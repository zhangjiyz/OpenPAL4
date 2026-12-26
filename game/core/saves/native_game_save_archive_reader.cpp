#include "core/saves/native_game_save_archive_reader.h"
#include <cstring>
#include <limits>
#include <stdexcept>
namespace pal4 {
namespace {
constexpr std::uint32_t kStreamHandle = 1u;
constexpr std::uint32_t kTextStorage = 0x1000u;
}
void NativeGameSaveArchiveReader::Close() noexcept {
    file_.close();
    file_.clear();
    position_ = size_ = 0u;
    text_storage_.clear();
}
bool NativeGameSaveArchiveReader::OpenSlot(const std::filesystem::path& root, std::int32_t slot) {
    return OpenFile(root / "save" / (std::to_string(slot) + ".dat"));
}
bool NativeGameSaveArchiveReader::OpenFile(const std::filesystem::path& path) {
    Close();
    last_error_.clear();
    file_.open(path, std::ios::binary | std::ios::ate);
    if (!file_) { last_error_ = "cannot open save file"; return false; }
    const auto end = file_.tellg();
    if (end < 0 || static_cast<std::uint64_t>(end) < sizeof(std::int32_t) + sizeof(GameSaveHeader) ||
        static_cast<std::uint64_t>(end) > std::numeric_limits<std::uint32_t>::max()) {
        last_error_ = "invalid save file size";
        Close();
        return false;
    }
    size_ = static_cast<std::uint64_t>(end);
    return Seek(0u);
}
bool NativeGameSaveArchiveReader::Seek(std::uint64_t position) {
    if (!file_.is_open() || position > size_) { last_error_ = "save seek out of range"; return false; }
    file_.clear();
    file_.seekg(static_cast<std::streamoff>(position));
    if (!file_) { last_error_ = "save seek failed"; return false; }
    position_ = position;
    return true;
}
bool NativeGameSaveArchiveReader::ReadBytes(std::span<std::byte> bytes) {
    if (!file_.is_open() || bytes.size() > std::numeric_limits<std::uint32_t>::max()) {
        last_error_ = "save stream is not readable";
        return false;
    }
    ArchiveStreamAdapter adapter(*this);
    ArchiveStreamAdapterState stream{};
    adapter.Construct(stream, kStreamHandle, 1u);
    if (!adapter.Read(stream, bytes.data(), static_cast<std::uint32_t>(bytes.size()))) {
        last_error_ = "save stream is truncated";
        return false;
    }
    return true;
}
std::optional<std::string> NativeGameSaveArchiveReader::ReadMarker() {
    const auto start = position_;
    std::int32_t length = 0;
    if (!ReadBytes(std::as_writable_bytes(std::span(&length, 1u)))) return std::nullopt;
    if (length < 0 || static_cast<std::uint64_t>(length) > Remaining()) {
        (void)Seek(start);
        last_error_ = "invalid save marker length";
        return std::nullopt;
    }
    if (!Seek(start)) return std::nullopt;
    try {
        ArchiveStreamAdapter adapter(*this);
        ArchiveStreamAdapterState stream{};
        adapter.Construct(stream, kStreamHandle, 1u);
        ArchiveTextReader reader(adapter, *this);
        StringBufferState text{};
        if (!reader.Read(stream, text)) { last_error_ = "cannot read save marker"; return std::nullopt; }
        if(!text.data)return std::string{};
        if(text.data!=kTextStorage+1u || text.length+1ull>=text_storage_.size())
            throw std::out_of_range("save marker result token");
        return std::string(text_storage_.data()+1u,text.length);
    } catch (const std::exception& error) {
        last_error_ = error.what();
        return std::nullopt;
    }
}
bool NativeGameSaveArchiveReader::ReadHeader(GameSaveHeader& header) {
    GameSaveHeader next;
    if (!ReadBytes(std::as_writable_bytes(std::span(&next, 1u)))) {
        last_error_ = "cannot read save header";
        return false;
    }
    header = next;
    return true;
}
bool NativeGameSaveArchiveReader::ReadPrefix(const PrefixParser& parse, std::string_view error) {
    if (!file_.is_open()) { last_error_ = "save stream is not readable"; return false; }
    if (!parse) throw std::invalid_argument("PAL4 missing archive prefix parser");
    const auto start = position_;
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(Remaining()));
    if (!ReadBytes(std::as_writable_bytes(std::span(bytes)))) {
        (void)Seek(start);
        return false;
    }
    std::size_t consumed = 0u;
    bool parsed = false;
    try { parsed = parse(bytes, consumed); }
    catch (...) { (void)Seek(start); throw; }
    if (!parsed || consumed == 0u || consumed > bytes.size()) {
        (void)Seek(start);
        last_error_ = error;
        return false;
    }
    if (!Seek(start + consumed)) return false;
    last_error_.clear();
    return true;
}
bool NativeGameSaveArchiveReader::ReadConfig(BinaryXmlConfig& config) {
    BinaryXmlConfig next;
    if (!ReadPrefix([&](auto bytes, auto& consumed) {
            return next.ParsePrefix(bytes, consumed);
        }, "invalid save XML")) return false;
    config = std::move(next);
    return true;
}
std::uint32_t NativeGameSaveArchiveReader::InvokeVirtual(
    const std::uint32_t stream, const std::uint32_t slot_offset,
    const std::uintptr_t buffer, const std::uint32_t bytes) {
    if (stream != kStreamHandle || slot_offset != 12u ||
        position_ > size_ || bytes > size_ - position_)
        return 0u;
    if (bytes != 0u) {
        file_.read(reinterpret_cast<char*>(buffer), bytes);
        if (!file_) return 0u;
    }
    position_ += bytes;
    return 1u;
}

bool NativeGameSaveArchiveReader::AllocateText(
    StringBufferState& text, const std::uint32_t length, std::uint8_t) {
    if (length == 0u) {
        SetErrorFlag(text, 0u);
        return false;
    }
    Reallocate(text, length);
    return true;
}

void NativeGameSaveArchiveReader::SetErrorFlag(
    StringBufferState& text, std::uint8_t) {
    text = {};
    text_storage_.clear();
}

void NativeGameSaveArchiveReader::Reallocate(
    StringBufferState& text, const std::uint32_t length) {
    text_storage_.assign(static_cast<std::size_t>(length) + 2u, '\0');
    text.data = kTextStorage+1u;
    text.capacity = length;
}

void NativeGameSaveArchiveReader::SetTextSize(
    StringBufferState& text, const std::uint32_t length) {
    text.length = length;
    WriteByte(text.data + length, 0u);
}

std::uint8_t NativeGameSaveArchiveReader::ReadByte(
    const std::uint32_t address) {
    const auto base = kTextStorage;
    if (address < base || address - base >= text_storage_.size())
        throw std::out_of_range("save text read");
    return static_cast<std::uint8_t>(text_storage_[address - base]);
}

void NativeGameSaveArchiveReader::WriteByte(
    const std::uint32_t address, const std::uint8_t value) {
    const auto base = kTextStorage;
    if (address < base || address - base >= text_storage_.size())
        throw std::out_of_range("save text write");
    text_storage_[address - base] = static_cast<char>(value);
}

void NativeGameSaveArchiveReader::Copy(
    const std::uint32_t destination, const char* source,
    const std::uint32_t length) {
    const auto base = kTextStorage;
    if (destination < base || destination - base > text_storage_.size() ||
        length > text_storage_.size() - (destination - base))
        throw std::out_of_range("save text copy");
    std::memcpy(text_storage_.data()+(destination-base), source, length);
}

}  // namespace pal4
