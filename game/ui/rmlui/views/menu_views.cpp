#include "ui/rmlui/views/viewport.h"
#include "ui/rmlui/views/menu_views.h"
#include "ui/rmlui/views/session.h"
#include "ui/game/loading_window.h"
#include <RmlUi/Core.h>
#include <array>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace pal4::rmlui {
namespace {
void CheckTime(float elapsed) {
    if(!std::isfinite(elapsed) || elapsed<0)throw std::invalid_argument("invalid UI time delta");
}
std::string Root(std::string root) {
    if(root.empty())throw std::invalid_argument("missing converted UI directory");
    if(root.back()!='/')root+='/';
    return root;
}
class Menu final : public portable::MainMenuView {
    Rml::Context& context_;
    std::string root_;
    Session session_;
    std::optional<MainMenuAction> action_;
    unsigned selected_{};
    bool open_{}, down_{}, abandoned_{}, picture_unlocked_{true},settings_available_{},alternate_{};
    static constexpr std::array<const char*,8> names_{
        "BtnNewGame","BtnLoadGame","BtnExit","BtnMovie","BtnInfomation",
        "BtnAboutPal","BtnQuest","BtnPicture"};
    bool SettingsMode()const{return settings_available_&&!alternate_;}
    bool SharedEntryEnabled()const{return SettingsMode()||picture_unlocked_;}
    void ApplyEntryMode(){
        if(!open_)return;
        session_.Document("menu").SetClass("settings-mode",SettingsMode());
        session_.SetVisible("menu","BtnPicture",settings_available_||picture_unlocked_);
        session_.SetEnabled("menu","BtnPicture",SharedEntryEnabled());
        session_.SetVisible("menu","youxia",settings_available_||picture_unlocked_);
        if(selected_==7&&!SharedEntryEnabled())selected_=0;
    }
    void RequireOpen() const {
        if(!open_ || abandoned_)throw std::logic_error("RmlUi menu is suspended or abandoned");
    }
    // A page switch may leave the tail of an input sequence in the queue.
    // Only a suspended document tolerates that. Drawing it or using an
    // abandoned graphics owner is still a lifecycle error.
    bool AcceptInput() const {
        if(abandoned_)RequireOpen();
        return open_;
    }
    void Events() {
        // Called after dispatch returns, never from an RmlUi event listener.
        for(const auto& event:session_.DrainEvents()) {
            if(event.type!="click")continue;
            for(unsigned i=0;i<names_.size();++i)if(event.control==names_[i]) {
                selected_=i;
                if(!action_&&(i!=7||SharedEntryEnabled()))action_=i==7&&SettingsMode()?MainMenuAction::settings:static_cast<MainMenuAction>(i);
            }
        }
    }
public:
    Menu(Rml::Context& context,std::string root)
        :context_(context),root_(Root(std::move(root))),session_(context,root_) { ResumeUi(); }
    void Draw(float elapsed) override {
        RequireOpen();CheckTime(elapsed);const auto size=context_.GetDimensions();session_.Resize(size.x,size.y);session_.AdvanceTime(elapsed);context_.Update();context_.Render();
    }
    void SuspendUi() override {
        if(!open_)return;
        PointerCancel();session_.Close("menu");open_=false;alternate_=false;action_.reset();
    }
    void ResumeUi() override {
        if(open_ || abandoned_)throw std::logic_error("RmlUi menu cannot be reopened in current state");
        const auto size=context_.GetDimensions();session_.Resize(size.x,size.y);
        session_.Open("menu",root_+"layouts/MainWindow.rml");open_=true;
        SetPictureUnlocked(picture_unlocked_);
        SetSettingsAvailable(settings_available_);
        context_.Update();
        MoveSelection(0);
    }
    void PointerMove(float x,float y) override {
        if(!AcceptInput())return;
        if(!std::isfinite(x) || !std::isfinite(y))throw std::invalid_argument("invalid menu pointer");
        const auto size=context_.GetDimensions();
        session_.Resize(size.x,size.y);context_.Update();
        const auto pixel=UiViewport(size.x,size.y).ToPixels(x,y);
        context_.ProcessMouseMove(int(pixel[0]),int(pixel[1]),0);
        Events();
    }
    void PointerDown() override {
        if(!AcceptInput() || down_)return;down_=true;context_.ProcessMouseButtonDown(0,0);Events();
    }
    void PointerUp() override {
        if(!AcceptInput() || !down_)return;down_=false;context_.ProcessMouseButtonUp(0,0);Events();
    }
    void PointerCancel() override {
        if(!open_ || !down_ || abandoned_)return;
        // Hiding the document releases its active mouse chain before mouse-up,
        // so cancellation cannot synthesize a click on the pressed control.
        session_.SetPageVisible("menu",false);
        context_.ProcessMouseButtonUp(0,0);down_=false;
        session_.SetPageVisible("menu",true);session_.DrainEvents();
    }
    void MoveSelection(int delta) override {
        if(!AcceptInput())return;
        const auto viewport=context_.GetDimensions();session_.Resize(viewport.x,viewport.y);
        std::vector<unsigned> choices;
        for(unsigned i=0;i<names_.size();++i)if(i!=7||SharedEntryEnabled())choices.push_back(i);
        const auto found=std::find(choices.begin(),choices.end(),selected_);
        const int current=found==choices.end()?0:int(found-choices.begin()),count=int(choices.size());
        selected_=choices[unsigned((current+(delta%count)+count)%count)];
        context_.Update();auto& element=session_.Element("menu",names_[selected_]);
        const auto position=element.GetAbsoluteOffset(Rml::BoxArea::Border);
        const auto size=element.GetBox().GetSize(Rml::BoxArea::Border);
        context_.ProcessMouseMove(int(position.x+size.x/2),int(position.y+size.y/2),0);
        element.Focus();Events();
    }
    void ActivateSelection() override { MoveSelection(0);PointerDown();PointerUp(); }
    void SetPictureUnlocked(bool unlocked) override {
        picture_unlocked_=unlocked;
        ApplyEntryMode();
    }
    void SetSettingsAvailable(bool available) override {
        settings_available_=available;
        ApplyEntryMode();
    }
    void SetAlternateMode(bool alternate)override {
        if(alternate_==alternate)return;
        PointerCancel();alternate_=alternate;ApplyEntryMode();
    }
    std::optional<MainMenuAction> TakeAction() override { return std::exchange(action_,{}); }
    void AbandonGraphics() noexcept override { abandoned_=true; }
};

class Loading final : public portable::LoadingView, private ILoadingWindowRuntime {
    Rml::Context& context_;
    std::string root_;
    Session session_;
    LoadingWindowState state_;
    bool abandoned_{};
    Rml::Element& Window(std::uint32_t id) {
        if(id!=1 && id!=2)throw std::invalid_argument("invalid loading window identity");
        return session_.Element("loading",id==1?"ImgPoser":"ImgMask");
    }
    float ParentWidth(std::uint32_t id) {
        auto* parent=Window(id).GetParentNode();
        auto* width=parent?parent->GetLocalProperty("width"):nullptr;
        if(!width || width->unit!=Rml::Unit::DP || width->Get<float>()<=0)
            throw std::runtime_error("loading parent must have a positive design width");
        return width->Get<float>();
    }
    float Property(std::uint32_t id,const char* name) {
        // Converted XML uses design pixels (dp). LoadingWindow expects CEGUI
        // relative coordinates; do not feed viewport-scaled pixel geometry.
        auto* property=Window(id).GetLocalProperty(name);
        if(!property || property->unit!=Rml::Unit::DP)throw std::runtime_error("loading geometry must use design pixels");
        return property->Get<float>()/ParentWidth(id);
    }
    void LoadLayout(LoadingWindowState& state,std::string_view name,std::uint32_t first,std::uint32_t second) override {
        if(name!="loading" || first || second)throw std::invalid_argument("invalid loading layout request");
        session_.Open("loading",root_+"layouts/loading.rml");state.layout_prefix.clear();
    }
    std::uint32_t GetWindow(std::string_view name) override {
        if(name=="ImgPoser")return 1;if(name=="ImgMask")return 2;
        throw std::invalid_argument("unknown loading child");
    }
    float GetXPosition(std::uint32_t id) override { return Property(id,"left"); }
    float GetWidth(std::uint32_t id) override { return Property(id,"width"); }
    void SetWidth(std::uint32_t id,float value) override { Window(id).SetProperty("width",std::to_string(value*ParentWidth(id))+"dp"); }
    void SetXPosition(std::uint32_t id,float value) override { Window(id).SetProperty("left",std::to_string(value*ParentWidth(id))+"dp"); }
    void SetParent(LoadingWindowState&,bool visible,std::uint32_t parent) override {
        if(parent)throw std::invalid_argument("loading uses the current UI root");
        session_.SetPageVisible("loading",visible);
    }
public:
    Loading(Rml::Context& context,std::string root)
        :context_(context),root_(Root(std::move(root))),session_(context,root_) {
        const auto size=context_.GetDimensions();session_.Resize(size.x,size.y);
        (void)LoadingWindow::Construct(state_,*this);LoadingWindow::SetVisible(state_,true,0,*this);
    }
    void Draw(float progress,float elapsed) override {
        CheckTime(elapsed);
        if(!std::isfinite(progress) || progress<0 || progress>1)throw std::invalid_argument("invalid loading progress");
        if(abandoned_)throw std::logic_error("RmlUi loading view is abandoned");
        const auto size=context_.GetDimensions();session_.Resize(size.x,size.y);
        LoadingWindow::UpdateProgress(state_,progress,*this);
        session_.AdvanceTime(elapsed);context_.Update();context_.Render();
    }
    void AbandonGraphics() noexcept override { abandoned_=true; }
};
} // namespace
std::unique_ptr<portable::MainMenuView> CreateMainMenuView(Rml::Context& context,std::string root) {
    return std::make_unique<Menu>(context,std::move(root));
}
std::unique_ptr<portable::LoadingView> CreateLoadingView(Rml::Context& context,std::string root) {
    return std::make_unique<Loading>(context,std::move(root));
}
} // namespace pal4::rmlui
