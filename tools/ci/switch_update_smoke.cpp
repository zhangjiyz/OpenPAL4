// Opt-in Linux smoke test for the LIVE Switch channel. No real SD or console.
// Build against the same switch_update.cpp as the NRO and the recovery_host libnx stub.
#include "switch_update.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

bool test_loader_supported = true;
bool test_handoff_failure = false;
bool test_handoff_forbidden = false;
bool test_write_failure = false;

namespace fs = std::filesystem;
using namespace pal4::switch_update;

static Snapshot waitFor(Client &client, Phase desired) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::minutes(6);
    while (std::chrono::steady_clock::now() < until) {
        auto state = client.snapshot();
        if (state.phase == desired)
            return state;
        if (state.phase == Phase::error)
            throw std::runtime_error(state.error);
        if (state.phase == Phase::up_to_date || state.phase == Phase::available)
            throw std::runtime_error("Unexpected release: " + state.versionName);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    throw std::runtime_error("Timed out");
}

int main(int argc, char **argv) try {
    if (argc != 7 || !fs::is_empty(fs::current_path()))
        throw std::runtime_error("Run from an empty temporary directory: smoke <CA-directory> <version> <previous-NRO> <previous-version> <core> <previous-core>");
    const std::string path = "sdmc:/switch/pal4-vulkan/pal4_vulkan.nro";
    fs::create_directories(fs::path(path).parent_path());
    fs::create_directories("romfs:");
    fs::copy(argv[1], "romfs:/certs", fs::copy_options::recursive);
    // Use an actual older release: the installer checks both NACP identities.
    fs::copy_file(argv[3], path);
    Client old(argv[4], path, argv[6]);
    if (!old.startCheck())
        throw std::runtime_error("check not started");
    const auto update = waitFor(old, Phase::available);
    if (update.versionName != argv[2] || update.received != 0 || !old.startDownload())
        throw std::runtime_error("Unexpected version/automatic download");
    const auto ready = waitFor(old, Phase::ready_to_install);
    if (ready.received != update.total || !old.installAndRestart().empty())
        throw std::runtime_error("Download or installation failure");
    std::string next;
    std::getline(std::ifstream("nextload.txt"), next);
    if (next != path || fs::file_size(path) != update.total || fs::file_size(path + ".previous.0") != fs::file_size(argv[3]))
        throw std::runtime_error("Invalid install or handoff path");
    Client current(argv[2], path, argv[5]);
    if (!current.startCheck() || waitFor(current, Phase::up_to_date).versionName != argv[2])
        throw std::runtime_error("Unexpected version after installation");
    std::cout << "Live channel OK: " << update.versionName << " via " << update.source << ", bytes=" << update.total << '\n';
    return 0;
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
