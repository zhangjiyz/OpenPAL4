#pragma once

#include "ui/game/property_view.h"
#include "core/scene/scene_stunt_recovery.h"
#include "ui/game/popup_menu_view.h"
#include "ui/game/role_selector_view.h"
#include "ui/rmlui/rmlui_equipment_page.h"
#include <optional>

namespace pal4::portable { struct ChapterHost; }

namespace pal4::sdl_game {
struct SceneRecoveryActions {
    std::function<bool(std::int32_t skill)> supports;
    std::function<bool(std::int32_t skill, unsigned selected, bool whole_party)> apply;
    std::function<bool(std::int32_t magic)> supports_magic;
    std::function<bool(std::int32_t magic,unsigned caster,unsigned selected)> cast;
    std::function<portable::SceneStuntResult(std::uint32_t key,unsigned caster,std::optional<unsigned> target)> stunt;
};

class RmlPropertyBrowser final {
public:
    using ConfirmDiscard=std::function<void(std::string_view,std::function<void(bool)>)>;
    RmlPropertyBrowser(portable::ChapterHost&,std::shared_ptr<portable::PropertyView>,
        std::shared_ptr<portable::PopupMenuView>,std::shared_ptr<portable::RoleSelectorView>,
        SceneRecoveryActions,ConfirmDiscard);
    ~RmlPropertyBrowser();
    void Open();
    void Close();
    bool Key(unsigned);
    bool TakeEarthBallRequested() noexcept;
    std::optional<std::uint32_t> TakeSaveItemRequested() noexcept;
    bool ModalActive() const;
    void Update(float elapsed);
    void PointerMove(float,float); void PointerDown(); void PointerUp(); void PointerCancel();
    void Refresh();
    std::optional<EquipmentPreviewSelection> Preview() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
