#include "../../app/sdl/player_host.h"
#include "dev_control.h"
#include "frame_workers.h"
#include "vulkan_shader_paths.h"
#include "error_recovery.h"
#include "launcher/ports/switch/application_mode.h"
#include "launcher/ports/switch/launcher.h"
#include "launcher/ports/switch/launch_policy.h"

#include <switch.h>

#include <cstdio>
#include <exception>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace pal4::sdl_game {
namespace {

constexpr auto logRoot = "sdmc:/switch/pal4-vulkan/logs";

class SwitchPlayerHost final : public PlayerHost {
public:
    SwitchPlayerHost(pal4::dev::Control* control, bool validArtifact, bool launcherShown)
        : control_(control), validArtifact_(validArtifact), launcherShown_(launcherShown) {}

    PlayerStartupDefaults Defaults() const override {
        return {"sdmc:/switch/pal4-test/PAL4/gamedata", logRoot,
                "sdmc:/switch/pal4-vulkan", {}, 1280, 720, true, "hos"};
    }

    bool AcceptArgument(std::string_view argument) const override {
        if (!argument.starts_with(switch_game::buildPrefix)) return false;
        if (!validArtifact_) throw std::invalid_argument("invalid development artifact identity");
        return true;
    }

    std::filesystem::path ResolvePath(const std::filesystem::path& path) const override {
        // libnx device prefixes are outside std::filesystem's POSIX root model.
        return path;
    }

    std::filesystem::path ShaderPath(std::string_view name) const override {
        return pal4::switch_game::VulkanShaderPath(name);
    }

    bool NeedsSdlVideo() const override { return false; }
    bool UseLauncherOverlay() const override { return launcherShown_; }
    bool LiveStatus() const override { return control_ != nullptr; }
    void ReportRuntimeFailure(const char* message) noexcept override {
        pal4::dev::RecordRuntimeFailure(message);
    }

    bool Poll(std::ostream& trace) override {
        if (!appletMainLoop()) return false;
        if (control_ && control_->ReturnRequested()) {
            trace << "development launcher return requested" << std::endl;
            return false;
        }
        return true;
    }

    void PresentedTitle(std::ostream& trace) override {
        if (!control_ || titlePresented_) return;
        control_->SetReady(true);
        titlePresented_ = true;
        trace << "development control ready: main menu presented" << std::endl;
    }

    void PresentedScene(std::string_view world, std::string_view scene, int story,
                        bool controllerEnabled, std::ostream& trace) override {
        if (world == world_ && scene == scene_) return;
        world_ = world;
        scene_ = scene;
        if (control_) control_->SetReady(true);
        trace << "Switch Vulkan scene presented scene=" << world << '/' << scene << " story=" << story
              << " controller_enabled=" << (controllerEnabled ? 1 : 0) << std::endl;
    }

private:
    pal4::dev::Control* control_;
    bool validArtifact_;
    bool launcherShown_;
    bool titlePresented_ = false;
    std::string world_;
    std::string scene_;
};

} // namespace

int RunPlayerHost(int argc, char** argv, RunPlayer run) {
    const bool showLauncher = switch_game::ShowLauncher(argc, argv);
    if (showLauncher && !switch_game::CheckLauncherMode()) return 0;
    (void)fsdevMountSdmc();
    struct ExitGuard {
        bool locked = R_SUCCEEDED(appletLockExit());
        ~ExitGuard() { if (locked) appletUnlockExit(); }
    } exitGuard;
    const auto romfsResult = romfsInit();
    if (auto* log = std::fopen("sdmc:/switch/pal4-vulkan/boot.log", "w")) {
        std::fprintf(log, "main entered, RomFS result=%08x\n", romfsResult);
        std::fclose(log);
    }
    if (R_FAILED(romfsResult)) {
        std::cerr << "PAL4: cannot mount shader RomFS\n";
        return 1;
    }
    struct RomfsGuard { bool mounted = true; ~RomfsGuard() { if (mounted) romfsExit(); } } romfs;

    const bool network = R_SUCCEEDED(socketInitializeDefault());
    struct SocketGuard {
        bool open;
        ~SocketGuard() { if (open) socketExit(); }
    } sockets{network};
    if (network && __nxlink_host.s_addr) nxlinkStdio();
    const auto artifact = pal4::dev::ArtifactArgument(argc, argv);
    std::error_code launcherError;
    const bool handoff = envHasNextLoad() && std::filesystem::exists(pal4::dev::launcher_path, launcherError)
        && !launcherError;
    std::unique_ptr<pal4::dev::Control> control;
    int result = 1;
    bool launcherShown=false;
    try {
        bool performanceMode=true;
        if(showLauncher){
            std::ofstream("sdmc:/switch/pal4-vulkan/boot.log", std::ios::app) << "opening launcher\n";
            const auto choice=pal4::switch_game::RunLauncher(network,performanceMode,argc?argv[0]:nullptr,romfs.mounted);
            if(choice!=0) return 0;
            launcherShown=true;
        }
        // Let the launcher read the previous record before opening the fatal
        // writer. HOME now forwards to this very NRO: never pre-arm a loop.
        pal4::dev::InitializeErrorRecovery(PAL4_SWITCH_VERSION, false);
        pal4::dev::SetRecoveryArtifact(argc, argv);
        // The game control listener must never run during launcher setup or
        // an NRO handoff: the old code mapping disappears on the next load.
#if defined(PAL4_SWITCH_DEV_CONTROL)
        if (network)
            control=std::make_unique<pal4::dev::Control>("pal4", PAL4_TEST_VERSION, handoff, artifact);
#endif
        switch_game::ConfigureFrameWorkers();
        SwitchPlayerHost host(control.get(), !artifact.empty(), launcherShown);
        portable::FrameWorker::Session frameWorkers;
        if(launcherShown){
            std::vector<char*> arguments(argv,argv+argc);
            static char noShadows[]="--no-shadows";
            static char originalShadows[]="--original-shadows";
            arguments.push_back(performanceMode?noShadows:originalShadows);
            result=run(static_cast<int>(arguments.size()),arguments.data(),host);
        }else result = run(argc, argv, host);
    } catch (const std::exception& error) {
        std::cerr << "PAL4: " << error.what() << '\n';
        try {
            std::filesystem::create_directories(logRoot);
            std::ofstream out(std::filesystem::path(logRoot) / "startup-error.log", std::ios::trunc);
            if (out) out << "PAL4 startup failure: " << error.what() << '\n';
        } catch (...) {}
    }
    if (control) control->SetReady(false);
    const bool returnToLauncher = handoff && ((control && control->ReturnRequested()) ||
                                              (!launcherShown && !artifact.empty()));
    control.reset();
    pal4::dev::ShutdownErrorRecovery();
    if (returnToLauncher && R_FAILED(envSetNextLoad(pal4::dev::launcher_path, pal4::dev::launcher_path))) {
        std::cerr << "PAL4: development launcher handoff failed\n";
        return 1;
    }
    return result;
}

} // namespace pal4::sdl_game
