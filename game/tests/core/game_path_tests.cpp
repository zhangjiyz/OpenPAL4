#include "core/resources/game_path.h"
#include <chrono>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;
using pal4::portable::ResolveOriginalPath;

namespace {
struct Fixture {
    fs::path root = fs::absolute("game-path-" + std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path storage = root / "storage";
    fs::path data = storage / "emulated/0/GameData";
    Fixture() {
        if (!fs::create_directory(root)) throw std::runtime_error("fixture already exists");
    }
    ~Fixture() {
        std::error_code ec;
#ifndef _WIN32
        fs::permissions(storage, fs::perms::owner_all, ec);
#endif
        fs::remove_all(root, ec);
    }
};
void Check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
}

int main() try {
    const Fixture fixture;
    const auto& data = fixture.data;
    fs::create_directories(data);
    const auto exact = data / "Sound.CPK";
    Check(bool(std::ofstream(exact) << "test"), "create test resource");
    const auto mixed = data.parent_path() / "gamedata/sound.cpk";
    const auto relative = fs::relative(mixed);
    const auto missing = data / "Optional.cpk";
    Check(ResolveOriginalPath(exact) == exact, "exact spelling");
    Check(fs::equivalent(ResolveOriginalPath(mixed), exact), "mixed case components");
    Check(fs::equivalent(ResolveOriginalPath(relative), exact), "relative path");
    Check(ResolveOriginalPath(missing) == missing, "missing optional resource");
    if (!fs::exists(data / "SOUND.CPK")) {
        Check(bool(std::ofstream(data / "SOUND.CPK") << "other"), "create ambiguous resource");
        bool rejected = false;
        try { (void)ResolveOriginalPath(mixed); }
        catch (const std::runtime_error& e) {
            rejected = std::string_view(e.what()).starts_with("ambiguous original game path:");
        }
        Check(rejected, "ambiguous path must not select an arbitrary file");
        fs::remove(data / "SOUND.CPK");
    }
#ifndef _WIN32
    // App storage can be traversed by known path without permission to list it.
    fs::permissions(fixture.storage, fs::perms::owner_exec);
    std::error_code ec;
    (void)fs::directory_iterator(fixture.storage, ec);
    if (ec == std::errc::permission_denied) {
        Check(fs::equivalent(ResolveOriginalPath(mixed), exact), "known subtree");
        Check(ResolveOriginalPath(missing) == missing, "missing leaf inside known subtree");
        const auto unknown = fixture.storage / "unknown/GameData/Sound.cpk";
        Check(ResolveOriginalPath(unknown) == unknown, "inaccessible listing");
        std::cout << "Traverse-only storage contract passed\n";
    } else {
        Check(!ec, "unexpected directory error");
        std::cout << "Storage listing allowed; permission test skipped\n";
    }
#endif
    std::cout << "Original game path contract passed\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
