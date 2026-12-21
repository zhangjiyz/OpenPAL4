#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace pal4::portable {
class Inventory;
class PlayerEquipment;
struct OriginalTable;

enum class ForgeOrigin { shop, system };
enum class ForgeStatus {
    ready, unknown_recipe, wrong_type, not_learned, insufficient_money,
    missing_material, product_limit, missing_product, material_selection_required,
    invalid_material, material_owner_unavailable
};
struct ForgeMaterial {
    std::uint32_t id{},quantity{};
    bool equipment{};
};
struct ForgeRecipe {
    std::uint32_t id{},product{};
    std::string name,description;
    std::vector<ForgeMaterial> materials;
};
struct ForgeEvaluation {
    ForgeStatus status{ForgeStatus::unknown_recipe};
    const ForgeRecipe* recipe{};
    std::uint32_t fee{};
};
struct ForgeResult {
    ForgeStatus status{ForgeStatus::unknown_recipe};
    std::uint32_t product_sequence{};
};

// Ordinary foundry only. Callers own state permissions, confirmation,
// presentation and sound. Recipe and owners must outlive this object.
class PortableForge final {
public:
    PortableForge(const OriginalTable&,Inventory&,PlayerEquipment&);
    const std::vector<ForgeRecipe>& Recipes()const noexcept{return recipes_;}
    ForgeEvaluation Evaluate(std::uint32_t,ForgeOrigin,
                             std::optional<std::uint32_t> material_sequence={})const;
    ForgeResult Craft(std::uint32_t,ForgeOrigin,
                      std::optional<std::uint32_t> material_sequence={});
private:
    Inventory& inventory_;
    PlayerEquipment& equipment_;
    std::vector<ForgeRecipe> recipes_;
    std::vector<std::uint32_t> other_types_;
};
}
