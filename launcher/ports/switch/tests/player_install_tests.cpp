#include "../player_install.h"
#include <cassert>
#include <chrono>
#include <iterator>

namespace fs = std::filesystem;
using namespace pal4;
using namespace pal4::switch_update;

static void Fixture(const std::string &path, const char *version) {
    std::uint32_t nro[32]{};
    std::memcpy(nro + 4, "NRO0", 4);
    nro[6] = nro[9] = sizeof nro;
    std::uint64_t aset[7]{0, 0, 0, 56, 0x4000, 56 + 0x4000, 1};
    std::memcpy(aset, "ASET", 4);
    char data[0x4001] = "PAL4 Vulkan";
    std::strcpy(data + 512, "OpenPAL4");
    std::strcpy(data + 0x3060, version);
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<char *>(nro), sizeof nro);
    out.write(reinterpret_cast<char *>(aset), sizeof aset);
    out.write(data, sizeof data);
    assert(out.good());
}

int main(int argc, char **argv) {
    const auto dir = fs::temp_directory_path() /
        ("pal4-ota-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    assert(fs::create_directory(dir));
    const std::string target = (dir / "player.nro").string(), temp = target + ".download.0";
    launcher::UpdateManifest manifest;
    if (argc == 3 || argc == 4) {
        // Run against a real local release and its exact published-format manifest.
        std::ifstream stream(argv[1]);
        std::string json(std::istreambuf_iterator<char>{stream}, {});
        manifest = launcher::ParseManifest(json, launcher::Platform::switch_nro);
        fs::copy_file(argv[2], temp);
    } else {
        Fixture(temp, "0.1.6");
        std::ifstream stream(temp, std::ios::binary);
        std::string bytes(std::istreambuf_iterator<char>{stream}, {});
        launcher::DataSha256 hash;
        hash.Update(bytes.data(), bytes.size());
        manifest.version = "0.1.6";
        manifest.size = bytes.size();
        manifest.sha256 = hash.Finish();
    }
    assert(PlayerMatches(temp, manifest.version));
    if (argc == 4)
        fs::copy_file(argv[3], target);
    else
        Fixture(target, "0.1.5");
    assert(PlayerMatches(target, "0.1.5"));
    Fixture(target + ".previous.0", "0.1.4");
    auto rejected = [&](launcher::UpdateManifest invalid) {
        bool refused = false;
        try { InstallVerifiedPlayer(target, "0.1.5", temp, invalid); }
        catch (const std::runtime_error &) { refused = true; }
        assert(refused && PlayerMatches(target, "0.1.5") && fs::exists(temp));
        assert(!fs::exists(target + ".previous.1"));
    };
    auto bad = manifest;
    bad.version = "0.1.5";
    rejected(bad);
    bad.version = "9.8.7";
    rejected(bad);
    bad = manifest;
    ++bad.size;
    rejected(bad);
    bad = manifest;
    bad.sha256[0] = bad.sha256[0] == '0' ? '1' : '0';
    rejected(bad);
    InstallVerifiedPlayer(target, "0.1.5", temp, manifest);
    assert(PlayerMatches(target, manifest.version) && !fs::exists(temp));
    assert(PlayerMatches(target + ".previous.0", "0.1.4"));
    assert(PlayerMatches(target + ".previous.1", "0.1.5"));
    if (argc == 1) {
    // The port identity may stay fixed when only the core increases.
    Fixture(temp, manifest.version.c_str());
    auto samePort = manifest;
    samePort.tag = "R1";
    samePort.coreVersion = "0.1.6";
    bool downgradeRejected = false;
    try { InstallVerifiedPlayer(target, manifest.version, temp, samePort, "0.1.7"); }
    catch (const std::runtime_error &) { downgradeRejected = true; }
    assert(downgradeRejected && fs::exists(temp));
    InstallVerifiedPlayer(target, manifest.version, temp, samePort, "0.1.5");
    assert(PlayerMatches(target, manifest.version) && !fs::exists(temp));
    assert(PlayerMatches(target + ".previous.2", manifest.version));
    }
    fs::remove_all(dir);
}
