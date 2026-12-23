// Included by rmlui_combat_factory.cpp in its anonymous namespace.
constexpr std::array commandControls{"BtnAttack","BtnMagic","BtnStunt","BtnArticle","BtnDefend","BtnFlee"};

// The original Action page closes between turns. Keep a second instance of
// the same document, at the lower screen's density, for its disabled state.
// Only the live controller can activate a command.
struct SecondaryCommands {
    struct RemoveContext {
        void operator()(Rml::Context*)const { Rml::RemoveContext(kCommandContext); }
    };
    std::unique_ptr<Rml::Context,RemoveContext> context;
    std::shared_ptr<portable::ControlPageView> view;
    std::shared_ptr<const BattleHud::Window> image;
    int enabled{-1},selected{-1},width{};
    bool badge{},pressed{};

    SecondaryCommands(RmlCombatPages& pages,const std::string& assets,portable::UiReader reader)
        :context(Rml::CreateContext(kCommandContext,{800,600})){
        if(!context)throw std::runtime_error("cannot create secondary command context");
        view=rmlui::CreateControlPageView(*context,assets,std::move(reader),"CombatActionConsoleWindow");
        view->BindInput([&pages](const auto& event){pages.SecondaryAction(event);});
        view->SetPresented(true);
    }

    void Release(){
        if(pressed)view->PointerCancel();
        pressed=false;
        view->PointerMove(-1000,-1000);
        if(auto* focus=context->GetFocusElement())focus->Blur();
        image.reset();
    }

    void Prepare(const BattleHud& hud,int lowerWidth){
        const bool target=hud.mode==BattleHud::target;
        const int mask=target ? 1<<hud.selected : hud.enabled;
        if(width==lowerWidth && enabled==mask && selected==hud.selected && badge==target)return;
        Release();
        width=lowerWidth;
        enabled=mask;
        selected=hud.selected;
        badge=target;
        // The 180dp panel occupies 560 of the lower display's 1200 design units.
        const int units=std::clamp(int(std::lround(width*(560.f/1200)*200/180)),200,1000);
        context->SetDimensions({4*units,3*units});
        for(int i=0;i<6;++i){
            view->SetEnabled(commandControls[i],(mask&(1<<i))!=0);
            view->SetSelected(commandControls[i],selected==i);
        }
    }

    void Touch(const BattleTap& tap){
        if(tap.kind==BattleTap::cancel){Release();return;}
        if(tap.value<0 || tap.value>=10000 || tap.actor>=10000)return;
        const auto [x,y,w,h]=view->Rectangle("StaticControlPanel");
        if(tap.kind==BattleTap::press && pressed)Release();
        view->PointerMove(x+w*tap.value/10000.f,y+h*tap.actor/10000.f);
        if(!pressed)view->PointerDown();
        pressed=true;
        image.reset();
        if(tap.kind==BattleTap::action){
            view->PointerUp();
            pressed=false;
            Release();
        }
    }
};
