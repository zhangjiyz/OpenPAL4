#pragma once
#include "launcher_tap.h"
#include "launcher/core/lan/service.h"
#include <algorithm>

namespace pal4::switch_game {
namespace lan = launcher::lan;
enum class LanAction { enable, share, automatic, discover, address, pair, fetch, sync, forget };
constexpr HitBox LanBox(int index) {
    return {212 + index % 3 * 336, 302 + index / 3 * 74, 324, 62};
}
constexpr HitBox LanDigit(int index) {
    return {347 + index * 96 + (index >= 3 ? 24 : 0), 315, 82, 96};
}
constexpr int LanPercent(std::uint64_t done, std::uint64_t total) {
    return total ? int(100.0 * std::min(done, total) / total) : -1;
}
inline constexpr HitBox LanTrack{96, 583, 1088, 10};
constexpr HitBox LanWaitingSegment(std::uint64_t milliseconds) {
    // Reflect at both ends, keeping the entire segment visible even between phases.
    constexpr int travelMs = 1800, width = LanTrack.w / 4;
    const int phase = int(milliseconds % (2 * travelMs));
    const int offset = (LanTrack.w - width) * std::min(phase, 2 * travelMs - phase) / travelMs;
    return {LanTrack.x + offset, LanTrack.y, width, LanTrack.h};
}
constexpr int LanStep(int index, int dx, int dy) {
    return (index / 3 + dy + 3) % 3 * 3 + (index % 3 + dx + 3) % 3;
}
constexpr bool LanAvailable(LanAction action, bool enabled, const lan::Peer *peer) {
    if (action == LanAction::enable)
        return true;
    if (!enabled)
        return false;
    if (action == LanAction::pair)
        return peer && !peer->paired;
    if (action >= LanAction::fetch)
        return peer && peer->paired;
    return true;
}
inline int LanPeerIndex(const lan::State &state, const std::string &key) {
    auto it = std::find_if(state.peers.begin(), state.peers.end(),
                           [&](const auto &peer) { return peer.id == key; });
    return it == state.peers.end() ? 0 : int(it - state.peers.begin());
}
} // namespace pal4::switch_game
