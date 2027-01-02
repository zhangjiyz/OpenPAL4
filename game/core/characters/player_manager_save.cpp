#include "core/characters/player_manager_save.h"
#include "core/base/gbk.h"

#include "core/session/host_server_data_codec.h"
#include "core/base/indexed_collection_reset.h"
#include "core/characters/native_player_equipment_save_text.h"
#include "core/characters/native_player_field_schema.h"
#include "core/characters/native_player_basic_field_schema.h"
#include "core/characters/player_save_document_serializer.h"
#include "core/characters/player_equipment.h"
#include "core/saves/save_validation.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace pal4::portable {
namespace {

constexpr std::uint32_t kStream = 1u;
constexpr std::uint32_t kMarkerAddress = 1u;
constexpr std::uint32_t kFirstMemoryAddress = 0x10000u;
constexpr std::uint32_t kMaximumHostCount = 1'000'000u;

void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

std::uint32_t ReadLittleWord(NativeGameSaveArchiveReader& archive) {
    std::array<std::byte, 4> bytes{};
    Require(archive.ReadBytes(bytes), "truncated HostServer count");
    return std::to_integer<std::uint32_t>(bytes[0]) |
        (std::to_integer<std::uint32_t>(bytes[1]) << 8u) |
        (std::to_integer<std::uint32_t>(bytes[2]) << 16u) |
        (std::to_integer<std::uint32_t>(bytes[3]) << 24u);
}

bool IsExpectedValueType(const BinaryXmlAttribute& attribute,
                         std::uint32_t type) {
    if (attribute.type != type) return false;
    switch (type) {
    case 1u: return std::holds_alternative<std::int32_t>(attribute.value);
    case 2u: return std::holds_alternative<float>(attribute.value);
    case 3u: return std::holds_alternative<std::string>(attribute.value);
    default: return false;
    }
}

void ValidateFields(const std::vector<BinaryXmlAttribute>& attributes,
                    const std::vector<NativePlayerBasicField>& schema,
                    const char* error) {
    Require(attributes.size() == schema.size(), error);
    std::set<std::string> seen;
    for (const auto& attribute : attributes)
        Require(seen.insert(attribute.name).second, error);
    for (const auto& field : schema) {
        const auto found = std::find_if(attributes.begin(), attributes.end(),
            [&](const auto& value) { return value.name == field.name; });
        Require(found != attributes.end() &&
                    IsExpectedValueType(*found, field.type),
                error);
    }
}

BinaryXmlConfig ReadDocument(NativeGameSaveArchiveReader& input,
                             std::string_view root_name) {
    BinaryXmlConfig document;
    Require(input.ReadConfig(document), "truncated player-manager XML document");
    Require(document.MajorVersion() == 1u && document.MinorVersion() == 1u &&
                document.Root().name == root_name,
            "player-manager XML version or root is invalid");
    return document;
}

class HostServerReadRuntime final : public IHostServerReadRuntime {
public:
    explicit HostServerReadRuntime(NativeGameSaveArchiveReader& archive)
        : archive_(archive) {}

    std::uint8_t ReadMarker(std::uint32_t stream,
                            ConfigStringState& marker) override {
        Require(stream == kStream, "invalid HostServer stream");
        const auto value = archive_.ReadMarker();
        Require(value.has_value(), "truncated HostServer marker");
        marker_ = *value;
        marker.data = 0u;
        marker.size = static_cast<std::uint32_t>(marker_.size());
        index_ = 0u;
        return 1u;
    }

    std::int32_t CompareMarker(const ConfigStringState&,
                               std::string_view expected) override {
        return marker_.compare(expected);
    }

    std::uint8_t ReadCount(std::uint32_t stream,
                           std::uint32_t& count) override {
        Require(stream == kStream && index_ < 11u,
                "HostServer array order is invalid");
        count = ReadLittleWord(archive_);
        const auto stride = Stride(index_);
        Require(count <= kMaximumHostCount &&
                    static_cast<std::uint64_t>(count) * stride <=
                        archive_.Remaining(),
                "HostServer count exceeds bounded input");
        ++index_;
        return 1u;
    }

    std::uint8_t ReadBytes(std::uint32_t stream,
                           std::uint32_t destination,
                           std::uint32_t size) override {
        Require(stream == kStream, "invalid HostServer stream");
        auto* target = Resolve(destination, size);
        std::vector<std::byte> bytes(size);
        Require(archive_.ReadBytes(bytes), "truncated HostServer data");
        if (size != 0u) std::memcpy(target, bytes.data(), size);
        return 1u;
    }

    std::array<std::uint32_t, 2> PairFillWords() override { return {}; }

    std::uint32_t Allocate(std::uint32_t bytes) override {
        if (bytes == 0u) return 0u;
        if (bytes > archive_.Remaining())
            throw std::runtime_error("HostServer allocation exceeds input");
        const auto aligned = (next_address_ + 15u) & ~15u;
        if (bytes > std::numeric_limits<std::uint32_t>::max() - aligned)
            throw std::bad_alloc();
        next_address_ = aligned + bytes;
        blocks_.emplace(aligned, std::vector<std::byte>(bytes));
        return aligned;
    }

    std::uint32_t ReadDword(std::uint32_t address) override {
        const auto* bytes = Resolve(address, 4u);
        return std::to_integer<std::uint32_t>(bytes[0]) |
            (std::to_integer<std::uint32_t>(bytes[1]) << 8u) |
            (std::to_integer<std::uint32_t>(bytes[2]) << 16u) |
            (std::to_integer<std::uint32_t>(bytes[3]) << 24u);
    }

    void WriteDword(std::uint32_t address, std::uint32_t value) override {
        auto* bytes = Resolve(address, 4u);
        for (unsigned shift = 0u; shift < 32u; shift += 8u)
            bytes[shift / 8u] = static_cast<std::byte>(value >> shift);
    }

    void BeforeFreePairs(std::uint32_t, std::uint32_t) override {}

    void Free(std::uint32_t address) override {
        if (address == 0u) return;
        Require(blocks_.erase(address) == 1u,
                "HostServer attempted to free an unowned buffer");
    }

    std::uint8_t ReadByte(std::uint32_t address) override {
        return std::to_integer<std::uint8_t>(*Resolve(address, 1u));
    }

    void WriteByte(std::uint32_t address, std::uint8_t value) override {
        *Resolve(address, 1u) = static_cast<std::byte>(value);
    }

    [[nodiscard]] PlayerHostServerSaveState Extract(
        const IndexedCollectionResetState& state) {
        PlayerHostServerSaveState result;
        for (std::size_t index = 0u; index < state.values.size(); ++index) {
            const auto& slot = state.values[index];
            Require(slot.end >= slot.begin && (slot.end - slot.begin) % 4u == 0u,
                    "invalid HostServer value range");
            auto& values = result.values[index];
            for (auto address = slot.begin; address != slot.end; address += 4u)
                values.push_back(ReadDword(address));
        }
        for (std::size_t index = 0u; index < result.key_values.size(); ++index) {
            const auto& slot = state.key_values[index];
            Require(slot.end >= slot.begin && (slot.end - slot.begin) % 8u == 0u,
                    "invalid HostServer pair range");
            auto& values = result.key_values[index];
            for (auto address = slot.begin; address != slot.end; address += 8u)
                values.push_back({ReadDword(address), ReadDword(address + 4u)});
        }
        const auto& trailing = state.key_values[5u];
        Require(trailing.end >= trailing.begin &&
                    (trailing.end - trailing.begin) % 4u == 0u,
                "invalid HostServer trailing value range");
        for (auto address = trailing.begin; address != trailing.end; address += 4u)
            result.trailing_values.push_back(ReadDword(address));
        return result;
    }

private:
    static std::uint32_t Stride(std::uint32_t index) {
        return index < 10u && (index & 1u) ? 8u : 4u;
    }

    std::byte* Resolve(std::uint32_t address, std::uint32_t size) {
        if (size == 0u) return nullptr;
        auto found = blocks_.upper_bound(address);
        if (found == blocks_.begin())
            throw std::out_of_range("HostServer memory address is unbound");
        --found;
        const auto offset = address - found->first;
        Require(offset <= found->second.size() &&
                    size <= found->second.size() - offset,
                "HostServer memory range is out of bounds");
        return found->second.data() + offset;
    }

    NativeGameSaveArchiveReader& archive_;
    std::map<std::uint32_t, std::vector<std::byte>> blocks_;
    std::uint32_t next_address_{kFirstMemoryAddress};
    std::uint32_t index_{};
    std::string marker_;
};

class HostServerWriteRuntime final : public IHostServerStreamRuntime {
public:
    HostServerWriteRuntime(NativeGameSaveArchiveBuffer& archive,
                           const PlayerHostServerSaveState& values)
        : archive_(archive) {
        auto next = 0x1000u;
        for (std::size_t index = 0u; index < values.values.size(); ++index)
            Bind(values.values[index], state_.values[index], next);
        for (std::size_t index = 0u; index < values.key_values.size(); ++index)
            Bind(values.key_values[index], state_.key_values[index], next);
        Bind(values.trailing_values, state_.key_values[5u], next);
    }

    [[nodiscard]] const IndexedCollectionResetState& State() const noexcept {
        return state_;
    }

    void AssignMarker(ConfigStringState& marker,
                      std::string_view text) override {
        Require(text == HostServerDataCodec::kMarker,
                "unexpected HostServer marker");
        marker.size = static_cast<std::uint32_t>(text.size());
    }

    std::uint32_t EmptyStringAddress() override { return kMarkerAddress; }

    std::uint8_t WriteCount(std::uint32_t stream,
                            std::uint32_t value) override {
        Require(stream == kStream, "invalid HostServer stream");
        WriteWord(value);
        return 1u;
    }

    std::uint8_t WriteBytes(std::uint32_t stream, std::uint32_t address,
                            std::uint32_t size) override {
        Require(stream == kStream, "invalid HostServer stream");
        if (address == kMarkerAddress) {
            Require(size == HostServerDataCodec::kMarker.size(),
                    "invalid HostServer marker length");
            const auto text = HostServerDataCodec::kMarker;
            Require(archive_.WriteBytes(std::as_bytes(std::span(text.data(), text.size()))),
                    "HostServer marker write failed");
            return 1u;
        }
        if (address == 0u && size == 0u) return 1u;
        const auto found = bytes_.find(address);
        Require(found != bytes_.end() && found->second.size() == size,
                "HostServer output span is unbound");
        Require(archive_.WriteBytes(found->second),
                "HostServer payload write failed");
        return 1u;
    }

    std::uint8_t ReadByte(std::uint32_t) override {
        throw std::logic_error("HostServer writer cannot read marker storage");
    }
    void WriteByte(std::uint32_t, std::uint8_t) override {
        throw std::logic_error("HostServer writer cannot mutate marker storage");
    }
    void Free(std::uint32_t) override {
        throw std::logic_error("HostServer writer has no allocated marker");
    }

private:
    template <class Values, class Slot>
    void Bind(const Values& values, Slot& slot, std::uint32_t& next) {
        if (values.empty()) return;
        Require(values.size() <= kMaximumHostCount,
                "HostServer output count exceeds bound");
        std::vector<std::byte> bytes;
        if constexpr (sizeof(typename Values::value_type) == sizeof(std::uint32_t)) {
            bytes.reserve(values.size() * 4u);
            for (const auto value : values) AppendWord(bytes, value);
        } else {
            bytes.reserve(values.size() * 8u);
            for (const auto& pair : values) {
                AppendWord(bytes, pair[0]);
                AppendWord(bytes, pair[1]);
            }
        }
        slot.begin = next;
        slot.end = next + static_cast<std::uint32_t>(bytes.size());
        slot.capacity_end = slot.end;
        bytes_.emplace(next, std::move(bytes));
        next = slot.end + 16u;
    }

    static void AppendWord(std::vector<std::byte>& bytes,
                           std::uint32_t value) {
        for (unsigned shift = 0u; shift < 32u; shift += 8u)
            bytes.push_back(static_cast<std::byte>(value >> shift));
    }

    void WriteWord(std::uint32_t value) {
        std::array<std::byte, 4> bytes{};
        for (unsigned shift = 0u; shift < 32u; shift += 8u)
            bytes[shift / 8u] = static_cast<std::byte>(value >> shift);
        Require(archive_.WriteBytes(bytes), "HostServer count write failed");
    }

    NativeGameSaveArchiveBuffer& archive_;
    IndexedCollectionResetState state_{};
    std::map<std::uint32_t, std::vector<std::byte>> bytes_;
};

void WriteHostServer(NativeGameSaveArchiveBuffer& output,
                     const PlayerHostServerSaveState& host) {
    HostServerWriteRuntime runtime(output, host);
    Require(HostServerDataCodec::Serialize(runtime.State(), kStream, runtime),
            "HostServer codec rejected player data");
}

PlayerHostServerSaveState ReadHostServer(
    NativeGameSaveArchiveReader& input) {
    HostServerReadRuntime runtime(input);
    IndexedCollectionResetState slots{};
    Require(HostServerDataCodec::Deserialize(slots, kStream, runtime),
            "HostServer marker is invalid");
    return runtime.Extract(slots);
}

std::int32_t ParseForbidden(const BinaryXmlNode& child) {
    Require(child.attributes.empty() && child.children.empty(),
            "ForbidenSkill entry is not a leaf");
    return std::atoi(child.name.c_str());
}

void RequireMarker(NativeGameSaveArchiveReader& input,
                   std::string_view expected) {
    const auto marker = input.ReadMarker();
    Require(marker && *marker == expected,
            "player-manager save marker is invalid");
}

const BinaryXmlAttribute* FindField(
    const std::vector<BinaryXmlAttribute>& fields,
    std::string_view name) {
    const auto found = std::find_if(fields.begin(), fields.end(),
        [&](const auto& field) { return field.name == name; });
    return found == fields.end() ? nullptr : &*found;
}

PlayerSaveValueResolver Resolver(
    const std::vector<BinaryXmlAttribute>& fields) {
    return [&fields](const NativePlayerBasicField& field)
        -> std::optional<BinaryXmlAttribute::Value> {
        const auto* value = FindField(fields, field.name);
        if (value == nullptr || value->type != field.type) return std::nullopt;
        return value->value;
    };
}

void ValidateRole(const PlayerRoleSaveState& role) {
    ValidateFields(role.basic_fields, NativePlayerBasicFieldSchema::Build(),
                   "BASIC player field set is invalid");
    ValidateFields(role.player_fields, NativePlayerFieldSchema::Build(),
                   "Player field set is invalid");
}

const BinaryXmlAttribute& RequireField(
    const std::vector<BinaryXmlAttribute>& fields, std::string_view name);

void ValidateIndexedFields(
    const std::vector<BinaryXmlAttribute>& values,
    const std::vector<NativePlayerBasicField>& schema) {
    for (const auto& field : schema) {
        if (field.index_count == 0u) continue;
        const auto& value = RequireField(values, field.name);
        const auto* integer = std::get_if<std::int32_t>(&value.value);
        if (!integer || *integer < 0 || static_cast<std::uint32_t>(*integer) >= field.index_count)
            throw SaveValidationError(SaveIssue::attributes,
                                      "saved player enum index is outside its registered range");
    }
}

void ValidateDocumentNode(const BinaryXmlNode& node,
                          std::string_view root_name,
                          std::span<const std::pair<std::string_view,
                                                   std::uint32_t>> fields) {
    Require(node.name == root_name && node.children.empty() &&
                node.attributes.size() == fields.size(),
            "trailing save document root or field count is invalid");
    std::set<std::string> seen;
    for (const auto& attribute : node.attributes)
        Require(seen.insert(attribute.name).second,
                "trailing save document has duplicate fields");
    for (const auto& [name, type] : fields) {
        const auto* attribute = node.FindAttribute(name);
        Require(attribute != nullptr && IsExpectedValueType(*attribute, type),
                "trailing save document has a missing or mistyped field");
    }
}

void ValidateTrailingDocuments(const GameSaveAfterInventoryState& state) {
    using FieldType = std::pair<std::string_view, std::uint32_t>;
    constexpr std::array<FieldType, 3u> arena_fields{{
        {"area", 3u}, {"diff", 3u}, {"world", 3u}}};
    constexpr std::array<FieldType, 3u> camera_fields{{
        {"current-camera-mode", 1u},
        {"current-camera-PIT", 2u}, {"current-camera-YAW", 2u}}};
    constexpr std::array<FieldType, 1u> control_fields{{
        {"m_isNeedBlendTailAngle", 1u}}};
    ValidateDocumentNode(state.arena, "ARENA", arena_fields);
    ValidateDocumentNode(state.camera_manager, "CAM_MGR", camera_fields);
    ValidateDocumentNode(state.actor_control, "Actor-Controller", control_fields);
}

std::optional<BinaryXmlAttribute::Value> BasicValue(
    const PlayerSlot& slot, const NativePlayerBasicField& field) {
    const auto& words = slot.combat_source.State().base;
    if (field.slot_offset < 0x658u ||
        (field.slot_offset - 0x658u) % 4u != 0u)
        return std::nullopt;
    const auto index = (field.slot_offset - 0x658u) / 4u;
    if (index >= words.size()) return std::nullopt;
    if (field.type == 2u) return std::bit_cast<float>(words[index]);
    return std::bit_cast<std::int32_t>(words[index]);
}

std::optional<std::string> EquipmentName(const EquipmentInventory& equipment,
                                         std::uint32_t sequence) {
    const auto found = std::find_if(equipment.Instances().begin(),
        equipment.Instances().end(), [&](const auto& instance) {
            return instance.sequence == sequence;
        });
    if (found == equipment.Instances().end()) return std::nullopt;
    for (const auto& field : found->snapshot.fields)
        if (field.name == "EA_NAME") {
            if (const auto* text = std::get_if<std::string>(&field.value))
                return *text;
            throw std::runtime_error("equipment EA_NAME has wrong type");
        }
    throw std::runtime_error("equipment instance has no owned EA_NAME");
}

std::optional<BinaryXmlAttribute::Value> PlayerValue(
    const PlayerSlot& slot, const EquipmentInventory& equipment,
    const NativePlayerBasicField& field) {
    if (field.slot_offset >= 0x654u + 85u * 4u &&
        field.slot_offset <= 0x654u + 168u * 4u &&
        (field.slot_offset - 0x654u) % 4u == 0u) {
        const auto index = (field.slot_offset - 0x654u) / 4u - 85u;
        const auto raw = slot.combat_source.State().current.at(index);
        if (field.type == 2u) return std::bit_cast<float>(raw);
        return std::bit_cast<std::int32_t>(raw);
    }
    if (field.slot_offset >= 0x920u && field.slot_offset < 0x938u &&
        (field.slot_offset - 0x920u) % 4u == 0u) {
        const auto index = (field.slot_offset - 0x920u) / 4u;
        const auto sequence = slot.equipment[index];
        const auto id = std::bit_cast<std::int32_t>(sequence);
        return NativePlayerEquipmentSaveText::Format(
            id, EquipmentName(equipment, sequence));
    }
    if (field.slot_offset >= 0x9f8u && field.slot_offset <= 0xa98u) {
        const auto offset = field.slot_offset - 0x9f8u;
        const auto& role = slot.combat_source.Role();
        if (field.type == 3u && offset < 64u && offset % 16u == 0u)
            return EncodeGbk(role.texts[offset / 16u]);
        if (field.type == 3u && offset >= 96u && offset <= 160u &&
            (offset - 96u) % 16u == 0u)
            return EncodeGbk(role.sounds[(offset - 96u) / 16u]);
        if (field.type == 1u) {
            if (offset >= 64u && offset <= 76u && offset % 4u == 0u)
                return std::bit_cast<std::int32_t>(role.words[(offset - 64u) / 4u]);
            if (offset == 80u)
                return std::bit_cast<std::int32_t>(role.words[4u]);
            if (offset == 88u)
                return std::bit_cast<std::int32_t>(role.words[6u]);
            if (offset == 92u)
                return std::bit_cast<std::int32_t>(role.words[7u]);
        }
    }
    if (field.slot_offset >= 2796u && field.slot_offset <= 2820u &&
        (field.slot_offset - 2796u) % 4u == 0u && field.type == 1u) {
        const auto index = (field.slot_offset - 2796u) / 4u;
        const auto& value = slot.mine_skill_words[index];
        if (!value)
            throw std::logic_error("PlayerManager mine-skill owner is uninitialized");
        return std::bit_cast<std::int32_t>(*value);
    }
    if (field.slot_offset == 2824u && field.type == 1u)
        return std::int32_t{slot.inventory_enabled ? 1 : 0};
    return std::nullopt;
}

std::uint32_t FieldWord(const BinaryXmlAttribute& field) {
    if (const auto* value = std::get_if<std::int32_t>(&field.value))
        return std::bit_cast<std::uint32_t>(*value);
    if (const auto* value = std::get_if<float>(&field.value))
        return std::bit_cast<std::uint32_t>(*value);
    throw std::runtime_error("player progress field has nonnumeric storage");
}

const BinaryXmlAttribute& RequireField(
    const std::vector<BinaryXmlAttribute>& fields, std::string_view name) {
    const auto* field = FindField(fields, name);
    if (field == nullptr)
        throw std::runtime_error("player progress field is missing: " +
                                 std::string(name));
    return *field;
}

void ReadStats(const std::array<std::uint32_t, 84u>& words,
               PlayerStats& stats) {
    std::copy_n(words.begin() + 1, stats.core.size(), stats.core.begin());
    for (std::size_t i = 0u; i < stats.rates.size(); ++i)
        stats.rates[i] = std::bit_cast<float>(words[9u + i]);
    for (std::size_t i = 0u; i < stats.attack.size(); ++i) {
        stats.attack[i] = words[13u + i];
        stats.react[i] = std::bit_cast<float>(words[19u + i]);
        stats.extract[i] = std::bit_cast<float>(words[25u + i]);
    }
    std::copy_n(words.begin() + 31, stats.elements.size(),
                stats.elements.begin());
}

PlayerSavedProgress RestoredProgress(const PlayerRoleSaveState& role,
                                    const PlayerProgress& current) {
    PlayerSavedProgress result;
    auto& base = result.base_words;
    auto& live = result.current_words;
    const auto basic_schema = NativePlayerBasicFieldSchema::Build();
    const auto player_schema = NativePlayerFieldSchema::Build();
    ValidateIndexedFields(role.basic_fields, basic_schema);
    ValidateIndexedFields(role.player_fields, player_schema);
    std::size_t base_count = 0u;
    for (const auto& field : basic_schema) {
        const auto offset = field.slot_offset - 0x658u;
        Require(offset < 84u * 4u && offset % 4u == 0u,
                "BASIC progress schema offset is invalid");
        base[offset / 4u] = FieldWord(RequireField(role.basic_fields,
                                                  field.name));
        ++base_count;
    }
    std::size_t current_count = 0u;
    for (const auto& field : player_schema) {
        if (field.slot_offset < 0x7a8u || field.slot_offset > 0x8f4u ||
            (field.slot_offset - 0x7a8u) % 4u != 0u)
            continue;
        live[(field.slot_offset - 0x7a8u) / 4u] =
            FieldWord(RequireField(role.player_fields, field.name));
        ++current_count;
    }
    Require(base_count == base.size() && current_count == live.size(),
            "BASIC/Player schemas do not cover the complete saved combat records");

    result.progress = current;
    ReadStats(base, result.progress.base);
    ReadStats(live, result.progress.effective);
    result.progress.level = std::bit_cast<std::int32_t>(live[55u]);
    result.progress.experience = std::bit_cast<std::int32_t>(live[56u]);
    result.progress.hp = std::bit_cast<std::int32_t>(live[58u]);
    result.progress.rage = std::bit_cast<std::int32_t>(live[59u]);
    result.progress.mp = std::bit_cast<std::int32_t>(live[60u]);
    result.progress.dead = std::bit_cast<std::int32_t>(live[77u]) == 3;
    return result;
}

}  // namespace

PlayerManagerSaveState ReadPlayerManagerSaveSection(
    NativeGameSaveArchiveReader& input) {
    if (!input.IsOpen())
        throw std::invalid_argument("player-manager restore requires an open archive");
    RequireMarker(input, "P_MGR_SERIALIZE_FLAG");
    PlayerManagerSaveState staged;
    const auto basic_schema = NativePlayerBasicFieldSchema::Build();
    const auto player_schema = NativePlayerFieldSchema::Build();
    for (auto& role : staged.roles) {
        RequireMarker(input, "PR_SERIALIZE_FLAG");
        const auto basic = ReadDocument(input, "BASIC");
        role.basic_fields = basic.Root().attributes;
        ValidateFields(role.basic_fields, basic_schema,
                       "BASIC player field set is invalid");

        const auto player = ReadDocument(input, "Player");
        ValidateFields(player.Root().attributes, player_schema,
                       "Player field set is invalid");
        Require(player.Root().children.size() == 1u &&
                    player.Root().children[0].name == "ForbidenSkill",
                "Player forbidden-skill node is missing or invalid");
        role.player_fields = player.Root().attributes;
        for (const auto& child : player.Root().children[0].children)
            role.forbidden_skills.push_back(ParseForbidden(child));
        role.host_server = ReadHostServer(input);
    }
    staged.metadata = ReadPlayerManagerMetadata(input);
    return staged;
}

void WritePlayerManagerSaveSection(
    NativeGameSaveArchiveBuffer& output,
    const PlayerManagerSaveState& state) {
    NativeGameSaveArchiveBuffer staged;
    Require(staged.WriteMarker("P_MGR_SERIALIZE_FLAG"),
            "P_MGR marker write failed");
    for (const auto& role : state.roles) {
        ValidateRole(role);
        Require(staged.WriteMarker("PR_SERIALIZE_FLAG"),
                "PR marker write failed");
        Require(PlayerBasicSaveDocumentSerializer::Serialize(
                    staged, Resolver(role.basic_fields)),
                "BASIC player serializer rejected staged data");
        Require(PlayerSaveDocumentSerializer::Serialize(
                    staged, Resolver(role.player_fields),
                    role.forbidden_skills),
                "Player serializer rejected staged data");
        WriteHostServer(staged, role.host_server);
    }
    WritePlayerManagerMetadata(staged, state.metadata);
    Require(output.WriteBytes(staged.Bytes()),
            "player-manager staged section append failed");
}

void ValidateSavedPlayerValues(const PlayerManagerSaveState& state) {
    const auto basic_schema = NativePlayerBasicFieldSchema::Build();
    const auto player_schema = NativePlayerFieldSchema::Build();
    for (std::size_t slot = 0; slot < state.roles.size(); ++slot) {
        const auto& role = state.roles[slot];
        ValidateIndexedFields(role.basic_fields, basic_schema);
        ValidateIndexedFields(role.player_fields, player_schema);
        for (const auto* fields : {&role.basic_fields, &role.player_fields}) {
            for (const auto& field : *fields) {
                if (const auto* value = std::get_if<float>(&field.value); value && !std::isfinite(*value))
                    throw SaveValidationError(SaveIssue::attributes, "saved player attribute is not finite");
            }
            const auto level = std::get<std::int32_t>(RequireField(*fields, "CA_LEVEL").value);
            if (level < 1 || level > 99)
                throw SaveValidationError(SaveIssue::level, "saved Player level is outside the upgrade table");
        }

        // PLAYER_TYPE identifies the fixed role, not the mutable CombatPosition.
        // A mismatched identity otherwise survives loading until the next battle.
        const auto type = std::get<std::int32_t>(RequireField(role.player_fields, "PLAYER_TYPE").value);
        if (type != static_cast<std::int32_t>(slot))
            throw SaveValidationError(SaveIssue::identity, "saved Player identity differs from its roster slot");
        const auto& model = std::get<std::string>(RequireField(role.player_fields, "RA_MODEL").value);
        if (model.empty() || model.find('\0') != std::string::npos)
            throw SaveValidationError(SaveIssue::model, "saved Player model name is empty or truncated");
    }
}

void RestorePlayerManagerProgress(const PlayerManagerSaveState& state,
                                  PlayerRoster& players) {
    if (!players.Prepared() || players.GraphicsSuspended())
        throw std::logic_error("player progress restore requires a live prepared roster");
    std::array<PlayerSavedProgress, 4u> staged;
    for (std::size_t index = 0u; index < staged.size(); ++index) {
        ValidateRole(state.roles[index]);
        staged[index] = RestoredProgress(state.roles[index],
                                         players.Slots()[index].progress);
    }
    players.RestoreSavedProgress(staged);
}

PlayerManagerSaveState CapturePlayerManagerSaveSection(
    const PlayerRoster& players, const EquipmentInventory& equipment,
    const PlayerManagerSaveBindings& bindings) {
    if (!players.Prepared())
        throw std::logic_error("player-manager save requires prepared players");
    std::array<std::uint32_t, 4> valid_words{};
    for (std::size_t index = 0u; index < bindings.valid_words.size(); ++index) {
        if (!bindings.valid_words[index])
            throw std::logic_error("player-manager validity owner is not bound");
        valid_words[index] = *bindings.valid_words[index];
    }

    PlayerManagerSaveState state;
    state.metadata = CapturePlayerManagerMetadata(players, valid_words);
    const auto basic_schema = NativePlayerBasicFieldSchema::Build();
    const auto player_schema = NativePlayerFieldSchema::Build();
    for (std::size_t index = 0u; index < state.roles.size(); ++index) {
        if (!bindings.roles[index])
            throw std::logic_error("player role save owner is not bound");
        const auto& slot = players.Slots()[index];
        auto& role = state.roles[index];
        for (const auto& field : basic_schema) {
            const auto value = BasicValue(slot, field);
            Require(value.has_value(), "BASIC source field is not represented");
            role.basic_fields.push_back({field.name, field.type, *value});
        }
        for (const auto& field : player_schema) {
            const auto value = PlayerValue(slot, equipment, field);
            Require(value.has_value(), "Player source field is not represented");
            role.player_fields.push_back({field.name, field.type, *value});
        }
        role.forbidden_skills = bindings.roles[index]->forbidden_skills;
        role.host_server = bindings.roles[index]->host_server;
        ValidateRole(role);
    }
    return state;
}

GameSaveAfterInventoryState ReadGameSaveAfterInventory(
    NativeGameSaveArchiveReader& input) {
    if (!input.IsOpen())
        throw std::invalid_argument("save payload read requires an open archive");
    GameSaveAfterInventoryState staged;
    staged.player_manager = ReadPlayerManagerSaveSection(input);

    std::optional<NativeArenaCacheSection> arena_cache;
    Require(input.ReadPrefix([&](std::span<const std::uint8_t> bytes,
                                 std::size_t& consumed) {
                arena_cache = NativeArenaCacheSaveSection::ParsePrefix(bytes,
                                                                       consumed);
                return arena_cache.has_value();
            }, "invalid save arena cache"),
            "ArenaCache prefix is invalid or truncated");
    staged.arena_cache = std::move(*arena_cache);

    RequireMarker(input, "ARENA_SERIALIZE_FLAG");
    staged.arena = ReadDocument(input, "ARENA").Root();
    staged.camera_manager = ReadDocument(input, "CAM_MGR").Root();
    staged.actor_control = ReadDocument(input, "Actor-Controller").Root();
    ValidateTrailingDocuments(staged);
    Require(input.Remaining() == 0u,
            "save has bytes after the final Actor-Controller document");
    return staged;
}

void WriteGameSaveAfterInventory(
    NativeGameSaveArchiveBuffer& output,
    const GameSaveAfterInventoryState& state) {
    ValidateTrailingDocuments(state);
    NativeGameSaveArchiveBuffer staged;
    WritePlayerManagerSaveSection(staged, state.player_manager);
    NativeArenaCacheSaveSection arena_cache(staged);
    Require(arena_cache.Serialize(state.arena_cache),
            "ArenaCache serializer rejected staged data");
    Require(staged.WriteMarker("ARENA_SERIALIZE_FLAG") &&
                staged.WriteConfig(state.arena) &&
                staged.WriteConfig(state.camera_manager) &&
                staged.WriteConfig(state.actor_control),
            "trailing save document write failed");
    Require(output.WriteBytes(staged.Bytes()),
            "staged post-Inventory save append failed");
}

}  // namespace pal4::portable
