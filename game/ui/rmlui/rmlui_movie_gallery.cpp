#include "rmlui_movie_gallery.h"
#include "../../app/sdl/media.h"
#include "ui/rmlui/views/control_page_view.h"
#include "ui/game/control_page_view.h"
#include <algorithm>
#include <stdexcept>
#include <utility>
namespace pal4::sdl_game {
using namespace portable;
struct RmlMovieGallery::Impl {
 DialogAssets assets;std::shared_ptr<ControlPageView> page;std::vector<OriginalPicture> records;Media& media;const std::uint32_t& unlock;int selected{};bool visible{},awaiting_playback{};
 Impl(Rml::Context& c,std::string root,UiReader reader,const OriginalDatabaseCatalogs& db,Media& m,const std::uint32_t& flags)
  :assets(reader),page(rmlui::CreateControlPageView(c,root,reader,"moviePreviewWindow")),records(db.pictures),media(m),unlock(flags){
  page->BindInput([this](const ControlPointerEvent& e){if(e.kind==ControlPointerEvent::Kind::activate && e.control=="BtnClose"){Close();return;}for(int i=0;i<13;++i)if(e.control=="Img"+std::to_string(i+1)){if(e.kind==ControlPointerEvent::Kind::move)Select(i);else if(e.kind==ControlPointerEvent::Kind::activate){Select(i);Play(i);}return;}});
 }
 ~Impl(){page->BindInput({});Close();}
 const OriginalPicture* Item(int i)const{if(i<0||i>=13||!(unlock&(1u<<i)))return nullptr;auto it=std::find_if(records.begin(),records.end(),[&](const auto& p){return p.id==static_cast<std::uint32_t>(i);});return it==records.end()?nullptr:&*it;}
 void Select(int i,bool restore=false){
  const auto* p=Item(i);if(!p)return;
  // SDL updates hover immediately before button-up. ReparentControl cancels
  // the active press, so only move the mask when its owner really changes.
  if(!restore && selected==i)return;
  selected=i;
  page->ReparentControl("ImgSelectMask","Img"+std::to_string(i+1));
  page->SetPosition("ImgSelectMask",{0,0});
  page->SetSize("ImgSelectMask",page->ParentSize("ImgSelectMask"));
  page->SetVisible("ImgSelectMask",true);
  page->SetText("StaticInfo",p->description);
 }
 void Play(int i){const auto* p=Item(i);if(!p)return;media.PlayTitleMovie(p->file);page->PointerCancel();page->SetPresented(false);visible=false;awaiting_playback=true;}
 void ResumeAfterPlayback(){if(!awaiting_playback)return;if(media.PlayingMovie())return;awaiting_playback=false;visible=true;page->SetPresented(true);Select(selected,true);}
 void Open(){if(visible)return;visible=true;selected=0;page->SetPresented(true);page->SetVisible("ImgSelectMask",false);for(int i=0;i<13;++i){const auto* p=Item(i);auto name="Img"+std::to_string(i+1);if(p)page->SetImage(name,assets.Image("imagesets/biaoti3_0.imageset",p->preview));page->SetEnabled(name,p!=nullptr);page->SetInputBlocker(name,true);page->SetAlwaysOnTop(name,true);}Select(0,true);}
 void Close(){if(!visible && !awaiting_playback)return;page->PointerCancel();page->SetPresented(false);visible=false;awaiting_playback=false;}
};
RmlMovieGallery::RmlMovieGallery(Rml::Context& c,std::string root,UiReader reader,const OriginalDatabaseCatalogs& d,Media& m,const std::uint32_t& flags):impl_(std::make_unique<Impl>(c,std::move(root),std::move(reader),d,m,flags)){}
RmlMovieGallery::~RmlMovieGallery()=default;
void RmlMovieGallery::Open(){impl_->Open();}void RmlMovieGallery::Close(){impl_->Close();}bool RmlMovieGallery::Visible()const noexcept{return impl_->visible;}
bool RmlMovieGallery::AwaitingPlayback()const noexcept{return impl_->awaiting_playback;}
void RmlMovieGallery::ResumeAfterPlayback(){impl_->ResumeAfterPlayback();}
bool RmlMovieGallery::SlotEnabled(unsigned i)const{return i<13u && impl_->visible && impl_->page->IsEnabled("Img"+std::to_string(i+1));}
std::array<float,2> RmlMovieGallery::SlotCenter(unsigned i)const{
 if(!SlotEnabled(i))throw std::invalid_argument("inactive movie slot");
 const auto r=impl_->page->PhysicalRectangle("Img"+std::to_string(i+1));
 return {r[0]+r[2]/2,r[1]+r[3]/2};
}
void RmlMovieGallery::Draw(float dt){if(impl_->visible)impl_->page->Draw(dt);}
bool RmlMovieGallery::Key(std::uint32_t k){auto& p=*impl_;if(!p.visible)return false;if(k==1){p.Close();return true;}int n=p.selected;if(k==203)--n;else if(k==205)++n;else if(k==200)n-=4;else if(k==208)n+=4;else if(k==28){p.Play(n);return true;}else return false;p.Select(n);return true;}
void RmlMovieGallery::PointerMove(float x,float y){if(impl_->visible)impl_->page->PointerMove(x,y);}void RmlMovieGallery::PointerDown(){if(impl_->visible)impl_->page->PointerDown();}void RmlMovieGallery::PointerUp(){if(impl_->visible)impl_->page->PointerUp();}void RmlMovieGallery::PointerCancel(){if(impl_->visible)impl_->page->PointerCancel();}
}
