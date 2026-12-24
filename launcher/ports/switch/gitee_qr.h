#pragma once
#include "launcher/ui/home.h"
#include <string_view>

namespace pal4::switch_game {
// Offline OpenCV QRCodeEncoder, byte mode, level M, v3. Bit 0 is leftmost.
// Keep a four-module white margin on every side when drawing.
static_assert(std::string_view(ui::gitee) == "https://gitee.com/betesla/OpenPAL4",
              "Regenerate the offline QR for the new Gitee project URL");
inline constexpr unsigned giteeQr[29] = {
    0x1fd8ef7fu, 0x10412541u, 0x175d0c5du, 0x1742c95du, 0x1749585du, 0x104da641u,
    0x1fd5557fu, 0x00038700u, 0x1a5fa4edu, 0x11fce38au, 0x0c222957u, 0x10fc07adu,
    0x0627d576u, 0x1c48c89cu, 0x1c2f3850u, 0x09e9cb9eu, 0x0b36c17bu, 0x0e925412u,
    0x05b3ff61u, 0x05ee7994u, 0x07f773efu, 0x1f118300u, 0x0b5a517fu, 0x03196941u,
    0x0df38e5du, 0x13bb2d5du, 0x14957b5du, 0x0ad14c41u, 0x087cd37fu,
};
} // namespace pal4::switch_game
