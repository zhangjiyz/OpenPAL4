#include "ui/rmlui/views/menu_views.h"
#include "ui/rmlui/views/poetry_view.h"
#include "ui/rmlui/views/viewport.h"
#include "ui/rmlui/views/session.h"
#include "../../ui/rmlui/views/frame_skin_layers.h"
#include <RmlUi/Core.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <chrono>
#include <cmath>
#include <algorithm>
#include <map>
#include <vector>

namespace fs=std::filesystem;
// Layout/input contract tests only. No window or GPU; this renderer cannot
// establish pixel parity or platform graphics/context-loss correctness.
struct Renderer final:Rml::RenderInterface {
    std::map<Rml::TextureHandle,Rml::String> textures;
    std::vector<Rml::String> drawn;
    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex>,Rml::Span<const int>) override{return 1;}
    void RenderGeometry(Rml::CompiledGeometryHandle,Rml::Vector2f,Rml::TextureHandle texture) override{if(textures.contains(texture))drawn.push_back(textures.at(texture));}
    void ReleaseGeometry(Rml::CompiledGeometryHandle) override{}
    Rml::TextureHandle LoadTexture(Rml::Vector2i& size,const Rml::String& source) override{size={1,1};const auto id=Rml::TextureHandle(textures.size()+1);textures.emplace(id,source);return id;}
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte>,Rml::Vector2i) override{return 1;}
    void ReleaseTexture(Rml::TextureHandle) override{}
    void EnableScissorRegion(bool) override{}
    void SetScissorRegion(Rml::Rectanglei) override{}
};
void Require(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
Rml::Element& Find(Rml::Context& context,const char* name){
    for(int i=0;i<context.GetNumDocuments();++i){
        auto* doc=context.GetDocument(i);
        if(auto* element=doc->QuerySelector(Rml::String("[data-name=\"")+name+"\"]"))return *element;
    }
    throw std::runtime_error("missing test control");
}
float Local(Rml::Context& context,const char* control,const char* property){
    return Find(context,control).GetLocalProperty(property)->Get<float>();
}
void Near(float actual,float expected){Require(std::abs(actual-expected)<0.002f,"loading design geometry mismatch");}
struct Fixture {
    fs::path path;
    ~Fixture(){if(!path.empty())fs::remove_all(path);}
    void Create(){
        path=fs::temp_directory_path()/("pal4-rmlui-view-test-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        fs::create_directories(path/"layouts");
        std::ofstream(path/"sprites.txt");std::ofstream(path/"sequences.txt");
        const char* names[]{"BtnNewGame","BtnLoadGame","BtnExit","BtnMovie","BtnInfomation","BtnAboutPal","BtnQuest","BtnPicture"};
        const std::string head="<rml><head><style>body { margin:0; } #canvas { position:absolute; width:800dp; height:600dp; left:50%; top:50%; margin-left:-400dp; margin-top:-300dp; } button { position:absolute; width:80dp; height:40dp; } div { position:absolute; }</style></head><body><div id=\"canvas\">";
        std::ofstream menu(path/"layouts/MainWindow.rml");menu<<head;
        for(int i=0;i<8;++i)menu<<"<button id=\"b"<<i<<"\" data-name=\""<<names[i]<<"\" style=\"left:"<<i*90<<"dp;top:100dp;\"></button>";
        menu<<"<div data-name=\"youxia\"></div></div></body></rml>";
        std::ofstream loading(path/"layouts/loading.rml");
        loading<<head<<"<div style=\"width:800dp;height:600dp;\"><div style=\"width:298dp;height:24dp;\"><div data-name=\"ImgMask\" style=\"left:20dp;top:5dp;width:258dp;height:12dp;\"></div></div><div data-name=\"ImgPoser\" style=\"left:241dp;top:460dp;width:85dp;height:85dp;\"></div></div></div></body></rml>";
    }
};
void CheckPoetryWithoutSequences(Rml::Context& context,const fs::path& fixture){
    // Deliberately omit sprites.txt, sequences.txt and their frame files.
    const auto root=fixture/"poetry";
    fs::create_directories(root/"layouts");
    std::ofstream page(root/"layouts/PoetryWindow1.rml");
    page<<"<rml><head></head><body><div id='canvas' data-name='Root'>";
    for(int i=1;i<=28;++i)
        page<<"<div data-name='No"<<(i<10?"0":"")<<i<<"'></div>";
    page<<"</div></body></rml>";
    page.close();
    Require(bool(page),"cannot write poetry layout");
    const auto before=context.GetNumDocuments();
    auto view=pal4::rmlui::CreatePoetryView(context,root.generic_string(),1);
    view->SetEnabled(true);
    Require(view->Snapshot().document_open && !view->Snapshot().presented &&
            context.GetNumDocuments()==before+1 && !context.GetDocument(before)->IsVisible(),
            "preparing poetry must not present a document");
    view->SetPresented(true);
    view->SetLetterAlpha(0,0.25f);
    view->SetLetterAlpha(27,0.75f);
    view->Draw(0);
    Require(view->LetterAlpha(0)==0.25f && view->LetterAlpha(27)==0.75f,"poetry opacity");
    view->SetPresented(false);
    Require(context.GetNumDocuments()==before,"poetry document not released");
}
void CheckFrameReplacement(Rml::Context& context){
    auto* document=context.CreateDocument();Require(document!=nullptr,"frame replacement document missing");
    document->SetInnerRML("<div id='frame'><img/><div class='frame'><img class='frame-image'/></div><span class='content'>keep</span><div id='control'><img/></div></div>");
    auto* frame=document->GetElementById("frame");Require(frame!=nullptr,"frame replacement fixture missing");
    for(int i=0;i<2;++i){
        pal4::rmlui::detail::ClearFrameSkinLayers(*frame);
        Require(frame->GetNumChildren()==2 && frame->QuerySelector(".frame")==nullptr,"stale converted frame edge survived runtime replacement");
        Require(frame->QuerySelector(".content") && frame->QuerySelector("#control img"),"frame replacement removed document content or child controls");
    }
    document->Close();context.Update();
}
void CheckAuthoredHud(Rml::Context& context,const std::string& root){
    if(!fs::is_regular_file(fs::path(root)/"layouts/portrait.rml"))return;
    pal4::rmlui::Session session(context,root);
    session.Open("portrait",root+"/layouts/portrait.rml");
    session.Open("minimap",root+"/layouts/minimap.rml");
    const auto near_pixel=[](float actual,float expected){Require(std::abs(actual-expected)<=0.51f,"authored responsive HUD geometry mismatch");};
    for(const auto size:{std::array{800,600},std::array{1280,800},std::array{1280,720},std::array{1920,1080},std::array{2560,1080},std::array{800,600}}){
        session.Resize(size[0],size[1]);context.Update();
        // Real legacy placement requests cannot displace RML-owned anchors.
        session.SetRectangle("portrait","Root",{0,0,800,600});
        session.SetRectangle("minimap","Root",{0,397,265,203});context.Update();
        auto& portrait=session.Element("portrait","Root");const auto extent=portrait.GetBox().GetSize(Rml::BoxArea::Border);
        near_pixel(extent.x,float(size[0]));near_pixel(extent.y,float(size[1]));
        auto& right=session.Element("portrait","youshang");const auto rp=right.GetAbsoluteOffset(Rml::BoxArea::Border),rs=right.GetBox().GetSize(Rml::BoxArea::Border);
        near_pixel(rp.x+rs.x,float(size[0]));
        auto& minimap=session.Element("minimap","Root");const auto mp=minimap.GetAbsoluteOffset(Rml::BoxArea::Border),ms=minimap.GetBox().GetSize(Rml::BoxArea::Border);
        near_pixel(mp.x,0);near_pixel(mp.y+ms.y,float(size[1]));
        session.SetRectangle("portrait","ImgJumpHint",{161,121,56,42});context.Update();
        const auto jump=session.Element("portrait","ImgJumpHint").GetAbsoluteOffset(Rml::BoxArea::Border);
        const auto expected=pal4::rmlui::UiViewport(size[0],size[1]).ToPixels(161,121);
        near_pixel(jump.x,expected[0]);near_pixel(jump.y,expected[1]);
    }
    session.CloseAll();context.Update();Require(context.GetNumDocuments()==0,"authored HUD documents leaked");
}
void CheckAuthoredMenu(Rml::Context& context,const std::string& root){
    auto menu=pal4::rmlui::CreateMainMenuView(context,root);
    if(!context.GetDocument(0)->GetElementById("main-menu"))return;
    menu->SetSettingsAvailable(true);
    const auto near=[](float a,float b){Require(std::abs(a-b)<0.51f,"main menu did not follow viewport anchors");};
    for(const auto size:{std::array{800,600},std::array{1280,720},std::array{1920,1080},std::array{2560,1080},std::array{3840,2160},std::array{800,600}}){
        context.SetDimensions({size[0],size[1]});menu->Draw(0);
        const pal4::rmlui::UiViewport viewport(size[0],size[1]);const auto scale=viewport.Scale();
        const auto box=[&](const char* name){auto& e=Find(context,name);const auto p=e.GetAbsoluteOffset(Rml::BoxArea::Border),s=e.GetBox().GetSize(Rml::BoxArea::Border);return std::array{p.x,p.y,s.x,s.y};};
        const auto root_box=box("Root"),logo=box("logo"),corner=box("youshang"),left=box("BtnNewGame"),right=box("BtnPicture"),bottom=box("BtnExit");
        near(root_box[0],0);near(root_box[1],0);near(root_box[2],float(size[0]));near(root_box[3],float(size[1]));
        near(logo[0]+logo[2]/2,float(size[0])/2);near(corner[0]+corner[2],float(size[0]));
        near(left[0],56*scale);near(right[0]+right[2],size[0]-24*scale);near(bottom[1]+bottom[3],float(size[1]));
        Require(context.GetDocument(0)->QuerySelector("[data-name=\"BtnSettings\"]")==nullptr,"obsolete extra Settings button remained");
        for(const auto pair:{std::pair{"BtnNewGame",MainMenuAction::new_game},std::pair{"BtnPicture",MainMenuAction::settings}}){
            const auto b=box(pair.first);const auto source=viewport.ToSource(b[0]+b[2]/2,b[1]+b[3]/2);
            menu->PointerMove(source[0],source[1]);menu->PointerDown();menu->PointerUp();Require(menu->TakeAction()==pair.second,"wide-edge menu input missed its visible button");
        }
        const auto shared=box("BtnPicture");menu->SetAlternateMode(true);context.Update();
        Require(shared==box("BtnPicture"),"Shift changed shared button geometry");
        const auto source=viewport.ToSource(shared[0]+shared[2]/2,shared[1]+shared[3]/2);
        menu->PointerMove(source[0],source[1]);menu->PointerDown();menu->PointerUp();
        Require(menu->TakeAction()==MainMenuAction::picture,"Shift did not restore picture action");
        menu->PointerDown();menu->SetAlternateMode(false);menu->PointerUp();
        Require(!menu->TakeAction(),"changing shared action while pressed synthesized a click");
        menu->PointerDown();menu->PointerUp();Require(menu->TakeAction()==MainMenuAction::settings,"Shift release did not restore settings");
        menu->SetPictureUnlocked(false);menu->SetAlternateMode(true);menu->PointerDown();menu->PointerUp();
        Require(!menu->TakeAction(),"locked picture entry was activated through Shift");
        menu->SetAlternateMode(false);menu->PointerDown();menu->PointerUp();
        Require(menu->TakeAction()==MainMenuAction::settings,"picture lock also disabled settings");
        menu->SetPictureUnlocked(true);
    }
}
void CheckAuthoredPageFrames(Rml::Context& context,const std::string& root){
    for(const auto* page:{"loadWindow","moviePreviewWindow","PictureViewWindow","picturePreviewWindow","olInfo"}){
        const auto file=root+"/layouts/"+page+".rml";if(!fs::is_regular_file(file))continue;
        pal4::rmlui::Session session(context,root);session.Open("frame",file);
        if(!session.Document("frame").QuerySelector(".page-frame"))continue;
        for(const auto size:{std::array{800,600},std::array{1280,800},std::array{1920,1080},std::array{2560,1080},std::array{3840,2160},std::array{800,600}}){
            session.Resize(size[0],size[1]);session.SetRectangle("frame","Root",{0,0,800,600});context.Update();
            const auto rectangle=[&](const char* name){auto& e=session.Element("frame",name);const auto p=e.GetAbsoluteOffset(Rml::BoxArea::Border),s=e.GetBox().GetSize(Rml::BoxArea::Border);return std::array{p.x,p.y,s.x,s.y};};
            const auto near=[](float a,float b){Require(std::abs(a-b)<.51f,"shared page frame lost viewport anchor");};
            const auto left=rectangle("zuoshang"),right=rectangle("youshang"),top=rectangle("shang"),bottom=rectangle("youxia"),strip=rectangle("xia"),lower_left=rectangle("zuoxia");
            near(left[0],0);near(right[0]+right[2],float(size[0]));near(top[0],left[2]);near(top[0]+top[2],right[0]);
            near(bottom[0]+bottom[2],float(size[0]));near(bottom[1]+bottom[3],float(size[1]));
            near(strip[0],lower_left[2]);near(strip[0]+strip[2],bottom[0]);
            const auto box=rectangle("BtnClose");
            context.ProcessMouseMove(int(box[0]+box[2]/2),int(box[1]+box[3]/2),0);context.ProcessMouseButtonDown(0,0);context.ProcessMouseButtonUp(0,0);
            const auto events=session.DrainEvents();Require(std::any_of(events.begin(),events.end(),[](const auto& e){return e.control=="BtnClose"&&e.type=="click";}),"shared frame close button lost pointer routing");
        }
    }
    context.Update();
}
void CheckAuthoredSidebars(Rml::Context& context,const std::string& root){
    struct Page {const char* name;const char* left;const char* right;float gap;};
    const std::array<Page,6> pages{{{"PropertyWindow","PropertyClassImage","NewProp",11.f},
                        {"EquipmentWindow","PropertyClassImage","BtnEquipmentClass5",11.f},
                        {"magicWindow","zuozi","BtnStunt",11.f},
                        {"SmithWindow","zuozi","ButtonFound",11.f},
                        {"MissionWindow","zj","BtnMission",11.f},
                        {"SystemSetting","cucunyouxi","BtnSaveData",5.f}}};
    for(const auto& page:pages){
        const auto file=root+"/layouts/"+page.name+".rml";if(!fs::is_regular_file(file))continue;
        pal4::rmlui::Session session(context,root);session.Open("sidebar",file);
        if(!session.Document("sidebar").QuerySelector(".source-layer"))continue;
        for(const auto size:{std::array{800,600},std::array{1280,800},std::array{1920,1080},std::array{2560,1080},std::array{3840,2160},std::array{800,600}}){
            session.Resize(size[0],size[1]);session.SetRectangle("sidebar","Root",{0,0,800,600});context.Update();
            auto& left=session.Element("sidebar",page.left);auto& right=session.Element("sidebar",page.right);
            const auto lp=left.GetAbsoluteOffset(Rml::BoxArea::Border),rp=right.GetAbsoluteOffset(Rml::BoxArea::Border),rs=right.GetBox().GetSize(Rml::BoxArea::Border);
            const auto scale=pal4::rmlui::UiViewport(size[0],size[1]).Scale();
            Require(std::abs(lp.x)<.51f&&std::abs(rp.x+rs.x-(size[0]-page.gap*scale))<.51f,"sidebar did not follow viewport edges");
            context.ProcessMouseMove(int(rp.x+rs.x/2),int(rp.y+rs.y/2),0);context.ProcessMouseButtonDown(0,0);context.ProcessMouseButtonUp(0,0);
            const auto events=session.DrainEvents();Require(std::any_of(events.begin(),events.end(),[&](const auto& e){return e.control==page.right&&e.type=="click";}),"sidebar lost pointer routing");
        }
    }
    context.Update();
}
void CheckAuthoredBattleLayouts(Rml::Context& context,const std::string& root){
    for(const auto* page:{"CombatMagicSelectWindow","CombatPropertySelectWindow","CombatStuntSelectWindow","CombatRoleState","CombatActionConsoleWindow"}){
        const auto file=root+"/layouts/"+page+".rml";if(!fs::is_regular_file(file))continue;
        pal4::rmlui::Session session(context,root);session.Open("battle",file);
        for(const auto size:{std::array{800,600},std::array{1280,800},std::array{1920,1080},std::array{2560,1080},std::array{801,600},std::array{800,600}}){
            session.Resize(size[0],size[1]);context.Update();
            const auto rectangle=[&](const char* name){auto& e=session.Element("battle",name);const auto p=e.GetAbsoluteOffset(Rml::BoxArea::Border),s=e.GetBox().GetSize(Rml::BoxArea::Border);return std::array{p.x,p.y,s.x,s.y};};
            const auto near=[](float a,float b){Require(std::abs(a-b)<.51f,"battle responsive anchor mismatch");};
            const float scale=pal4::rmlui::UiViewport(size[0],size[1]).Scale();
            const std::string_view name(page);
            if(name.ends_with("SelectWindow")){
                // Exercise old service updates as well as both directions of the media query.
                session.SetRectangle("battle","WinSelect",{90,219,500,300});context.Update();
                const auto box=rectangle("WinSelect");
                const bool wide=size[0]*3>size[1]*4;
                const float y=(name=="CombatStuntSelectWindow"?239.f:219.f)-(wide?70.f:0.f);
                near(box[0],90*scale);near(box[1],y*scale);
            }else if(name=="CombatRoleState"){
                session.SetRectangle("battle","PanelRoleState",{0,0,800,600});context.Update();
                const auto panel=rectangle("PanelRoleState");near(panel[0],0);near(panel[2],float(size[0]));
                for(int n=1;n<=3;++n){const auto box=rectangle(("ImageFrame"+std::to_string(n)).c_str());near(box[0],size[0]*.375f+(-229.f+(n-1)*228.f)*scale);}
            }else{
                const auto box=rectangle("StaticControlPanel");near(box[0],size[0]*.7f-6*scale);
            }
        }
    }
    context.Update();
}
void CheckAuthoredTextButtons(Rml::Context& context,const std::string& root){
    unsigned checked{};
    for(const auto* page:{"CommonDialog","CommonDialog2","SystemSetting","TradeWindow","TutorialWindow","PalTestWindow"}){
        const auto file=root+"/layouts/"+page+".rml";if(!fs::is_regular_file(file))continue;
        pal4::rmlui::Session session(context,root);session.Open("text-buttons",file);
        session.Resize(1920,1080);context.Update();
        Rml::ElementList buttons;session.Document("text-buttons").QuerySelectorAll(buttons,".text-button");
        for(auto* button:buttons){
            const auto name=button->GetAttribute<Rml::String>("data-name","");
            auto* skin=button->QuerySelector(".normal");auto* text=button->QuerySelector(".content");
            Require(skin&&text,"authored text button is incomplete");
            const auto uri=skin->GetAttribute<Rml::String>("src","");
            session.SetImage("text-buttons",name,"original-packed-button.tga");
            Require(skin->GetAttribute<Rml::String>("src","")==uri,"packed button update replaced cleaned image");
            const auto position=button->GetAbsoluteOffset(Rml::BoxArea::Border),size=button->GetBox().GetSize(Rml::BoxArea::Border);
            session.SetEnabled("text-buttons",name,true);context.Update();
            context.ProcessMouseMove(int(position.x+size.x/2),int(position.y+size.y/2),0);
            context.ProcessMouseButtonDown(0,0);context.ProcessMouseButtonUp(0,0);
            const auto events=session.DrainEvents();
            Require(std::any_of(events.begin(),events.end(),[&](const auto& e){return e.control==name&&e.type=="click";}),"authored text button lost source click routing");
            if(auto* mark=button->QuerySelector(".selection-mark")){
                button->SetClass("chosen",true);context.Update();Require(mark->IsVisible(),"selected checkmark missing");
                session.SetEnabled("text-buttons",name,false);context.Update();Require(!mark->IsVisible(),"disabled option retained selected checkmark");
                context.ProcessMouseButtonDown(0,0);context.ProcessMouseButtonUp(0,0);
                const auto disabled=session.DrainEvents();Require(std::none_of(disabled.begin(),disabled.end(),[](const auto& e){return e.type=="click";}),"disabled text option activated");
                session.SetEnabled("text-buttons",name,true);button->SetClass("chosen",false);
            }
            ++checked;
        }
    }
    if(fs::is_regular_file(root+"/layouts/text_buttons.rcss"))Require(checked==19,"text button migration coverage changed");
    context.Update();
}
void CheckPreservedPageContent(Rml::Context& context,const std::string& root){
    for(const auto* page:{"CastWindow","IntroductionWindow","PalTestWindow","HelpWindow","RepeatGameWindow","WorldMap"}){
        const auto file=root+"/layouts/"+page+".rml";if(!fs::is_regular_file(file))continue;
        pal4::rmlui::Session session(context,root);session.Open("preserved",file);
        auto& doc=session.Document("preserved");
        auto* content=doc.QuerySelector(".source-layer");if(!content)content=doc.GetElementById("canvas");
        Require(content!=nullptr,"preserved page content missing");
        for(const auto size:{std::array{800,600},std::array{1280,800},std::array{2560,1080},std::array{3840,2160},std::array{800,600}}){
            session.Resize(size[0],size[1]);context.Update();
            const auto near=[](float a,float b){Require(std::abs(a-b)<.51f,"preserved page lost centered source canvas");};
            const auto p=content->GetAbsoluteOffset(Rml::BoxArea::Border),s=content->GetBox().GetSize(Rml::BoxArea::Border);
            const auto scale=pal4::rmlui::UiViewport(size[0],size[1]).Scale();
            near(s.x,800*scale);near(s.y,600*scale);near(p.x,(size[0]-s.x)/2);near(p.y,(size[1]-s.y)/2);
            if(auto* left=doc.QuerySelector(".page-header-left")){
                auto* right=doc.QuerySelector(".page-header-right");auto* strip=doc.QuerySelector(".page-header-strip");
                Require(right&&strip,"composite header parts missing");
                const auto lp=left->GetAbsoluteOffset(Rml::BoxArea::Border),ls=left->GetBox().GetSize(Rml::BoxArea::Border);
                const auto rp=right->GetAbsoluteOffset(Rml::BoxArea::Border),rs=right->GetBox().GetSize(Rml::BoxArea::Border);
                const auto sp=strip->GetAbsoluteOffset(Rml::BoxArea::Border),ss=strip->GetBox().GetSize(Rml::BoxArea::Border);
                near(lp.x,0);near(rp.x+rs.x,float(size[0]));near(sp.x,lp.x+ls.x);near(sp.x+ss.x,rp.x);
            }
        }
    }
    context.Update();
}
void Run(Rml::Context& context,const std::string& root,Renderer& renderer){
    for(const auto size:{std::array{800,600},std::array{1280,800},std::array{1280,720},std::array{1920,1080},std::array{2560,1080}}){
        const pal4::rmlui::UiViewport viewport(size[0],size[1]);
        for(const auto source:{std::array{-200.f,0.f},std::array{0.f,0.f},std::array{400.f,300.f},std::array{1000.f,600.f}}){
            const auto pixel=viewport.ToPixels(source[0],source[1]);const auto result=viewport.ToSource(pixel[0],pixel[1]);
            Near(result[0],source[0]);Near(result[1],source[1]);
        }
    }
    CheckFrameReplacement(context);
    CheckAuthoredPageFrames(context,root);
    CheckAuthoredSidebars(context,root);
    CheckAuthoredBattleLayouts(context,root);
    CheckAuthoredTextButtons(context,root);
    CheckPreservedPageContent(context,root);
    CheckAuthoredMenu(context,root);context.Update();
    auto menu=pal4::rmlui::CreateMainMenuView(context,root);
    for(int i=0;i<8;++i){
        menu->MoveSelection(i?1:0);menu->ActivateSelection();
        Require(menu->TakeAction()==static_cast<MainMenuAction>(i),"menu action must be ready before Draw");
        Require(!menu->TakeAction(),"menu action must be consumed once");
    }
    menu->MoveSelection(1); // Wrap back to NewGame.
    menu->SetPictureUnlocked(false);
    menu->MoveSelection(-1);menu->ActivateSelection();
    Require(menu->TakeAction()==MainMenuAction::quest,"locked picture entered keyboard navigation");
    menu->MoveSelection(1);menu->ActivateSelection();
    Require(menu->TakeAction()==MainMenuAction::new_game,"locked menu did not wrap over seven buttons");
    menu->SetPictureUnlocked(true);
    menu->PointerDown();menu->PointerCancel();menu->PointerUp();
    Require(!menu->TakeAction(),"cancel activated a menu action");
    menu->PointerDown();menu->PointerUp();
    Require(menu->TakeAction()==MainMenuAction::new_game,"cancel prevented same-position retry");
    Find(context,"BtnNewGame").SetPseudoClass("disabled",true);
    menu->ActivateSelection();Require(!menu->TakeAction(),"disabled menu action escaped");
    Find(context,"BtnNewGame").SetPseudoClass("disabled",false);
    menu->PointerDown();menu->SuspendUi();
    menu->PointerUp();menu->PointerMove(10,10);menu->PointerDown();
    menu->MoveSelection(1);menu->ActivateSelection();
    Require(!menu->TakeAction(),"suspended menu consumed delayed input");
    bool rejectedDraw=false;
    try{menu->Draw(0);}catch(const std::logic_error&){rejectedDraw=true;}
    Require(rejectedDraw,"drawing a suspended title must still fail");
    menu->ResumeUi();menu->PointerUp();
    Require(!menu->TakeAction(),"suspend retained a pressed control");
    menu->ActivateSelection();menu->SuspendUi();menu->ResumeUi();
    Require(!menu->TakeAction(),"suspend retained a queued action");
    context.SetDimensions({1600,900});menu->ActivateSelection();
    Require(menu->TakeAction()==MainMenuAction::new_game,"resized menu selection failed");
    context.Update();
    auto& load=Find(context,"BtnLoadGame");
    const auto offset=load.GetAbsoluteOffset(Rml::BoxArea::Border);
    const auto extent=load.GetBox().GetSize(Rml::BoxArea::Border);
    menu->PointerMove((offset.x+extent.x/2-200)/1.5f,(offset.y+extent.y/2)/1.5f);
    menu->PointerDown();menu->PointerUp();
    Require(menu->TakeAction()==MainMenuAction::load_game,"original-canvas pointer mapping failed after resize");
    menu->MoveSelection(-1);
    menu->Draw(0);menu->SuspendUi();context.Update();
    Require(context.GetNumDocuments()==0,"menu document leaked on suspend");
    {
        auto loading=pal4::rmlui::CreateLoadingView(context,root);
        for(float p:{0.f,0.25f,0.5f,1.f,0.f}){
            renderer.drawn.clear();
            loading->Draw(p,0);
            Near(Local(context,"ImgMask","width"),258*(1-p));
            Near(Local(context,"ImgMask","left"),20+258*p);
            Near(Local(context,"ImgPoser","left"),241+800*0.32249999f*p);
            // With real converted assets, inspect actual RmlUi draw order:
            // ImgMask is AlwaysOnTop only inside its progress-bar parent.
            auto* mask=Find(context,"ImgMask").QuerySelector("img");
            auto* poser=Find(context,"ImgPoser").QuerySelector("img");
            if(mask && poser && p<1.f){
                const auto mask_file=fs::path(mask->GetAttribute<Rml::String>("src","")).filename().string();
                const auto poser_file=fs::path(poser->GetAttribute<Rml::String>("src","")).filename().string();
                auto drawn=[&](const std::string& file){return std::find_if(renderer.drawn.begin(),renderer.drawn.end(),[&](const auto& source){return source.ends_with(file);});};
                const auto m=drawn(mask_file),pet=drawn(poser_file);
                Require(m!=renderer.drawn.end() && pet!=renderer.drawn.end() && m<pet,"Loading progress mask painted over its later animal sibling");
            }
        }
        bool rejected=false;try{loading->Draw(-1,0);}catch(const std::invalid_argument&){rejected=true;}
        Require(rejected,"invalid loading progress accepted");
    }
    context.Update();Require(context.GetNumDocuments()==0,"loading document leaked");
    menu->ResumeUi();menu->ActivateSelection();
    Require(menu->TakeAction()==MainMenuAction::new_game,"menu did not return after loading");
    menu->SuspendUi();menu->AbandonGraphics();
    bool rejectedInput=false;
    try{menu->PointerUp();}catch(const std::logic_error&){rejectedInput=true;}
    Require(rejectedInput,"abandoned graphics must not be treated as temporary suspension");
    menu.reset();context.Update();Require(context.GetNumDocuments()==0,"menu document leaked on destruction");
    CheckAuthoredHud(context,root);
}
int main(int argc,char** argv){
    Renderer renderer;Rml::SystemInterface system;Fixture fixture;bool initialized=false;
    try{
        std::string root;
        if(argc==2)root=fs::absolute(argv[1]).generic_string();
        else if(argc==1){fixture.Create();root=fixture.path.generic_string();}
        else throw std::invalid_argument("usage: pal4-rmlui-menu-tests [converted-assets]");
        Rml::SetSystemInterface(&system);Rml::SetRenderInterface(&renderer);
        Require(Rml::Initialise(),"RmlUi initialization failed");initialized=true;
        auto* context=Rml::CreateContext("menu-contract",{800,600});Require(context!=nullptr,"context creation failed");
        if(argc==1)CheckPoetryWithoutSequences(*context,fixture.path);
        Run(*context,root,renderer);Rml::RemoveContext("menu-contract");Rml::Shutdown();initialized=false;
        std::cout<<"PASS menu input/action timing, cancel/retry, disabled, suspend/reopen, resize, LoadingWindow geometry, return, document release\n";
        return 0;
    }catch(const std::exception& error){
        if(initialized)Rml::Shutdown();std::cerr<<error.what()<<'\n';return 1;
    }
}
