#include "service.h"
#include "resources.h"
#include "saves.h"
#include "session.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>

namespace pal4::launcher::lan {
namespace {
using namespace std::chrono_literals;
namespace fs = std::filesystem;
constexpr std::string_view protocol = "OP4-LAN-1";
struct Cancelled {};
struct Job {
    char mode{};
    std::string argument;
};
struct Contact {
    std::string name, ip;
    Clock::time_point seen{}, next{};
    bool automatic{};
};
std::string safeName(std::string_view source) {
    // Discovery names are untrusted and later passed to native text controls.
    std::string out;
    for (std::size_t i = 0; i < source.size() && out.size() < 80;) {
        unsigned char c = source[i];
        if (c < 128) {
            if (c >= 32 && c != 127 && c != '<' && c != '>' && c != '&')
                out += char(c);
            ++i;
            continue;
        }
        int len = c >= 0xc2 && c < 0xe0 ? 2 : c >= 0xe0 && c < 0xf0 ? 3 : c >= 0xf0 && c <= 0xf4 ? 4 : 0;
        if (!len || i + len > source.size())
            return "OpenPAL4";
        unsigned cp = c & ((1u << (7 - len)) - 1);
        for (int j = 1; j < len; ++j) {
            auto b = static_cast<unsigned char>(source[i + j]);
            if ((b & 192) != 128)
                return "OpenPAL4";
            cp = (cp << 6) | (b & 63);
        }
        if ((len == 3 && cp < 2048) || (len == 4 && cp < 65536) || cp > 0x10ffff ||
            (cp >= 0xd800 && cp <= 0xdfff))
            return "OpenPAL4";
        if (cp >= 160 && !(cp >= 0x2000 && cp <= 0x206f))
            out += source.substr(i, len);
        i += len;
    }
    return out.empty() ? "OpenPAL4" : out;
}
std::string loadFile(fs::path p) {
    auto s = fs::symlink_status(p);
    if (!fs::exists(s))
        return {};
    require(fs::is_regular_file(s) && fs::file_size(p) <= 512, "局域网配置文件异常");
    std::ifstream in(p, std::ios::binary);
    std::string text(static_cast<std::size_t>(fs::file_size(p)), 0);
    require(bool(in.read(text.data(), text.size())), "无法读取设备信息");
    return text;
}
void storeFile(fs::path p, std::string_view value) {
    auto tmp = p;
    tmp += ".new";
    require(!fs::is_symlink(fs::symlink_status(p)) && !fs::is_symlink(fs::symlink_status(tmp)),
            "局域网配置路径无效");
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    out.write(value.data(), value.size());
    out.close();
    require(bool(out), "不能保存局域网设置");
#if !defined(__SWITCH__) && !defined(_WIN32)
    fs::permissions(tmp, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace);
#endif
#ifdef __SWITCH__
    fs::remove(p);
#endif
    fs::rename(tmp, p);
}
unsigned serveSaves(Session &channel, Saves &saves, const Progress &progress) {
    channel.send('M', saves.manifest());
    progress("等待对方比对存档", 0, 0);
    for (unsigned requests = 0;; ++requests) {
        auto [kind, key] = channel.next(256, 180);
        if (kind == 'F')
            return requests;
        require(kind == 'G' && requests < 500, "无效的存档请求");
        saves.send(key, [&](const char *p, std::size_t n) {
            while (n) {
                auto size = std::min<std::size_t>(n, 65536);
                channel.send('B', {p, size});
                p += size;
                n -= size;
            }
        });
        channel.send('E');
        // The existing protocol requests files individually. Only the receiver
        // knows the full plan, so never invent a whole-session percentage.
        const auto label = "已发送 " + std::to_string(requests + 1) + " 个文件，等待对方处理";
        progress(label.c_str(), 0, 0);
    }
}
unsigned pullSaves(Session &channel, Saves &saves, const Progress &progress) {
    progress("等待对方检查存档", 0, 0);
    auto list = channel.receive('M', 1u << 20, 180);
    unsigned n = saves.pull(channel.peer, list, [&](const std::string &key, const Saves::Write &write) {
        channel.send('G', key);
        for (;;) {
            auto [kind, b] = channel.next();
            if (kind == 'E')
                return;
            require(kind == 'B' && !b.empty(), "存档传输中断");
            write(b.data(), b.size());
        }
    });
    channel.send('F');
    return n;
}
} // namespace

struct Service::Impl {
    DataLocations locations;
    fs::path dir;
    std::string id, bindIp;
    State ui;
    std::mutex mutex;
    std::condition_variable wake;
    std::map<std::string, Contact> contacts;
    std::map<std::string, Key> trust;
    Job job;
    std::atomic<unsigned> revision{};
    bool stopped{}, paused{}, active{};
    int answer{};
    std::thread thread;
    Impl(DataLocations loc, fs::path home, std::string name, std::string bind)
        : locations(std::move(loc)), dir(std::move(home)), bindIp(std::move(bind)) {
        ui.name = safeName(name);
        cleanupAudioStages(dir);
        try {
            require(!dir.empty(), "设备目录不可用");
            id = loadFile(dir / "device");
            if (isId(id)) {
                auto s = loadFile(dir / "options");
                if (s.size() == 3) {
                    ui.enabled = s[0] == '1';
                    ui.shareData = s[1] == '1';
                    ui.autoSync = s[2] == '1';
                }
                for (auto &entry : fs::directory_iterator(dir)) {
                    auto n = entry.path().filename().string();
                    if (!n.starts_with("peer-") || !isId(n.substr(5)))
                        continue;
                    auto data = loadFile(entry.path());
                    if (data.size() < 33)
                        continue;
                    auto peer = n.substr(5);
                    std::copy_n(reinterpret_cast<const uint8_t *>(data.data()), 32, trust[peer].begin());
                    auto end = data.find('\n', 32);
                    auto &c = contacts[peer];
                    c.name = safeName(data.substr(32, end - 32));
                    if (end != data.npos && localAddress(data.substr(end + 1)))
                        c.ip = data.substr(end + 1);
                }
            }
        } catch (...) {
            ui.enabled = false;
            ui.message = "无法读取局域网配置";
        }
        thread = std::thread([this] { worker(); });
    }
    ~Impl() {
        {
            std::lock_guard lock(mutex);
            stopped = true;
            ++revision;
            wake.notify_all();
        }
        thread.join();
        for (auto &[_, k] : trust)
            crypto_wipe(k.data(), k.size());
    }
    void cancelLocked() {
        job = {};
        ++revision;
        wake.notify_all();
    }
    void configure(bool enabled, bool data, bool automatic) {
        std::lock_guard lock(mutex);
        try {
            require(!dir.empty(), "设备目录不可用");
            fs::create_directories(dir);
            if (!isId(id)) {
                uint8_t random[16];
                randomBytes(random, sizeof random);
                auto device = hex(random, sizeof random);
                storeFile(dir / "device", device);
                id = device;
            }
            const char s[]{char('0' + enabled), char('0' + data), char('0' + automatic)};
            storeFile(dir / "options", {s, 3});
            ui.message = enabled ? "正在发现附近设备" : "局域网共享已关闭";
            ui.enabled = enabled;
            ui.shareData = data;
            ui.autoSync = automatic;
        } catch (...) {
            ui.message = "无法保存局域网设置，请检查权限";
            ui.enabled = false;
        }
        cancelLocked();
    }
    void enqueue(char mode, std::string arg) {
        std::lock_guard lock(mutex);
        if (!ui.enabled || paused) {
            ui.message = "请先开启局域网共享";
            return;
        }
        if (ui.busy || job.mode) {
            ui.message = "正在处理另一项任务";
            return;
        }
        if (mode == '?' && !arg.empty() && !localAddress(arg)) {
            ui.message = "请输入有效的局域网 IPv4";
            return;
        }
        job = {mode, std::move(arg)};
        wake.notify_all();
    }
    void savePair(Session &channel, const std::string &ip, const std::string &name) {
        std::string bytes(reinterpret_cast<char *>(channel.pairingKey.data()), 32);
        storeFile(dir / ("peer-" + channel.peer), bytes + name + "\n" + ip);
        trust[channel.peer] = channel.pairingKey;
        auto &c = contacts[channel.peer];
        c.ip = ip;
        c.name = name;
        c.seen = Clock::now();
        c.next = c.seen + 2s;
    }
    void compare(Session &channel, const std::string &ip, const Checkpoint &check) {
        std::string name;
        {
            std::lock_guard lock(mutex);
            name = ui.name;
        }
        channel.send('N', name);
        auto other = safeName(channel.receive('N', 96, 6));
        {
            std::unique_lock lock(mutex);
            check();
            answer = 0;
            ui.pairingName = other;
            ui.pairingCode = channel.code;
            ui.message = "请在两台设备上确认相同的配对码";
            wake.wait_for(lock, 75s, [&] {
                check();
                return answer != 0;
            });
            ui.pairingCode.clear();
            ui.pairingName.clear();
            require(answer == 1, "配对已取消或超时");
            ui.message = "等待对方确认配对";
        }
        channel.send('Y');
        channel.receive('Y', 0, 80);
        std::lock_guard lock(mutex);
        check();
        savePair(channel, ip, other);
    }
    void run(Socket &socket, const std::string &ip, Job op, unsigned generation) {
        auto check = [&] {
            if (generation != revision.load())
                throw Cancelled{};
        };
        bool client = op.mode != 0;
        {
            std::lock_guard lock(mutex);
            check();
            ui.busy = true;
            ui.done = ui.total = 0;
            ui.message = "正在验证设备";
        }
        Session channel(socket, check);
        channel.mode = op.mode;
        channel.open(client, id, op.argument, [&](const std::string &peer) {
            std::lock_guard lock(mutex);
            check();
            auto it = trust.find(peer);
            require(it != trust.end(), "对方未配对");
            return it->second;
        });
        std::string result;
        if (channel.mode == 'P') {
            compare(channel, ip, check);
            result = "配对成功";
        } else {
            {
                std::lock_guard lock(mutex);
                check();
                auto &c = contacts.at(channel.peer);
                c.ip = ip;
                c.seen = Clock::now();
                c.next = c.seen + 30s;
                bool allowed = channel.mode == 'D' ? ui.shareData : ui.autoSync;
                if (!client && !allowed) {
                    channel.send('X');
                    throw std::runtime_error(channel.mode == 'D' ? "本机未允许共享游戏数据"
                                                                 : "本机未开启自动同步，已拒绝存档请求");
                }
                ui.message = channel.mode == 'D' ? "正在准备共享资源" : "正在同步存档";
            }
            if (client) {
                if (channel.next(0, 8).first != 'A')
                    throw std::runtime_error(channel.mode == 'D' ? "请让对方开启游戏数据共享"
                                                                 : "请让对方开启存档自动同步");
            } else
                channel.send('A');
            Progress progress = [&](const char *label, auto done, auto total) {
                check();
                std::lock_guard lock(mutex);
                ui.message = label;
                ui.done = done;
                ui.total = total;
            };
            if (channel.mode == 'D') {
                if (client)
                    receiveData(channel, locations, progress);
                else
                    serveData(channel, locations, dir, progress);
                result = client ? "游戏数据已校验并安装" : "游戏数据已发送";
            } else {
                Saves saves(locations, dir, id, progress);
                unsigned received, sent;
                if (client) {
                    received = pullSaves(channel, saves, progress);
                    sent = serveSaves(channel, saves, progress);
                    progress("等待对方确认同步", 0, 0);
                    channel.receive('K', 0);
                } else {
                    sent = serveSaves(channel, saves, progress);
                    received = pullSaves(channel, saves, progress);
                    channel.send('K');
                }
                result = received || sent ? "存档同步完成" : "存档已同步";
                if (received)
                    result += "，接收 " + std::to_string(received) + " 个存档";
                if (sent)
                    result += "，发送 " + std::to_string(sent) + " 个文件";
            }
        }
        std::lock_guard lock(mutex);
        check();
        // A long SD-card sync must not immediately trigger another full scan.
        if (channel.mode == 'S')
            contacts.at(channel.peer).next = Clock::now() + 30s;
        ui.message = result;
    }
    void advertise(Socket &udp, const std::string &ip, bool query) {
        std::string message(protocol);
        {
            std::lock_guard lock(mutex);
            message += query ? '?' : '!';
            message += id;
            message += ui.autoSync ? '1' : '0';
            message += ui.name;
        }
        udp.sendProbe(ip, message);
    }
    void listenUdp(Socket &udp) {
        for (int i = 0; i < 16; ++i) {
            std::string ip;
            auto s = udp.probe(ip);
            if (s.empty())
                return;
            if (!s.starts_with(protocol) || s.size() <= 43 || (s[9] != '?' && s[9] != '!'))
                continue;
            auto peer = s.substr(10, 32);
            if (!isId(peer) || peer == id)
                continue;
            {
                std::lock_guard lock(mutex);
                if (contacts.size() >= 64 && !contacts.contains(peer))
                    continue;
                auto &c = contacts[peer];
                if (!trust.contains(peer))
                    c.name = safeName(s.substr(43));
                c.ip = ip;
                c.seen = Clock::now();
                c.automatic = s[42] == '1';
            }
            if (s[9] == '?')
                advertise(udp, ip, false);
        }
    }
    void loop() {
        Network net;
        auto tcp = Socket::bindPort(false, bindIp), udp = Socket::bindPort(true, bindIp);
        {
            std::lock_guard lock(mutex);
            ui.address = bindIp == "0.0.0.0" ? Network::address() : bindIp;
            ui.message = "正在发现附近设备";
        }
        Clock::time_point ping{};
        for (;;) {
            Job op;
            unsigned gen;
            {
                std::unique_lock lock(mutex);
                wake.wait_for(lock, 85ms, [&] { return paused || stopped || !ui.enabled || job.mode; });
                if (paused || stopped || !ui.enabled)
                    return;
                gen = revision;
                op = std::exchange(job, Job{});
            }
            auto now = Clock::now();
            if (now >= ping || op.mode == '?') {
                ping = now + 8s;
                advertise(udp, op.argument.empty() || op.mode != '?' ? "" : op.argument, true);
                std::vector<std::string> known;
                {
                    std::lock_guard lock(mutex);
                    if (op.mode == '?')
                        ui.message = "正在搜索设备";
                    for (const auto &[pid, c] : contacts)
                        if (trust.contains(pid) && !c.ip.empty())
                            known.push_back(c.ip);
                }
                for (const auto &ip : known)
                    try {
                        advertise(udp, ip, true);
                    } catch (...) {
                    }
                if (op.mode == '?')
                    op = {};
            }
            listenUdp(udp);
            std::string ip;
            try {
                auto socket = op.mode ? Socket{} : tcp.acceptOne(ip);
                if (socket)
                    run(socket, ip, {}, gen);
                else {
                    {
                        std::lock_guard lock(mutex);
                        for (auto it = contacts.begin(); it != contacts.end();) {
                            auto &[pid, c] = *it;
                            if (!trust.contains(pid) && now - c.seen > 35s) {
                                it = contacts.erase(it);
                                continue;
                            }
                            if (!op.mode && ui.autoSync && c.automatic && trust.contains(pid) && id < pid &&
                                now - c.seen < 25s && now >= c.next) {
                                op = {'S', pid};
                                c.next = now + 30s;
                            }
                            ++it;
                        }
                        if (!op.mode)
                            continue;
                        auto it = contacts.find(op.argument);
                        require(it != contacts.end() && !it->second.ip.empty(), "设备不在线，请重新搜索");
                        require(op.mode == 'P' || trust.contains(op.argument), "请先配对");
                        ip = it->second.ip;
                        ui.busy = true;
                        ui.done = ui.total = 0;
                        ui.message = "正在连接设备";
                    }
                    auto client = Socket::connectTo(
                        ip,
                        [&] {
                            if (revision != gen)
                                throw Cancelled{};
                        },
                        bindIp);
                    run(client, ip, op, gen);
                }
            } catch (const Cancelled &) {
                std::lock_guard lock(mutex);
                ui.message = "任务已取消";
            } catch (const fs::filesystem_error &) {
                std::lock_guard lock(mutex);
                ui.message = "文件访问失败，请检查可用空间和存储权限";
            } catch (const std::exception &e) {
                std::lock_guard lock(mutex);
                ui.message = e.what();
            }
            std::lock_guard lock(mutex);
            ui.busy = false;
            ui.pairingCode.clear();
            ui.pairingName.clear();
        }
    }
    void worker() {
        std::unique_lock lock(mutex);
        while (!stopped) {
            wake.wait(lock, [&] { return stopped || (!paused && ui.enabled); });
            if (stopped)
                return;
            active = true;
            lock.unlock();
            try {
                loop();
            } catch (const std::exception &e) {
                lock.lock();
                ui.message = e.what();
                lock.unlock();
            }
            lock.lock();
            active = false;
            wake.notify_all();
            if (!paused && !stopped && ui.enabled)
                wake.wait_for(lock, 4s);
        }
    }
};
Service::Service(DataLocations l, fs::path dir, std::string name)
    : impl_(std::make_unique<Impl>(std::move(l), std::move(dir), std::move(name), "0.0.0.0")) {}
#ifdef PAL4_LAN_TESTING
Service::Service(DataLocations l, fs::path dir, std::string name, std::string ip)
    : impl_(std::make_unique<Impl>(std::move(l), std::move(dir), std::move(name), std::move(ip))) {}
#endif
Service::~Service() = default;
State Service::state() const {
    auto &p = *impl_;
    std::lock_guard lock(p.mutex);
    auto result = p.ui;
    for (const auto &[id, c] : p.contacts)
        result.peers.push_back({id, c.name, c.ip, p.trust.contains(id)});
    return result;
}
void Service::configure(bool enabled, bool share, bool automatic) {
    impl_->configure(enabled, share, automatic);
}
void Service::discover(std::string ip) { impl_->enqueue('?', std::move(ip)); }
void Service::pair(std::string id) { impl_->enqueue('P', std::move(id)); }
void Service::confirm(bool accept, std::string_view displayedCode) {
    auto &p = *impl_;
    std::lock_guard lock(p.mutex);
    if (!displayedCode.empty() && p.ui.pairingCode == displayedCode && !p.answer) {
        p.answer = accept ? 1 : -1;
        p.wake.notify_all();
    }
}
void Service::forget(std::string peer) {
    auto &p = *impl_;
    std::lock_guard lock(p.mutex);
    if (!p.trust.contains(peer))
        return;
    try {
        fs::remove(p.dir / ("peer-" + peer));
        p.trust.erase(peer);
        p.contacts.erase(peer);
        p.cancelLocked();
        p.ui.message = "已解除配对";
    } catch (...) {
        p.ui.message = "无法移除配对记录";
    }
}
void Service::fetchData(std::string id) { impl_->enqueue('D', std::move(id)); }
void Service::sync(std::string id) { impl_->enqueue('S', std::move(id)); }
void Service::cancel() {
    std::lock_guard lock(impl_->mutex);
    impl_->cancelLocked();
}
void Service::pause() {
    auto &p = *impl_;
    std::unique_lock lock(p.mutex);
    p.paused = true;
    p.cancelLocked();
    p.wake.wait(lock, [&] { return !p.active; });
}
void Service::resume() {
    auto &p = *impl_;
    std::lock_guard lock(p.mutex);
    p.paused = false;
    for (auto &[_, c] : p.contacts)
        c.next = {};
    p.wake.notify_all();
}
} // namespace pal4::launcher::lan
