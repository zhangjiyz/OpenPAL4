// Included after the private RmlCombatFactory::Impl and Encounter definitions.
bool RmlCombatFactory::ReadBattleHud(BattleHud& hud) const {
    auto* p=impl_->current.get();
    if(!p || !p->application || p->pages.View(Page::ending).Presented() ||
       p->quickView->Presented())return false;
    auto& platform=p->application->Platform();
    auto* live=platform.LiveBattle();
    if(!live)return false;
    auto& start=platform.Start();
    auto* stage=start.StageEntry();
    if(!stage || !start.WorldScene() || stage->PlayerStage().empty())return false;
    hud.area=start.WorldScene()->Area();
    auto& targets=live->Battle().Targets();
    auto& manager=start.ManagerEvents();
    auto& role=p->pages.View(Page::role);
    const auto& active=stage->PlayerStage();
    const auto& roster=start.Roster();
    const auto candidates=targets.Active()?targets.Candidates():std::vector<uint32_t>{};
    auto finish=[&](BattleHud::Actor& a) {
        if(!a.reserve && manager.HasActor(a.token))
            a.progress=int(std::clamp(manager.Progress(a.token),0.f,64.f)*100);
        a.eligible=targets.Active() && std::ranges::find(candidates,a.token)!=candidates.end()
                   && targets.IsValidTarget(a.token);
        hud.actors.push_back(std::move(a));
    };
    for(const auto& e:roster.Players()){
        auto& m=*e.model;
        BattleHud::Actor a;
        a.token=e.actor;
        a.role=int(m.RoleId())-1001;
        a.reserve=std::ranges::find(active,e.actor)==active.end();
        a.hp=m.CurrentStat(7); a.rage=m.CurrentStat(8); a.mp=m.CurrentStat(9);
        a.dead=m.ActorState().current[77]==3u || a.hp<=0;
        a.maxHp=m.Stat(0); a.maxMp=m.Stat(2);
        if(!a.reserve && e.position<3 && roster.Players().size()>active.size() && role.Presented()){
            const auto key="BtnSubstitution"+std::to_string(e.position+1);
            a.canSwap=role.IsEnabled(key) && role.IsVisible(key,true);
        }
        finish(a);
    }
    for(auto token:stage->Stage()){
        auto& m=start.Registry().Monster(token);
        BattleHud::Actor a;
        a.token=token;
        a.hp=m.CurrentStat(7);
        a.dead=m.HealthState()==3 || a.hp<=0;
        {
            const auto text=[&](const char* key)->std::string {
                const auto* field=m.BaseProperties().Find(key);
                if(field)if(auto* str=std::get_if<std::string>(field))return *str;
                return {};
            };
            a.icon=text("MA_ICON");
            a.description=text("MA_DESC");
            if(a.description.empty())a.description=text("MA_NAME");
        }
        finish(a);
    }
    if(!impl_->ui.CombatInputActive() || p->choice.Visible() || impl_->ui.TutorialVisible())return true;
    hud.active=live->PlayerReady().ControlActor();
    auto& action=p->pages.View(Page::action);
    if(auto modal=p->pages.SecondaryModal();modal && modal->Presented())rmlui::SelectorFor(*modal).Read(hud);
    else if(targets.Active()){
        hud.mode=BattleHud::target;
        hud.selectedTarget=targets.CurrentTarget();
        switch(targets.CurrentAction()){
        case CombatActionKind::Attack: hud.selected=0; break;
        case CombatActionKind::Magic: hud.selected=1; break;
        case CombatActionKind::Stunt: hud.selected=2; break;
        case CombatActionKind::Property: hud.selected=3; break;
        default: break;
        }
    }else if(action.Presented()){
        hud.mode=BattleHud::command;
        for(int i=0;i<6;++i){
            if(action.IsEnabled(commandControls[i]))hud.enabled|=1<<i;
            if(action.IsSelected(commandControls[i]))hud.selected=i;
        }
    }
    return true;
}

// Crop the original Rml window after presenting the upper screen. The
// framebuffer and command images are reused until the displayed state changes.
void RmlCombatFactory::CaptureBattleWindow(BattleHud& hud,int lowerWidth){
    auto* p=impl_->current.get();
    if(!p || hud.window || lowerWidth<=0)return;
    const bool command=hud.mode<=BattleHud::command || hud.mode==BattleHud::target;
    if(hud.mode==BattleHud::target && (hud.selected<0 || hud.selected>=6))return;
    if(command){
        if(!p->commands)p->commands=std::make_unique<SecondaryCommands>(p->pages,impl_->assets,impl_->reader);
        p->commands->Prepare(hud,lowerWidth);
        if((hud.window=p->commands->image))return;
    }else if(p->commands && p->commands->pressed)p->commands->Release();
    auto modal=p->pages.SecondaryModal();
    if(!command && (!modal || !modal->Presented()))return;
    auto& view=command?*p->commands->view:*modal;
    auto& device=impl_->vulkan.Backend().device();
    if(!device.resourceChangesAllowed() || SelectedRenderTarget(device))return;
    view.Update(0);
    const auto region=hud.mode==BattleHud::target?commandControls[hud.selected]:
                      command?"StaticControlPanel":"WinSelect";
    const auto [x,y,w,h]=view.PhysicalRectangle(region);
    const portable::RenderTextureOptions size{int(std::ceil(w)),int(std::ceil(h)),portable::RenderTextureFormat::rgba8};
    if(size.width<=0 || size.height<=0)return;
    auto& target=p->selectorTarget;
    std::string error;
    if(!target || target->options()!=size){
        target=CreateVulkanRenderTexture(impl_->vulkan.NativeHost(),device,size,error);
        if(!target)throw std::runtime_error(error);
    }
    auto& renderer=*Rml::GetRenderInterface();
    if(!device.setRenderTarget(target.get(),error))throw std::runtime_error(error);
    try {
        if(!device.beginFrame({0,0,0,0},error))throw std::runtime_error(error);
        SetRmlVulkanOrigin(renderer,int(std::round(x)),int(std::round(y)));
        if(command)p->commands->context->Render();
        else rmlui::DrawSecondarySelector(view);
        SetRmlVulkanOrigin(renderer,0,0);
        if(!device.endFrame(error) || !device.present(error) || !device.setRenderTarget(nullptr,error))
            throw std::runtime_error(error);
    } catch(...) {
        SetRmlVulkanOrigin(renderer,0,0);
        if(IsFrameActive(device) && device.endFrame(error))device.present(error);
        device.setRenderTarget(nullptr,error);
        throw;
    }
    hud.window=std::make_shared<BattleHud::Window>(BattleHud::Window{size.width,size.height,target->CapturePixels().rgba});
    if(command)p->commands->image=hud.window;
    else rmlui::SelectorFor(view).image=hud.window;
}

void RmlCombatFactory::HandleBattleTap(const BattleTap& tap){
    auto* p=impl_->current.get();
    if(!p || !p->application || !impl_->ui.CombatInputActive() ||
       impl_->ui.TutorialVisible() || p->choice.Visible())return;
    auto& platform=p->application->Platform();
    auto* live=platform.LiveBattle();
    if(!live || !platform.Start().StageEntry())return;
    auto& targets=live->Battle().Targets();
    if(tap.kind==BattleTap::back){
        if(p->selectors.SelectorVisible() || targets.Active())impl_->ui.DispatchCombatKey(1u);
    }else if(auto modal=p->pages.SecondaryModal();modal && modal->Presented()){
        // Activation can close the modal. Hold its view until dispatch returns.
        rmlui::SelectorFor(*modal).Handle(p->selectors,*modal,tap);
    }else if(targets.Active()){
        const auto candidates=targets.Candidates();
        if((tap.kind==BattleTap::select || tap.kind==BattleTap::highlight) &&
           std::ranges::find(candidates,tap.actor)!=candidates.end() &&
           targets.IsValidTarget(tap.actor)){
            targets.Select(tap.actor);
            if(tap.kind==BattleTap::select)targets.Confirm();
        }
    }else if(p->pages.View(Page::action).Presented()){
        if(p->commands && (tap.kind==BattleTap::action || tap.kind==BattleTap::press || tap.kind==BattleTap::cancel)){
            p->commands->Touch(tap);
        }else if(tap.kind==BattleTap::substitute){
            BattleHud hud;
            if(ReadBattleHud(hud) && std::ranges::any_of(hud.actors,[&](const auto& a){
                    return a.canSwap && a.token==tap.actor;
                }))platform.Start().Substitute(tap.actor);
        }
    }
}
