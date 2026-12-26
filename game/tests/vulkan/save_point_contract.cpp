#include "../../render/vulkan/sdl_player_platform.h"
#include "../../app/sdl/graphics_context.h"
#include "../../ui/rmlui/rmlui_save_point.h"
#include "../../app/sdl/manual_save_request.h"
#include "../../ui/rmlui/rmlui_player_views.h"
#include "core/session/game_session.h"
#include "core/saves/save_catalog.h"
#include <lodepng.h>
#include <filesystem>
#include <iostream>
#include <stdexcept>
using namespace pal4::portable;using namespace pal4::sdl_game;using namespace pal4::vulkan;
namespace {void Check(bool v,const char* s){if(!v)throw std::runtime_error(s);}}
int main(int argc,char** argv)try{
 Check(argc==7,"usage: save-point-contract GAME_DATA VERT_SPV FRAG_SPV UI_ASSETS LOG PRIVATE_SAVE_ROOT");const std::filesystem::path saveRoot=argv[6];SaveCatalog catalog(saveRoot);Check(catalog.ReadSlot(0).header.has_value(),"private slot0 fixture missing");Check(!catalog.ReadSlot(1).header.has_value(),"private slot1 must be empty");
 SDL_SetMainReady();Check(SDL_Init(SDL_INIT_VIDEO)==0,SDL_GetError());struct Quit{~Quit(){SDL_Quit();}}quit;auto graphics=CreateVulkanGraphicsContext("SaveWindow contract",800,600,SDL_WINDOW_HIDDEN);
 ChapterHost host;host.game_data=argv[1];host.interaction_text[109]="Overwrite?";host.interaction_text[231]="Save?";auto originalReader=MakeRmlPlayerUiReader(host,saveRoot);
 bool green=false;auto reader=[&](std::string_view name)->std::optional<std::vector<std::uint8_t>>{
  if(name!="save/0.png")return originalReader(name);
  std::vector<std::uint8_t> pixels(98u*75u*4u);for(std::size_t i=0;i<pixels.size();i+=4){pixels[i]=green?0:255;pixels[i+1]=green?255:0;pixels[i+3]=255;}
  std::vector<std::uint8_t> png;Check(lodepng::encode(png,pixels,98,75)==0,"create thumbnail fixture");return png;
 };
 SdlPlayerPlatform platform(graphics->Window(),argv[2],argv[3],argv[4],argv[5],reader);int requested=-1,closed=0;
 RmlSavePoint page(host,platform.UiContext(),argv[4],reader,saveRoot,[&](int slot){requested=slot;},[&]{++closed;});
 page.Open(0);Check(page.Presented(),"SaveWindow not shown");
 const auto capture=[&]{platform.Frames().Bind();platform.Frames().BeginFrame();platform.UiFrames().Draw([&]{page.Draw(0);});platform.Frames().RequestCapture();platform.Frames().Present();return platform.Frames().CaptureRgba();};
 const auto red=capture();green=true;page.Refresh(0);const auto greenPixels=capture();
 Check(red.size()==800u*600u*4u && greenPixels.size()==red.size(),"save thumbnail capture size");
 unsigned changed=0;for(unsigned y=0;y<600;++y)for(unsigned x=400;x<800;++x){const auto i=(std::size_t(y)*800+x)*4;if(red[i]>red[i+1]+40 && greenPixels[i+1]>greenPixels[i]+40)++changed;}
 Check(changed>100,"right-hand save thumbnail did not render or refresh");
 using Stage=ManualSaveResult::Stage;
 int stores=0,refreshes=0;
 const auto captureFailure=RunManualSave([]()->int{throw std::runtime_error("capture");},
     [&](int){++stores;},[&]{++refreshes;});
 Check(captureFailure.stage==Stage::thumbnail && !stores && !refreshes,"capture failure wrote a save");
 const auto exdev=std::make_error_code(std::errc::cross_device_link);
 const auto writeFailure=RunManualSave([]{return 1;},
     [&](int){++stores;throw std::filesystem::filesystem_error("rename","private/from","private/to",exdev);},
     [&]{++refreshes;});
 Check(writeFailure.stage==Stage::archive && writeFailure.error==exdev.value() && stores==1 && !refreshes,
       "failed publish escaped or refreshed storage");
 page.ShowSaveWarning("Save failed");(void)capture();
 Check(page.Key(28) && requested==-1 && !page.PromptId() && page.Presented(),"warning confirmed a save");
 Check(page.Key(28) && page.PromptId()==109u,"cannot retry after warning");page.Key(1);
 const auto refreshFailure=RunManualSave([]{return 1;},[&](int){++stores;},
     [&]{++refreshes;throw std::runtime_error("refresh");});
 Check(refreshFailure.stage==Stage::refresh && stores==2 && refreshes==1,"refresh failure retried a save");
 page.ShowSaveWarning("Saved, list unavailable");page.Key(1);
 Check(!closed && page.Presented() && requested==-1,"warning cancel escaped the save page");
 Check(page.Key(28)&&page.PromptId()==109u,"occupied overwrite prompt");page.Key(1);Check(!page.PromptId()&&requested==-1,"overwrite cancellation");
 page.Key(28);page.Key(28);Check(requested==0,"overwrite confirmation callback");page.Close();page.Open(1);page.Key(28);Check(page.PromptId()==231u,"empty save prompt");page.Key(1);Check(requested==0&&!page.PromptId(),"empty cancellation");page.Key(28);page.Key(28);Check(requested==1,"empty confirmation callback");page.Close();page.Open(1);page.Key(1);Check(closed==1,"SaveWindow close input");page.Close();Check(!page.Presented(),"SaveWindow retirement");
 // Main-menu load uses the same actual Rml slot and prompt owners.
 RmlPlayerViews views(platform.UiContext(),argv[4],host,saveRoot,reader);
 int requestedPage=-1;views.OpenLoadMenu(0,[&](unsigned n){requestedPage=int(n);return catalog.ReadPage(n);});
 Check(requestedPage==0,"load opens first page");views.MoveLoadPage(1);Check(requestedPage==1,"load right advances page");
 views.MoveLoadPage(-1);Check(requestedPage==0,"load left returns page");
 views.ActivateMenuSelection();views.MoveLoadPage(1);views.ActivateMenuSelection();
 Check(!views.TakeLoadSlot() && views.LoadMenuVisible(),"load no closes prompt only");
 views.ActivateMenuSelection();Check(views.BackFromLoadMenu() && views.LoadMenuVisible(),"load back closes prompt only");
 views.ActivateMenuSelection();views.MoveLoadPage(1);views.MoveLoadPage(-1);views.ActivateMenuSelection();
 const auto accepted=views.TakeLoadSlot();Check(accepted && *accepted==0,"load yes accepts selected slot");
 views.DismissMenu();
 // A readable summary can still fail full archive validation. Reuse the
 // real summary on a later page without copying or modifying a save file.
 views.OpenLoadMenu(26,[&](unsigned n){
     auto entries=catalog.ReadPage(n);
     if(n==2){entries[6]=catalog.ReadSlot(0);entries[6].slot=26;}
     return entries;
 });
 views.ShowLoadFailure("读档失败，请重试或选择其他存档。");
 platform.Frames().Bind();platform.Frames().BeginFrame();
 platform.UiFrames().Draw([&]{views.DrawMenu(0);});platform.Frames().Present();
 views.MoveLoadPage(1);views.MoveMenuSelection(1);views.ScrollLoadMenu(180);
 const auto rejected=views.ObserveLoadMenu();
 Check(rejected.visible && rejected.failure_visible && !rejected.confirmation_visible &&
       !rejected.pending_slot && rejected.page==2 && rejected.hover==6 && rejected.hovered_slot==26,
       "title failure lost selection or allowed navigation underneath");
 views.ActivateMenuSelection();
 Check(!views.TakeLoadSlot() && !views.ObserveLoadMenu().failure_visible && views.LoadMenuVisible(),
       "title warning confirmation reloaded the save");
 views.ActivateMenuSelection();
 Check(views.ObserveLoadMenu().confirmation_visible && views.ObserveLoadMenu().confirmation_yes,
       "load retry did not restore the yes/no prompt");
 views.ActivateMenuSelection();Check(views.TakeLoadSlot()==26,"load retry selected the wrong slot");
 views.ShowLoadFailure("读档失败");
 Check(views.BackFromLoadMenu() && views.LoadMenuVisible() && !views.TakeLoadSlot(),
       "title warning cancellation escaped the slot list");
 Check(views.BackFromLoadMenu() && !views.LoadMenuVisible(),"load back closes page");
 std::cout<<"original Rml SaveWindow occupied/empty cancellation confirmation and reopen passed; no writes performed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
