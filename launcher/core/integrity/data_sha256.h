#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <string>
#ifdef __SWITCH__
#include <switch.h>
#endif

namespace pal4::launcher {
// One incremental digest per member. Use libnx's hardware implementation on
// Switch; the portable FIPS 180-4 path does not depend on a TLS provider.
class DataSha256 {
    using Word = std::uint32_t;
#ifdef __SWITCH__
    Sha256Context context{};
#else
    std::array<Word, 8> state{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                              0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::uint64_t bytes{};
    unsigned char pending[64]{};
    void Block(const unsigned char *block) {
        static constexpr Word K[64]{
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        Word w[64]{};
        for (int i = 0; i < 16; ++i)
            for (int j = 0; j < 4; ++j)
                w[i] = (w[i] << 8) | block[i * 4 + j];
        for (int i = 16; i < 64; ++i) {
            const auto x = w[i - 15], y = w[i - 2];
            w[i] = w[i - 16] + (std::rotr(x, 7) ^ std::rotr(x, 18) ^ (x >> 3)) + w[i - 7] +
                   (std::rotr(y, 17) ^ std::rotr(y, 19) ^ (y >> 10));
        }
        auto [a, b, c, d, e, f, g, h] = state;
        for (int i = 0; i < 64; ++i) {
            const Word first = h + (std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25)) +
                               ((e & f) ^ (~e & g)) + K[i] + w[i];
            const Word second =
                (std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            h = g;
            g = f;
            f = e;
            e = d + first;
            d = c;
            c = b;
            b = a;
            a = first + second;
        }
        state[0] += a;
        state[1] += b;
        state[2] += c;
        state[3] += d;
        state[4] += e;
        state[5] += f;
        state[6] += g;
        state[7] += h;
    }
#endif
  public:
    DataSha256() {
#ifdef __SWITCH__
        sha256ContextCreate(&context);
#endif
    }
    void Update(const void *input, std::size_t size) {
        if (!size)
            return;
#ifdef __SWITCH__
        sha256ContextUpdate(&context, input, size);
#else
        auto *p = static_cast<const unsigned char *>(input);
        const auto used = std::size_t(bytes % 64);
        bytes += size;
        if (used) {
            auto part = std::min(64 - used, size);
            std::memcpy(pending + used, p, part);
            if (used + part < 64)
                return;
            Block(pending);
            p += part;
            size -= part;
        }
        while (size >= 64) {
            Block(p);
            p += 64;
            size -= 64;
        }
        if (size)
            std::memcpy(pending, p, size);
#endif
    }
    std::string Finish() {
        unsigned char digest[32];
#ifdef __SWITCH__
        sha256ContextGetHash(&context, digest);
#else
        auto used = std::size_t(bytes % 64);
        pending[used++] = 0x80;
        std::memset(pending + used, 0, 64 - used);
        if (used > 56) {
            Block(pending);
            std::memset(pending, 0, 56);
        }
        for (int i = 0; i < 8; ++i)
            pending[63 - i] = static_cast<unsigned char>((bytes * 8) >> (8 * i));
        Block(pending);
        for (int i = 0; i < 32; ++i)
            digest[i] = static_cast<unsigned char>(state[i / 4] >> (24 - 8 * (i % 4)));
#endif
        constexpr char hex[] = "0123456789abcdef";
        std::string result;
        result.reserve(64);
        for (auto byte : digest) {
            result += hex[byte >> 4];
            result += hex[byte & 15];
        }
        return result;
    }
};
} // namespace pal4::launcher
