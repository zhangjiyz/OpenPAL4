#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include "ui/game/dialog_assets.h"

namespace pal4::portable { struct ChapterHost; class ControlPageView; class PopupMenuView; }

namespace pal4::sdl_game {
struct SceneRecoveryActions;
class RmlPropertyTargets;

struct RmlMagicObservation {
    bool visible{}, waterSelected{}, firstRowVisible{};
    std::uint32_t firstRowId{};
    std::string roleName;
};

class RmlMagicPage final {
public:
    RmlMagicPage(portable::ChapterHost&, std::shared_ptr<portable::ControlPageView>, portable::UiReader,
                 const SceneRecoveryActions&,RmlPropertyTargets&,portable::PopupMenuView&,
                 std::function<void(std::string_view)>);
    ~RmlMagicPage();
    void Open();
    void Close();
    bool Key(unsigned key);
    bool CycleCategory(int direction);
    RmlMagicObservation Observe() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
