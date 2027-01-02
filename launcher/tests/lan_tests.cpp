#include "launcher/core/lan/service.h"
#include "launcher/core/lan/resources.h"
#include "launcher/core/lan/transport.h"
#include "launcher/core/import/data_manifest.h"
#include "launcher/core/import/data_sources.h"
#include "launcher/core/import/package_writer.h"
#include "launcher/core/integrity/data_sha256.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <thread>
using namespace pal4::launcher;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
namespace {
struct Fixture {
    fs::path path = fs::temp_directory_path() /
                    ("openpal4-lan-test-" + std::to_string(lan::Clock::now().time_since_epoch().count()));
    Fixture() {
        if (!fs::create_directory(path))
            throw std::runtime_error("temp directory");
    }
    ~Fixture() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};
void check(bool ok, const char *what) {
    if (!ok)
        throw std::runtime_error(what);
}
std::string hash(std::string_view bytes) {
    DataSha256 d;
    d.Update(bytes.data(), bytes.size());
    return d.Finish();
}
void put(const fs::path &path, std::string_view text) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    check(bool(out.write(text.data(), text.size())), "write");
}
std::string get(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
std::string dat(char c) {
    std::string s(60, '\0');
    s[56] = 17;
    return s + "GA_SERIALIZE_FLAG" + std::string(72000, c);
}
const std::string track = "gamedata/Music/example.smp";
void data(const fs::path &root) {
    const std::pair<const char *, const char *> stock[]{
#include "stock_cpks.inc"
    };
    for (auto [path, _] : stock) {
        auto dest = std::string(path);
        if (dest.starts_with("gamedata/palworld/"))
            dest.replace(9, 8, "PALWorld");
        put(root / dest, std::string("test-only:") + path);
    }
    put(root / track, std::string(1024 * 1024, 'z'));
    put(root / "gamedata/Common/foo.hnt", "n");
    put(root / "gamedata/cursor/foo.cur", "c");
    put(root / "gamedata/PALSound/voice.wav", "s");
    put(root / "gamedata/PALSound/private.txt", "not shared");
    put(root / "gamedata/Music/custom.lua", "not shared");
    put(root / "profile/token", "not shared");
    for (auto name : data_detail::markers)
        put(root / "ui/rmlui" / name, "u");
}
// Same installed data can be exported to a file without LAN pairing or import.
void testPackage(const DataLocations &source, const fs::path &scratch) {
    using namespace data_sources;
    auto write = [&](std::ostream &out, bool saves, DataProgress progress = {}) {
        auto inputs = Prepare(source, scratch, true, Purpose::package, [](const char *) {});
        package_writer::WriteData(source, std::move(inputs.files), saves, out, progress,
            [&](const std::string &index, const std::string &uiIndex) {
                check(Validate(index, source, Purpose::package).hasUi && !uiIndex.empty(), "missing UI");
            });
    };
    for (bool saves : {false, true}) {
        std::stringstream stream;
        write(stream, saves);
        const auto root = scratch / (saves ? "with-saves" : "data-only");
        DataLocations dest{root, root / "save"};
        fs::create_directories(root);
        const auto result = ImportDataPackage(dest, stream, true);
        check(DataReady(dest) && result.savedSlots == unsigned(saves) &&
              fs::exists(dest.saveDirectory / "3.dat") == saves &&
              !fs::exists(root / "gamedata/Music/custom.lua") && !fs::exists(root / "profile"),
              "package round trip or save isolation failed");
    }
    auto rejects = [&](const char *what, DataProgress progress = {}) {
        std::ostringstream stream;
        try {
            write(stream, false, progress);
        } catch (const std::runtime_error &) {
            check(stream.str().empty() == !progress, "unexpected package publication stage");
            return;
        }
        throw std::runtime_error(what);
    };
    rejects("ignored cancellation while copying", [](auto done, auto total) { return done <= total / 2; });
    const auto extra = source.root / "gamedata/Common/mod.cpk";
    put(extra, "extra");
    rejects("extra CPK accepted");
    fs::remove(extra);
    const auto stock = source.root / "gamedata/2d.cpk";
    const auto original = get(stock);
    fs::remove(stock);
    rejects("incomplete CPK list accepted");
    put(stock, original);
    const auto other = source.root / "gamedata/ui.cpk";
    const auto bytes = get(other);
    check(!bytes.empty(), "fixture UI CPK");
    put(other, std::string(bytes.size(), 'x'));
    rejects("same-size modified CPK accepted");
    put(other, bytes);
}
void run(int argc, char **argv) {
    check(!lan::localAddress("8.8.8.8") && !lan::localAddress("172.32.0.5") &&
              lan::localAddress("192.168.0.5"),
          "LAN filter");
    Fixture dir;
    const auto root = dir.path;
    // Simulate a killed sender. Reap only marked, exclusively owned stages;
    // unexpected user files, old unmarked folders and live jobs are preserved.
    const auto staging = root / "audio-cleanup";
    const auto orphan = staging / "audio-stage-v2-123-0";
    put(orphan / ".openpal4-audio-stage", "OpenPAL4 LAN temporary audio v2\n");
    put(orphan / "PALSound.cpk", "partial sound");
    put(orphan / "Music.cpk", "partial music");
    const auto user = staging / "audio-stage-v2-124-0";
    put(user / ".openpal4-audio-stage", "OpenPAL4 LAN temporary audio v2\n");
    put(user / "notes.txt", "user file");
    const auto legacy = staging / "audio-tmp-123-0";
    put(legacy / "Music.cpk", "unmarked");
    const auto malformed = staging / "audio-stage-v2-125-0";
    put(malformed / ".openpal4-audio-stage", "not our marker");
    put(malformed / "Music.cpk", "keep");
    const auto linked = staging / "audio-stage-v2-126-0";
    put(linked / ".openpal4-audio-stage", "OpenPAL4 LAN temporary audio v2\n");
    put(root / "outside-file", "outside");
    std::error_code linkError;
    fs::create_symlink(root / "outside-file", linked / "Music.cpk", linkError);
    check(lan::audioStageSurvivesConcurrentCleanup(staging), "active audio stage was reaped");
    lan::cleanupAudioStages(staging);
    check(!fs::exists(orphan) && get(user / "notes.txt") == "user file" &&
          get(legacy / "Music.cpk") == "unmarked" && get(malformed / "Music.cpk") == "keep",
          "audio stage cleanup ownership");
    if (!linkError) check(fs::is_symlink(fs::symlink_status(linked / "Music.cpk")) &&
                          get(root / "outside-file") == "outside", "audio stage link protection");
    const auto startupOrphan = root / "A/audio-stage-v2-200-0";
    put(startupOrphan / ".openpal4-audio-stage", "OpenPAL4 LAN temporary audio v2\n");
    put(startupOrphan / "Music.cpk", "partial");
    DataLocations a{root / "gameA", root / "savesA"}, b{root / "gameB", root / "savesB"};
    const bool original = argc == 3;
    if (original) {
        a.root = fs::absolute(argv[1]);
        fs::create_directories(a.saveDirectory);
        for (auto name : {"1.dat", "1.png"})
            fs::copy_file(fs::path(argv[2]) / name, a.saveDirectory / name);
    } else {
        data(a.root);
        a.standaloneUi = root / "selected-ui";
        fs::rename(a.root / "ui/rmlui", a.standaloneUi);
    }
    put(a.saveDirectory / "3.dat", dat('A'));
    put(b.saveDirectory / "6.dat", dat('B'));
    check(DataReady(a) && !DataReady(b), "fixture readiness");
    if (!original)
        testPackage(a, root / "package-test");
    const std::string ipA = "127.0.0.2", ipB = "127.0.0.3";
    auto startA = [&] { return std::make_unique<lan::Service>(a, root / "A", "电脑", ipA); };
    auto startB = [&] { return std::make_unique<lan::Service>(b, root / "B", "手机", ipB); };
    auto left = startA(), right = startB();
    check(!fs::exists(startupOrphan), "startup did not recover audio stage");
    auto wait = [&](const char *label, auto done, int seconds = 10) {
        auto end = lan::Clock::now() + std::chrono::seconds(seconds);
        do {
            auto x = left->state(), y = right->state();
            if (done(x, y))
                return;
            std::this_thread::sleep_for(25ms);
        } while (lan::Clock::now() < end);
        std::cerr << "timeout: " << label << " | " << left->state().message << " | " << right->state().message
                  << "\n";
        throw std::runtime_error(label);
    };
    check(!left->state().enabled && !right->state().enabled, "must opt in");
    left->configure(true, false, true);
    right->configure(true, false, true);
    wait("listening", [](auto &x, auto &y) { return !x.address.empty() && !y.address.empty(); });
    right->discover(ipA);
    wait("discover", [](auto &x, auto &y) { return x.peers.size() == 1 && y.peers.size() == 1; });
    const auto idA = right->state().peers.front().id, idB = left->state().peers.front().id;
    right->pair(idA);
    auto matches = [](auto &x, auto &y) {
        return x.pairingCode.size() == 6 && x.pairingCode == y.pairingCode;
    };
    wait("pair", matches);
    const auto first = left->state().pairingCode;
    left->confirm(true, "wrong"); // stale dialog must not approve this request
    left->confirm(false, first);
    right->confirm(true, first);
    wait("reject", [](auto &x, auto &y) { return !x.busy && !y.busy; });
    check(!left->state().peers[0].paired && !right->state().peers[0].paired, "one-sided approval");
    right->pair(idA);
    wait("retry", matches);
    const auto second = right->state().pairingCode;
    right->confirm(true, second);
    left->confirm(true, second);
    wait("paired",
         [](auto &x, auto &y) { return !x.busy && !y.busy && x.peers[0].paired && y.peers[0].paired; });
    wait("automatic two-way saves", [&](auto &x, auto &y) {
        return !x.busy && !y.busy && get(a.saveDirectory / "6.dat") == dat('B') &&
               get(b.saveDirectory / "3.dat") == dat('A');
    });
    if (!original) {
        const auto summary = "存档同步完成，接收 1 个存档，发送 1 个文件";
        check(left->state().message == summary && right->state().message == summary,
              "missing two-way sync summary");
    }
    right->fetchData(idA);
    wait("deny data sharing", [](auto &x, auto &y) {
        return !x.busy && !y.busy && y.message.find("请让对方") != std::string::npos;
    });
    check(!DataReady(b), "data permission");
    left->configure(true, true, true);
    if (original) {
        check(get(b.saveDirectory / "1.dat") == get(a.saveDirectory / "1.dat") &&
                  get(b.saveDirectory / "1.png") == get(a.saveDirectory / "1.png"),
              "actual save pair");
        right->fetchData(idA);
        wait(
            "stock transfer",
            [&](auto &x, auto &y) {
                static std::string last;
                auto progress = x.message + " | " + y.message + " " + std::to_string(y.done / (64 << 20));
                if (progress != last) {
                    last = progress;
                    std::cout << progress << std::endl;
                }
                return !x.busy && !y.busy && DataReady(b);
            },
            900);
        check(fs::is_regular_file(b.root / "gamedata/PALSound.cpk") &&
                  fs::is_regular_file(b.root / "gamedata/Music.cpk") &&
                  !fs::exists(b.root / "gamedata/PALSound") && !fs::exists(b.root / "gamedata/Music"),
              "original audio should transfer as packed archives");
        std::cout << "Verified original resources, packed audio, remote readiness, DAT and PNG" << std::endl;
        return;
    }
    // Synthetic archive names must never bypass the two fixed derived hashes.
    put(a.root / "gamedata/PALSound.cpk", "forged sound");
    put(a.root / "gamedata/Music.cpk", "forged music");
    right->fetchData(idA);
    wait("reject forged audio archive", [](auto &x, auto &y) {
        return !x.busy && !y.busy && x.message.find("音频 CPK 校验失败") != std::string::npos;
    });
    check(!fs::exists(b.root / "gamedata/PALSound.cpk") && !fs::exists(b.root / "gamedata/Music.cpk"),
          "forged audio published");
    fs::remove(a.root / "gamedata/PALSound.cpk");
    fs::remove(a.root / "gamedata/Music.cpk");
    auto bytes = get(a.root / track);
    auto partial = b.root / ".openpal4-lan-stage" / hash(track + ":" + hash(bytes));
    // Neither an existing conflict nor a bad partial may publish any resource.
    put(b.root / "gamedata/2d.cpk", "local");
    right->fetchData(idA);
    wait("preserve existing", [&](auto &x, auto &y) {
        return !x.busy && !y.busy && y.message.find("未覆盖") != std::string::npos;
    });
    check(get(b.root / "gamedata/2d.cpk") == "local" && !DataReady(b), "overwrote local file");
    put(partial, "corrupt fragment");
    put(b.root / "gamedata/2d.cpk", get(a.root / "gamedata/2d.cpk"));
    right->fetchData(idA);
    wait("corrupt partial", [&](auto &x, auto &y) {
        return !x.busy && !y.busy && y.message.find("资源校验失败") != std::string::npos;
    });
    check(!fs::exists(partial) && !DataReady(b) && !fs::exists(b.root / track), "published corrupt partial");
    put(partial, bytes.substr(0, 34567));
    right->fetchData(idA);
    wait("resume resources", [&](auto &x, auto &y) { return !x.busy && !y.busy && DataReady(b); }, 25);
    check(get(b.root / track) == bytes && !fs::exists(partial) &&
              !fs::exists(b.root / "gamedata/Music/custom.lua") &&
              !fs::exists(b.root / "gamedata/PALSound/private.txt") && !fs::exists(b.root / "profile/token"),
          "data isolation");
    right->pause();
    right->pause();
    put(a.saveDirectory / "3.dat", dat('C'));
    put(b.saveDirectory / "3.dat", dat('D'));
    right.reset();
    left.reset();
    left = startA();
    right = startB();
    wait(
        "relaunch and conflict",
        [&](auto &x, auto &y) {
            return !x.busy && !y.busy && fs::exists(a.saveDirectory / "0.dat") &&
                   fs::exists(b.saveDirectory / "0.dat");
        },
        15);
    auto c = get(a.saveDirectory / "3.dat"), d = get(a.saveDirectory / "0.dat");
    check(c == get(b.saveDirectory / "3.dat") && d == get(b.saveDirectory / "0.dat") &&
              ((c == dat('D') && d == dat('C')) || (c == dat('C') && d == dat('D'))),
          "offline conflict loss");
    left->forget(idB);
    right->sync(idA);
    wait("revoked", [](auto &x, auto &y) {
        return !x.busy && !y.busy && x.message.find("未配对") != std::string::npos;
    });
}
} // namespace
int main(int argc, char **argv) {
    try {
        run(argc, argv);
        if (argc == 3)
            return 0;
        std::cout << "LAN discovery, two-sided pairing, permissions, resumed resources, restart, automatic "
                     "sync, conflicts, revocation passed\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
}
