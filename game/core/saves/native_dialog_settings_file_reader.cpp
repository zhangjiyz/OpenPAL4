#include "core/saves/native_dialog_settings_file_reader.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <vector>

namespace pal4 {
namespace {

constexpr std::uint32_t kHandle = 1u;

// A player may restart without saving the defaults. Reuse a byte-identical
// independent copy, never a link to the file that the next save may replace.
bool SameBackup(const std::filesystem::path& source,const std::filesystem::path& backup) {
    std::error_code error;
    if(!std::filesystem::is_regular_file(std::filesystem::symlink_status(backup,error)) ||
       std::filesystem::equivalent(source,backup,error) || error)return false;
    std::ifstream input(source,std::ios::binary), saved(backup,std::ios::binary);
    std::array<char,4096> a,b;
    while(input && saved) {
        input.read(a.data(),a.size());
        saved.read(b.data(),b.size());
        if(input.gcount()!=saved.gcount() ||
           !std::equal(a.begin(),a.begin()+input.gcount(),b.begin()))return false;
    }
    return input.eof() && saved.eof() && !input.bad() && !saved.bad();
}

}  // namespace

void NativeDialogSettingsFileReader::Reset(DialogManagerState& state) {
    sink_.Reset(state);
    // IDA 5CE0A0 calls 5CD050 before attempting to open pal4.set.
    GlobalDataSettingsState defaults;
    static_cast<void>(GlobalDataSettings::ResetDefaults(defaults, *this));
    for (std::size_t i = 0; i < defaults.words.size(); ++i)
        state.SetWord(i * 4u, defaults.words[i]);
    state.SetByte(20u, defaults.byte_14);
}

std::uint32_t NativeDialogSettingsFileReader::OpenFile(
    const char* path, const char* mode) {
    if (std::strcmp(path, "pal4.set") != 0 ||
        std::strcmp(mode, "rb") != 0 || file_open_)
        throw std::invalid_argument("PAL4 settings input request");
    std::error_code status_error;
    const auto initial_status = std::filesystem::status(path_, status_error);
    if (status_error && status_error != std::errc::no_such_file_or_directory)
        throw std::filesystem::filesystem_error("PAL4 settings status", path_, status_error);
    if (std::filesystem::exists(initial_status) && !std::filesystem::is_regular_file(initial_status))
        throw std::filesystem::filesystem_error("PAL4 settings is not a regular file", path_,
            std::make_error_code(std::errc::io_error));
    read_path_ = path_;
    input_.clear();
    input_.open(path_, std::ios::binary);
#ifdef __SWITCH__
    if (!input_) {
        std::error_code error;
        if (!std::filesystem::exists(path_, error) && !error) {
            auto backup = path_;
            backup += ".bak";
            input_.open(backup, std::ios::binary);
            if (input_) read_path_ = std::move(backup);
            else {
                std::error_code backup_error;
                const auto backup_status = std::filesystem::status(backup, backup_error);
                if (backup_error && backup_error != std::errc::no_such_file_or_directory)
                    throw std::filesystem::filesystem_error("PAL4 settings backup status", backup, backup_error);
                if (std::filesystem::exists(backup_status))
                    throw std::filesystem::filesystem_error("PAL4 settings backup cannot be read", backup,
                        std::make_error_code(std::errc::io_error));
            }
        }
    }
#endif
    if (!input_) {
        std::error_code error;
        const auto status = std::filesystem::status(path_, error);
        if (error && error != std::errc::no_such_file_or_directory)
            throw std::filesystem::filesystem_error("PAL4 settings status", path_, error);
        if (!std::filesystem::exists(status)) return 0u;
        throw std::filesystem::filesystem_error("PAL4 settings cannot be read", path_,
            std::make_error_code(std::errc::io_error));
    }
    const auto size = std::filesystem::file_size(read_path_, status_error);
    if (status_error || size > 64u * 1024u * 1024u) {
        input_.close();
        if (status_error) throw std::filesystem::filesystem_error("PAL4 settings size", read_path_, status_error);
        throw SettingsDataError("PAL4 settings exceeds size limit");
    }
    file_open_ = true;
    return kHandle;
}

void NativeDialogSettingsFileReader::RequireFile(
    const std::uint32_t handle) const {
    if (handle != kHandle || !file_open_)
        throw std::logic_error("PAL4 settings input is not open");
}

void NativeDialogSettingsFileReader::InitializeFileStream(
    const std::uint32_t file) {
    RequireFile(file);
}

std::uint32_t NativeDialogSettingsFileReader::CreateInputArchive(
    const std::uint32_t file) {
    RequireFile(file);
    return kHandle;
}

void NativeDialogSettingsFileReader::ReadBytes(
    const std::uint32_t archive, void* data, const std::size_t length) {
    RequireFile(archive);
    if (length > static_cast<std::size_t>(
                     std::numeric_limits<std::streamsize>::max()))
        throw std::length_error("PAL4 settings read is too large");
    input_.read(static_cast<char*>(data),
                static_cast<std::streamsize>(length));
    if (!input_) {
        if (input_.bad()) throw std::filesystem::filesystem_error("PAL4 settings read failed", path_,
            std::make_error_code(std::errc::io_error));
        throw SettingsDataError("PAL4 settings truncated");
    }
}

void NativeDialogSettingsFileReader::WriteBytes(
    std::uint32_t, const void*, std::size_t) {
    throw std::logic_error("PAL4 settings input cannot write");
}

std::uint32_t NativeDialogSettingsFileReader::AudioManager() {
    return kHandle;
}

float NativeDialogSettingsFileReader::AudioLevel(
    std::uint32_t, std::uint32_t) {
    throw std::logic_error("PAL4 settings input cannot query output level");
}

void NativeDialogSettingsFileReader::RequireAudioManager(
    const std::uint32_t handle) const {
    if (handle != kHandle)
        throw std::invalid_argument("PAL4 audio manager handle");
}

void NativeDialogSettingsFileReader::SetAudioLevel(
    const std::uint32_t manager, const std::uint32_t index,
    const float value) {
    RequireAudioManager(manager);
    sink_.SetAudioLevel(index, value);
}

std::size_t NativeDialogSettingsFileReader::AudioStreamCount(
    const std::uint32_t manager,
    const GlobalDataAudioCollection collection) {
    RequireAudioManager(manager);
    return sink_.AudioStreamCount(collection);
}

std::uint32_t NativeDialogSettingsFileReader::AudioStreamAt(
    const std::uint32_t manager,
    const GlobalDataAudioCollection collection, const std::size_t index) {
    RequireAudioManager(manager);
    return sink_.AudioStreamAt(collection, index);
}

std::uint32_t NativeDialogSettingsFileReader::AudioStreamKind(
    const std::uint32_t stream) {
    return sink_.AudioStreamKind(stream);
}

void NativeDialogSettingsFileReader::SetStreamVolume(
    const std::uint32_t stream, const float value) {
    sink_.SetStreamVolume(stream, value);
}

void NativeDialogSettingsFileReader::RefreshStream(
    const std::uint32_t stream) {
    sink_.RefreshStream(stream);
}

void NativeDialogSettingsFileReader::SetAtomicPluginFloatData(
    const float value) {
    sink_.SetAtomicPluginFloatData(value);
}

bool NativeDialogSettingsFileReader::HasEffectSystem() {
    return sink_.HasEffectSystem();
}

std::int32_t NativeDialogSettingsFileReader::SetEffectSystemSquaredValue(
    const float value) {
    return sink_.SetEffectSystemSquaredValue(value);
}

std::string NativeDialogSettingsFileReader::ReadFlagString(
    const std::uint32_t archive) {
    std::uint32_t length{};
    ReadBytes(archive, &length, sizeof(length));
    if (length > 1024u * 1024u)
        throw SettingsDataError("PAL4 settings flag string is too large");
    std::string result(length, '\0');
    if (length != 0u) ReadBytes(archive, result.data(), length);
    return result;
}

void NativeDialogSettingsFileReader::ClearTree(
    DialogManagerState& state, const std::size_t tree_offset) {
    sink_.ClearTree(state, tree_offset);
}

void NativeDialogSettingsFileReader::InsertTreeValue(
    DialogManagerState& state, const std::size_t tree_offset,
    const std::uint32_t value) {
    sink_.InsertTreeValue(state, tree_offset, value);
}

void NativeDialogSettingsFileReader::WriteArrayWord(
    const std::uint32_t address, const std::uint32_t value) {
    sink_.WriteStoryWord(address, value);
}

std::uint32_t NativeDialogSettingsFileReader::CreateXml(const char* root) {
    if (xml_open_) throw std::logic_error("PAL4 settings XML already open");
    const std::vector<std::uint8_t> data{
        std::istreambuf_iterator<char>(input_),
        std::istreambuf_iterator<char>()};
    if (input_.bad()) throw std::filesystem::filesystem_error("PAL4 settings read failed", path_,
        std::make_error_code(std::errc::io_error));
    if (!xml_.Parse(data) || xml_.Root().name != root)
        throw SettingsDataError("PAL4 settings XML is invalid");
    xml_open_ = true;
    return kHandle;
}

std::filesystem::path NativeDialogSettingsFileReader::BackupCorrupt() const {
    if (file_open_ || xml_open_ || read_path_.empty())
        throw std::logic_error("PAL4 settings recovery requires a closed reader");
    for (unsigned number = 1; number <= 10000; ++number) {
        auto backup = path_;
        backup += ".corrupt-" + std::to_string(number) + ".bak";
        std::error_code error;
        if (std::filesystem::copy_file(read_path_, backup, std::filesystem::copy_options::none, error)) {
            return backup;
        }
        if (error != std::errc::file_exists)
            throw std::filesystem::filesystem_error("PAL4 settings backup failed", read_path_, backup, error);
        if (SameBackup(read_path_,backup))return backup;
    }
    throw std::filesystem::filesystem_error("PAL4 settings backup names exhausted",read_path_,
        std::make_error_code(std::errc::file_exists));
}

void NativeDialogSettingsFileReader::RequireXml(
    const std::uint32_t handle) const {
    if (handle != kHandle || !xml_open_)
        throw std::logic_error("PAL4 settings XML is not open");
}

bool NativeDialogSettingsFileReader::XmlVersionMatches(
    const std::uint32_t xml, const std::uint32_t archive) {
    RequireXml(xml);
    RequireFile(archive);
    return xml_.MajorVersion() == 1u && xml_.MinorVersion() == 1u;
}

std::optional<std::uint32_t> NativeDialogSettingsFileReader::XmlInteger(
    const std::uint32_t xml, const std::string& name) {
    RequireXml(xml);
    const auto* attribute = xml_.Root().FindAttribute(name);
    if (attribute == nullptr) return std::nullopt;
    return attribute->ToInt(0u);
}

void NativeDialogSettingsFileReader::CloseFile(
    const std::uint32_t file) {
    if (!file_open_) return;
    RequireFile(file);
    input_.close();
    file_open_ = false;
}

void NativeDialogSettingsFileReader::DestroyXml(
    const std::uint32_t xml) {
    RequireXml(xml);
    xml_open_ = false;
    xml_ = {};
}

void NativeDialogSettingsFileReader::DestroyArchive(
    const std::uint32_t archive) {
    if (archive != kHandle)
        throw std::invalid_argument("PAL4 settings input archive handle");
}

}  // namespace pal4
