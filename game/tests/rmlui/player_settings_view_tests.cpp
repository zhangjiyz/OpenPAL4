#include "ui/rmlui/views/player_settings_view.h"
#include "ui/rmlui/views/viewport.h"
#include <RmlUi/Core.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
namespace {
using namespace pal4::portable;
void Check(bool v,const char* m){if(!v)throw std::runtime_error(m);}
struct Renderer final:Rml::RenderInterface {
 Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex>,Rml::Span<const int>)override{return 1;}
 void RenderGeometry(Rml::CompiledGeometryHandle,Rml::Vector2f,Rml::TextureHandle)override{}
 void ReleaseGeometry(Rml::CompiledGeometryHandle)override{}
 Rml::TextureHandle LoadTexture(Rml::Vector2i& s,const Rml::String&)override{s={1,1};return 1;}
 Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte>,Rml::Vector2i)override{return 1;}
 void ReleaseTexture(Rml::TextureHandle)override{}
 void EnableScissorRegion(bool)override{} void SetScissorRegion(Rml::Rectanglei)override{}
};
struct Fixture {
 std::filesystem::path path=std::filesystem::temp_directory_path()/("pal4-settings-view-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
 Fixture(){
  std::filesystem::create_directories(path/"layouts");std::ofstream(path/"sprites.txt");std::ofstream(path/"sequences.txt");
  const auto source=std::filesystem::path(__FILE__).parent_path().parent_path().parent_path().parent_path()/"assets/rmlui/layouts";
  std::filesystem::copy_file(source/"player_settings.rcss",path/"player_settings.rcss");
  std::ifstream input(source/"PlayerSettings.rml");std::string rml{std::istreambuf_iterator<char>(input),{}};
  rml.insert(rml.find("</head>"),"<style>body{margin:0;} #viewport{width:100%;height:100%;} #canvas{position:absolute;left:50%;top:50%;width:800dp;height:600dp;margin-left:-400dp;margin-top:-300dp;}</style>");
  std::ofstream(path/"layouts/PlayerSettings.rml")<<rml;
 }
 ~Fixture(){std::error_code e;std::filesystem::remove_all(path,e);}
};
Rml::Element& Find(Rml::Context& c,const char* name){for(int i=0;i<c.GetNumDocuments();++i)if(auto* e=c.GetDocument(i)->QuerySelector(Rml::String("[data-name=\"")+name+"\"]"))return *e;throw std::runtime_error(std::string("missing settings control: ")+name);}
void Click(Rml::Context& c,PlayerSettingsView& v,const char* name){
 c.Update();auto& e=Find(c,name);const auto p=e.GetAbsoluteOffset(Rml::BoxArea::Border),s=e.GetBox().GetSize(Rml::BoxArea::Border);Check(s.x>0&&s.y>0,"empty settings button");
 const auto size=c.GetDimensions();const auto source=pal4::rmlui::UiViewport(size.x,size.y).ToSource(p.x+s.x/2,p.y+s.y/2);v.PointerMove(source[0],source[1]);v.PointerDown();v.PointerUp();
}
void Run(Rml::Context& c,const std::string& assets){
 unsigned clicks=0;
 auto view=pal4::rmlui::CreatePlayerSettingsView(c,assets,pal4::rmlui::DisplaySettingsOwnership::app,[&]{++clicks;});
 const PlayerSettingOption quality{"GraphicsQuality","Display","画质档",{"完整远景","流畅远景"},0};
 view->Configure({{"first","Display 1"},{"second","Display 2"}},{{"MusicVolume","Audio","Music",{"0%","50%","100%"},1},{"Tutorial","Game","Tutorial",{"Off","On"},1},{"ControllerEnabled","Controller","Controller",{"Off","On"},0,false},quality});
 const PlayerDisplaySettings current{};const std::vector<PlayerDisplayMode> modes{{800,600},{1280,720},{1280,720}};
 view->Show(current,modes);Check(view->Visible()&&!view->TakeApplyRequest(),"show applied settings");
 Click(c,*view,"NextGraphicsQuality");
 Check(view->Options().back().value==1 && !view->TakeApplyRequest(),"desktop quality pointer draft");
 Click(c,*view,"TabAudio");Click(c,*view,"NextMusicVolume");Check(view->Options()[0].value==2,"audio draft did not change");
 Check(clicks==3,"title settings button feedback missing or duplicated");
 Click(c,*view,"TabGame");Click(c,*view,"NextTutorial");Click(c,*view,"TabController");Click(c,*view,"NextControllerEnabled");Check(view->Options()[2].value==0,"disabled comparison controller setting changed");
 Check(clicks==6,"disabled settings button produced sound");
 Click(c,*view,"TabDisplay");Click(c,*view,"NextMonitor");Click(c,*view,"NextResolution");Click(c,*view,"NextWindowMode");Click(c,*view,"NextVSync");
 Check(!view->TakeApplyRequest(),"editing applied before confirmation");Click(c,*view,"ApplySettings");
 const auto beforeApply=clicks;
 const PlayerDisplaySettings expected{1280,720,PlayerWindowMode::fullscreen,false,"second"};Check(view->TakeApplyRequest()==expected,"apply did not transfer exact display draft");
 Click(c,*view,"ApplySettings");view->Key(PlayerSettingsKey::close);Check(!view->TakeApplyRequest()&&!view->TakeClose()&&view->Visible(),"pending apply accepted overlap");
 view->SetApplyResult(false,"Unsupported test mode");Check(clicks==beforeApply,"pending or failed apply produced sound");
 Click(c,*view,"TabAudio");Check(view->Options()[0].value==2&&view->Options()[1].value==0,"tab switch or failure lost draft");
 Check(clicks==beforeApply+1,"retry tab selection feedback");
 Click(c,*view,"ApplySettings");Check(view->TakeApplyRequest()==expected,"retry lost display draft");view->SetApplyResult(true,"");Click(c,*view,"CloseSettings");Check(!view->Visible()&&view->TakeClose()&&!view->TakeClose(),"close not consumed once");
 Check(clicks==beforeApply+3,"apply result or close feedback count");
 view->Show(current,modes);c.SetDimensions({1600,900});view->Draw(0);auto& e=Find(c,"NextResolution");const auto p=e.GetAbsoluteOffset(Rml::BoxArea::Border),s=e.GetBox().GetSize(Rml::BoxArea::Border);const auto source=pal4::rmlui::UiViewport(1600,900).ToSource(p.x+s.x/2,p.y+s.y/2);
 view->PointerMove(source[0],source[1]);view->PointerDown();view->PointerCancel();view->PointerUp();Click(c,*view,"ApplySettings");Check(view->TakeApplyRequest()==current,"cancelled press changed resolution");view->SetApplyResult(true,"");
 Click(c,*view,"NextResolution");Click(c,*view,"ApplySettings");const PlayerDisplaySettings resized{1280,720,PlayerWindowMode::windowed,true};Check(view->TakeApplyRequest()==resized,"resized pointer missed resolution");view->SetApplyResult(true,"");view->Hide();c.Update();Check(c.GetNumDocuments()==0,"settings page leaked");
 view->Show(current,{});Click(c,*view,"NextResolution");Click(c,*view,"ApplySettings");Check(view->TakeApplyRequest()==current,"empty modes lost current size");view->SetApplyResult(true,"");view->Hide();
 c.Update();
 auto systemView=pal4::rmlui::CreatePlayerSettingsView(c,assets,pal4::rmlui::DisplaySettingsOwnership::system);
 systemView->Configure({},{{"VoiceEnabled","Audio","Voice",{"Off","On"},1},
                           {"FieldBattleMusicResume","Game","增强功能：野外遇怪后续播场景音乐",{"关闭","开启"},0},quality});
 systemView->Show(current,modes);
 const auto rows=Find(c,"SettingsRows").GetChild(0);
 Check(rows && rows->IsClassSet("settings-empty") && rows->GetNextSibling() && !rows->GetNextSibling()->GetNextSibling(),
       "system display should only expose the game quality row");
 systemView->Key(PlayerSettingsKey::next);
 systemView->Key(PlayerSettingsKey::increase);
 Check(systemView->Options().back().value==1 && !systemView->TakeApplyRequest(),"system quality controller draft");
 systemView->Key(PlayerSettingsKey::next);
 systemView->Key(PlayerSettingsKey::activate);
 Check(systemView->TakeApplyRequest()==current && systemView->Options().back().value==1,"quality changed system display");
 systemView->SetApplyResult(true,"");
 Click(c,*systemView,"PreviousGraphicsQuality");
 Check(systemView->Options().back().value==0,"touch could not restore full quality");
 systemView->Key(PlayerSettingsKey::tab_next);
 systemView->Key(PlayerSettingsKey::next);
 systemView->Key(PlayerSettingsKey::decrease);
 systemView->Key(PlayerSettingsKey::next);
 systemView->Key(PlayerSettingsKey::activate);
 Check(systemView->TakeApplyRequest()==current && systemView->Options()[0].value==0,
       "controller apply did not preserve system display and transfer audio draft");
 systemView->SetApplyResult(true,"");
 systemView->Key(PlayerSettingsKey::tab_next);
 Click(c,*systemView,"NextFieldBattleMusicResume");
 Check(systemView->Options()[1].value==1 && !systemView->TakeApplyRequest(),"enhancement pointer edit failed");
 systemView->Key(PlayerSettingsKey::decrease);
 Check(systemView->Options()[1].value==0,"enhancement controller change failed");
 systemView->Key(PlayerSettingsKey::increase);
 systemView->Key(PlayerSettingsKey::next);
 systemView->Key(PlayerSettingsKey::activate);
 Check(systemView->TakeApplyRequest()==current && systemView->Options()[1].value==1,"enhancement apply failed");
 systemView->SetApplyResult(true,"");
 systemView->Key(PlayerSettingsKey::close);
 Check(systemView->TakeClose() && !systemView->Visible(),"controller back did not close system-managed settings");

 // Isolated display-group regression: preserve the baseline above while
 // exercising the restart-only choices and live distance on both display owners.
 const PlayerSettingOption frame{"FrameRateLimit","Display","帧率上限",{"不限制","30","60","90","120"},0};
 const PlayerSettingOption filter{"Anisotropy","Display","各向异性过滤",{"关闭","2×","4×","8×","16×"},0};
 const PlayerSettingOption distance{"RenderDistance","Display","渲染距离",{"1×","2×","3×","4×","5×","6×","7×","8×"},0};
 const PlayerSettingOption scale{"RenderScalePercent","Display","渲染缩放",{"50%","67%","75%","85%","100%"},4};
 for(const auto dimensions:{Rml::Vector2i{800,600},Rml::Vector2i{640,360}}){
  c.SetDimensions(dimensions);
  for(const auto owner:{pal4::rmlui::DisplaySettingsOwnership::app,pal4::rmlui::DisplaySettingsOwnership::system}){
   auto extra=pal4::rmlui::CreatePlayerSettingsView(c,assets,owner);
   extra->Configure({}, {quality,frame,filter,distance,scale});extra->Show(current,modes);extra->Draw(0);
   auto& region=Find(c,"SettingsRows");auto& bottom=Find(c,"NextRenderScalePercent");
   const auto top=region.GetAbsoluteOffset(Rml::BoxArea::Content).y;
   const auto y=bottom.GetAbsoluteOffset(Rml::BoxArea::Border).y;
   Check(y>=top && y+bottom.GetBox().GetSize(Rml::BoxArea::Border).y<=top+region.GetClientHeight()+1,
         "new display options do not fit the viewport");
   Click(c,*extra,"NextFrameRateLimit");Click(c,*extra,"NextAnisotropy");Click(c,*extra,"NextRenderDistance");
   Click(c,*extra,"PreviousRenderScalePercent");
   Check(extra->Options()[1].value==1 && extra->Options()[2].value==1 && extra->Options()[3].value==1 &&
         extra->Options()[4].value==3 && !extra->TakeApplyRequest(),
         "new display pointer controls failed");
   extra->Key(PlayerSettingsKey::decrease);
   Check(extra->Options()[4].value==2,"controller render scale edit failed");
   Click(c,*extra,"ApplySettings");Check(extra->TakeApplyRequest().has_value(),"new display options did not apply");
   extra->SetApplyResult(true,"");extra->Hide();c.Update();
  }
 }
 // More rows than the viewport should scroll with keyboard/controller focus.
 c.SetDimensions({800,600});
 auto scrollView=pal4::rmlui::CreatePlayerSettingsView(c,assets);
 scrollView->Configure({}, {quality,frame,filter,distance,scale,{"Extra1","Display","Extra 1",{"Off","On"},0},
                           {"Extra2","Display","Extra 2",{"Off","On"},0},
                           {"Extra3","Display","Extra 3",{"Off","On"},0}});
 scrollView->Show(current,modes);scrollView->Draw(0);
 for(int i=0;i<12;++i)scrollView->Key(PlayerSettingsKey::next);
 c.Update();Check(Find(c,"SettingsRows").GetScrollTop()>0,"controller focus did not scroll overflowing rows");
 scrollView->Key(PlayerSettingsKey::increase);
 Check(scrollView->Options().back().value==1,"scrolled controller option did not change");
 scrollView->Hide();c.Update();
}
}
int main(int argc,char** argv){Renderer renderer;Rml::SystemInterface system;bool initialized=false;try{Fixture fixture;Check(argc==1||argc==2,"usage: settings-tests [assets]");Rml::SetRenderInterface(&renderer);Rml::SetSystemInterface(&system);Check(Rml::Initialise(),"RmlUi init");initialized=true;auto* c=Rml::CreateContext("settings",{800,600});Check(c,"RmlUi context");Run(*c,argc==2?std::filesystem::absolute(argv[1]).generic_string():fixture.path.generic_string());Rml::RemoveContext("settings");Rml::Shutdown();initialized=false;std::cout<<"PASS settings tabs, retained drafts, monitor, disabled options, apply/retry and responsive pointer\n";return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';if(initialized)Rml::Shutdown();return 1;}}
