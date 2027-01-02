#pragma once
#include "ui/game/hud_layout.h"

#include "ui/game/dialog_assets.h"
#include "ui/game/menu_view.h"
#include "core/saves/save_catalog.h"

#include <filesystem>
#include <functional>
#include <memory>

namespace Rml { class Context; }
namespace pal4::portable { struct ChapterHost; class SlotListView; }

namespace pal4::sdl_game {
portable::UiReader MakeRmlPlayerUiReader(portable::ChapterHost&, std::filesystem::path saveRoot);

// Shared game-loop views. The platform owns the RmlUi context and brackets
// draw calls with its frame service. Game logic owns the actual load action.
struct TitleLoadObservation {
    bool visible{},confirmation_visible{},confirmation_yes{};
    int page{},hover{-1};
    std::optional<std::int32_t> hovered_slot,pending_slot;
    bool failure_visible{};
};
class RmlPlayerViews final {
public:
    using SavePages = std::function<std::array<portable::SaveSlotSummary,portable::SaveCatalog::slots_per_page>(unsigned)>;
    RmlPlayerViews(Rml::Context&, std::string assets, portable::ChapterHost&,
                   std::filesystem::path saveRoot, portable::UiReader);
    ~RmlPlayerViews();

    void DrawMenu(float elapsed);
    void EnableMenuSettings();
    void SetPictureUnlocked(bool);
    void SetMenuAlternate(bool);
    void SuspendMenu();
    void ResumeMenu();
    void DismissMenu();
    void OpenLoadMenu(std::int32_t initialSlot = -1, SavePages source = {});
    void ShowLoadFailure(std::string_view message);
    bool BackFromLoadMenu();
    bool LoadMenuVisible() const;
    TitleLoadObservation ObserveLoadMenu() const;
    void MoveMenuSelection(int delta);
    void MoveLoadPage(int delta);
    void ActivateMenuSelection();
    std::optional<MainMenuAction> TakeMenuAction();
    std::optional<std::int32_t> TakeLoadSlot();
    void MenuPointerMove(float x, float y);
    void MenuPointerDown();
    void MenuPointerUp();
    void CancelMenuPointer();
    void ScrollLoadMenu(float pixels);

    void PrepareDialogue();
    bool DrawDialogue(float elapsed);
    bool TutorialVisible() const;
    void ConfirmDialogue();
    void CloseDialogue();
    void DialoguePointerMove(float x, float y);
    void DialoguePointerDown();
    void DialoguePointerUp();
    void CancelDialoguePointer();
    void ScrollDialogue(float pixels);
    std::unique_ptr<portable::LoadingView> CreateLoadingView() const;
    std::filesystem::path SaveRoot() const;

private:
    friend class RmlChapterUi;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class RmlSaveRows final {
public:
    RmlSaveRows(portable::ChapterHost&,std::filesystem::path,std::shared_ptr<portable::SlotListView>);
    ~RmlSaveRows();
    void SetPage(int page,int row=0);
    void MovePage(int delta);
    void MoveRow(int delta);
    portable::SaveSlotProblem Problem(int row) const;
    std::optional<std::int32_t> Selected(int row) const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Owns the menu lifetime while the main loop is in its title state. An optional
// background callback records the platform's title scene in the active frame.
class RmlChapterMenu final {
public:
    struct LoadRequest { std::int32_t slot{}; std::filesystem::path path; };
    using SavePath = std::function<std::filesystem::path(std::int32_t)>;
    using Background = std::function<void(float)>;
    explicit RmlChapterMenu(RmlPlayerViews&, Background = {});
    ~RmlChapterMenu();
    void Draw(float elapsed);
    void DrawBackground(float elapsed);
    void Redraw();
    void SuspendUi();
    void ResumeUi();
    void SetMenuAlternate(bool);
    void PointerMove(float x, float y);
    void PointerDown();
    void PointerUp();
    void PointerCancel();
    void MoveSelection(int delta);
    void MoveLoadPage(int delta);
    void ActivateSelection();
    std::optional<MainMenuAction> TakeAction();
    void OpenLoadWindow(RmlPlayerViews::SavePages, SavePath, std::int32_t initial = -1);
    void CloseLoadWindow();
    bool LoadWindowVisible() const;
    TitleLoadObservation ObserveLoadWindow() const;
    std::optional<LoadRequest> TakeLoadRequest();
private:
    RmlPlayerViews& views_;
    Background background_;
    SavePath savePath_;
};

// APIs used by the existing gameplay loop. Modal factories that have no
// portable RmlUi implementation must be rejected before changing game state.
class RmlChapterUi final {
public:
    struct CombatInputServices {
        std::function<bool()> active,choiceVisible;
        std::function<bool(std::uint32_t)> key;
        std::function<void(float,float)> pointerMove;
        std::function<bool()> pointerDown,pointerUp;
        std::function<void()> pointerCancel;
        std::function<void(float)> draw;
        std::function<bool()> pointerContext;
        std::function<bool(float)> scroll;
    };
    RmlChapterUi(portable::ChapterHost&, RmlPlayerViews&);
    ~RmlChapterUi();
    RmlChapterUi(const RmlChapterUi&) = delete;
    RmlChapterUi& operator=(const RmlChapterUi&) = delete;
    void SuspendDialogGraphics();
    void PrepareDialog();
    void PreloadDialogue();
    void DrawDialog(float elapsed);
    void StatusGamepad(bool held,bool pressed,bool released);
    HudCorner SyncHudLayout(HudLayoutMode);
    void SyncSceneHud();
    void HudPointerMove(float x, float y
#if defined(__ANDROID__) || defined(PAL4_IOS)
        , bool androidTouch=false
#endif
    );
#if defined(__ANDROID__) || defined(PAL4_IOS)
    bool HudPrefersTouchPointer(float x,float y);
#endif
    bool HudPointerDown();
    bool HudPointerUp();
    void HudPointerCancel();
    bool TakeHudSystemRequest();
    bool TakeHudHelpRequest();
    void SetHudHelpAvailable(bool);
    bool ToggleMinimap();
    bool HudMinimapVisible() const;
    std::array<float,2> HudMinimapButtonCenter() const;
    bool PlaceHudMarker();
    bool UseHudSkill();
    bool HudSystemButtonInteractive() const;
    std::array<float,2> HudSystemButtonCenter() const;
    std::array<float,2> HudHelpButtonCenter() const;
    std::array<float,2> HudMarkerButtonCenter() const;
    bool TutorialVisible() const;
    void TutorialPointerMove(float x, float y);
    void TutorialPointerDown();
    void TutorialPointerUp();
    void TutorialPointerCancel();
    void ScrollTutorial(float pixels);
    void Confirm();
    bool CombatInputActive() const;
    bool CombatChoiceVisible() const;
    bool DispatchCombatKey(std::uint32_t);
    void CombatPointerMove(float,float);
    bool CombatPointerDown();
    bool CombatPointerUp();
    void CombatPointerCancel();
    bool CombatPointerContext();
    bool CombatPointerScroll(float);
    void DrawCombat(float);
    void SuppressScenarioDialog(bool);
    void BindCombatInput(const void* owner,CombatInputServices);
    void UnbindCombatInput(const void* owner);
    void RequireCombatUi() const;
    [[noreturn]] void RequireSystemUi() const;
private:
    void ValidateCurrentState() const;
    portable::ChapterHost& host_;
    RmlPlayerViews& views_;
    const void* combatInputOwner_{};
    CombatInputServices combatInput_;
    bool scenarioDialogSuppressed_{};
};
}
