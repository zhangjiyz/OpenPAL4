#pragma once
#include "core/characters/player_display_settings.h"
#include <functional>
#include <memory>
#include <string>
namespace Rml { class Context; }
namespace pal4::rmlui {
enum class DisplaySettingsOwnership { app, system };
std::unique_ptr<portable::PlayerSettingsView> CreatePlayerSettingsView(
    Rml::Context&,std::string asset_root,DisplaySettingsOwnership=DisplaySettingsOwnership::app,
    std::function<void()> onClick={});
}
