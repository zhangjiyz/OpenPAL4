#include "rmlui_player_views.h"
#ifdef PAL4_ANDROID_DUAL_SCREEN
#include "ports/android-ds/cpp/secondary_screen.h"
#endif

#include "rmlui_scene_hud_movement.h"
#include "ui/game/native_scalar_text_format.h"
#include "ui/game/repeat_game_window.h"
#include "ui/game/click_game_window_lifecycle.h"
#include "core/session/game_session.h"
#include "ui/game/dialog.h"
#include "core/scripting/tutorial.h"
#include "ui/game/tutorial_assets.h"
#include "core/base/frame_profile.h"
#include "ui/game/save_row_title.h"
#include "ui/game/save_warning.h"
#include "core/resources/gameplay_database.h"
#include "core/saves/save_catalog.h"
#include "ui/rmlui/views/dialogue_view.h"
#include "ui/rmlui/views/menu_views.h"
#include "ui/rmlui/views/prompt_view.h"
#include "ui/rmlui/views/slot_list_view.h"
#include "ui/rmlui/views/text_window_view.h"
#include "ui/rmlui/views/control_page_view.h"

#include <algorithm>
#include <bit>
#include <fstream>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace pal4::sdl_game {
namespace {
using namespace portable;

template<bool Repeat>
class StatusWindow final : public IChapterStatusWindows,
    private std::conditional_t<Repeat,pal4::IRepeatGameWindowLifecycleRuntime,pal4::IClickGameWindowLifecycleRuntime> {
public:
    StatusWindow(Rml::Context& context,std::string assets,UiReader reader,std::ostream& trace)
        :context_(context),assets_(std::move(assets)),reader_(std::move(reader)),trace_(trace) {}
    void Open(std::uint32_t mode) override {
        if(Repeat?(mode!=2 && mode!=3):mode!=1)throw std::invalid_argument("foreign status mode");
        if(!view_){
            view_=rmlui::CreateControlPageView(context_,assets_,reader_,
                Repeat?"RepeatGameWindow":"ClickGameWindow",{},rmlui::RootSizing::source_maximum);
            view_->SetInputBlocker("Root",true);
            view_->BindInput([this](const ControlPointerEvent& event){
                if(event.kind==ControlPointerEvent::Kind::activate)MouseClick(0);
            });
            if constexpr(Repeat)(void)view_->Rectangle("ImgPointer");
            else {
                view_->SetSequence("kuaisuanniu","kuaisuanniu");
                view_->SetClipped("ImgBar",true);
                barWidth_=view_->RelativeSize("ImgBar")[0];
            }
        }
        mode_=mode;
        Show(true);
        trace_<<"status window opened mode="<<mode_<<std::endl;
    }
    bool Visible(std::uint32_t mode)const override {
        return (Repeat?(mode==2 || mode==3):mode==1) && view_ && view_->Presented();
    }
    bool RepeatPositionInRange() override {
        if constexpr(Repeat)return pal4::RepeatGameWindow::CheckPositionRange(object,*this);
        throw std::logic_error("ClickGame has no pointer range");
    }
    void Advance(float elapsed) override {
        if(!Visible(mode_))return;
        if constexpr(Repeat)(void)pal4::RepeatGameWindow::UpdatePosition(object,elapsed,*this);
        else (void)pal4::ClickGameWindowLifecycle::UpdateTimer(object,elapsed,*this);
    }
    void KeyDown(std::uint32_t key) override {
        if constexpr(Repeat)if(Visible(mode_)){
            input_=key;
            (void)pal4::RepeatGameWindow::OnKeyDown(object,inputEvent,*this);
        }
    }
    void KeyUp(std::uint32_t key) override {
        if constexpr(!Repeat)if(Visible(mode_)){
            input_=key;
            (void)pal4::ClickGameWindowLifecycle::OnKeyUp(object,inputEvent,*this);
        }
    }
    void MouseClick(std::uint32_t button) override {
        if(!Visible(mode_))return;
        input_=button;
        if constexpr(Repeat)(void)pal4::RepeatGameWindow::OnMouseClick(object,inputEvent,*this);
        else (void)pal4::ClickGameWindowLifecycle::OnProgressClick(object,inputEvent,*this);
    }
    void Reset() override {
        PointerCancel();
        if(Visible(mode_))Show(false);
        mode_=0;
    }
    void PointerMove(float x,float y) override {if(Visible(mode_))view_->PointerMove(x,y);}
    void PointerDown() override {if(Visible(mode_))view_->PointerDown();}
    void PointerUp() override {if(Visible(mode_))view_->PointerUp();}
    void PointerCancel() override {if(view_)view_->PointerCancel();}
    bool Draw(float elapsed) {
        if(!Visible(mode_))return false;
        view_->Draw(elapsed);
        return true;
    }
private:
    static constexpr std::uint32_t object=0x1000,root=0x2000,pointer=0x2010,inputEvent=0x3000;
    Rml::Context& context_;
    std::string assets_;
    UiReader reader_;
    std::ostream& trace_;
    std::shared_ptr<ControlPageView> view_;
    std::uint32_t mode_{},input_{};
    float progress_{},x_{},barWidth_{},timer_{};
    void Show(bool visible){
        if constexpr(Repeat)pal4::RepeatGameWindow::SetVisible(object,visible,0,*this);
        else pal4::ClickGameWindowLifecycle::SetModal(object,visible?1u:0u,0,*this);
    }
    static void Check(bool valid) {if(!valid)throw std::logic_error("invalid RepeatGameWindow runtime request");}
    std::uint32_t ReadWord(std::uint32_t address) override {
        if(address==object+0x24u)return root;
        if(address==object+0x28u)return pointer;
        Check(address==inputEvent+0x10u || address==inputEvent+0x1cu);
        return input_;
    }
    void WriteWord(std::uint32_t address,std::uint32_t value) override {
        if constexpr(!Repeat)if(address==object+0x34u){timer_=std::bit_cast<float>(value);return;}
        Check(address==object);
    }
    float ReadFloat(std::uint32_t address) override {
        if constexpr(Repeat){
            // Original RepeatGameWindow::Construct start/end coordinates.
            if(address==object+0x2cu)return 14.0f;
            if(address==object+0x30u)return 269.0f;
        }else{
            if(address==object+0x2cu)return barWidth_;
            if(address==object+0x30u)return progress_;
            if(address==object+0x34u)return timer_;
        }
        Check(address==object+0x34u);
        return progress_;
    }
    void WriteFloat(std::uint32_t address,float value) override {
        if constexpr(!Repeat)if(address==object+0x34u){timer_=value;return;}
        Check(address==object+(Repeat?0x34u:0x30u));progress_=value;
    }
    std::uint32_t DestroyBase(std::uint32_t value) override {return Close(value);}
    std::uint32_t FrameManager() override {return root;}
    void ProcessUiEvents(std::uint32_t manager,bool) {Check(manager==root);}
    void ProcessUIEvents(std::uint32_t manager,bool visible) {ProcessUiEvents(manager,visible);}
    void SetParent(std::uint32_t value,bool visible,std::uint32_t parent) {
        Check(value==object && !parent);
        view_->SetPresented(visible);
    }
    void SetParent(std::uint32_t value,std::uint8_t visible,std::uint32_t parent){SetParent(value,visible!=0,parent);}
    void SetModal(std::uint32_t window,bool) {Check(window==root);}
    void SetModalState(std::uint32_t window,std::uint8_t visible){SetModal(window,visible!=0);}
    using Visibility=std::conditional_t<Repeat,bool,std::uint8_t>;
    Visibility IsVisible(std::uint32_t value) override {Check(value==object);return Visible(mode_);}
    void SetWidth(std::uint32_t window,float width){
        Check(window==pointer);
        const auto parent=view_->ParentSize("ImgBar");
        const auto rect=view_->Rectangle("ImgBar");
        view_->SetSize("ImgBar",{width*parent[0],rect[3]});
    }
    void SetXPosition(std::uint32_t window,std::uint32_t metrics,float x) {
        Check(window==pointer && metrics==1u);
        const auto parent=view_->ParentSize("ImgPointer");
        const auto position=view_->RelativePosition("ImgPointer");
        view_->SetPosition("ImgPointer",{x,position[1]*parent[1]});
        x_=x;
    }
    float GetXPosition(std::uint32_t window,std::uint32_t metrics) {
        Check(window==pointer && metrics==1u);
        return x_;
    }
    std::uint32_t Close(std::uint32_t value) {
        Check(value==object);
        trace_<<"status window closed mode="<<mode_<<" success="
              <<(Repeat?RepeatPositionInRange():progress_>=1.0f)<<std::endl;
        Show(false);
        return object;
    }
    std::uint32_t Close(std::uint32_t value,std::uint32_t first,std::uint32_t second){Check(!first&&!second);return Close(value);}
};

class StatusWindows final : public IChapterStatusWindows {
public:
    StatusWindows(Rml::Context& context,const std::string& assets,const UiReader& reader,std::ostream& trace)
        :click_(context,assets,reader,trace),repeat_(context,assets,reader,trace){}
    void Open(std::uint32_t mode) override {Reset();Select(mode).Open(mode);mode_=mode;}
    bool Visible(std::uint32_t mode) const override {return mode==1?click_.Visible(mode):repeat_.Visible(mode);}
    bool RepeatPositionInRange() override {return repeat_.RepeatPositionInRange();}
    void Advance(float elapsed) override {Select(mode_).Advance(elapsed);}
    void KeyDown(std::uint32_t key) override {Select(mode_).KeyDown(key);}
    void KeyUp(std::uint32_t key) override {Select(mode_).KeyUp(key);}
    void MouseClick(std::uint32_t key) override {Select(mode_).MouseClick(key);}
    void PointerMove(float x,float y) override {Select(mode_).PointerMove(x,y);}
    void PointerDown() override {Select(mode_).PointerDown();}
    void PointerUp() override {Select(mode_).PointerUp();}
    void PointerCancel() override {Select(mode_).PointerCancel();}
    void Reset() override {Select(mode_).Reset();mode_=0;clickArmed_=false;}
    void Gamepad(bool held,bool pressed,bool released){
        // Ice counts completed taps, not a release inherited from the scene
        // or an earlier attempt. The timing pointer stops on the down edge.
        if(Visible(1)){
            if(clickArmed_ && released)KeyUp(28);
            clickArmed_=held && (clickArmed_ || pressed);
        }else if(Visible(2) && pressed)KeyDown(28);
    }
    bool Draw(float elapsed) {return mode_==1?click_.Draw(elapsed):repeat_.Draw(elapsed);}
private:
    StatusWindow<false> click_;
    StatusWindow<true> repeat_;
    bool clickArmed_{};
    std::uint32_t mode_{};
    IChapterStatusWindows& Select(std::uint32_t mode) {
        if(mode==1)return click_;
        return repeat_;
    }
};

class SaveCardData final : public INumberedListRenderDataRuntime {
public:
    SaveCardData(const OriginalDatabaseCatalogs& data, SlotListView& view) : data_(data), view_(view) {}

    std::uint32_t GetIconImage(std::uint32_t slot, std::uint32_t category, std::uint32_t variant) override {
        if (slot >= 4 || category != 6 || (variant != 1 && variant != 2))
            throw std::invalid_argument("invalid save-card portrait");
        constexpr const char* normal[]{"tou1b","tou2b","tou4b","tou3b"};
        constexpr const char* highlighted[]{"tou1b_2","tou2b_2","tou4b_2","tou3b"};
        return view_.ImageKey("gy0", variant == 1 ? normal[slot] : highlighted[slot]);
    }
    std::string FormatItemCount(std::uint32_t trigger, std::uint32_t count) override {
        return pal4::detail::FormatScalarText(data_.game_strings.at(trigger), count, true);
    }
    std::vector<NumberedGameRecord> GetGameRecords() override { return data_.save_story_records; }
    bool TriggerObject(std::uint32_t id) override {
        return std::any_of(data_.scenes.begin(), data_.scenes.end(),
                           [id](const auto& scene) { return scene.id == id; });
    }
    void TriggerPlayer(std::uint32_t) override {}

private:
    const OriginalDatabaseCatalogs& data_;
    SlotListView& view_;
};
void SetSavePageLabels(SlotListView& slots,const OriginalDatabaseCatalogs& database) {
    constexpr unsigned firstPageLabel = 205u;
    for (unsigned page = 0; page < SaveCatalog::pages; ++page)
        slots.SetPageLabel(static_cast<int>(page), database.game_strings.at(firstPageLabel + page));
}

void SetSaveRows(SlotListView& slots,const OriginalDatabaseCatalogs& database,int page,int row,
                 std::array<SaveSlotSummary,SaveCatalog::slots_per_page>& summaries) {
    std::vector<NumberedRowData> rows;
    for (auto& entry : summaries) {
        std::array<std::uint32_t, 13> words{};
        std::string marker;
        const bool available = entry.header && entry.error.empty();
        if (available) {
            words = std::bit_cast<decltype(words)>(entry.header->header);
            marker = SaveRowTitle(entry, database.scenes);
        }
        auto row = NumberedRowFromSaveData(entry.slot, words, marker);
        if (entry.problem == SaveSlotProblem::unreadable) {
            row.unreadable = true;
            row.name = "存档无法读取";
        }
        row.detail_image = slots.ImageKey("kuang20","kuang21");
        row.empty_image = slots.ImageKey("kuang0","kuang21");
        row.selected_image = slots.ImageKey("gy0","xuanzhekuang2");
        const auto extent = slots.ImageExtent(row.detail_image);
        row.detail_width = extent[0];
        row.detail_height = extent[1];
        if (available) {
            try { row.thumbnail = slots.Thumbnail(entry.slot); }
            catch (const std::exception&) { row.thumbnail = 0; }
        }
        rows.push_back(std::move(row));
    }
    slots.SetPage(page);
    slots.SetScroll(0);
    slots.SetRows(rows, slots.Snapshot().page_size / 4.f);
    slots.SetHover(row, true);
}
}

portable::UiReader MakeRmlPlayerUiReader(ChapterHost& host, std::filesystem::path saveRoot) {
    return [&host, saveRoot = std::move(saveRoot)](std::string_view member)
        -> std::optional<std::vector<std::uint8_t>> {
        if (!member.starts_with("save/")) return ReadUiMember(host,member);
        const auto filename = std::filesystem::path(member.substr(5));
        if (filename.has_parent_path() || filename.extension() != ".png") return {};
        std::ifstream input(saveRoot / "save" / filename, std::ios::binary);
        if (!input) return {};
        return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(input), {});
    };
}

struct RmlPlayerViews::Impl {
    Rml::Context& context;
    std::string assets;
    ChapterHost& host;
    std::filesystem::path saveRoot;
    UiReader reader;
    std::unique_ptr<MainMenuView> menu;
    std::unique_ptr<DialogueView> dialogue;
    std::unique_ptr<TextWindowView> text;
    std::unique_ptr<RmlSceneHudMovement> hud;
    std::unique_ptr<StatusWindows> status;
    std::optional<OriginalDatabaseCatalogs> database;
    std::unique_ptr<SaveCardData> cards;
    std::shared_ptr<SlotListView> slots;
    std::shared_ptr<PromptView> confirmation;
    RmlPlayerViews::SavePages pageSource;
    std::array<SaveSlotSummary, SaveCatalog::slots_per_page> summaries;
    std::optional<std::int32_t> pending, accepted;
    std::uint64_t revision{};
    bool textVisible{}, menuSuspended{}, confirmationYes{true};

    Impl(Rml::Context& context, std::string root, ChapterHost& host,
         std::filesystem::path saveRoot, UiReader reader)
        : context(context), assets(std::move(root)), host(host), saveRoot(std::move(saveRoot)),
          reader(std::move(reader)), menu(rmlui::CreateMainMenuView(context, assets)),
          dialogue(rmlui::CreateDialogueView(context, assets, this->reader)),
          text(rmlui::CreateTextWindowView(context, assets, this->reader, [&host](auto generation, auto id) {
              return CloseChapterTextWindow(host, generation, id);
          })) {}

    void Populate(int page) {
        auto next = pageSource ? pageSource(static_cast<unsigned>(page))
                               : SaveCatalog(saveRoot).ReadPage(static_cast<unsigned>(page));
        SetSaveRows(*slots,*database,page,0,next);
        summaries = std::move(next);
    }

    bool LoadPromptVisible() const { return confirmation && confirmation->Presented(); }

    void ResolveConfirmation(bool yes) {
        if (!LoadPromptVisible()) return;
        const auto slot = std::exchange(pending, {});
        confirmation->SetPresented(false);
        if (yes && slot) accepted = slot;
    }

    void PresentLoadPrompt(std::optional<std::int32_t> slot,std::string_view text) {
        if (!confirmation) {
            confirmation = rmlui::CreatePromptView(context, assets, reader, PromptKind::common,
                                                    [this] { return ++revision; });
            confirmation->BindInput([this](bool key, std::uint32_t value) {
                if (key) {
                    if (value == 28) ResolveConfirmation(confirmationYes);
                    else if (value == 1) ResolveConfirmation(false);
                } else if (!pending) {
                    if (value == static_cast<std::uint32_t>(PromptControl::ok)) ResolveConfirmation(false);
                } else {
                    if (value == static_cast<std::uint32_t>(PromptControl::yes)) ResolveConfirmation(true);
                    else if (value == static_cast<std::uint32_t>(PromptControl::no)) ResolveConfirmation(false);
                }
            });
        }
        slots->PointerCancel();
        confirmation->SetVisible(PromptControl::ok,!slot);
        confirmation->SetVisible(PromptControl::yes,slot.has_value());
        confirmation->SetVisible(PromptControl::no,slot.has_value());
        confirmation->SetText(text);
        portable::LayoutGamePrompt(*confirmation);
        confirmationYes = slot.has_value();
        confirmation->SetPresented(true);
        confirmation->SetSelected(PromptControl::yes,confirmationYes);
        confirmation->SetSelected(PromptControl::no,false);
        pending = slot;
    }

    void SelectRow(int row) {
        if (LoadPromptVisible() || row < 0 || row >= int(summaries.size())) return;
        const auto& entry = summaries[static_cast<std::size_t>(row)];
        if (entry.problem == SaveSlotProblem::unreadable) {
            PresentLoadPrompt(std::nullopt,kSaveUnreadable);
            return;
        }
        if (!entry.header || !entry.error.empty()) return;
        PresentLoadPrompt(entry.slot,entry.problem == SaveSlotProblem::invalid_title
            ? kSaveInvalidTitle : database->game_strings.at(229));
    }
};

RmlPlayerViews::RmlPlayerViews(Rml::Context& context, std::string assets, ChapterHost& host,
                               std::filesystem::path saves, UiReader reader)
    : impl_(std::make_unique<Impl>(context, std::move(assets), host, std::move(saves), std::move(reader))) {}
RmlPlayerViews::~RmlPlayerViews() = default;
std::filesystem::path RmlPlayerViews::SaveRoot() const {return impl_->saveRoot;}

struct RmlSaveRows::Impl {
    SaveCatalog catalog;
    OriginalDatabaseCatalogs database;
    std::shared_ptr<SlotListView> slots;
    SaveCardData cards;
    std::array<SaveSlotSummary,SaveCatalog::slots_per_page> summaries;
    Impl(ChapterHost& host,std::filesystem::path root,std::shared_ptr<SlotListView> list)
        :catalog(std::move(root)),database(ReadGameplayDatabasePackage(host.game_data)),slots(std::move(list)),
         cards(database,*slots) {
        slots->BindData(&cards,[](std::string_view text){return std::string(text);});
        SetSavePageLabels(*slots, database);
    }
};
RmlSaveRows::RmlSaveRows(ChapterHost& host,std::filesystem::path root,std::shared_ptr<SlotListView> view) {
    if(!view)throw std::invalid_argument("save list view missing");
    impl_=std::make_unique<Impl>(host,std::move(root),std::move(view));
}
RmlSaveRows::~RmlSaveRows() {
    try {impl_->slots->BindInput({});impl_->slots->BindData(nullptr,{});} catch (...) {}
}
void RmlSaveRows::SetPage(int page,int row) {
    if(page<0 || page>=int(SaveCatalog::pages) || row<0 || row>=int(SaveCatalog::slots_per_page))
        throw std::out_of_range("System save page or row");
    auto next=impl_->catalog.ReadPage(static_cast<unsigned>(page));
    SetSaveRows(*impl_->slots,impl_->database,page,row,next);
    impl_->summaries=std::move(next);
}
void RmlSaveRows::MovePage(int delta) {
    const auto state=impl_->slots->Snapshot();
    const auto next=std::clamp(state.page+delta,0,int(SaveCatalog::pages)-1);
    if(next!=state.page)SetPage(next);
}
void RmlSaveRows::MoveRow(int delta) {
    const auto state=impl_->slots->Snapshot();
    impl_->slots->SetHover(std::clamp(state.hover+delta,0,int(SaveCatalog::slots_per_page)-1),true);
}
SaveSlotProblem RmlSaveRows::Problem(int row) const {
    if(row<0 || row>=int(impl_->summaries.size()))return SaveSlotProblem::none;
    return impl_->summaries[static_cast<unsigned>(row)].problem;
}
std::optional<std::int32_t> RmlSaveRows::Selected(int row) const {
    if(row<0 || row>=int(impl_->summaries.size()))return {};
    const auto& item=impl_->summaries[static_cast<unsigned>(row)];
    return item.header && item.error.empty()?std::optional{item.slot}:std::nullopt;
}

void RmlPlayerViews::DrawMenu(float elapsed) {
    auto& p = *impl_;
    if (p.LoadPromptVisible()) p.confirmation->Draw(elapsed);
    else if (LoadMenuVisible()) p.slots->Draw(elapsed);
    else p.menu->Draw(elapsed);
}
void RmlPlayerViews::EnableMenuSettings() { impl_->menu->SetSettingsAvailable(true); }
void RmlPlayerViews::SetPictureUnlocked(bool value) { impl_->menu->SetPictureUnlocked(value); }
void RmlPlayerViews::SetMenuAlternate(bool value) { impl_->menu->SetAlternateMode(value); }
void RmlPlayerViews::SuspendMenu() {
    if (impl_->menuSuspended) return;
    impl_->menu->SuspendUi();
    impl_->menuSuspended = true;
}
void RmlPlayerViews::ResumeMenu() {
    if (!impl_->menuSuspended) return;
    impl_->menu->ResumeUi();
    impl_->menuSuspended = false;
}
void RmlPlayerViews::DismissMenu() {
    auto& p = *impl_;
    if (p.LoadPromptVisible()) p.ResolveConfirmation(false);
    if (LoadMenuVisible()) p.slots->SetPresented(false);
    p.pageSource = {};
    SuspendMenu();
}

void RmlPlayerViews::OpenLoadMenu(std::int32_t initialSlot, SavePages source) {
    auto& p = *impl_;
    if (LoadMenuVisible()) return;
    if (initialSlot < -1 || initialSlot >= 100) throw std::out_of_range("invalid initial save slot");
    if (!p.slots) {
        p.database = ReadGameplayDatabasePackage(p.host.game_data);
        p.slots = rmlui::CreateSlotListView(p.context, p.assets, p.reader);
        p.cards = std::make_unique<SaveCardData>(*p.database,*p.slots);
        p.slots->BindData(p.cards.get(),[](std::string_view text) { return std::string(text); });
        p.slots->BindInput([this](SlotListEvent event) {
            if (impl_->LoadPromptVisible()) return;
            switch (event.kind) {
            case SlotListEvent::Kind::close: (void)BackFromLoadMenu(); break;
            case SlotListEvent::Kind::page: impl_->Populate(event.index); break;
            case SlotListEvent::Kind::row: impl_->SelectRow(event.index); break;
            }
        });
    }
    SuspendMenu();
    p.pageSource = std::move(source);
    try {
        p.slots->SetPresented(true);
        SetSavePageLabels(*p.slots, *p.database);
        p.Populate(std::max(0,initialSlot) / int(SaveCatalog::slots_per_page));
        p.slots->SetHover(std::max(0,initialSlot) % int(SaveCatalog::slots_per_page),true);
    } catch (...) {
        p.slots->SetPresented(false);
        p.pageSource = {};
        ResumeMenu();
        throw;
    }
}

void RmlPlayerViews::ShowLoadFailure(std::string_view message) {
    if (!LoadMenuVisible()) throw std::logic_error("title load warning requires a visible list");
    impl_->accepted.reset();
    impl_->PresentLoadPrompt(std::nullopt,message);
}

bool RmlPlayerViews::BackFromLoadMenu() {
    auto& p = *impl_;
    if (p.LoadPromptVisible()) { p.ResolveConfirmation(false); return true; }
    if (!LoadMenuVisible()) return false;
    p.slots->SetPresented(false);
    p.pageSource = {};
    ResumeMenu();
    return true;
}
bool RmlPlayerViews::LoadMenuVisible() const { return impl_->slots && impl_->slots->Presented(); }
TitleLoadObservation RmlPlayerViews::ObserveLoadMenu() const {
    TitleLoadObservation result;const auto& p=*impl_;
    result.visible=LoadMenuVisible();result.pending_slot=p.pending;
    result.confirmation_visible=p.pending.has_value() && p.LoadPromptVisible();
    result.failure_visible=!p.pending && p.LoadPromptVisible();
    result.confirmation_yes=p.confirmationYes;
    if(result.visible){const auto state=p.slots->Snapshot();result.page=state.page;result.hover=state.hover;
        if(state.hover>=0 && state.hover<int(p.summaries.size())){
            const auto& item=p.summaries[static_cast<std::size_t>(state.hover)];
            if(item.header && item.error.empty())result.hovered_slot=item.slot;
        }}
    return result;
}
void RmlPlayerViews::MoveMenuSelection(int delta) {
    auto& p = *impl_;
    if (p.LoadPromptVisible()) return;
    if (LoadMenuVisible()) {
        const auto row = p.slots->Snapshot().hover;
        p.slots->SetHover(std::clamp(row+delta,0,int(SaveCatalog::slots_per_page)-1),true);
    } else p.menu->MoveSelection(delta);
}
void RmlPlayerViews::MoveLoadPage(int delta) {
    auto& p = *impl_;
    if (p.LoadPromptVisible()) {
        if (!p.pending || !delta) return;
        p.confirmationYes = delta < 0;
        p.confirmation->SetSelected(PromptControl::yes,p.confirmationYes);
        p.confirmation->SetSelected(PromptControl::no,!p.confirmationYes);
    } else if (LoadMenuVisible()) {
        const auto previous = p.slots->Snapshot().page;
        const auto page = std::clamp(previous+delta,0,int(SaveCatalog::pages)-1);
        if (previous != page) p.Populate(page);
    }
}
void RmlPlayerViews::ActivateMenuSelection() {
    auto& p = *impl_;
    if (p.LoadPromptVisible()) p.ResolveConfirmation(p.confirmationYes);
    else if (LoadMenuVisible()) p.SelectRow(p.slots->Snapshot().hover);
    else p.menu->ActivateSelection();
}
std::optional<MainMenuAction> RmlPlayerViews::TakeMenuAction() { return impl_->menu->TakeAction(); }
std::optional<std::int32_t> RmlPlayerViews::TakeLoadSlot() { return std::exchange(impl_->accepted,{}); }
void RmlPlayerViews::MenuPointerMove(float x,float y) {
    auto& p = *impl_;
    if (p.LoadPromptVisible()) p.confirmation->PointerMove(x,y);
    else if (LoadMenuVisible()) p.slots->PointerMove(x,y);
    else p.menu->PointerMove(x,y);
}
void RmlPlayerViews::MenuPointerDown() {
    auto& p = *impl_;
    if (p.LoadPromptVisible()) p.confirmation->PointerDown();
    else if (LoadMenuVisible()) p.slots->PointerDown();
    else p.menu->PointerDown();
}
void RmlPlayerViews::MenuPointerUp() {
    auto& p = *impl_;
    if (p.LoadPromptVisible()) p.confirmation->PointerUp();
    else if (LoadMenuVisible()) p.slots->PointerUp();
    else p.menu->PointerUp();
}
void RmlPlayerViews::CancelMenuPointer() {
    auto& p = *impl_;
    if (p.LoadPromptVisible()) p.confirmation->PointerCancel();
    else if (LoadMenuVisible()) p.slots->PointerCancel();
    else p.menu->PointerCancel();
}
void RmlPlayerViews::ScrollLoadMenu(float pixels) {
    if (!impl_->LoadPromptVisible() && LoadMenuVisible()) impl_->slots->Scroll(pixels);
}

void RmlPlayerViews::PrepareDialogue() {
    auto& p = *impl_;
    const bool textVisible=(p.host.interaction_hints && p.host.interaction_hints->View().visible) ||
                           (p.host.tutorial && p.host.tutorial->Visible());
    if (textVisible) {
        p.dialogue->Close();
        const auto view = ChapterTextWindowView(p.host);
        const auto* presentation = ChapterTextWindowPresentation(p.host);
        if (!presentation) throw std::logic_error("missing shared text-window presentation");
        p.text->Prepare(view,*presentation);
        p.textVisible = true;
        return;
    }
    p.text->Close();
    p.textVisible = false;
    if (p.host.dialog && p.host.dialog->Visible()) p.dialogue->Prepare(*p.host.dialog);
    else p.dialogue->Close();
}
bool RmlPlayerViews::DrawDialogue(float elapsed) {
    auto& p = *impl_;
    PrepareDialogue();
    if (p.textVisible) { p.text->Draw(elapsed); return true; }
    return p.host.dialog && p.host.dialog->Visible() && p.dialogue->Draw(*p.host.dialog,elapsed);
}
bool RmlPlayerViews::TutorialVisible() const {
    const auto& host = impl_->host;
    return host.tutorial && host.tutorial->Visible() &&
           !(host.interaction_hints && host.interaction_hints->View().visible);
}
void RmlPlayerViews::ConfirmDialogue() {
    auto& host = impl_->host;
    if (host.interaction_hints && host.interaction_hints->View().visible) return;
    const auto tutorial = ChapterTextWindowView(host);
    if (tutorial.visible) {
        CancelDialoguePointer();
        (void)CloseChapterTextWindow(host,tutorial.generation,tutorial.id);
        return;
    }
    if (!host.dialog) return;
    const auto dialog = host.dialog->View();
    if (host.dialog->Confirm(dialog.generation,dialog.id)) {
        host.confirm_suppressed = host.input_confirm;
        host.confirm_pending = false;
        host.trace << "SDL dialogue confirmed id=" << dialog.id << std::endl;
    }
}
void RmlPlayerViews::CloseDialogue() {
    auto& p = *impl_;
    p.dialogue->Close();
    p.text->Close();
    p.textVisible = false;
}
void RmlPlayerViews::DialoguePointerMove(float x,float y) { if (impl_->textVisible) impl_->text->PointerMove(x,y); }
void RmlPlayerViews::DialoguePointerDown() { if (impl_->textVisible) impl_->text->PointerDown(); }
void RmlPlayerViews::DialoguePointerUp() { if (impl_->textVisible) impl_->text->PointerUp(); }
void RmlPlayerViews::CancelDialoguePointer() { impl_->text->PointerCancel(); }
void RmlPlayerViews::ScrollDialogue(float pixels) { if (impl_->textVisible) impl_->text->Scroll(pixels); }
std::unique_ptr<LoadingView> RmlPlayerViews::CreateLoadingView() const {
    return rmlui::CreateLoadingView(impl_->context,impl_->assets);
}

RmlChapterMenu::RmlChapterMenu(RmlPlayerViews& views, Background background)
    : views_(views), background_(std::move(background)) { views_.ResumeMenu(); }
RmlChapterMenu::~RmlChapterMenu() {
    try { views_.DismissMenu(); } catch (...) {}
}
void RmlChapterMenu::Draw(float elapsed) { DrawBackground(elapsed); views_.DrawMenu(elapsed); }
void RmlChapterMenu::DrawBackground(float elapsed) { if (background_) background_(elapsed); }
void RmlChapterMenu::Redraw() { Draw(0.f); }
void RmlChapterMenu::SuspendUi() { views_.SuspendMenu(); }
void RmlChapterMenu::ResumeUi() { views_.ResumeMenu(); }
void RmlChapterMenu::SetMenuAlternate(bool value) { views_.SetMenuAlternate(value); }
void RmlChapterMenu::PointerMove(float x,float y) { views_.MenuPointerMove(x,y); }
void RmlChapterMenu::PointerDown() { views_.MenuPointerDown(); }
void RmlChapterMenu::PointerUp() { views_.MenuPointerUp(); }
void RmlChapterMenu::PointerCancel() { views_.CancelMenuPointer(); }
void RmlChapterMenu::MoveSelection(int delta) { views_.MoveMenuSelection(delta); }
void RmlChapterMenu::MoveLoadPage(int delta) { views_.MoveLoadPage(delta); }
void RmlChapterMenu::ActivateSelection() { views_.ActivateMenuSelection(); }
std::optional<MainMenuAction> RmlChapterMenu::TakeAction() { return views_.TakeMenuAction(); }
void RmlChapterMenu::OpenLoadWindow(RmlPlayerViews::SavePages pages, SavePath resolver, std::int32_t initial) {
    if (!pages || !resolver) throw std::invalid_argument("save selection requires catalog and path services");
    views_.OpenLoadMenu(initial,std::move(pages));
    savePath_ = std::move(resolver);
}
void RmlChapterMenu::CloseLoadWindow() { (void)views_.BackFromLoadMenu(); }
bool RmlChapterMenu::LoadWindowVisible() const { return views_.LoadMenuVisible(); }
TitleLoadObservation RmlChapterMenu::ObserveLoadWindow() const { return views_.ObserveLoadMenu(); }
std::optional<RmlChapterMenu::LoadRequest> RmlChapterMenu::TakeLoadRequest() {
    if (const auto slot = views_.TakeLoadSlot()) return LoadRequest{*slot,savePath_(*slot)};
    return {};
}

RmlChapterUi::RmlChapterUi(ChapterHost& host, RmlPlayerViews& views) : host_(host), views_(views) {
    auto& p = *views_.impl_;
    if (p.hud || &p.host != &host_) throw std::logic_error("invalid SDL RmlUi scene HUD owner");
    p.hud = std::make_unique<RmlSceneHudMovement>(host_,p.context,p.assets,p.reader);
    if(host_.status_windows)throw std::logic_error("status window owner already bound");
    p.status=std::make_unique<StatusWindows>(p.context,p.assets,p.reader,host_.trace);
    host_.status_windows=p.status.get();
}
RmlChapterUi::~RmlChapterUi() {
    host_.status_windows=nullptr;
    views_.impl_->status.reset();
    views_.impl_->hud.reset();
}
void RmlChapterUi::ValidateCurrentState() const {
    if (!host_.application_states) return;
    const auto state = host_.application_states->CurrentStateId();
    if (state == 3u) RequireCombatUi();
}
void RmlChapterUi::SuspendDialogGraphics() { views_.impl_->hud->Hide(); views_.CloseDialogue(); }
void RmlChapterUi::PrepareDialog() {
    portable::profile::Scope stage("hud.scene.prepare_dialog");
    ValidateCurrentState();
    // Combat renders the same Rml context without calling DrawDialog/SyncSceneHud.
    // Retire the field portrait, help button and pointer capture before rendering.
    if(host_.application_states && host_.application_states->CurrentStateId()==3u)
        views_.impl_->hud->Hide();
    else views_.impl_->hud->HideMinimapIfBlocked();
    // Combat suppresses scenario dialogue, but the tutorial document shares
    // that presentation. Retire it as soon as the tutorial owner closes;
    // Rml renders every still-open document, even from the Combat draw path.
    if(scenarioDialogSuppressed_ && !TutorialVisible()) views_.CloseDialogue();
    else views_.PrepareDialogue();
}
void RmlChapterUi::PreloadDialogue() { PrepareDialog(); }
void RmlChapterUi::StatusGamepad(bool held,bool pressed,bool released){
    views_.impl_->status->Gamepad(held,pressed,released);
    // A pointer stop can close the page on this very press.
    host_.input_confirm=held;
    host_.confirm_pending=false;
    if(held || released)host_.confirm_suppressed=held;
}
void RmlChapterUi::DrawDialog(float elapsed) {
    if(views_.impl_->status->Visible(1) || views_.impl_->status->Visible(2)){
        views_.impl_->hud->Hide();
        (void)views_.impl_->status->Draw(elapsed);
        return;
    }
    SyncSceneHud();
    if ((scenarioDialogSuppressed_ && !TutorialVisible()) || !views_.DrawDialogue(elapsed)) {
#ifdef PAL4_ANDROID_DUAL_SCREEN
        if(SecondaryFieldHudHidden())return;
#endif
        views_.impl_->hud->Draw(elapsed);
    }
}
HudCorner RmlChapterUi::SyncHudLayout(HudLayoutMode mode) { return views_.impl_->hud->SyncLayout(mode); }
void RmlChapterUi::SyncSceneHud() {
    ValidateCurrentState();
    views_.impl_->hud->Sync();
#ifdef PAL4_ANDROID_DUAL_SCREEN
    RouteSecondaryFieldHud(views_.impl_->context);
#endif
}
void RmlChapterUi::HudPointerMove(float x,float y
#if defined(__ANDROID__) || defined(PAL4_IOS)
    ,bool androidTouch
#endif
) { views_.impl_->hud->PointerMove(x,y
#if defined(__ANDROID__) || defined(PAL4_IOS)
    ,androidTouch
#endif
); }
#if defined(__ANDROID__) || defined(PAL4_IOS)
bool RmlChapterUi::HudPrefersTouchPointer(float x,float y) { return views_.impl_->hud->PrefersTouchPointer(x,y); }
#endif
bool RmlChapterUi::HudPointerDown() { return views_.impl_->hud->PointerDown(); }
bool RmlChapterUi::HudPointerUp() { return views_.impl_->hud->PointerUp(); }
void RmlChapterUi::HudPointerCancel() { views_.impl_->hud->PointerCancel(); }
bool RmlChapterUi::TakeHudSystemRequest() { return views_.impl_->hud->TakeSystemRequest(); }
bool RmlChapterUi::TakeHudHelpRequest() { return views_.impl_->hud->TakeHelpRequest(); }
void RmlChapterUi::SetHudHelpAvailable(bool available) { views_.impl_->hud->SetHelpAvailable(available); }
bool RmlChapterUi::ToggleMinimap() { return views_.impl_->hud->ToggleMinimap(); }
bool RmlChapterUi::HudMinimapVisible() const { return views_.impl_->hud->MinimapVisible(); }
std::array<float,2> RmlChapterUi::HudMinimapButtonCenter() const { return views_.impl_->hud->MinimapButtonCenter(); }
bool RmlChapterUi::PlaceHudMarker() { return views_.impl_->hud->PlaceMarker(); }
bool RmlChapterUi::UseHudSkill() { return views_.impl_->hud->UseSkill(); }
bool RmlChapterUi::HudSystemButtonInteractive() const { return views_.impl_->hud->SystemButtonInteractive(); }
std::array<float,2> RmlChapterUi::HudSystemButtonCenter() const { return views_.impl_->hud->SystemButtonCenter(); }
std::array<float,2> RmlChapterUi::HudHelpButtonCenter() const { return views_.impl_->hud->HelpButtonCenter(); }
std::array<float,2> RmlChapterUi::HudMarkerButtonCenter() const { return views_.impl_->hud->MarkerButtonCenter(); }
bool RmlChapterUi::TutorialVisible() const { return views_.TutorialVisible(); }
void RmlChapterUi::TutorialPointerMove(float x,float y) { views_.PrepareDialogue(); views_.DialoguePointerMove(x,y); }
void RmlChapterUi::TutorialPointerDown() { views_.DialoguePointerDown(); }
void RmlChapterUi::TutorialPointerUp() { views_.DialoguePointerUp(); }
void RmlChapterUi::TutorialPointerCancel() { views_.CancelDialoguePointer(); }
void RmlChapterUi::ScrollTutorial(float pixels) { views_.ScrollDialogue(pixels); }
void RmlChapterUi::Confirm() { ValidateCurrentState(); if(!scenarioDialogSuppressed_ || TutorialVisible())views_.ConfirmDialogue(); }
bool RmlChapterUi::CombatInputActive() const { ValidateCurrentState(); return combatInputOwner_ && combatInput_.active(); }
bool RmlChapterUi::CombatChoiceVisible() const { ValidateCurrentState(); return combatInputOwner_ && combatInput_.choiceVisible(); }
bool RmlChapterUi::DispatchCombatKey(std::uint32_t key) { ValidateCurrentState();return combatInputOwner_ && combatInput_.key(key); }
void RmlChapterUi::CombatPointerMove(float x,float y){RequireCombatUi();combatInput_.pointerMove(x,y);}
bool RmlChapterUi::CombatPointerDown(){RequireCombatUi();return combatInput_.pointerDown();}
bool RmlChapterUi::CombatPointerUp(){RequireCombatUi();return combatInput_.pointerUp();}
bool RmlChapterUi::CombatPointerContext(){RequireCombatUi();return combatInput_.pointerContext && combatInput_.pointerContext();}
bool RmlChapterUi::CombatPointerScroll(float steps){RequireCombatUi();return combatInput_.scroll && combatInput_.scroll(steps);}
void RmlChapterUi::CombatPointerCancel(){if(combatInputOwner_)combatInput_.pointerCancel();}
void RmlChapterUi::DrawCombat(float elapsed){
    RequireCombatUi();
#ifdef PAL4_ANDROID_DUAL_SCREEN
    // The shared context can still contain the field portrait and marker
    // buttons until the next scene sync, even when field drawing was skipped.
    if(SecondaryActive())views_.impl_->hud->Hide();
#endif
    combatInput_.draw(elapsed);
}
void RmlChapterUi::SuppressScenarioDialog(bool suppressed){
    scenarioDialogSuppressed_=suppressed;
    if(suppressed)views_.CloseDialogue();
}
void RmlChapterUi::BindCombatInput(const void* owner,CombatInputServices input) {
    if(!owner || combatInputOwner_ || !input.active || !input.choiceVisible || !input.key ||
       !input.pointerMove || !input.pointerDown || !input.pointerUp || !input.pointerCancel || !input.draw)
        throw std::logic_error("Combat input requires one complete live owner");
    combatInput_=std::move(input);combatInputOwner_=owner;
}
void RmlChapterUi::UnbindCombatInput(const void* owner) {
    if(!owner || owner!=combatInputOwner_)throw std::logic_error("foreign Combat input owner");
    combatInputOwner_=nullptr;combatInput_={};
}
void RmlChapterUi::RequireCombatUi() const {
    if(!combatInputOwner_)throw std::logic_error("SDL RmlUi combat interface is unavailable");
}
void RmlChapterUi::RequireSystemUi() const { throw std::logic_error("SDL RmlUi system interface is unavailable"); }
}
