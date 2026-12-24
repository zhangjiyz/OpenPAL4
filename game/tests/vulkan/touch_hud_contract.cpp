#include "../../render/vulkan/sdl_player_platform.h"
#include "../../app/sdl/graphics_context.h"
#include "../../app/sdl/touch_controls.h"
#include "../../app/sdl/vulkan_huarong_modal.h"
#include "core/resources/original_database.h"
#include "../../app/combat/combat_pointer_geometry.h"
#include "core/resources/package.h"
#include "core/session/game_session.h"
#include "core/scene/arena.h"
#include "ui/game/minimap.h"
#include "ui/rmlui/rmlui_scene_minimap.h"
#include "ui/rmlui/rmlui_scene_hud_movement.h"
#include "ui/rmlui/rmlui_touch_controls.h"
#include "ui/rmlui/views/viewport.h"
#include "ui/rmlui/mobile_touch.h"
#include "ui/rmlui/mobile_ui.h"
#include "ui/rmlui/views/system_menu_view.h"
#include "ui/rmlui/views/control_page_view.h"
#include <RmlUi/Core.h>
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

using namespace pal4::portable;
using namespace pal4::sdl_game;
using namespace pal4::vulkan;
namespace {
void Check(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
void CheckMobileButtons(Rml::Context& context){
    using namespace pal4::rmlui;
    const bool initial=MobileUiEnabled();
    auto* doc=context.LoadDocumentFromMemory(R"(<rml><head><style>
        body { margin:0; pointer-events:none; }
        .button { position:absolute; top:120px; width:20px; height:20px; pointer-events:auto; }
    </style></head><body>
        <div class="button" style="left:100px;"/>
        <div class="button" style="left:140px;"/>
        <div class="button" style="left:200px;" disabled="disabled"/>
        <div class="list" style="position:absolute;left:80px;top:120px;width:12px;height:20px;pointer-events:auto;"/>
        <div data-type="OiramLook/MultiColumnList" style="position:absolute;left:100px;top:142px;width:20px;height:16px;pointer-events:auto;"/>
        <div data-type="OiramLook/HorzScrollbar" style="position:absolute;left:140px;top:142px;width:20px;height:16px;pointer-events:auto;"/>
        </body></rml>)");
    Check(doc!=nullptr,"button test document");
    doc->Show();context.Update();
    TouchControls pad;
    pad.Configure(1600,1200,TouchControlMode::pointer);
    auto target=[&](float x,float y){return MobileButtonTarget(context,pad.Layout(),{2*x,2*y});};
    SetMobileUiEnabled(false);
    Check(!target(126,130),"disabled touch assist moved a click");
    SetMobileUiEnabled(true);
    Check(target(110,130)==TouchControlPoint{220,260},"direct hit moved");
    Check(!target(130,130) && !target(88,130) && !target(194,130) && !target(110,90),
          "ambiguous / list / disabled / distant touch was redirected");
    Check(!target(110,145) && !target(150,145),"manual list or slider lost contact to nearby button");
    auto fractional=pad.Layout();fractional.width=1601;
    const auto edge=MobileButtonTarget(context,fractional,{200.25f,260.f});
    Check(edge && int(edge->x)*800/1601>=100 && int(edge->x)*800/1601<120,
          "rounding an exact touch put the press outside the button");
    const auto hit=target(126,130);
    Check(hit && hit->x>200 && hit->x<240,"small button missed or chose adjacent button");
    SDL_Event finger{},mouse{};
    finger.type=SDL_FINGERDOWN;finger.tfinger.x=126.f/800;finger.tfinger.y=130.f/600;
    pad.Handle(finger,false,hit);
    Check(pad.PopPointer(mouse) && mouse.button.x==int(hit->x),"assisted press did not reach button");
    finger.type=SDL_FINGERUP;finger.tfinger.x=128.f/800;
    pad.Handle(finger);
    Check(pad.PopPointer(mouse) && mouse.button.x==int(hit->x),"small jitter lost press");
    doc->Close();context.Update();
    SetMobileUiEnabled(initial);
}
auto Members(PackageReader& package){
    return [&package](auto name)->std::optional<std::vector<std::uint8_t>>{
        if(!package.Find(name))return {};
        return package.Read(name);
    };
}
}
int main(int argc,char** argv)try{
    Check(argc==6 || argc==7 || (argc==8 && std::string_view(argv[7])=="--mobile"),
          "usage: touch-hud-contract GAME_DATA VERT FRAG UI LOG [CAPTURE_DIR [--mobile]]");
    pal4::rmlui::SetMobileUiEnabled(argc==8);
    SDL_SetMainReady();
    Check(SDL_Init(SDL_INIT_VIDEO)==0,SDL_GetError());
    struct Quit{~Quit(){SDL_Quit();}}quit;
    auto graphics=CreateVulkanGraphicsContext("Touch HUD",800,600,SDL_WINDOW_HIDDEN);
    const std::filesystem::path data(argv[1]);
    std::ifstream scenes(data/"scenedata.cpk",std::ios::binary),ui(data/"ui.cpk",std::ios::binary);
    PackageReader scenePackage(scenes),uiPackage(ui);
    ChapterHost host;
    host.game_data=argv[1];
    host.arena=std::make_unique<ArenaResources>();
    host.arena->description.title="青鸾峰";
    host.minimap=std::make_unique<SceneMinimap>("Q01","Q01",Members(scenePackage),Members(uiPackage));
    // Exercise real map pixels up to the frame edges using an in-memory exploration mask.
    auto explored=host.minimap->CaptureSaveMasks();
    for(auto& layer:explored.elements)
        for(std::size_t i=0;i<layer.size();i+=19)layer[i]=1;
    host.minimap->RestoreSaveSnapshot(explored.header,explored.elements);
    host.minimap->UpdatePlayer({0,0,0},{0,0,0});
    auto reader=[&](std::string_view name){return ReadUiMember(host,name);};
    SdlPlayerPlatform platform(graphics->Window(),argv[2],argv[3],argv[4],argv[5],reader);
    auto& context=platform.UiContext();
    CheckMobileButtons(context);
    RmlSceneMinimap minimap(host,context,argv[4]);
    TouchControls controls{pal4::rmlui::MobileUiEnabled()};
    TouchControlsView view(context);
    auto draw=[&](const char* name,VulkanHuarongModal* puzzle=nullptr){
        view.Sync(controls.Layout(),controls.Visual());
        auto& frame=platform.Frames();
        frame.Bind();frame.BeginFrame();
        platform.UiFrames().Draw([&]{if(puzzle)puzzle->Draw(0);else{context.Update();context.Render();}});
        auto pixels=frame.CaptureRgba();
        if(argc>=7){
            auto path=std::filesystem::path(argv[6])/(std::string(name)+".bmp");
            auto* surface=SDL_CreateRGBSurfaceWithFormatFrom(pixels.data(),800,600,32,3200,SDL_PIXELFORMAT_RGBA32);
            Check(surface && SDL_SaveBMP(surface,path.string().c_str())==0,"HUD capture");
            SDL_FreeSurface(surface);
        }
        return pixels;
    };
    {
        const auto strings=ReadOriginalDatabasePackage(data).game_strings;
        VulkanSlidingPuzzle model;
        VulkanHuarongModal puzzle(context,argv[4],reader,model,[&](unsigned id){return strings.at(id);});
        std::ostringstream trace;
        const auto pointer=[&](unsigned type,int x,int y){
            SDL_Event e{};e.type=type;e.button.button=SDL_BUTTON_LEFT;e.button.x=x;e.button.y=y;
            Check(puzzle.Input(e,graphics->Window(),trace),"puzzle input missing");
        };
        for(int i=0;i<6;++i){
            Check(model.Invoke({{1,1},{300,0,{i}}}).suspend && model.titleTextId()==0xeau+unsigned(i),
                  "puzzle source title binding");
            const auto before=draw(("puzzle-"+std::to_string(i)).c_str(),&puzzle);
            if(!i){
                // Original StaticBoard starts at (265,47), not the placeholder's y=94.
                pointer(SDL_MOUSEBUTTONDOWN,365,77);pointer(SDL_MOUSEBUTTONUP,432,77);
                Check(model.selected()==7 && model.remaining()==59 && draw("puzzle-moved",&puzzle)!=before,
                      "original puzzle board drag or display failed");
            }
            pointer(SDL_MOUSEBUTTONDOWN,581,543);pointer(SDL_MOUSEBUTTONUP,581,543);
            Check(!model.visible() && model.TakeCompletion().has_value(),"original puzzle close button");
            puzzle.SyncClosed();
        }
    }
    if(argc>=7){
        auto* sample=context.LoadDocumentFromMemory(R"(<rml><head><style>
            body { margin:0; color:#f4f3de; font-family:pal4-system; font-size:15dp; }
            div { position:absolute; left:100dp; top:140dp; width:500dp; height:80dp; }
        </style></head><body><div>青鸾峰　云天河　韩菱纱　柳梦璃　慕容紫英<br/>精 1250/1300　气 100　神 600　经验值 123456</div></body></rml>)");
        Check(sample!=nullptr,"font sample");
        sample->Show();draw("text");sample->Close();context.Update();
    }
    {
        const bool mobile=pal4::rmlui::MobileUiEnabled();
        auto menu=pal4::rmlui::CreateSystemMenuView(context,argv[4],reader);
        menu->SetPresented(true);
        menu->SetOptions(true);
        menu->SetSliderValue(0,.5f);menu->SetSliderValue(1,.25f);
        auto& frame=platform.Frames();
        frame.Bind();frame.BeginFrame();
        platform.UiFrames().Draw([&]{menu->Draw(0);});
        frame.Present();
        draw("options");
        unsigned chosen=100;
        menu->BindOptions([&](unsigned i){chosen=i;},{});
        const auto button=menu->OptionRectangle(0);
        TouchControlsLayout layout{};layout.width=800;layout.height=600;
        TouchControlPoint tap{button[0]+button[2]*.5f,button[1]-4};
        const auto point=pal4::rmlui::MobileButtonTarget(context,layout,tap).value_or(tap);
        menu->PointerMove(point.x,point.y);menu->PointerDown();menu->PointerUp();
        Check(chosen==(mobile?0u:100u),"real settings button hit expansion");

        const auto first=menu->SliderRectangle(0),second=menu->SliderRectangle(1);
        const auto thumb=menu->ThumbRectangle(0);
        Check(first[2]>thumb[2] && thumb[3]>0 && thumb[3]<=second[1]-first[1] &&
              (mobile ? thumb[2]>=32 : thumb[2]==25),"system slider layout");
        const float left=first[0]+1;
        const float middle=first[1]+first[3]*.5f;
        menu->PointerMove(left,middle);
        menu->PointerDown();
        const auto seek=menu->Snapshot().slider_values[0];
        Check(std::abs(seek-(mobile?1.f:.51f))<.001f,"system slider tap");
        menu->PointerMove(first[0]+first[2]-1,second[1]+second[3]*.5f);
        menu->PointerUp();
        const auto result=menu->Snapshot().slider_values;
        Check(std::abs(result[0]-(mobile?0.f:.51f))<.001f && result[1]==.25f,
              "capture crossed into another slider");
        std::cout<<"volume thumb "<<thumb[2]<<" x "<<thumb[3]<<" seek="<<seek<<" end="<<result[0]<<"\n";
        menu->SetPresented(false);context.Update();
    }
    {
        auto page=pal4::rmlui::CreateControlPageView(context,argv[4],reader,"TradeWindow");
        page->SetPresented(true);
        page->SetVisible("List",true);
        page->SetEnabled("List",true);
        const std::array<ControlListColumn,2> columns{{{"item",.40f,{}},{"number",.45f,{}}}};
        page->SetListColumns("List",columns,false);
        std::array<ControlListRow,2> rows{};
        for(auto& row:rows)row.cells={{1,"item"},{2,"",false,false,QuantitySpinnerState{2,1,5,true,true,false,"2"}}};
        page->SetListRows("List",rows);
        page->Update(0);
        const auto list=page->ListSnapshot("List");
        Check(list.quantities.size()==2,"trade spinner layout");
        const auto r=page->Rectangle("List");
        const auto plus=list.quantities.front().increase;
        unsigned count{};
        page->BindQuantityInput([&](const ControlQuantityEvent& event){
            if(event.phase!=ControlQuantityEvent::Phase::activate)return;
            Check(event.row==0 && event.direction==pal4::SpinnerDirection::increase,"wrong quantity cell");
            ++count;
        });
        auto click=[&](float gap){
            page->PointerMove(r[0]+plus[0]+plus[2]+gap,r[1]+plus[1]+plus[3]*.5f);
            page->PointerDown();page->PointerUp();
        };
        click(-plus[2]*.5f);
        Check(count==1,"trade spinner direct tap");
        click(5);
        Check(count==(pal4::rmlui::MobileUiEnabled()?2u:1u),"trade spinner margin");
        for(auto size:{Rml::Vector2i{1600,720},Rml::Vector2i{2400,1080},Rml::Vector2i{800,600}}){
            context.SetDimensions(size);
            page->Update(0);
            const pal4::rmlui::UiViewport viewport(size.x,size.y);
            const auto anchor=viewport.ToPixels(181.5f,0);
            for(const auto name:{"ditu","dt2"}){
                const auto panel=page->PhysicalRectangle(name);
                Check(std::abs(panel[0]+panel[2]*.5f-anchor[0])<2.f,
                      "shop description drifted away from preview");
            }
        }
        page->SetPresented(false);context.Update();
    }
    minimap.Sync(true);
    Check(minimap.MapVisible(),"Q01 minimap missing");
    const auto original=minimap.ToggleButtonRectangle();
    const auto originalMap=minimap.TouchMapRectangle();
    Check(original[1]>500 && originalMap[1]<original[1],"classic lower-left anchor");
    const auto desktop=draw("classic");
    auto skillPane=pal4::rmlui::CreateControlPageView(context,argv[4],reader,"minimap",{},
                                                  pal4::rmlui::RootSizing::source_maximum);
    skillPane->SetPresented(true);
    skillPane->SetClipped("Root",false);
    skillPane->SetVisible("ImgMinimap",false);
    skillPane->SetVisible("zuoxia1",false);
    LayoutSceneSkillPane(*skillPane,HudLayoutMode::Classic,800,600);
    const auto classicSkillPlate=skillPane->Rectangle("dituanniudi1");
    const auto classicMarker=skillPane->Rectangle("BtnMarker");
    pal4::portable::DialogAssets skillAssets(reader);
    for(auto role:{1001u,1002u,1003u,1004u,1001u}){
        BindSceneSkillButton(*skillPane,skillAssets,role);
        Check(skillPane->IsVisible("BtnSkill",true) && skillPane->IsEnabled("BtnSkill")== (role<=1002u),
              "scene skill icon missing or unsupported skill clickable");
    }
    Check(classicSkillPlate[1]>500,"PC scene skill plate left the lower edge");
    for(auto size:{Rml::Vector2i{1600,720},Rml::Vector2i{1280,635},Rml::Vector2i{2176,1080},
                   Rml::Vector2i{2400,1080},Rml::Vector2i{800,600}}){
        context.SetDimensions(size);
        minimap.SyncLayout(HudLayoutMode::VirtualPad);
        const auto button=minimap.ToggleButtonRectangle();
        const auto map=minimap.TouchMapRectangle();
        const pal4::rmlui::UiViewport viewport(size.x,size.y);
        const auto origin=viewport.ToPixels(button[0],button[1]);
        const auto skillCorner=LayoutSceneSkillPane(*skillPane,HudLayoutMode::VirtualPad,size.x,size.y);
        const auto plate=skillPane->PhysicalRectangle("dituanniudi1");
        const auto marker=skillPane->PhysicalRectangle("BtnMarker");
        Check(std::abs(marker[1]-plate[1]-plate[3]*2.f/40.f)<1.6f,"marker left the flipped socket");
        Check(std::abs(plate[1])<=1.1f && skillCorner.width>0 && skillCorner.height>0,
              "virtual-pad scene skill plate did not dock to the top edge");
        for(const auto name:{"BtnSkill","BtnMarker"}){
            const auto r=skillPane->PhysicalRectangle(name);
            Check(r[0]>=plate[0] && r[1]>=plate[1] && r[0]+r[2]<=plate[0]+plate[2]+1,
                  "scene skill button no longer follows its plate");
        }
        // Fullscreen and cutout changes: verify hit testing against the
        // actual rendered position, including both outside edges of 4:3.
        controls.Configure(size.x,size.y,TouchControlMode::field);
        view.Sync(controls.Layout(),controls.Visual());
        context.Update();
        Rml::Element* action=nullptr;
        for(int i=0;i<context.GetNumDocuments() && !action;++i)
            action=context.GetDocument(i)->GetElementById("touch-a");
        Check(action && action->IsVisible(true),"field action button hidden");
        const auto box=action->GetBox().GetSize(Rml::BoxArea::Border);
        const auto center=action->GetAbsoluteOffset(Rml::BoxArea::Border)+box*.5f;
        const auto expected=controls.Layout().buttonCenters[0];
        Check(std::abs(box.x-box.y)<1 && std::abs(center.x-expected.x)<1 &&
              std::abs(center.y-expected.y)<1,"stretched or offset action button");
        for(auto xy:{center,Rml::Vector2f{origin[0]+10,origin[1]+10}}){
            auto source=CombatPointerGeometry::MapPointerToResponsiveCanvas(int(xy.x),int(xy.y),size.x,size.y);
            Check(bool(source),"wide touch lost");
            const auto pixel=viewport.ToPixels((*source)[0]*800.f,(*source)[1]*600.f);
            Check(std::abs(pixel[0]-xy.x)<=1.001f && std::abs(pixel[1]-xy.y)<=1.001f,"HUD pointer drift");
        }
        Check(origin[0]<24 && std::abs(origin[1])<1 &&
              std::abs(map[1]+map[3]-203.f)<1 && map[2]==originalMap[2] &&
              map[3]==originalMap[3],"top edge or title overlap");
        Check(minimap.ContainsPoint(button[0]+10,button[1]+10) &&
              minimap.ContainsPoint(map[0]+15,map[1]+85),"touch hit boxes did not move");
        Check(minimap.Toggle() && !minimap.MapVisible() &&
              !minimap.ContainsPoint(map[0]+15,map[1]+85),"collapsed map stole the joystick");
        const auto closed=minimap.SyncLayout(HudLayoutMode::VirtualPad);
        Check(closed.height<.13f,"hidden map retained a full overlay reservation");
        Check(minimap.SyncLayout(HudLayoutMode::Classic)==HudCorner{},"classic overlay reservation");
        Check(!minimap.MapVisible(),"controller switch reopened the map");
        minimap.SyncLayout(HudLayoutMode::VirtualPad);
        Check(minimap.Toggle() && minimap.MapVisible(),"map did not reopen");
    }
    controls.Configure(800,600,TouchControlMode::field);
    BindSceneSkillButton(*skillPane,skillAssets,1003);
    const auto thirdSkill=draw("skill-1003");
    BindSceneSkillButton(*skillPane,skillAssets,1004);
    const auto fourthSkill=draw("skill-1004");
    unsigned changedSkillPixels{};
    for(int y=0;y<40;++y)for(int x=196;x<238;++x){
        const auto i=(800*y+x)*4;
        if(thirdSkill[i]!=fourthSkill[i] || thirdSkill[i+1]!=fourthSkill[i+1] ||
           thirdSkill[i+2]!=fourthSkill[i+2])++changedSkillPixels;
    }
    Check(changedSkillPixels>100,"disabled skill buttons still use the empty source placeholder");
    LayoutSceneSkillPane(*skillPane,HudLayoutMode::Classic,800,600);
    Check(skillPane->Rectangle("dituanniudi1")==classicSkillPlate,"PC scene skill plate not restored");
    Check(skillPane->Rectangle("BtnMarker")==classicMarker,"PC marker socket not restored");
    skillPane->SetPresented(false);
    const auto noPlate=draw("no-skill-plate");
    unsigned plateRim{};
    // Only the pointed end of the flipped shell occupies the top row here.
    for(int x=272;x<287;++x){
        const int i=x*4;
        plateRim+=noPlate[i]!=fourthSkill[i] || noPlate[i+1]!=fourthSkill[i+1] || noPlate[i+2]!=fourthSkill[i+2];
    }
    Check(plateRim>=10,"skill plate art not flipped flush against top edge");
    minimap.Toggle();
    const auto collapsed=draw("collapsed");
    // Check actual plate pixels, not just the position of the invisible root.
    unsigned topRim{},northAbove{},northBelow{};
    for(int x=80;x<175;++x)if(collapsed[x*4+1]>50)++topRim;
    for(int y=0;y<59;++y)for(int x=20;x<46;++x){
        const auto* pixel=&collapsed[(y*800+x)*4];
        if(pixel[0]>160 && pixel[1]>125 && pixel[2]<100){
            if(y<20)++northAbove;
            if(y>45)++northBelow;
        }
    }
    Check(topRim>80 && northAbove>5 && northBelow==0,"detached plate or mirrored compass north");
    minimap.Toggle();
    const auto idle=draw("idle");
    auto finger=[&](Uint32 type,float x,float y){
        SDL_Event e{};e.type=type;e.tfinger.x=x/800;e.tfinger.y=y/600;
        controls.Handle(e,minimap.ContainsPoint(x,y));
    };
    const auto corner=minimap.SyncLayout(HudLayoutMode::VirtualPad);
    Check(corner.width>.27f && corner.width<.31f && corner.height>.33f && corner.height<.35f,
          "native overlays do not clear expanded map");
    finger(SDL_FINGERDOWN,55,170);
    Check(!controls.Visual().stickActive,"touching the map started the stick");
    finger(SDL_FINGERUP,55,170);
    SDL_Event event{};
    while(controls.PopPointer(event)){}
    finger(SDL_FINGERDOWN,98,380);
    finger(SDL_FINGERMOTION,134,361);
    const auto active=draw("stick");
    Check(active!=idle,"stick missing");
    // A single-sample framebuffer should still contain partial coverage at the rim.
    unsigned blended{};
    for(int y=322;y<=437;++y)for(int x=40;x<=155;++x) {
        if(std::hypot(x+.5f-98,y+.5f-380)<57.f)continue;
        const unsigned green=active[(y*800+x)*4+1];
        if(green>0 && green<100)++blended;
    }
    Check(blended>50,"stick outer edge has no smooth coverage");
    finger(SDL_FINGERUP,134,361);
    Check(draw("released")==idle,"stick left pixels behind");
    controls.Configure(800,600,TouchControlMode::pointer);
    minimap.SyncLayout(HudLayoutMode::Classic);
    Check(minimap.ToggleButtonRectangle()==original && minimap.TouchMapRectangle()==originalMap &&
          draw("restored")==desktop,"classic layout changed after gamepad attachment");
    std::cout<<"Q01 touch HUD, collapse, floating stick and classic frame restoration passed\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
