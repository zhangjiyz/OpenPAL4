#pragma once

#include <cstdint>
#include <functional>

namespace pal4::launcher::lan {
// Bytes within the named phase, not an estimate of the whole session. A zero
// total denotes an indeterminate phase (e.g. the peer is committing its files).
using Progress = std::function<void(const char *, std::uint64_t, std::uint64_t)>;
} // namespace pal4::launcher::lan
