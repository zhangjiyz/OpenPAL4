#include "core/combat/combat_world_resources.h"
#ifdef __APPLE__
#include "core/resources/game_path.h"
#endif
#include "core/scene/arena_source.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace pal4::portable {
namespace {
bool SafeArea(std::string_view area) {
    return !area.empty() && area.size() <= 64u &&
        area.find_first_not_of(
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") ==
            std::string_view::npos;
}

} // namespace

struct CombatWorldResources::State final {
    std::string area;
    std::array<std::uint8_t, 16> lightmap_config{};
    Scene world;
};

struct CombatWorldResources::Control final {
    std::shared_ptr<ArenaSource> source;
    std::unique_ptr<State> state;
    std::size_t leases{};
};

CombatWorldResources::Lease::Lease(std::shared_ptr<Control> control)
    : control_(std::move(control)) {
    if (!control_ || !control_->state)
        throw std::logic_error("CombatWorld lease requires loaded resources");
    ++control_->leases;
}

CombatWorldResources::Lease::~Lease() { Release(); }

CombatWorldResources::Lease::Lease(Lease&& other) noexcept
    : control_(std::move(other.control_)) {}

CombatWorldResources::Lease& CombatWorldResources::Lease::operator=(
    Lease&& other) noexcept {
    if (this != &other) {
        Release();
        control_ = std::move(other.control_);
    }
    return *this;
}

CombatWorldResources::Lease::operator bool() const noexcept {
    return control_ && control_->state;
}

const Scene& CombatWorldResources::Lease::World() const {
    if (!*this) throw std::logic_error("CombatWorld lease is empty");
    return control_->state->world;
}

std::string_view CombatWorldResources::Lease::Area() const {
    if (!*this) throw std::logic_error("CombatWorld lease is empty");
    return control_->state->area;
}

const std::array<std::uint8_t, 16>&
CombatWorldResources::Lease::LightmapConfig() const {
    if (!*this) throw std::logic_error("CombatWorld lease is empty");
    return control_->state->lightmap_config;
}

std::shared_ptr<ArenaSource> CombatWorldResources::Lease::Source() const {
    if (!*this || !control_->source)
        throw std::logic_error("CombatWorld lease has no original resource source");
    return control_->source;
}

void CombatWorldResources::Lease::Release() noexcept {
    if (!control_) return;
    if (control_->leases) --control_->leases;
    control_.reset();
}

CombatWorldResources::CombatWorldResources(std::filesystem::path game_data)
    : game_data_(std::move(game_data)), control_(std::make_shared<Control>()) {
    if (game_data_.empty())
        throw std::invalid_argument("CombatWorld resources require a game-data path");
    control_->source = std::make_shared<ArenaSource>(game_data_);
}

CombatWorldResources::~CombatWorldResources() = default;

void CombatWorldResources::Load(std::string_view area) {
    if (!SafeArea(area)) throw std::invalid_argument("invalid CombatWorld area");
    if (control_->state) {
        if (control_->state->area == area) return;
        throw std::logic_error("CombatWorld must be reset before area replacement");
    }

    auto next = std::make_unique<State>();
    next->area = area;
#ifdef __APPLE__
    // Match ArenaSource's lookup on case-sensitive volumes (M01 -> m01.cpk).
    const auto package_path = ResolveOriginalPath(game_data_ / "PALWorld" / "CombatWorld" /
        (std::string(area) + ".cpk"));
    if (!std::filesystem::is_regular_file(package_path))
#else
    const auto package_path = game_data_ / "PALWorld" / "CombatWorld" /
        (std::string(area) + ".cpk");
    if (!std::filesystem::exists(package_path))
#endif
        throw std::runtime_error("cannot open original CombatWorld package: " +
                                 package_path.string());
    const auto directory = "gamedata\\PALWorld\\CombatWorld\\" +
        std::string(area) + "\\";
    const auto config = control_->source->ReadObjectMember(
        directory, std::string(area) + "_ltMap.cfg");
    if (!config)
        throw std::runtime_error("original CombatWorld lightmap config is missing: " +
                                 std::string(area));
    if (config->size() < next->lightmap_config.size())
        throw std::runtime_error("original CombatWorld lightmap config is truncated");
    std::copy_n(config->begin(), next->lightmap_config.size(),
                next->lightmap_config.begin());
    next->world = control_->source->ReadOriginalWorld("CombatWorld", area);
    control_->state = std::move(next);
}

void CombatWorldResources::Reset() {
    if (control_->leases)
        throw std::logic_error("CombatWorld reset while scene leases are active");
    control_->state.reset();
}

bool CombatWorldResources::Loaded() const noexcept {
    return control_ && bool(control_->state);
}

CombatWorldResources::Lease CombatWorldResources::Borrow() {
    return Lease(control_);
}

} // namespace pal4::portable
