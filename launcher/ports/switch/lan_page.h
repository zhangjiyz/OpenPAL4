#pragma once
#include "lan_navigation.h"
#include "screen.h"
#include <array>

namespace pal4::switch_game {
class LanPage {
    static constexpr HitBox previous{86, 208, 150, 64}, next{1044, 208, 150, 64};
    std::unique_ptr<lan::Service> service;
    lan::State state;
    int focus{};
    std::string selected, error, shownCode, shownName, forgetKey, forgetName;
    bool busy{}, modal{};
    const lan::Peer *Peer() const {
        return state.peers.empty() ? nullptr : &state.peers[LanPeerIndex(state, selected)];
    }
    void Address() {
        SwkbdConfig keyboard{};
        if (R_FAILED(swkbdCreate(&keyboard, 0))) {
            error = "无法打开系统键盘，请使用自动发现";
            return;
        }
        swkbdConfigMakePresetDefault(&keyboard);
        swkbdConfigSetGuideText(&keyboard, "输入对方的 IPv4 地址");
        swkbdConfigSetStringLenMax(&keyboard, 15);
        char ip[64]{};
        const auto result = swkbdShow(&keyboard, ip, sizeof(ip));
        swkbdClose(&keyboard);
        if (R_SUCCEEDED(result) && *ip)
            service->discover(ip);
    }
    void Execute(LanAction action, const lan::Peer *peer) {
        if (!service || !LanAvailable(action, state.enabled, peer))
            return;
        error.clear();
        switch (action) {
        case LanAction::enable:
            service->configure(!state.enabled, state.shareData, state.autoSync);
            break;
        case LanAction::share:
            service->configure(true, !state.shareData, state.autoSync);
            break;
        case LanAction::automatic:
            service->configure(true, state.shareData, !state.autoSync);
            break;
        case LanAction::discover:
            service->discover();
            break;
        case LanAction::address:
            Address();
            break;
        case LanAction::pair:
            service->pair(peer->id);
            break;
        case LanAction::fetch:
            service->fetchData(peer->id);
            busy = true;
            break;
        case LanAction::sync:
            service->sync(peer->id);
            break;
        case LanAction::forget:
            forgetKey = peer->id;
            forgetName = peer->name;
            break;
        }
    }

  public:
    LanPage(bool network, const launcher::DataLocations &paths) {
        if (!network) {
            error = "网络不可用，请检查主机网络后重启启动器";
            return;
        }
        try {
            service =
                std::make_unique<lan::Service>(paths, "sdmc:/switch/pal4-vulkan/lan", "Nintendo Switch");
        } catch (const std::exception &e) {
            error = e.what();
        }
    }
    void Pause() {
        if (service)
            service->pause();
    }
    void Resume() {
        if (service)
            service->resume();
    }
    bool Poll() {
        if (!service)
            return false;
        state = service->state();
        const bool completed = busy && !state.busy;
        busy = state.busy;
        return completed;
    }
    bool Pairing() const { return !state.pairingCode.empty(); }
    bool Busy() const { return state.busy; }
    bool Modal() const { return Pairing() || !forgetKey.empty(); }
    // Only accept actions for a peer or code that was already presented.
    bool Input(std::uint64_t keys, std::optional<Tap> tap) {
        const auto hit = [&](HitBox box) { return !keys && tap && Contains(box, *tap); };
        const bool back = (keys & HidNpadButton_B) || hit(Back);
        const bool accept = (keys & HidNpadButton_A) || hit(Accept);
        try {
            if (Modal() || modal) {
                if (!modal || shownCode != state.pairingCode || shownName != state.pairingName)
                    return false;
                if (back || accept) {
                    if (Pairing())
                        service->confirm(!back, shownCode);
                    else if (!back && !forgetKey.empty())
                        service->forget(forgetKey);
                    forgetKey.clear();
                }
                return false;
            }
            if (back) {
                if (!state.busy)
                    return true;
                service->cancel();
                return false;
            }
            if (state.busy)
                return false;
            const int step =
                bool((keys & HidNpadButton_R) || hit(next)) - bool((keys & HidNpadButton_L) || hit(previous));
            if (step && !state.peers.empty()) {
                const auto count = int(state.peers.size());
                selected = state.peers[(LanPeerIndex(state, selected) + step + count) % count].id;
                return false;
            }
            const int dx = bool(keys & HidNpadButton_AnyRight) - bool(keys & HidNpadButton_AnyLeft);
            const int dy = bool(keys & HidNpadButton_AnyDown) - bool(keys & HidNpadButton_AnyUp);
            if (dx || dy) {
                focus = LanStep(focus, dx, dy);
                return false;
            }
            bool activate = (keys & HidNpadButton_A) != 0;
            for (int i = 0; i < 9; ++i)
                if (hit(LanBox(i))) {
                    focus = i;
                    activate = true;
                }
            const auto peer = Peer();
            if (activate && (!peer || selected == peer->id))
                Execute(LanAction(focus), peer);
        } catch (const std::exception &e) {
            error = e.what();
        }
        return false;
    }
    void Draw(Screen &s) {
        modal = Modal();
        shownCode = state.pairingCode;
        shownName = state.pairingName;
        const auto &p = s.colors;
        auto center = [&](HitBox b, std::string_view label, int size, unsigned ink) {
            const int width = std::min(b.w, s.measure(label, size));
            s.text(b.x + (b.w - width) / 2, b.y + (b.h - size) / 2 - 1, label, size, ink, b.w);
        };
        if (modal) {
            s.box({174, 163, 932, 423}, p.panel, p.border);
            center({194, 194, 892, 46}, Pairing() ? "确认配对" : "取消配对？", 32, p.text);
            center({224, 253, 832, 42}, Pairing() ? shownName : forgetName, 25, p.accent);
            if (Pairing()) {
                for (int i = 0; i < 6 && i < int(shownCode.size()); ++i) {
                    const auto b = LanDigit(i);
                    s.box(b, p.background, p.border);
                    center(b, std::string_view(shownCode).substr(i, 1), 48, p.text);
                }
                center({190, 439, 900, 44}, "请核对另一台设备上的六位号码。", 23, p.text);
                center({190, 486, 900, 44}, "号码相同且信任对方时，在两台设备上分别确认。", 21, p.muted);
            } else {
                center({190, 339, 900, 65}, "取消后，需重新配对才能传输游戏数据或同步存档。", 23, p.muted);
            }
            s.button(Accept, Pairing() ? "A  号码一致，确认" : "A  取消配对", Pairing());
            s.button(Back, Pairing() ? "B  拒绝" : "B  返回");
            return;
        }
        s.text(72, 143, "局域网共享", 30, p.text);
        const auto local =
            "本机    " + state.name + (state.address.empty() ? "" : "    ·    " + state.address);
        s.text(1208 - std::min(810, s.measure(local, 21)), 150, local, 21, p.muted, 810);
        const auto peer = Peer();
        selected = peer ? peer->id : "";
        s.box({72, 191, 1136, 98}, p.panel, p.border);
        const bool multiple = state.peers.size() > 1 && !state.busy;
        for (auto b : {previous, next}) {
            s.box(b, p.background, p.border);
            center(b, b.x < 640 ? "L  上一台" : "R  下一台", 20, multiple ? p.accent : p.muted);
        }
        if (peer) {
            const auto index = std::to_string(LanPeerIndex(state, selected) + 1) + " / " +
                               std::to_string(state.peers.size());
            s.text(264, 206, peer->name, 25, p.text, 560);
            s.text(264, 246, peer->address + "     ·     " + index, 20, p.muted, 560);
            const HitBox badge{842, 218, 160, 44};
            s.box(badge, p.background, peer->paired ? p.accent : p.border);
            center(badge, peer->paired ? "已配对" : "未配对", 20, peer->paired ? p.accent : p.muted);
        } else {
            center({248, 202, 784, 74},
                   state.enabled ? "暂无设备，请在对方开启共享后选择「发现设备」。"
                                 : "打开局域网共享，发现同一网络内的设备。",
                   22, p.muted);
        }
        constexpr std::array<const char *, 3> groups{"本机设置", "设备连接", "数据传输"};
        constexpr std::array<const char *, 9> labels{"局域网共享",   "共享游戏数据", "自动同步存档",
                                                     "发现设备",     "输入 IP 地址", "发起配对",
                                                     "下载游戏数据", "立即同步存档", "取消配对"};
        const std::array<bool, 3> toggles{state.enabled, state.shareData, state.autoSync};
        for (int i = 0; i < 9; ++i) {
            const auto b = LanBox(i);
            if (i % 3 == 0)
                s.text(76, b.y + 19, groups[i / 3], 21, p.muted);
            const bool active = !state.busy && service && LanAvailable(LanAction(i), state.enabled, peer);
            const bool focused = !state.busy && focus == i;
            const bool primary = focused && active;
            const unsigned ink = !active                       ? p.muted
                                 : primary                     ? p.onPrimary
                                 : i == int(LanAction::forget) ? p.warning
                                                               : p.text;
            s.box(b, primary ? p.primary : p.panel, focused ? p.accent : p.border, focused ? 4 : 2);
            if (i < 3) {
                s.text(b.x + 20, b.y + 19, labels[i], 22, ink);
                const int x = b.x + b.w - 80, y = b.y + 16;
                const bool on = toggles[i];
                s.rounded({x, y, 58, 30}, primary ? p.onPrimary : on && active ? p.primary : p.border, 15);
                s.rounded({x + (on ? 32 : 4), y + 4, 22, 22},
                          primary        ? p.primary
                          : on && active ? p.onPrimary
                                         : p.panel,
                          11);
            } else
                center(b, labels[i], 22, ink);
        }
        const bool showError = !state.busy && !error.empty();
        const auto &message = showError ? error : state.message;
        s.box({72, 526, 1136, 87}, p.panel, p.border);
        if (state.busy) {
            const int percent = LanPercent(state.done, state.total);
            s.text(96, 544, message.empty() ? "正在处理局域网任务" : message, 21, p.text, 966, 1);
            center({1074, 535, 110, 40}, percent < 0 ? "进行中" : std::to_string(percent) + "%", 22, p.accent);
            s.rounded(LanTrack, p.border, 5);
            if (percent < 0)
                s.rounded(LanWaitingSegment(armTicksToNs(armGetSystemTick()) / 1000000), p.accent, 5);
            else if (percent)
                s.rounded({LanTrack.x, LanTrack.y, LanTrack.w * percent / 100, LanTrack.h}, p.accent, 5);
        } else {
            s.text(96, 544,
                   message.empty() ? "双方都需停留在启动器。下载前，请在对方打开「共享游戏数据」。" : message,
                   21, showError ? p.warning : p.text, 1088, 2);
        }
        s.text(72, 646, "方向键选择    A 确认    L / R 切换设备", 22, p.muted);
        s.button(Back, state.busy ? "B  取消任务" : "B  返回");
    }
};
} // namespace pal4::switch_game
