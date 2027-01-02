#include "core/saves/game_save_snapshot.h"
#include "core/characters/player_manager_equipment_restore.h"
#include "core/inventory/inventory_save.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <stdexcept>

namespace pal4::portable {
namespace {
GameSaveSnapshot DecodeSnapshot(NativeGameSaveArchiveReader& archive,
    const PropertyCatalog& properties,const EquipmentCatalog& equipment_catalog) {
    GameSaveSnapshot result;
    const auto marker=archive.ReadMarker();
    if(!marker || !archive.ReadHeader(result.header))
        throw std::runtime_error("truncated game save header: "+archive.LastError());
    result.marker=*marker;
    result.game_data=ReadGameDataSaveSection(archive);
    Inventory inventory(properties);
    EquipmentInventory equipment(equipment_catalog);
    ReadInventorySaveSection(archive,inventory,equipment);
    result.inventory=inventory.CaptureSaveState();
    result.equipment=equipment.CaptureSaveState();
    result.after_inventory=ReadGameSaveAfterInventory(archive);
    // Do not wait until after StopGame (or even the first encounter) to
    // resolve cross-record constraints that only need the decoded snapshot.
    const auto& players=result.after_inventory.player_manager;
    ValidateSavedPlayerValues(players);
    ValidatePlayerManagerEquipmentLinks(players,equipment);
    return result;
}
}

GameSaveSnapshot ReadGameSaveSnapshot(const std::filesystem::path& game_root,
    std::int32_t slot, const PropertyCatalog& properties,
    const EquipmentCatalog& equipment_catalog) {
    if(slot<0 || slot>=100)throw std::out_of_range("save slot outside menu range");
    NativeGameSaveArchiveReader archive;
    if(!archive.OpenSlot(game_root,slot))throw std::runtime_error(archive.LastError());
    return DecodeSnapshot(archive,properties,equipment_catalog);
}

GameSaveSnapshot ReadGameSaveSnapshotFile(const std::filesystem::path& file,
    const PropertyCatalog& properties,const EquipmentCatalog& equipment_catalog) {
    NativeGameSaveArchiveReader archive;
    if(!archive.OpenFile(file))throw std::runtime_error(archive.LastError());
    return DecodeSnapshot(archive,properties,equipment_catalog);
}

namespace {
// The checksum covers the *exact* DAT bytes followed by every overlay field.
// A crash between the two renames can only leave an absent/inapplicable overlay.
constexpr std::uint64_t hashBasis=14695981039346656037ull;
std::uint64_t ExtendHash(std::uint64_t hash,std::span<const std::byte> bytes) {
    for(auto byte:bytes)hash=(hash^std::to_integer<unsigned>(byte))*1099511628211ull;
    return hash;
}
constexpr std::uint32_t runtimeMagic=0x34525350u,runtimeVersion=1;
constexpr std::size_t mtStart=6,checksum=mtStart+RandomNumberGenerator::kStateCount;
using RuntimeWords=std::array<std::uint32_t,checksum+2>;
std::uint64_t FinishHash(std::uint64_t hash,const RuntimeWords& words) {
    return ExtendHash(hash,std::as_bytes(std::span(words).first(checksum)));
}
void WriteRuntime(const std::filesystem::path& recovery,std::span<const std::byte> bytes,
                  const RecoveryRuntime& runtime) {
    RuntimeWords words{runtimeMagic,runtimeVersion,static_cast<std::uint32_t>(bytes.size()),
        runtime.crt,std::bit_cast<std::uint32_t>(runtime.distance),runtime.mt.index};
    std::copy(runtime.mt.words.begin(),runtime.mt.words.end(),words.begin()+mtStart);
    const auto hash=FinishHash(ExtendHash(hashBasis,bytes),words);
    words[checksum]=static_cast<std::uint32_t>(hash);
    words[checksum+1]=static_cast<std::uint32_t>(hash>>32);
    const auto temp=recovery/"runtime.bin.tmp";
    std::ofstream out(temp,std::ios::binary|std::ios::trunc);
    out.write(reinterpret_cast<const char*>(words.data()),sizeof(words));
    out.close();
    if(!out)throw std::runtime_error("could not write recovery runtime");
    std::filesystem::rename(temp,recovery/"runtime.bin");
}
}

std::optional<RecoveryRuntime> ReadRecoveryRuntime(const std::filesystem::path& root) noexcept try {
    const auto recovery=root/".resume";
    RuntimeWords words{};
    std::ifstream input(recovery/"runtime.bin",std::ios::binary);
    if(!input.read(reinterpret_cast<char*>(words.data()),sizeof(words)) ||
       input.peek()!=std::char_traits<char>::eof() || words[0]!=runtimeMagic ||
       words[1]!=runtimeVersion || words[5]>RandomNumberGenerator::kStateCount+1u)return {};
    const auto file=recovery/"save"/"0.dat";
    if(std::filesystem::file_size(file)!=words[2])return {};
    std::ifstream dat(file,std::ios::binary);
    std::array<std::byte,16384> chunk;
    auto hash=hashBasis;
    for(std::size_t left=words[2];left;) {
        const auto count=std::min(left,chunk.size());
        if(!dat.read(reinterpret_cast<char*>(chunk.data()),static_cast<std::streamsize>(count)))return {};
        hash=ExtendHash(hash,std::span(chunk).first(count));
        left-=count;
    }
    if(FinishHash(hash,words)!=(std::uint64_t(words[checksum+1])<<32|words[checksum]))return {};
    RecoveryRuntime runtime;
    runtime.crt=words[3];
    runtime.distance=std::bit_cast<float>(words[4]);
    if(!std::isfinite(runtime.distance) || runtime.distance<0.f || runtime.distance>44700.f)return {};
    runtime.mt.index=words[5];
    std::copy_n(words.begin()+mtStart,runtime.mt.words.size(),runtime.mt.words.begin());
    return runtime;
} catch(...) {return {};}

bool PublishRecoveryArchive(const std::filesystem::path& root,
    std::span<const std::byte> bytes,const PropertyCatalog& properties,
    const EquipmentCatalog& equipment,const RecoveryRuntime& runtime) {
    if(root.empty() || bytes.empty())throw std::invalid_argument("missing recovery root or archive");
    const auto recovery=root/".resume";
    // Android emulated storage can return EXDEV even between sibling directories.
    // Stage each output in its final directory and leave the previous DAT in place
    // until the new archive has passed the full decode.
    const auto file=recovery/"save"/"0.dat.tmp";
    std::filesystem::create_directories(file.parent_path());
    try {
        std::ofstream out(file,std::ios::binary|std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));
        out.close();
        if(!out)throw std::runtime_error("could not write recovery archive");
        const auto snapshot=ReadGameSaveSnapshotFile(file,properties,equipment);
        if(snapshot.header.game_key!=snapshot.game_data.elapsed_time)
            throw std::runtime_error("invalid recovery archive header");
        std::filesystem::rename(file,recovery/"save"/"0.dat");
    } catch(...) {
        std::error_code ignored;
        std::filesystem::remove(file,ignored);
        throw;
    }
    try {
        WriteRuntime(recovery,bytes,runtime);
        return true;
    } catch(...) {
        std::error_code ignored;
        std::filesystem::remove(recovery/"runtime.bin.tmp",ignored);
        // Two pauses can yield identical DAT bytes but different RNG states.
        // Do not reuse an older overlay after a failed refresh.
        if(std::filesystem::is_regular_file(recovery/"runtime.bin",ignored))
            std::filesystem::remove(recovery/"runtime.bin",ignored);
        return false;
    }
}
}
