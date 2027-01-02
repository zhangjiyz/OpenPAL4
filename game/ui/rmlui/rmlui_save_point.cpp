#include "rmlui_save_point.h"
#include "rmlui_player_views.h"
#include "ui/game/save_warning.h"
#include "core/session/game_session.h"
#include "ui/game/slot_list_view.h"
#include "ui/game/prompt_view.h"
#include "ui/rmlui/views/slot_list_view.h"
#include "ui/rmlui/views/prompt_view.h"
#include <algorithm>
#include <optional>
#include <stdexcept>
#include <utility>
namespace pal4::sdl_game {
using namespace portable;
struct RmlSavePoint::Impl {
    ChapterHost& host;Rml::Context& context;std::string root;UiReader reader;SaveRequest save;CloseRequest close;
    std::shared_ptr<SlotListView> page;std::unique_ptr<RmlSaveRows> rows;std::shared_ptr<PromptView> prompt;std::optional<int> pending;std::optional<std::uint32_t> promptId;std::uint64_t order{};
    Impl(ChapterHost& h,Rml::Context& c,std::string r,UiReader read,std::filesystem::path path,SaveRequest s,CloseRequest x):host(h),context(c),root(std::move(r)),reader(std::move(read)),save(std::move(s)),close(std::move(x)){
        if(!reader||!save||!close)throw std::invalid_argument("SaveWindow services missing");
        page=rmlui::CreateSlotListView(context,root,reader,{},SlotListKind::save);rows=std::make_unique<RmlSaveRows>(host,std::move(path),page);
        page->BindInput([this](SlotListEvent e){if(pending)return;switch(e.kind){case SlotListEvent::Kind::close:close();break;case SlotListEvent::Kind::page:rows->SetPage(e.index);break;case SlotListEvent::Kind::row:Select(e.index);break;}});
    }
    ~Impl(){if(prompt){prompt->BindInput({});prompt->SetPresented(false);}page->BindInput({});page->SetPresented(false);}
    bool Modal()const{return prompt && prompt->Presented();}
    void ShowWarning(std::string_view text){
        page->PointerCancel();
        auto warning=rmlui::CreatePromptView(context,root,reader,PromptKind::common,[this]{return ++order;});
        warning->SetVisible(PromptControl::ok,true);
        warning->SetVisible(PromptControl::yes,false);
        warning->SetVisible(PromptControl::no,false);
        warning->BindInput([this](bool key,std::uint32_t value){
            if(key?(value==1 || value==28):value==std::uint32_t(PromptControl::ok))
                prompt->SetPresented(false);
        });
        warning->SetText(text);
        LayoutGamePrompt(*warning);
        warning->SetPresented(true);
        prompt=std::move(warning);
    }
    void Select(int row){if(pending||row<0||row>=10)return;const auto selected=rows->Selected(row);pending=page->Snapshot().page*10+row;
        prompt=rmlui::CreatePromptView(context,root,reader,PromptKind::common,[this]{return ++order;});
        prompt->SetVisible(PromptControl::ok,false);
        prompt->BindInput([this](bool key,std::uint32_t value){const bool yes=key?value==28:value==std::uint32_t(PromptControl::yes);const bool no=key?value==1:value==std::uint32_t(PromptControl::no);if(!yes&&!no)return;const auto slot=pending;pending.reset();promptId.reset();prompt->SetPresented(false);if(yes&&slot)save(*slot);});
        const bool abnormal=rows->Problem(row)!=SaveSlotProblem::none;
        promptId=(selected||abnormal)?109u:231u;
        prompt->SetText(abnormal?kSaveOverwriteWarning:host.interaction_text.at(*promptId));
        LayoutGamePrompt(*prompt);
        prompt->SetPresented(true);
    }
};
RmlSavePoint::RmlSavePoint(ChapterHost& h,Rml::Context& c,std::string r,UiReader read,std::filesystem::path p,SaveRequest s,CloseRequest x):impl_(std::make_unique<Impl>(h,c,std::move(r),std::move(read),std::move(p),std::move(s),std::move(x))){}
RmlSavePoint::~RmlSavePoint()=default;
void RmlSavePoint::Open(std::int32_t slot){if(slot<0||slot>=100)throw std::out_of_range("SaveWindow initial slot");auto& p=*impl_;p.pending.reset();p.promptId.reset();if(p.prompt)p.prompt->SetPresented(false);p.rows->SetPage(slot/10,slot%10);p.page->SetPresented(true);}
void RmlSavePoint::Refresh(std::int32_t slot){if(slot<0||slot>=100)throw std::out_of_range("SaveWindow slot");(void)impl_->page->InvalidateThumbnail(slot);impl_->rows->SetPage(slot/10,slot%10);}
void RmlSavePoint::ShowSaveWarning(std::string_view text){impl_->ShowWarning(text);}
void RmlSavePoint::Close(){auto& p=*impl_;p.pending.reset();p.promptId.reset();if(p.prompt)p.prompt->SetPresented(false);p.page->SetPresented(false);}
bool RmlSavePoint::Presented()const{return impl_->page->Presented();}
std::optional<std::uint32_t> RmlSavePoint::PromptId()const{return impl_->promptId;}
void RmlSavePoint::Draw(float t){auto& p=*impl_;if(p.Modal())p.prompt->Draw(t);else if(p.page->Presented())p.page->Draw(t);}
bool RmlSavePoint::Key(std::uint32_t k){auto& p=*impl_;if(!p.page->Presented())return false;if(p.Modal()){p.prompt->Key(k);return true;}switch(k){case 1:p.close();return true;case 28:p.Select(p.page->Snapshot().hover);return true;case 200:p.rows->MoveRow(-1);return true;case 208:p.rows->MoveRow(1);return true;case 203:p.rows->MovePage(-1);return true;case 205:p.rows->MovePage(1);return true;default:return false;}}
void RmlSavePoint::PointerMove(float x,float y){auto& p=*impl_;if(p.Modal())p.prompt->PointerMove(x,y);else p.page->PointerMove(x,y);}
void RmlSavePoint::PointerDown(){auto& p=*impl_;if(p.Modal())p.prompt->PointerDown();else p.page->PointerDown();}
void RmlSavePoint::PointerUp(){auto& p=*impl_;if(p.Modal())p.prompt->PointerUp();else p.page->PointerUp();}
void RmlSavePoint::PointerCancel(){auto& p=*impl_;if(p.Modal())p.prompt->PointerCancel();else p.page->PointerCancel();}
void RmlSavePoint::Scroll(float v){if(!impl_->Modal())impl_->page->Scroll(v);}
}
