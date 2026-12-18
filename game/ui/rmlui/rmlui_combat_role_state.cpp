#include "core/combat/combat_role_actor_payload.h"
#include "rmlui_combat_role_state.h"
#include "core/combat/combat_role_state_window.h"
#include "ui/game/ui_icon_catalog.h"
#include "core/scripting/native_script_event_router.h"
#include "core/combat/system_owner.h"
#include "core/combat/timed_events.h"
#include "core/combat/combat_actor_event_dispatcher.h"
#include "core/combat/combat_actor_registry.h"
#include "core/combat/portable_combat_actor_state_queries.h"
#include "core/combat/combat_player_model.h"
#include "core/combat/combat_property_chain.h"
#include "core/combat/combat_skill_execution.h"
#include "core/combat/combat_stage_entry.h"
#include "core/combat/combat_start_owner.h"
#include "core/characters/player.h"
#include <array>
#include <bit>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace pal4::sdl_game {

struct RmlCombatRoleState::Impl final:pal4::ICombatRoleStateElementsRuntime,
    pal4::ICombatRoleStateVisibilityRuntime,pal4::IUiIconImagesRuntime {
    static constexpr std::uint32_t owner=0x79000000u,control_base=0x60000000u,image_base=0x50000000u,
        callback_base=0x48000000u,event_token=0x47000000u,router_token=1u;
    portable::ControlPageView& view;portable::DialogAssets assets;std::uint32_t main_console;
    pal4::portable::CombatStartOwner& start;
    pal4::portable::CombatSkillExecution& skills;pal4::portable::ChapterCombatSystemOwner& system;
    pal4::portable::ChapterCombatTimedEvents& timers;pal4::portable::PlayerRoster& party;
    pal4::NativeScriptEventRouter& router;pal4::portable::ICombatActorEventDispatcher& actor_events;
    ActorDecoder actor_decoder;StatDecoder stat_decoder;StatusClick status_click;
    pal4::portable::CombatActorStateQueries queries;
    std::array<std::uint32_t,131> image{};std::map<std::uint32_t,std::string> controls;
    std::map<std::uint32_t,portable::UiImage> images;
    std::map<std::pair<std::uint32_t,std::string>,std::uint32_t> image_keys;
    std::map<std::uint32_t,std::uint32_t> control_images;
    std::map<std::uint32_t,std::array<float,2>> source_bar_sizes;
    std::map<std::uint32_t,std::uint32_t> button_values,callback_words;
    std::map<std::uint32_t,bool> dirty;
    std::map<std::uint32_t,std::uint32_t> click_methods;
    struct Cursor{std::vector<std::uint32_t> actors;std::size_t pos{};};
    struct Status{std::vector<std::int32_t> values;std::size_t pos{};};
    std::map<std::uint32_t,Cursor> cursors;std::map<std::uint32_t,Status> statuses;
    std::array<std::uint32_t,9> subscriptions{};
    std::uint32_t next_control{},next_image{},next_callback{},next_cursor{1u};
    std::uint32_t current_actor{},current_stat{};std::uint8_t blink{};bool visible{},closed{},dispatching{};
    Impl(portable::ControlPageView& v,portable::UiReader read,std::uint32_t console,pal4::portable::CombatStartOwner& s,
        pal4::portable::CombatSkillExecution& k,pal4::portable::ChapterCombatSystemOwner& c,
        pal4::portable::ChapterCombatTimedEvents& t,pal4::portable::PlayerRoster& p,
        pal4::NativeScriptEventRouter& r,pal4::portable::ICombatActorEventDispatcher& e,
        ActorDecoder decoder,StatDecoder stat,StatusClick click)
        :view(v),assets(std::move(read)),main_console(console),start(s),skills(k),system(c),timers(t),party(p),router(r),actor_events(e),
         actor_decoder(std::move(decoder)),stat_decoder(std::move(stat)),status_click(std::move(click)),queries(k){
        if(!main_console || !start.StageEntry() || !start.OwnsPlayers(party) ||
           system.ReadWord(system.Token()+412u)!=timers.Address() || !actor_decoder || !stat_decoder || !status_click)
            throw std::invalid_argument("Role frame requires live UI, actor, timer and event owners");
        try{(void)pal4::CombatRoleStateWindow::InitializeControls(owner,*this);Subscribe();}
        catch(...){Unsubscribe();throw;}
    }
    ~Impl(){try{Close();}catch(...){std::terminate();}}
    const std::string& Window(std::uint32_t id) const {return controls.at(id);}
    std::uint32_t Token(std::string name){
        for(const auto& [id,item]:controls)if(item==name)return id;
        const auto id=control_base+(++next_control)*0x1000u;
        controls.emplace(id,std::move(name));
        return id;
    }
    std::optional<portable::UiImage> Image(std::uint32_t id) const {
        if(!id)return std::nullopt;
        return images.at(id);
    }
    pal4::portable::CombatPlayerModel& Player(std::uint32_t actor){return start.Registry().Player(actor);}
    std::uint32_t ReadWord(std::uint32_t a)override{
        if(a>=owner && a<owner+524u && !(a%4u))return image[(a-owner)/4u];
        if(a>=callback_base && a<callback_base+0x100000u)return callback_words.at(a);
        if(a==event_token+8u)return current_actor;
        if(a==event_token+4u)return current_stat;
        if(a>=804u && start.Registry().Contains(a-804u))return start.Registry().Kind(a-804u)==pal4::portable::CombatActorKind::player?1u:2u;
        if(a>=1192u && start.Registry().Contains(a-1192u))return Player(a-1192u).RoleData().words[4];
        if(a>=280u && controls.contains(a-280u))return button_values[a-280u];
        if(a>=1712u && controls.contains(a-1712u))return control_images[a-1712u];
        throw std::out_of_range("Role frame word");
    }
    void WriteWord(std::uint32_t a,std::uint32_t v)override{
        if(a>=owner && a<owner+524u && !(a%4u)){image[(a-owner)/4u]=v;return;}
        if(a>=callback_base && a<callback_base+0x100000u){callback_words[a]=v;return;}
        if(a>=280u && controls.contains(a-280u)){button_values[a-280u]=v;return;}
        throw std::out_of_range("Role frame word write");
    }
    std::uint8_t ReadByte(std::uint32_t a)override{
        if(a==0x8f95b4u)return blink;
        if(a>=892u && start.Registry().Contains(a-892u))return dirty[a-892u]?1u:0u;
        throw std::out_of_range("Role frame byte");
    }
    void WriteByte(std::uint32_t a,std::uint8_t v)override{
        if(a==0x8f95b4u){blink=v;return;}
        if(a>=892u && start.Registry().Contains(a-892u)){dirty[a-892u]=v!=0;return;}
        throw std::out_of_range("Role frame byte write");
    }
    std::uint32_t Allocate(std::uint32_t bytes)override{if(bytes!=12u)throw std::invalid_argument("Role callback size");return callback_base+(++next_callback)*16u;}
    static constexpr std::array<std::string_view,4> set_names{"kuang0","zi0","gy0","zhujiemian0"};
    static constexpr std::array<const char*,4> set_files{"imagesets/kuang_0.imageset","imagesets/zi_0.imageset",
        "imagesets/gy_0.imageset","imagesets/zhujiemian_0.imageset"};
    std::uint32_t GetImageset(std::string_view name)override{
        for(std::size_t i=0;i<set_names.size();++i)if(set_names[i]==name)return static_cast<std::uint32_t>(i+1);
        throw std::invalid_argument("unknown Combat Role imageset");
    }
    std::uint32_t GetImage(std::uint32_t set,std::string_view name)override{
        if(!set || set>set_files.size())throw std::invalid_argument("Combat Role imageset");
        const auto key=std::pair{set,std::string(name)};
        if(const auto it=image_keys.find(key);it!=image_keys.end())return it->second;
        const auto picture=assets.Image(set_files[set-1],key.second);
        const auto id=image_base+(++next_image)*4u;
        images.emplace(id,picture);
        image_keys.emplace(key,id);
        return id;
    }
    std::uint32_t GetImage(std::string_view set,std::string_view name)override{return GetImage(GetImageset(set),name);}
    std::string ConvertToUtf8(const std::string& text)override{return text;}
    std::uint32_t GetWindowByName(std::uint32_t id,const std::string& name)override{
        constexpr std::string_view prefix="CombatRoleState/";
        if(id!=owner || !name.starts_with(prefix))throw std::invalid_argument("Role frame control name");
        return Token(name.substr(prefix.size()));
    }
    void SetFont(std::uint32_t id,std::string_view font)override{
        if(font!="Figures5")throw std::invalid_argument("Combat Role source font");
        view.SetBitmapFont(Window(id),"fonts/Figures5.font",0u,2u);
    }
    float GetWidth(std::uint32_t id)override{
        const auto& name=Window(id);
        const auto width=view.RelativeSize(name)[0];
        const auto rect=view.Rectangle(name);
        source_bar_sizes.emplace(id,std::array{width*view.ParentSize(name)[0],rect[3]});
        return width;
    }
    std::uint32_t SubscribeClick(std::uint32_t id,pal4::CombatRoleStateClickEvent event,std::uint32_t callback)override{
        const auto method=callback_words.at(callback+4u);if(callback_words.at(callback+8u)!=owner)throw std::invalid_argument("Role callback owner");
        const auto required=event==pal4::CombatRoleStateClickEvent::ButtonClicked
            ? pal4::CombatRoleStateWindow::kButtonCallback : pal4::CombatRoleStateWindow::kMouseCallback;
        if(method!=required || !click_methods.emplace(id,method).second)
            throw std::invalid_argument("Combat Role click registration");
        view.SetInputBlocker(Window(id),true);
        callback_words.erase(callback);callback_words.erase(callback+4u);callback_words.erase(callback+8u);
        return id;
    }
    void ReleaseSubscription(std::uint32_t id)override{if(!click_methods.contains(id))throw std::invalid_argument("Role click connection");}
    bool Pointer(const portable::ControlPointerEvent& event){
        if(closed || !visible || event.kind!=portable::ControlPointerEvent::Kind::activate)return false;
        for(const auto& [id,method]:click_methods){
            if(Window(id)!=event.control || !view.IsVisible(event.control,true) || !view.IsEnabled(event.control))continue;
            if(method==pal4::CombatRoleStateWindow::kMouseCallback){status_click();return true;}
            const auto actor=button_values[id];
            if(!actor || !IsCommandOrTargetSelection())return false;
            auto lease=start.Registry().Retain(actor);
            (void)start.Substitute(actor);
            return true;
        }
        return false;
    }
    std::uint32_t CleanupTemporaryString()override{return 0u;}
    void SetImage(std::uint32_t id,std::uint32_t value)override{view.SetImage(Window(id),Image(value));control_images[id]=value;}
    void SetWidth(std::uint32_t id,float value)override{
        const auto& name=Window(id);
        view.SetSize(name,{value*view.ParentSize(name)[0],source_bar_sizes.at(id)[1]});
    }
    void SetText(std::uint32_t id,std::string_view text)override{view.SetText(Window(id),text);}
    void SetControlVisible(std::uint32_t id,bool value)override{view.SetVisible(Window(id),value);}
    void SetControlEnabled(std::uint32_t id,bool value)override{view.SetEnabled(Window(id),value);}
    bool IsCommandOrTargetSelection()override{const auto v=system.ReadWord(system.Token()+508u);return v==4u || v==5u;}
    std::uint32_t InsertCursor(std::vector<std::uint32_t> actors){const auto id=next_cursor++;cursors.emplace(id,Cursor{std::move(actors),0u});return id;}
    std::uint32_t OpenCandidateIterator()override{std::vector<std::uint32_t> items;for(const auto& e:start.Roster().Players())items.push_back(e.actor);return InsertCursor(std::move(items));}
    std::uint32_t OpenActiveRoleIterator()override{return InsertCursor(start.StageEntry()->PlayerStage());}
    bool IteratorAtEnd(std::uint32_t id)override{const auto& c=cursors.at(id);return c.pos==c.actors.size();}
    std::uint32_t CurrentActor(std::uint32_t id)override{const auto& c=cursors.at(id);return c.actors.at(c.pos);}
    void AdvanceIterator(std::uint32_t id)override{++cursors.at(id).pos;}
    void ReleaseIterator(std::uint32_t id)override{if(cursors.erase(id)!=1u)throw std::invalid_argument("Role roster cursor");}
    std::uint32_t ReleaseActiveRoleIterator(std::uint32_t id)override{ReleaseIterator(id);return 0u;}
    bool ActorCheckState3(std::uint32_t actor)override{return queries.SecondaryState(actor)==3u;}
    bool ActorIsStateZero(std::uint32_t actor)override{return start.ManagerEvents().ActionState(actor)==0u;}
    std::int32_t ActorActionCount(std::uint32_t actor)override{for(const auto& e:start.Roster().Players())if(e.actor==actor)return static_cast<std::int32_t>(e.position);throw std::invalid_argument("Role actor absent from roster");}
    std::int32_t ActorStat(std::uint32_t actor,std::uint32_t stat)override{return Player(actor).CurrentStat(stat);}
    std::int32_t ActorStatMaximum(std::uint32_t actor,std::uint32_t stat)override{return Player(actor).Stat(stat);}
    std::uint32_t GetIconImage(std::uint32_t portrait,std::uint32_t category,std::uint32_t variant)override{
        if(variant)throw std::invalid_argument("Role portrait variant");
        return pal4::UiIconCatalog::GetIconImageForPlayerState(portrait,category,party.Slots()[0].name=="102",*this);
    }
    void SetBackgroundImage(std::uint32_t id,std::uint32_t value)override{view.SetBackgroundImage(Window(id),Image(value));}
    std::uint32_t OpenStatusIterator(std::uint32_t actor,bool secondary)override{const auto id=next_cursor++;statuses.emplace(id,Status{skills.StatusIconIds(actor,!secondary),0u});return id;}
    bool StatusIteratorAtEnd(std::uint32_t id)override{const auto& s=statuses.at(id);return s.pos==s.values.size();}
    std::int32_t StatusValue(std::uint32_t id)override{const auto& s=statuses.at(id);return s.values.at(s.pos);}
    void AdvanceStatusIterator(std::uint32_t id)override{++statuses.at(id).pos;}
    std::uint8_t ReleaseStatusIterator(std::uint32_t id)override{if(statuses.erase(id)!=1u)throw std::invalid_argument("Role status cursor");return 0u;}
    std::uint32_t GetDialogDataFromParam(std::uint32_t p)override{if(p!=event_token)throw std::invalid_argument("Role event payload");return current_actor;}
    std::int32_t PlayerRosterCount()override{return static_cast<std::int32_t>(start.Roster().Players().size());}
    std::uint32_t ActorAtRoleSlot(std::uint32_t slot)override{for(const auto actor:start.StageEntry()->PlayerStage())if(ActorActionCount(actor)==static_cast<std::int32_t>(slot))return actor;return 0u;}
    std::int32_t ActorStatusKind(std::uint32_t actor)override{return static_cast<std::int32_t>(queries.SecondaryState(actor));}
    std::int32_t ActorElement(std::uint32_t actor)override{return std::bit_cast<std::int32_t>(skills.Property(actor).Query236());}
    void SetImageColours(std::uint32_t id,const std::array<std::uint32_t,4>& bits)override{
        view.SetImageColour(Window(id),{std::bit_cast<float>(bits[0]),std::bit_cast<float>(bits[1]),
            std::bit_cast<float>(bits[2]),std::bit_cast<float>(bits[3])});
    }
    void SetParent(std::uint32_t a,bool value,std::uint32_t parent)override{
        if(a!=owner || (value && parent!=main_console) || (!value && parent))throw std::invalid_argument("Role visibility parent");
        view.SetPresented(value);visible=value;
    }
    std::uint8_t StartColourTimer(std::uint32_t a)override{
        if(a!=owner || system.ReadWord(system.Token()+412u)!=timers.Address())throw std::invalid_argument("Role timer owner");
        timers.Repeat("FlushRoleHead",.5f,[this]{(void)pal4::CombatRoleStateWindow::RefreshCombatantColours(owner,*this);});return 0u;
    }
    std::uint8_t StopColourTimer(std::uint32_t a)override{if(a!=owner)throw std::invalid_argument("Role timer owner");(void)timers.CancelTimer("FlushRoleHead");return 0u;}
    void Subscribe();
    void Unsubscribe()noexcept{for(auto& id:subscriptions){if(id)(void)router.Unsubscribe(id);id=0u;}}
    void Close(){
        if(closed)return;
        Unsubscribe();
        if(visible)(void)pal4::CombatRoleStateWindow::SetVisibility(owner,false,0u,*this);
        // The view outlives this battle. Do not let the next role owner use
        // this battle's last fill as its full-scale width.
        for(const auto& [id,size]:source_bar_sizes)view.SetSize(Window(id),size);
        closed=true;
    }
};
void RmlCombatRoleState::Impl::Subscribe(){
    constexpr std::array<const char*,9> names{"re_join_stage","re_attr_int_ext_changed","re_leave_stage",
        "re_can_take_action","stop_select_target","ae_end_action","ae_become_alive","re_can_take_action","combat_prepare"};
    for(std::size_t i=0;i<names.size();++i){
        subscriptions[i]=router.Subscribe(router.Key(names[i]),2u,[this,i](std::uint32_t payload){
            if(closed || dispatching)throw std::logic_error("Role event reentered or retired");
            dispatching=true;
            struct Reset{Impl& p;~Reset(){p.current_actor=0;p.current_stat=0;p.dispatching=false;}} reset{*this};
            if(i==0u || i==2u)current_actor=payload;
            else if(i==1u){const auto [actor,stat]=stat_decoder(payload);current_actor=actor;current_stat=stat;}
            else if(i==6u)current_actor=pal4::portable::DecodeCombatRoleAliveActor(start.Registry(),payload);
            else if(i==7u)current_actor=actor_decoder(payload);
            auto lease=current_actor?start.Registry().Retain(current_actor):pal4::portable::CombatActorRegistry::Lease{};
            switch(i){
            case 0u:(void)pal4::CombatRoleStateWindow::OnCharacterDisplayEvent(owner,event_token,*this);break;
            case 1u:(void)pal4::CombatRoleStateWindow::OnCombatantStatEvent(owner,event_token,*this);break;
            case 2u:pal4::CombatRoleStateWindow::OnRoleDisplayEvent(owner,event_token,*this);break;
            case 3u:pal4::CombatRoleStateWindow::RefreshSubstitutionButtons(owner,*this);break;
            case 4u:pal4::CombatRoleStateWindow::DisableSubstitutionButtons(owner,*this);break;
            case 5u:
                // VK keeps +892 in this view, not in the skill owner. A single
                // action can change permanent/timed icons on every party member.
                // Invalidate once at action end, never per frame or only on ready.
                for(const auto actor:start.StageEntry()->PlayerStage())dirty[actor]=true;
                (void)pal4::CombatRoleStateWindow::UpdateAllCharacterImages(owner,*this);
                break;
            case 6u:case 7u:(void)pal4::CombatRoleStateWindow::OnCharacterImageEvent(owner,event_token,*this);break;
            case 8u:(void)pal4::CombatRoleStateWindow::RefreshCombatantVisibility(owner,*this);break;
            default:throw std::logic_error("unknown Role event");
            }
        });
    }
}
RmlCombatRoleState::RmlCombatRoleState(portable::ControlPageView& view,portable::UiReader read,std::uint32_t console,
    pal4::portable::CombatStartOwner& start,pal4::portable::CombatSkillExecution& skills,
    pal4::portable::ChapterCombatSystemOwner& system,pal4::portable::ChapterCombatTimedEvents& timers,
    pal4::portable::PlayerRoster& party,pal4::NativeScriptEventRouter& router,
    pal4::portable::ICombatActorEventDispatcher& events,ActorDecoder actor,StatDecoder stat,StatusClick click)
    :impl_(std::make_unique<Impl>(view,std::move(read),console,start,skills,system,timers,party,router,events,
        std::move(actor),std::move(stat),std::move(click))){}
RmlCombatRoleState::~RmlCombatRoleState()=default;
void RmlCombatRoleState::SetVisible(bool value,std::uint32_t parent){
    if(impl_->closed)throw std::logic_error("Role frame is closed");
    if((value && parent!=impl_->main_console) || (!value && parent))
        throw std::invalid_argument("Role visibility parent");
    if(impl_->visible==value)return;
    try{(void)pal4::CombatRoleStateWindow::SetVisibility(Impl::owner,value,parent,*impl_);}
    catch(...){if(value){(void)impl_->StopColourTimer(Impl::owner);impl_->SetParent(Impl::owner,false,0u);}throw;}
}
void RmlCombatRoleState::Close(){impl_->Close();}
void RmlCombatRoleState::RefreshActor(std::uint32_t actor){
    if(impl_->closed)throw std::logic_error("Role frame is closed");
    auto lease=impl_->start.Registry().Retain(actor);(void)pal4::CombatRoleStateWindow::UpdateCharacterDisplay(Impl::owner,actor,*impl_);
}
void RmlCombatRoleState::RefreshStatus(std::uint32_t actor){
    if(impl_->closed)throw std::logic_error("Role frame is closed");
    auto lease=impl_->start.Registry().Retain(actor);impl_->WriteByte(actor+892u,1u);
    (void)pal4::CombatRoleStateWindow::UpdateCharacterImages(Impl::owner,actor,*impl_);
}
bool RmlCombatRoleState::Pointer(const portable::ControlPointerEvent& event){return impl_->Pointer(event);}
}
