#pragma once
#include "launcher/core/update/update_manifest.h"
#include <filesystem>

namespace pal4::sdl_game::windows {
// A successful handoff requires the launcher to exit and release its image.
void StartUpdateInstall(const std::filesystem::path &zip, const launcher::UpdateManifest &manifest);
void InstallHdUi(const std::filesystem::path &zip, const launcher::UpdateManifest &manifest,
                 const std::filesystem::path &target);
} // namespace pal4::sdl_game::windows
