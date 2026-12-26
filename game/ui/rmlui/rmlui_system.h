#pragma once

#include "core/session/system_state.h"
#include "ui/game/dialog_assets.h"
#include "ui/rmlui/rmlui_equipment_page.h"
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace Rml { class Context; }
namespace pal4::sdl_game {

class RmlPlayerViews;
enum class SystemGamepadAction { key, secondary, previous_main, next_main, previous_child, next_child };

struct RmlEquipmentPreviewState {
    bool visible{};
    std::optional<EquipmentPreviewSelection> item;
};

struct RmlSystemObservation {
    struct RoleCard {
        unsigned player{};
        bool visible{};
        std::string name,hp,mp,rage,experience;
        std::optional<int> level;
        std::optional<unsigned> portrait;
    };
    unsigned selected{};
    unsigned visibleRoleCards{};
    std::array<RoleCard,4> roleCards;
    bool missionVisible{},missionMode{};
    std::size_t missionRows{},storyRows{};
    bool propertyVisible{};
    std::size_t propertyRows{};
    std::string propertyDescription;
    bool magicVisible{},magicWaterSelected{},magicFirstRowVisible{};
    std::string magicRoleName;
    std::uint32_t magicFirstRowId{};
    unsigned settingsStorage{},settingsRows{};
    int settingsPage{-1},settingsHover{-1};
    bool loadConfirmVisible{};
    bool settingsOptionsVisible{},settingsQuitConfirmVisible{};
    std::optional<std::int32_t> loadRequest;
    EquipmentInputObservation equipment;
};

class RmlChapterSystemPresentation : public portable::IChapterSystemPresentation {
public:
    // Bind before state entry. The owner of this callback must outlive the
    // presentation and retire before the render backend.
    virtual void SetWorldBackground(std::function<void(float)>) = 0;
    virtual RmlEquipmentPreviewState EquipmentPreview() const = 0;
    virtual RmlSystemObservation Observe() = 0;
    virtual bool ToolbarButtonEnabled(unsigned selector) const = 0;
    virtual std::array<float,2> ToolbarButtonCenter(unsigned selector) = 0;
    // Call only when the host can retire state 2 and perform a full saved-game load.
    virtual void EnableStorageLoad() = 0;
    virtual std::optional<std::int32_t> TakeLoadRequest() = 0;
    virtual void EnableStorageSave() = 0;
    virtual std::optional<std::int32_t> TakeSaveRequest() = 0;
    virtual bool ItemSaveActive() const = 0;
    virtual void RefreshStorage() = 0;
    virtual void ShowSaveWarning(std::string_view text) = 0;
    virtual bool TakeQuitToTitleRequest() = 0;
    virtual void SetOptionsAudio(std::function<void(float,float)>) = 0;
    virtual std::array<float,2> SettingsButtonCenter(unsigned) = 0;
    virtual bool Key(unsigned originalScanCode) = 0;
    virtual bool Gamepad(SystemGamepadAction action, unsigned originalScanCode = 0) = 0;
    virtual void PointerMove(float x,float y) = 0;
    virtual void PointerDown() = 0;
    virtual void PointerUp() = 0;
    virtual void PointerCancel() = 0;
    virtual void Scroll(float wheelSteps) = 0;
    virtual void ShowLoadFailure() = 0;
};

// DrawBackdrop draws the retained 800x600 RGBA scene pixels before RmlUi.
// Render requires the platform's active UI frame.
using DrawSystemBackdrop=std::function<void(std::span<const std::uint8_t>)>;
struct SceneRecoveryActions;
std::unique_ptr<RmlChapterSystemPresentation> CreateRmlChapterSystemPresentation(
    portable::ChapterHost&,Rml::Context&,const std::string& assets,portable::UiReader,
    RmlPlayerViews&,DrawSystemBackdrop,SceneRecoveryActions);

}
