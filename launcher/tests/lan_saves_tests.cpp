#include "launcher/core/lan/saves.h"

#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <stdexcept>

namespace {
using namespace pal4::launcher;
using lan::Saves;
namespace fs = std::filesystem;
const std::string a(32, 'a'), b(32, 'b'), c(32, 'c');
void Check(bool ok, const char *reason) {
    if (!ok)
        throw std::runtime_error(reason);
}
void Reject(const auto &work) {
    try {
        work();
    } catch (const std::runtime_error &) {
        return;
    }
    throw std::runtime_error("invalid synchronization accepted");
}
struct Temp {
    fs::path root =
        fs::temp_directory_path() /
        ("pal4-lan-contract-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Temp() { Check(fs::create_directory(root), "test directory"); }
    ~Temp() {
        std::error_code error;
        fs::remove_all(root, error);
    }
};
void Put(const fs::path &path, const std::string &bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    Check(bool(out.write(bytes.data(), bytes.size())), "fixture write");
}
std::string Read(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    Check(bool(in), "fixture read");
    return {std::istreambuf_iterator<char>(in), {}};
}
// Synthetic native envelopes only, without original player data.
std::string Dat(char tag) {
    std::string bytes(60, '\0');
    bytes[56] = 17;
    return bytes + "GA_SERIALIZE_FLAG" + std::string(70000, tag);
}
std::string Png(char tag) {
    std::string bytes("\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16);
    bytes.resize(33, '\0');
    bytes[19] = 98;
    bytes[23] = 75;
    bytes.back() = tag;
    return bytes;
}
void Save(const fs::path &dir, unsigned slot, char tag) {
    Put(dir / (std::to_string(slot) + ".dat"), Dat(tag));
    Put(dir / (std::to_string(slot) + ".png"), Png(tag));
}
unsigned Pull(Saves &to, const std::string &fromId, Saves &from) {
    return to.pull(fromId, from.manifest(), [&](const auto &key, const auto &write) {
        Check(key.size() <= 256, "key bound");
        from.send(key, [&](const char *bytes, std::size_t count) {
            Check(count <= 65536, "chunk bound");
            write(bytes, count);
        });
    });
}
bool BackedUp(const fs::path &dir, unsigned slot, char tag) {
    for (const auto &item : fs::directory_iterator(dir / ".openpal4-save-backups")) {
        auto dat = item.path() / (std::to_string(slot) + ".dat");
        if (fs::exists(dat) && Read(dat) == Dat(tag) &&
            Read(item.path() / (std::to_string(slot) + ".png")) == Png(tag))
            return true;
    }
    return false;
}
void Connected() {
    Temp temp;
    const auto left = temp.root / "left", right = temp.root / "right";
    Saves one({{}, left}, temp.root / "one", a), two({{}, right}, temp.root / "two", b);
    Save(left, 1, 'A');
    Save(right, 1, 'B');
    Save(right, 2, 'C');
    Save(right / ".resume/save", 0, 'X');
    Save(right / ".openpal4-save-backups/old", 3, 'X');
    Save(right, 100, 'X');
    Put(right / "4.png", Png('X'));
    Put(right / "0005.DAT", Dat('D'));
    Put(right / "05.PNG", Png('D'));
    Check(Pull(one, b, two) == 3, "initial pull");
    Check(Pull(two, a, one) >= 1, "reverse pull");
    Check(!Pull(one, b, two) && !Pull(two, a, one), "conflict did not converge");
    // Simulate power loss between history renames on no-replace filesystems.
    const auto stable = one.manifest();
    const auto history = fs::directory_iterator(temp.root / "one")->path();
    auto previous = history;
    previous += ".prev";
    fs::rename(history, previous);
    Check(one.manifest() == stable && fs::exists(history), "history recovery");
    std::set<char> tags;
    for (unsigned slot : {0u, 1u, 2u, 5u}) {
        const auto name = std::to_string(slot);
        const auto tag = Read(left / (name + ".dat")).back();
        tags.insert(tag);
        Check(Read(left / (name + ".png")) == Png(tag), "mixed thumbnail");
        if (slot != 5)
            Check(Read(right / (name + ".dat")) == Dat(tag), "different resolution");
    }
    Check(tags == std::set<char>{'A', 'B', 'C', 'D'}, "lost conflict data");
    Check(!fs::exists(left / ".resume") && !fs::exists(left / "3.dat") && !fs::exists(left / "4.png") &&
              !fs::exists(left / "100.dat"),
          "private files copied");
    Check(Read(left / "1.dat") == Dat('A') ? BackedUp(right, 1, 'B') : BackedUp(left, 1, 'A'),
          "missing conflict backup");
    // Equal sizes and restored timestamps still count as an offline edit.
    const auto stamp = fs::last_write_time(left / "2.dat");
    Save(left, 2, 'E');
    fs::last_write_time(left / "2.dat", stamp);
    Saves restarted({{}, left}, temp.root / "one", a);
    Check(!Pull(restarted, b, two) && Pull(two, a, restarted) == 1, "offline edit direction");
    Check(Read(right / "2.dat") == Dat('E') && BackedUp(right, 2, 'C'), "replacement backup");
    fs::remove(right / "2.dat");
    fs::remove(right / "2.png");
    Check(!Pull(restarted, b, two) && fs::exists(left / "2.dat"), "deletion propagated");
    Check(Pull(two, a, restarted) == 1, "missing local slot not restored");
    Save(left, 2, 'F');
    Save(right, 2, 'G');
    Check(Pull(two, a, restarted) == 1 && Pull(restarted, b, two) >= 1, "offline conflict");
    Check(!Pull(two, a, restarted) && !Pull(restarted, b, two), "repeated conflict");
    Check(Read(left / "3.dat") != Read(left / "2.dat") && Read(left / "3.dat") == Read(right / "3.dat"),
          "conflict spare slot");
    Saves third({{}, temp.root / "third"}, temp.root / "three", c);
    Check(Pull(third, b, two) == 5 && !Pull(restarted, c, third), "forwarded history forked");
}
void RejectionAndRollback() {
    Temp temp;
    const auto left = temp.root / "left", right = temp.root / "right";
    DataLocations locations{{}, left};
    Saves one(locations, temp.root / "one", a), two({{}, right}, temp.root / "two", b);
    Save(right, 9, 'A');
    Pull(one, b, two);
    Save(right, 9, 'B');
    const auto index = two.manifest();
    Reject([&] { one.pull(c, index, {}); });
    Reject([&] { one.pull(b, index + "9\tbogus\t../outside\n", {}); });
    Reject([&] { one.pull(b, std::string(1048577, 'x'), {}); });
    Reject([&] { two.send("../9.dat", [](auto, auto) {}); });
    Reject([&] { two.send("9.dat:" + std::string(64, 'f'), [](auto, auto) {}); });
    Reject([&] {
        one.pull(b, index, [&](const auto &key, const auto &write) {
            two.send(key, [&](const char *bytes, std::size_t n) {
                auto corrupted = std::string(bytes, n);
                corrupted.back() ^= 1;
                write(corrupted.data(), n);
            });
        });
    });
    Check(Read(left / "9.dat") == Dat('A'), "corruption published");
    locations.publishing = [](std::size_t moves, std::size_t) {
        if (moves == 1)
            throw std::runtime_error("simulated failure after preview");
    };
    Saves interrupted(locations, temp.root / "one", a);
    Reject([&] { Pull(interrupted, b, two); });
    Check(Read(left / "9.dat") == Dat('A') && Read(left / "9.png") == Png('A'), "rollback failed");
    Check(Pull(one, b, two) == 1 && Read(left / "9.dat") == Dat('B'), "retry not possible");
    Save(right, 9, 'C');
    Reject([&] {
        one.pull(b, two.manifest(), [&](const auto &key, const auto &write) {
            two.send(key, write);
            Save(left, 9, 'D');
        });
    });
    Check(Read(left / "9.dat") == Dat('D'), "overwrote mid-transfer local edit");
    Put(right / "9.dat", "not a native archive");
    Reject([&] { (void)two.manifest(); });
    Save(right, 9, 'C');
    Put(right / "9.png", "not a preview");
    Reject([&] { (void)two.manifest(); });
}
void Full() {
    Temp temp;
    const auto left = temp.root / "left", right = temp.root / "right";
    for (unsigned i = 0; i < 100; ++i)
        Put(left / (std::to_string(i) + ".dat"), Dat('A'));
    Save(right, 8, 'B');
    Saves one({{}, left}, temp.root / "one", a), two({{}, right}, temp.root / "two", b);
    Reject([&] { Pull(one, b, two); });
    Check(Read(left / "8.dat") == Dat('A') && Read(right / "8.dat") == Dat('B'), "full slot overwrite");
}
void ProgressAndOffers() {
    Temp temp;
    const auto left = temp.root / "left", right = temp.root / "right";
    Save(left, 1, 'A');
    Save(right, 2, 'B');
    Save(right, 3, 'C');
    const auto bytes = Dat('A').size() + Png('A').size();
    std::uint64_t received{}, sent{}, scanned{};
    bool partial{}, packaged{}, verified{}, installing{}, cancel = true;
    Saves one({{}, left}, temp.root / "one", a, [&](std::string_view phase, auto n, auto total) {
        Check(n <= total, "progress overflow");
        if (phase == "正在接收存档") {
            if (cancel && n)
                throw std::runtime_error("cancel before publication");
            Check(n >= received && total == bytes * 2, "receive progress must cover the whole plan");
            partial |= n && n < total;
            received = n;
        } else if (phase == "正在整理存档")
            packaged |= n == total && total != 0;
        else if (phase == "正在校验并备份存档")
            verified |= n == total && total != 0;
        else if (phase == "正在写入存档")
            installing = total == 0;
    });
    Saves two({{}, right}, temp.root / "two", b, [&](std::string_view phase, auto n, auto total) {
        Check(n <= total, "send progress overflow");
        if (phase == "正在检查本机存档")
            scanned = n;
        if (phase == "正在发送存档文件" && n == total)
            sent += n;
    });
    Reject([&] { Pull(one, b, two); });
    Check(!fs::exists(left / "2.dat") && Read(left / "1.dat") == Dat('A'), "cancelled save was published");
    cancel = false;
    Check(Pull(one, b, two) == 2 && scanned == bytes * 2 && received == scanned && sent == received &&
              partial && packaged && verified && installing,
          "missing save transfer progress");
    // A file with the same size and name changed after the offer. Do not send even its first byte.
    const auto index = two.manifest();
    const auto digest = index.substr(index.find(':', index.find(".dat:") + 5) + 1, 64);
    const auto key = "2.dat:" + digest;
    bool wrote{};
    auto write = [&](auto, auto) { wrote = true; };
    two.send(key, write);
    Check(wrote, "missing advertised file");
    wrote = false;
    Save(right, 2, 'D');
    Reject([&] { two.send(key, write); });
    Check(!wrote, "stale offer leaked bytes");
    two.manifest();
    Save(right, 2, 'B');
    Reject([&] { two.send(key, write); });
    Check(!wrote, "previous manifest still authorized");
}
} // namespace
int main() try {
    Connected();
    RejectionAndRollback();
    Full();
    ProgressAndOffers();
    std::cout << "LAN save reconciliation and transaction checks passed\n";
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
