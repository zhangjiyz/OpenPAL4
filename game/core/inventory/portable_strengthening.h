#pragma once
#include "core/inventory/portable_forge.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace pal4::portable {
class GameplayCrtRandom;
class Inventory;
class PlayerEquipment;
struct OriginalTable;

enum class StrengthenStatus { ready, success, failed, unknown_recipe, not_learned,
    insufficient_money, missing_material, invalid_material, invalid_target, equipped_target, no_potential, wrong_category };
struct StrengthenResult { StrengthenStatus status; std::uint32_t potential{}; };
struct StrengthenRecipe {
    std::uint32_t id{};
    std::string name,description,property;
    std::int32_t required_potential{};
    std::array<std::int32_t,7> eligible_categories{};
    std::vector<ForgeMaterial> materials;
};
struct StrengthenEvaluation {
    StrengthenStatus status{StrengthenStatus::unknown_recipe};
    std::int32_t current_potential{},result_potential{};
    std::uint32_t chance{},fee{};
};

// Original category-1 recipe data; only unequipped instances can be mutated.
class PortableStrengthening final {
public:
    PortableStrengthening(const OriginalTable&,Inventory&,PlayerEquipment&,GameplayCrtRandom&);
    std::vector<StrengthenRecipe> LearnedRecipes() const;
    StrengthenEvaluation Evaluate(std::uint32_t recipe,std::uint32_t sequence,ForgeOrigin) const;
    StrengthenResult Apply(std::uint32_t recipe,std::uint32_t sequence,ForgeOrigin);
private:
    struct Recipe {std::uint32_t id;std::array<std::uint32_t,82> words;StrengthenRecipe view;};
    Inventory& inventory_;
    PlayerEquipment& equipment_;
    GameplayCrtRandom& random_;
    std::vector<Recipe> recipes_;
};
}
