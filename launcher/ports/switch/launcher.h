#pragma once
namespace pal4::switch_game {
// 0: launch game; 1: exit; 2: update installed and next load requested.
int RunLauncher(bool network, bool &performanceMode, const char *executable);
} // namespace pal4::switch_game
