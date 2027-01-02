#include "../../render/vulkan/sdl_player_platform.h"
#include "core/combat/encounter_entry.h"
#include "../../ui/rmlui/views/original_atlas_reader.h"
#include "../../ui/rmlui/views/original_image.h"
#include "../../ui/rmlui/views/control_list_viewport.h"
#include "ui/game/tutorial_assets.h"
#include "../../ui/rmlui/views/session.h"
#include "../../app/sdl/graphics_context.h"
#include "../../ui/rmlui/rmlui_combat_pages.h"
#include "../../ui/rmlui/rmlui_combat_session.h"
#include "../../ui/rmlui/rmlui_combat_ending_input.h"
#include "../../ui/rmlui/rmlui_combat_ending_layout.h"
#include "../../ui/rmlui/rmlui_combat_choice.h"
#include "../../ui/rmlui/rmlui_combat_sequence.h"
#include "../../ui/rmlui/rmlui_player_views.h"
#include "core/combat/system_owner.h"
#include "core/session/game_session.h"
#include "ui/game/dialog.h"
#include "core/combat/combat_actor_registry.h"
#include "core/combat/combat_command_selection.h"
#include "core/combat/combat_player_model.h"
#include "core/combat/combat_monster_model.h"
#include "core/objects/object_memory.h"
#include "core/characters/original_player_data.h"
#include "core/scripting/native_script_event_router.h"
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <array>
#include <iostream>
#include <cmath>
#include <stdexcept>

using namespace pal4::portable;
using namespace pal4::sdl_game;
using namespace pal4::vulkan;
namespace {
void Check(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
struct Stats final:ICombatLiveStatEvents {
    void MirrorCurrentStat4(std::int32_t) override {throw std::logic_error("unexpected stat event");}
    void HealthStateChanged(std::int32_t,std::int32_t) override {throw std::logic_error("unexpected health event");}
    void BecameAlive() override {throw std::logic_error("unexpected revive");}
    void CurrentStatChanged(std::uint32_t,std::int32_t,std::int32_t) override {throw std::logic_error("unexpected stat write");}
};
struct Selection final:ICombatAttackSelection {
    std::uint32_t AttackMode(std::uint32_t) override{return 0;}
    std::optional<std::uint32_t> FirstOpposingActor(std::uint32_t) override{return {};}
};
}
int main(int argc,char** argv) try {
    Check(argc==6,"usage: combat-pages-contract GAME_DATA VERT_SPV FRAG_SPV UI_ASSETS LOG");
    {
        struct Stage {
            void VisitMonsters(const std::function<void(unsigned)>& visit){visit(1);}
            void VisitPlayers(const std::function<void(unsigned)>& visit){visit(2);visit(3);}
        } stage;
        std::vector<unsigned> order;
        const auto begin=[&](unsigned actor){order.push_back(actor);};
        const auto notice=[&](int count){order.push_back(100+count);};
        PrepareEncounter(stage,0,1,begin,notice);
        Check(order.empty(),"ordinary encounter changed facing or posted hint");
        PrepareEncounter(stage,1,1,begin,notice);
        PrepareEncounter(stage,2,3,begin,notice);
        PrepareEncounter(stage,0,2,begin,notice);
        Check(order==std::vector<unsigned>{1,2,3,103,102},"encounter side or group count changed");
        Check(EncounterNotice("groups: %d!",3)=="groups: 3!","incorrect encounter text");
    }
    SDL_SetMainReady();Check(SDL_Init(SDL_INIT_VIDEO)==0,SDL_GetError());struct Quit{~Quit(){SDL_Quit();}} quit;
    auto graphics=CreateVulkanGraphicsContext("Combat pages contract",800,600,SDL_WINDOW_HIDDEN);
    ChapterHost chapter;chapter.game_data=argv[1];
    unsigned fontReads{};
    auto reader=[&](std::string_view member){
        if(member.ends_with(".ttf") || member.ends_with(".ttc"))++fontReads;
        return ReadUiMember(chapter,member);
    };
    SdlPlayerPlatform platform(graphics->Window(),argv[2],argv[3],argv[4],argv[5],reader);
    const auto startupFontReads=fontReads;
    for(const std::string layout:{"CombatStuntSelectWindow","CombatPropertySelectWindow","CombatMagicSelectWindow"}){
        pal4::rmlui::Session session(platform.UiContext(),argv[4]);
        session.Resize(800,600);
        session.Open("controls",std::string(argv[4])+"/layouts/"+layout+".rml");
        DialogAssets assets(reader);
        const auto strip=pal4::rmlui::OriginalImageUri(ResolveTutorialImage(assets,"gy0","xuanzhekuang"));
        const auto mask=pal4::rmlui::OriginalImageUri(ResolveTutorialImage(assets,"OiramLook","MultiListSelectionBrush"));
        ControlListSnapshot state;
        state.columns={{"Name",.5f},{"Cost",.3f}};
        state.rows={{1,"",false,false,{{1,"Unavailable",true},{1,"10",true}}}};
        pal4::rmlui::ControlListViewport list(session,assets,layout,"List",state,{});
        list.PointerMove(state.area[2]+8,state.area[0]+5,true);
        list.PointerDown();
        list.PointerUp();
        Check(state.hover==0 && state.selected==0,"selector tap did not retain the unavailable row");
        for(int hover:{0,-1}){
            list.SetHover(hover,false);
            list.Build();
            const auto markup=session.Element("controls","List").GetInnerRML();
            Check(markup.find(strip)!=std::string::npos && markup.find(mask)==std::string::npos,
                  "combat selection must retain its focus strip without a white overlay");
        }
    }
    {
        pal4::rmlui::Session first(platform.UiContext(),argv[4]),second(platform.UiContext(),argv[4]);
        const auto metrics=first.SourceMetrics("systemBold",13);
        Check(metrics==second.SourceMetrics("systembold",13),"font metrics not shared across pages");
        Check(!first.SourceMetrics("missing-font",13),"missing metrics must use fallback");
    }
    {
        unsigned reads{};
        const auto counted=[&](std::string_view name){++reads;return reader(name);};
        pal4::rmlui::OriginalAtlasReader cache(counted);
        const std::string uri="pal4-ui:imagesets/gy0.png?0,0,32,24,";
        for(const char* suffix:{"0","1","0,1"}){
            const auto actual=cache.Read(uri+suffix);
            const auto reference=pal4::rmlui::ReadOriginalImage(reader,uri+suffix);
            Check(actual.rgba==reference.rgba,"cached atlas changed UI pixels");
        }
        bool rejected=false;
        try{(void)cache.Read("pal4-ui:imagesets/gy0.png?4096,0,1,1,0");}
        catch(const std::invalid_argument&){rejected=true;}
        Check(reads==1 && rejected,"atlas hit reloaded or accepted invalid crop");
        pal4::rmlui::OriginalAtlasReader small(counted,1);
        (void)small.Read(uri+"0");(void)small.Read(uri+"1");
        Check(reads==3,"oversized atlas retained or shared with another reader");
    }
    const auto db=ReadOriginalDatabasePackage(chapter.game_data);const auto data=ReadOriginalPlayerData(db);
    ArenaSource source(chapter.game_data);PlayerRoster players;
    players.Prepare(data.roles,data.upgrades,[&](std::string_view model){return source.ReadOriginalActorResource(
        "gamedata\\PALActor\\"+std::string(model)+"\\",model,{},true);});
    Stats stats;const auto& slot=players.Slots()[0];CombatPlayerModel player(slot,{},slot.role.Text("RA_MODEL"),stats);
    CombatActorRegistry actors;const auto id=actors.Register(player);ObjectMemory memory;pal4::NativeScriptEventRouter router;Selection selection;
    CombatCommandSelection commands(memory,actors,router,selection);unsigned attacks{};
    const auto sub=router.Subscribe(router.Key("start_select_target"),3,[&](auto record){
        Check(commands.ReadWord(record,0)==id+716,"wrong live actor payload");++attacks;
    });
    RmlCombatPages pages(platform.UiContext(),argv[4],reader);
    bool rejected=false;try{pages.SetVisible(RmlCombatPages::Page::action,true);}catch(const std::logic_error&){rejected=true;}
    Check(rejected,"unbound Combat action page was accepted");
    pages.BindAction(commands,actors,[&]()->std::optional<std::uint32_t>{return id;},[](const auto&){});
    auto& action=pages.View(RmlCombatPages::Page::action);action.SetEnabled("BtnAttack",true);pages.SetVisible(RmlCombatPages::Page::action,true);
    platform.Frames().Bind();platform.Frames().BeginFrame();platform.UiFrames().Draw([&]{pages.Draw(0);});platform.Frames().Present();
    const auto bounds=action.Rectangle("BtnAttack");Check(bounds[2]>0 && bounds[3]>0,"original attack button has no bounds");
    pages.PointerMove(bounds[0]+bounds[2]/2,bounds[1]+bounds[3]/2);Check(pages.PointerDown(),"attack press not captured");
    pages.PointerCancel();Check(attacks==0,"cancel dispatched attack");
    pages.PointerMove(bounds[0]+bounds[2]/2,bounds[1]+bounds[3]/2);Check(pages.PointerDown() && pages.PointerUp(),"attack click not captured");
    Check(attacks==1,"attack did not dispatch original target selection");
    pages.SetVisible(RmlCombatPages::Page::action,false);pages.Bind(RmlCombatPages::Page::action,{});
    {
        bool suppressed{};unsigned chosen{};
        RmlCombatChoice choice(platform.UiContext(),argv[4],reader,[&](bool value){suppressed=value;});
        auto services=choice.Services();services.suppressScenarioDialog(true);Check(suppressed,"scenario dialog was not suppressed");
        services.showChoice("Combat?",[&](unsigned value){chosen=value;});
        platform.Frames().Bind();platform.Frames().BeginFrame();platform.UiFrames().Draw([&]{choice.Draw(0);});platform.Frames().Present();
        Check(choice.Key(205) && choice.Key(28) && chosen==2 && !choice.Visible(),"Combat normal choice did not dispatch original No selection");
        services.showChoice("Combat?",[&](unsigned value){chosen=value;});
        Check(choice.Key(28) && chosen==1 && !choice.Visible(),"Combat quick choice did not dispatch original Yes selection");
        services.suppressScenarioDialog(false);Check(!suppressed,"scenario dialog suppression was not restored");
    }
    {
        RmlPlayerViews views(platform.UiContext(),argv[4],chapter,{},reader);RmlChapterUi ui(chapter,views);
        ChapterCombatSystemOwner system;RmlCombatSessionServices services;
        for(auto& page:services.pages)page=[](const auto&){};
        services.visibility=[&](auto page,bool visible,auto){pages.SetVisible(page,visible);};
        services.inputActive=[] {return true;};services.choiceVisible=[] {return false;};services.key=[](auto key){return key==28;};
        services.createHint=[](auto v){return v;};services.cleanupHint=[](auto){};services.unsubscribeConsole=[](auto){};
        services.endCombat=[](auto){};services.console=[] {return 1u;};services.syncPlayers=[]{};services.mainConsoleToken=0x50000;
        unsigned updates{};services.update=[&](float){++updates;};
        unsigned publications{},retirements{};
        bool staged=false;
        services.publishStagedPages=[&]{++publications;staged=true;};
        services.retireStagedPages=[&]{if(staged){++retirements;staged=false;}};
        RmlCombatSession session(ui,pages,system,router,std::move(services));
        Check(ui.CombatInputActive() && ui.DispatchCombatKey(28),"Combat input owner was not routed");
        (void)pal4::CombatSystemUi::Show(system.Token(),session);
        Check(!pages.View(RmlCombatPages::Page::main).IsVisible("PanelMonsterInfo",true),
              "Combat Main must not show an unpopulated monster tooltip");
        Check(pages.View(RmlCombatPages::Page::main).Presented() && pages.View(RmlCombatPages::Page::action).Presented() &&
              pages.View(RmlCombatPages::Page::role).Presented(),"Combat Show did not open original pages");
        auto& role=pages.View(RmlCombatPages::Page::role);
        DialogAssets role_assets(reader);
        const auto original_bar=role.Rectangle("ImageHp1");
        Check(original_bar[2]>0 && original_bar[3]>0,"Combat Role source HP bar has no geometry");
        role.SetBitmapFont("StaticRoleHp1","fonts/Figures5.font",0u,2u);
        role.SetText("StaticRoleHp1","123");
        role.SetImage("ImgStatus10",role_assets.Image("imagesets/kuang_0.imageset","ding"));
        role.SetImage("ImageRole1",role_assets.Image("imagesets/gy_0.imageset","zhandoutianhe"));
        const auto role_state=role.Snapshot();
        Check(role_state.controls.at("StaticRoleHp1").text==std::optional<std::string>{"123"} &&
              role_state.controls.at("ImageRole1").image && role_state.controls.at("ImgStatus10").image,
              "Combat Role did not resolve original text and images");
        platform.Frames().Bind();platform.Frames().BeginFrame();platform.UiFrames().Draw([&]{ui.DrawCombat(.016f);});platform.Frames().Present();
        Check(updates==1,"Combat frame did not update live UI once");
        auto& main=pages.View(RmlCombatPages::Page::main);
        RmlCombatSequence sequence(main,reader);
        const auto combat_data=ReadOriginalCombatData(db);
        CombatMonsterModel monster(combat_data,2500,0);
        {
            CombatMonsterModel other(combat_data,2501,1);
            const auto first=actors.Register(monster),second=actors.Register(other);
            const auto inspect=[&](std::uint32_t target,const CombatMonsterModel& expected){
                pages.ShowMonsterInfo(actors,target);
                main.Update(0);
                const auto text=std::get<std::string>(*expected.BaseProperties().Find("MA_DESC"));
                const auto info=main.Snapshot();
                Check(main.IsVisible("PanelMonsterInfo",true) &&
                      info.controls.at("EditMonsterInfo").text==text && text.find('\n')!=std::string::npos,
                      "selected monster must display its own original multiline attributes");
                const auto box=main.Rectangle("EditMonsterInfo");
                const auto hit=main.HitControl(box[0]+box[2]/2,box[1]+box[3]/2);
                Check(box[2]>0 && box[3]>0 && hit!="EditMonsterInfo" && hit!="PanelMonsterInfo",
                      "monster information must not capture target input");
            };
            inspect(first,monster);
            inspect(second,other);
            pages.ShowMonsterInfo(actors,id);
            main.Update(0);
            Check(!main.IsVisible("PanelMonsterInfo",true),"friendly target left an enemy hint");
            inspect(first,monster);
            pages.ShowMonsterInfo(actors,0);
            main.Update(0);
            Check(!main.IsVisible("PanelMonsterInfo",true),"cancel left an enemy hint");
            actors.Unregister(first);
            actors.Unregister(second);
        }
        const auto* field=monster.BaseProperties().Find("MA_ICON");
        const auto* icon=field?std::get_if<std::string>(field):nullptr;
        Check(icon && !icon->empty(),"original monster icon is missing");
        pal4::NativeCombatSequence actors;
        actors.players.push_back({1u,0u,"101",32.f});
        actors.monsters.push_back({2u,0u,*icon,64.f});
        actors.all_monsters.push_back({2u,0u,{},0.f,false,true,false});
        sequence.Refresh(actors,2u);
        const auto state=main.Snapshot();
        Check(state.controls.at("StaticRole1").image.value_or("").size()>0 &&
              state.controls.at("StaticMonster1").image.value_or("").size()>0,
              "Combat sequence did not resolve original atlas images");
        {
            auto& context=platform.UiContext();
            Rml::Element* control=nullptr;
            for(int i=0;i<context.GetNumDocuments() && !control;++i)
                control=context.GetDocument(i)->QuerySelector("[data-name='StaticRole1']");
            auto* layer=control?control->QuerySelector(".normal"):nullptr;
            const auto& expected=*state.controls.at("StaticRole1").image;
            Check(layer && layer->GetAttribute<Rml::String>("src","")==expected,"Combat rail lost its actual image");
            // Hiding retains src. A same-image refresh must still restore
            // display, and a changed live src must override the cached URI.
            main.SetImage("StaticRole1",std::nullopt);
            context.Update();
            Check(!layer->IsVisible(),"Cleared Combat rail image remained visible");
            sequence.Refresh(actors,2u);
            context.Update();
            Check(layer->IsVisible() && layer->GetAttribute<Rml::String>("src","")==expected,
                  "Repeated Combat rail image did not become visible again");
            layer->SetAttribute("src",*state.controls.at("StaticMonster1").image);
            sequence.Refresh(actors,2u);
            Check(layer->GetAttribute<Rml::String>("src","")==expected,"Combat rail trusted stale image state");
        }
        for(const auto size:std::array{Rml::Vector2i{800,600},Rml::Vector2i{1280,720}}) {
            platform.UiContext().SetDimensions(size);
            const auto rail=main.PhysicalRectangle("StaticActionSequence");
            const float scale=size.y/600.f;
            const float left=rail[0]-10.f*scale,right=rail[0]+rail[2]-55.f*scale;
            const auto on_rail=[&](std::string_view name,float progress){
                const auto icon=main.PhysicalRectangle(name);
                const float x=left+(right-left)*(progress/64.f),y=rail[1]-15.f*scale;
                return std::abs(icon[0]-x)<1.1f && std::abs(icon[1]-y)<1.1f;
            };
            for(const float progress:{0.f,32.f,64.f}) {
                actors.players[0].progress=progress;
                actors.monsters[0].progress=64.f-progress;
                sequence.Refresh(actors,2u);
                Check(on_rail("StaticRole1",progress) && on_rail("StaticMonster1",64.f-progress),
                      "Combat sequence icons left their rendered rail at 4:3 or 16:9");
            }
        }
        platform.UiContext().SetDimensions({800,600});
        Check(state.controls.at("guaishuliang").text==std::optional<std::string>{"1"},
              "Combat sequence original monster count differs");
        sequence.Refresh(actors,0u);
        Check(!main.Snapshot().controls.at("StaticMonster1").visible.value_or(true),
              "Combat sequence ignored original Role-only display mode");
        // #71: a full six-monster rail at the phone's aspect ratio. Check actual
        // RmlUi visibility, not just cached image URIs (which survive hiding).
        platform.UiContext().SetDimensions({1280,558});
        for(unsigned i=1;i<6;++i) {
            actors.monsters.push_back({2u+i,i,*icon,10.f*i});
            actors.all_monsters.push_back({2u+i,i,{},0.f,false,false,true});
        }
        const auto check_rail=[&](unsigned mode){
            sequence.Refresh(actors,mode);
            platform.UiContext().Update();
            Check(main.IsVisible("StaticRole1",true)==(mode!=1u),"Combat sequence player mode mismatch");
            const auto rail=main.PhysicalRectangle("StaticActionSequence");
            for(const auto& enemy:actors.monsters) {
                const auto name="StaticMonster"+std::to_string(enemy.slot+1);
                const bool visible=mode!=0u && !enemy.state_three;
                Check(main.IsVisible(name,true)==visible,"Combat sequence enemy visibility mismatch");
                if(!visible)continue;
                const auto rect=main.PhysicalRectangle(name);
                Check(rect[2]>0 && rect[3]>0 && rect[0]+rect[2]>rail[0] && rect[0]<rail[0]+rail[2] &&
                      rect[1]>=0 && rect[1]+rect[3]<=558,"Combat sequence enemy outside phone rail");
            }
        };
        check_rail(0u);
        check_rail(1u);
        check_rail(2u);
        actors.monsters[2].state_three=true;
        check_rail(2u);
        actors.monsters[2].state_three=false;
        check_rail(2u);
        platform.UiContext().SetDimensions({800,600});
        (void)pal4::CombatSystemUi::Close(system.Token(),session);
        Check(!pages.View(RmlCombatPages::Page::main).Presented(),"Combat Close left main page visible");
        auto& endingView=pages.View(RmlCombatPages::Page::ending);
        // End the first encounter while the third card is still entering.
        // A new ending owner reads its targets from the very same page.
        {
            pal4::NativeControlPageBinding binding("CombatEndingWindow/",
                pages.RetainView(RmlCombatPages::Page::ending),reader);
            binding.RegisterWindow(1u,"PanelRole2");
            binding.RegisterWindow(2u,"ImgHp2");
            RmlCombatEndingLayout first(binding);
            const float y=first.PanelY(1u),width=first.BarWidth(2u);
            pages.SetVisible(RmlCombatPages::Page::ending,true);
            binding.RelativeY(1u,-binding.Height(1u)*.5f);
            binding.RelativeWidth(2u,width*.5f);
            Check(binding.RelativeY(1u)<0 && binding.RelativeWidth(2u)<width,
                  "Ending did not enter the interrupted layout");
            pages.SetVisible(RmlCombatPages::Page::ending,false);
            first.Restore();
            RmlCombatEndingLayout second(binding);
            Check(std::abs(second.PanelY(1u)-y)<.0001f && std::abs(second.BarWidth(2u)-width)<.0001f,
                  "Ending reused an interrupted card position or depleted bar");
        }
        unsigned endingStep{},endingResult=1u;
        RmlCombatEndingInput ending(endingView,system,{
            [&]{return endingStep;},[&]{endingStep=1u;},[&]{endingStep=2u;},
            [&](auto value){endingResult=value;}});
        ending.SetResult(1u);
        pages.SetVisible(RmlCombatPages::Page::ending,true);
        const auto area=endingView.Rectangle("Root");
        pages.PointerMove(area[0]+area[2]*.5f,area[1]+area[3]*.5f);
        Check(pages.PointerDown() && endingStep==1u,"Combat Ending did not advance on pointer down");
        Check(pages.PointerUp() && endingStep==1u,"Combat Ending advanced on pointer release");
        Check(ending.Key(28u) && endingStep==2u && !ending.TakeEndRequest(),
            "Combat Ending confirm did not move to its final step");
        Check(ending.Key(28u) && !ending.Key(28u) && ending.TakeEndRequest()==1u && endingResult==3u,
            "Combat Ending exit was not deferred exactly once");
        ending.Close();
        pages.SetVisible(RmlCombatPages::Page::ending,false);
        session.PublishStagedPages();
        session.RetireStagedPages();
        session.RetireStagedPages();
        Check(publications==1 && retirements==1 && ui.CombatInputActive(),
            "Combat staged retirement did not preserve the outer UI session");
        session.PublishStagedPages();
        Check(publications==2 && staged,"Combat session did not publish a second stage");
        session.Close();
        Check(retirements==2 && !staged && !ui.CombatInputActive(),
            "Combat Close retained staged pages or outer input");
    }
    Check(startupFontReads>0 && fontReads==startupFontReads,"combat UI re-read original font files");
    (void)router.Unsubscribe(sub);actors.Unregister(id);
    std::cout<<"Original Combat Action SDL/Rml input dispatched real target selection\n";return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
