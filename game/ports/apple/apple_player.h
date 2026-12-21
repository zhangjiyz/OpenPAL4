#pragma once
#include "player_host.h"
#include "core/launcher/data_import.h"
#include <SDL.h>
#include <memory>

namespace pal4::sdl_game {
class ApplePlayerHost : public PlayerHost {
public:
    bool returnToLauncher{};
    void OnTitleExit() override { returnToLauncher = true; }
    void PresentMovieSkip(std::uint64_t id) override;
    bool ConsumeMovieSkip(std::uint64_t id) override;
    void PresentStorySpeed(bool available) override;
    bool StorySpeedHeld() const override;
#ifdef PAL4_IOS
    void ReserveHudCorner(float width, float height) override;
#endif
    void ReportSceneSampleMask(unsigned mask) override;
};

void PrepareAppleReports(const std::filesystem::path& root);
bool ShowAppleLauncher(const launcher::DataLocations&, void* scene = nullptr);
int RunAppleGame(int argc, char** argv, PlayerHost& host, RunPlayer run);
struct AppleGameSettings {
    bool active{}, fps{}, graph{}, debug{}, advance{}, speed{};
    bool mobileUi{}, combatTilt{};
    float position{}, height = .35f;
    int samples{};
    std::string version;
};
extern AppleGameSettings appleSettings;
void SavePanelSettings();
bool TakeAppleFeedbackRequest();
class ApplePanel {
public:
    ApplePanel();
    ~ApplePanel();
    bool HandleEvent(const SDL_Event&, SDL_Window*);
    void Draw(int width, int height, SDL_Window*, bool feedbackOpen, bool playing);
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
}
