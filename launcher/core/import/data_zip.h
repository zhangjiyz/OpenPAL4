#pragma once
#include <array>
#include <cstdint>
#include <istream>
#include <stdexcept>
#include <string>
#include <vector>

namespace pal4::launcher::data_detail {
// The maker writes STORED entries with sizes in the local headers. A URI
// need not support seeking, including when the directory offset is ZIP64.
class StoredZip {
    using U64 = std::uint64_t;
    using U32 = std::uint32_t;
    struct Record {
        std::string name;
        U64 offset, size;
        U32 crc;
    };
    std::istream &input;
    std::vector<Record> records;
    U64 position{}, remaining{};
    U32 crc{};
    static void Require(bool ok) {
        if (!ok)
            throw std::runtime_error("数据包的 ZIP 结构、大小或校验码不正确");
    }
    void Read(void *to, std::size_t n) {
        if (n && !input.read(static_cast<char *>(to), static_cast<std::streamsize>(n)))
            throw std::runtime_error("数据包读取失败或文件不完整");
        position += n;
    }
    std::string Text(unsigned n) {
        std::string s(n, '\0');
        Read(s.data(), n);
        return s;
    }
    static U64 Little(const char *bytes, int n) {
        U64 value = 0;
        while (n)
            value = (value << 8) | static_cast<unsigned char>(bytes[--n]);
        return value;
    }
    U64 Number(int n) {
        char b[8];
        Read(b, n);
        return Little(b, n);
    }
    Record Header(bool central) {
        const auto start = position;
        const auto signature = Number(4);
        if (start == 0 && signature == 0x1a545352u) // RST\x1a
            throw std::runtime_error("选中的是原版 .cpk 文件，不能单独导入。请使用打包器制作完整的 .pal4data 数据包。");
        Require(signature == (central ? 0x02014b50u : 0x04034b50u));
        if (central)
            Number(2);
        Number(2);
        Require((Number(2) & ~0x800ull) == 0 && Number(2) == 0); // UTF-8 only; no descriptor/encryption
        Number(4);
        const auto check = static_cast<U32>(Number(4));
        U64 compressed = Number(4), size = Number(4);
        const auto nameLength = unsigned(Number(2)), extraLength = unsigned(Number(2));
        Require(nameLength > 0 && nameLength <= 1024);
        unsigned comment = 0;
        U64 offset = start;
        if (central) {
            comment = unsigned(Number(2));
            Require(Number(2) == 0);
            Number(2);
            Number(4);
            offset = Number(4);
        }
        auto name = Text(nameLength);
        auto extra = Text(extraLength);
        bool zip64 = false;
        for (std::size_t i = 0; i < extra.size();) {
            Require(extra.size() - i >= 4);
            const auto id = Little(extra.data() + i, 2), length = Little(extra.data() + i + 2, 2);
            i += 4;
            Require(length <= extra.size() - i);
            const auto end = i + length;
            if (id == 1) {
                Require(!zip64);
                zip64 = true;
                auto extend = [&](U64 &field) {
                    if (field != 0xffffffffu)
                        return;
                    Require(end - i >= 8);
                    field = Little(extra.data() + i, 8);
                    i += 8;
                };
                extend(size);
                extend(compressed);
                if (central)
                    extend(offset);
            }
            i = end;
        }
        Require(zip64 ||
                (size != 0xffffffffu && compressed != 0xffffffffu && (!central || offset != 0xffffffffu)));
        Require(size == compressed);
        if (comment)
            Text(comment);
        return {std::move(name), offset, size, check};
    }
    void EndMember() const {
        Require(remaining == 0);
        if (!records.empty() && ~crc != records.back().crc)
            throw std::runtime_error("CRC 校验失败：" + records.back().name + "，请重新传输或打包");
    }

  public:
    explicit StoredZip(std::istream &stream) : input(stream) {}
    const std::string &Next() {
        EndMember();
        records.push_back(Header(false));
        remaining = records.back().size;
        crc = 0xffffffffu;
        return records.back().name;
    }
    U64 Size() const { return remaining; }
    void Payload(char *data, std::size_t count) {
        Require(count <= remaining);
        Read(data, count);
        remaining -= count;
        static constexpr auto table = [] {
            std::array<U32, 256> c{};
            for (U32 i = 0; i < 256; ++i) {
                auto v = i;
                for (int k = 0; k < 8; ++k)
                    v = (v >> 1) ^ ((v & 1) ? 0xedb88320u : 0);
                c[i] = v;
            }
            return c;
        }();
        for (std::size_t i = 0; i < count; ++i)
            crc = table[(crc ^ static_cast<unsigned char>(data[i])) & 255] ^ (crc >> 8);
    }
    void Finish() {
        EndMember();
        const auto start = position;
        for (const auto &record : records) {
            const auto copy = Header(true);
            Require(record.name == copy.name && record.offset == copy.offset && record.size == copy.size &&
                    record.crc == copy.crc);
        }
        const auto length = position - start, tail = position;
        auto signature = Number(4);
        const bool zip64 = signature == 0x06064b50;
        if (zip64) {
            Require(Number(8) == 44);
            Number(4);
            Require(Number(8) == 0 && Number(8) == records.size() && Number(8) == records.size() &&
                    Number(8) == length && Number(8) == start);
            Require(Number(4) == 0x07064b50 && Number(4) == 0 && Number(8) == tail && Number(4) == 1);
            signature = Number(4);
        }
        Require(signature == 0x06054b50 && Number(4) == 0 && Number(2) == records.size() &&
                Number(2) == records.size());
        const auto matches = [&](U64 field) {
            auto v = Number(4);
            return v == field || (zip64 && v == 0xffffffffu);
        };
        Require(matches(length) && matches(start));
        Text(unsigned(Number(2)));
        Require(input.peek() == std::char_traits<char>::eof() && !input.bad());
    }
};
} // namespace pal4::launcher::data_detail
