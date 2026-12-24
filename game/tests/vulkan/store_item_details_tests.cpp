#include "ui/rmlui/item_details.h"
#include "ui/rmlui/equipment_level.h"
#include "render/vulkan/atomic_ambient.h"
#include "render/vulkan/item_preview_pose.h"
#include "render/vulkan/system_background_camera.h"
#include "core/characters/original_player_data.h"
#include "core/characters/player_equipment.h"
#include "core/inventory/equipment_inventory.h"
#include "core/inventory/portable_trade.h"
#include "core/resources/original_database.h"
#include "core/session/game_session.h"

#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
using namespace pal4::portable;
using pal4::sdl_game::DescribeStoreItem;

void Check(bool success, const char *message) {
    if (!success)
        throw std::runtime_error(message);
}

void Fixture() {
    auto owner = std::make_unique<ChapterHost>();
    auto &host = *owner;
    TradeView view;
    TradeRow row;
    view.category = 1;
    view.buying = true;
    row.id = 3012;
    auto &property = host.property_catalog[row.id];
    property.id = row.id;
    property.name = "药";
    property.model = "OT";
    property.texture = "OT01";
    property.description = "说明<br/><colour red=1 green=2 blue=3>第二行</colour>";
    property.property = "<dc2>精+100</dc2>";
    auto details = DescribeStoreItem(host, view, row);
    Check(details.description == "说明\n第二行" && details.properties == "精+100" && details.model == "OT" &&
              details.texture == "OT01" && !details.equipment,
          "property buy");
    view.rows = {row};
    auto selection = pal4::sdl_game::DescribeStoreSelection(host, view, 0);
    Check(selection.properties == "精+100" && selection.preview.texture == "OT01" && !selection.count,
          "focused property details");
    selection = pal4::sdl_game::DescribeStoreSelection(host, view, -1);
    Check(selection.description.empty() && selection.properties.empty() && selection.preview.model.empty(),
          "clearing focus must retire details and preview");
    host.inventory = std::make_unique<Inventory>(host.property_catalog);
    host.inventory->Add(row.id, 1);
    view.buying = false;
    row.sequence = host.inventory->Records().front().sequence;
    Check(DescribeStoreItem(host, view, row).properties == "精+100", "property sale");
    ++row.sequence;
    Check(DescribeStoreItem(host, view, row).properties.empty(), "stale property sale");

    row.id = 3501;
    view.category = 0;
    view.buying = true;
    auto &item = host.equipment_catalog.definitions[row.id];
    item.id = row.id;
    item.type = 2;
    item.stats.core[3] = 8;
    item.stats.elements[0] = 3;
    item.stats.attack[0] = 12;
    item.stats.extract[0] = .25f;
    item.stats.react[0] = .125f;
    item.stats.rates[0] = .5f;
    item.fields = {{"EA_DESCRIPTION", 2u, std::string("琴")},
                   {"ePT_TIANHE_LV_LMT", 1u, 0xffffffffu},
                   {"ePT_MENGLI_LV_LMT", 1u, 19u},
                   {"EA_MODEL", 2u, std::string("WP")},
                   {"EA_TEXTURE", 2u, std::string("WP02")},
                   {"EA_LING_CAPACITY", 1u, 2u},
                   {"EA_FORGE_POTENTIAL", 1u, 4u},
                   {"EA_SKILL_ID", 1u, 0u}};
    for (auto name :
         {"EA_NAME", "EA_LING_INFO", "EA_EF1", "EA_EF2", "EA_EF3", "EA_LING_NAME", "EA_LHAND", "EA_RHAND"})
        item.fields.push_back({name, 2u, std::string{}});
    host.interaction_text = {{0x0c, "武"}, {0x11, "水"}, {0x42, "攻"}, {0x48, "吸"},
                             {0x4e, "反"}, {0x54, "暴"}, {0x59, "灵"}, {0x58, "潜"}};
    const std::string stats = "武+8 水+3 攻+12 吸+25% 反+12% 暴+50% 灵:2 潜:4";
    Check(pal4::rmlui::EquipmentLevel(item) == "19", "ignore unavailable role requirements");
    details = DescribeStoreItem(host, view, row);
    Check(details.description == "琴" && details.properties == stats && details.equipment == &item &&
              details.model == "WP" && details.texture == "WP02" && details.type == 2,
          "equipment stats and model");
    host.player_equipment = std::make_unique<PlayerEquipment>(host.players, host.equipment_catalog);
    auto &players = *host.player_equipment;
    const auto first = players.Acquire(item.id);
    const auto second = players.Acquire(item.id);
    EquipmentEnchantment enchant;
    enchant.info = "<dc1>注灵</dc1>";
    Check(first && second && first != second && players.SetUnequippedEnchantment(second, enchant),
          "sale fixture");
    view.buying = false;
    row.sequence = second;
    details = DescribeStoreItem(host, view, row);
    Check(details.equipment == &players.Instances().back().snapshot && details.properties == stats + "\n(注灵)",
          "sale must display the exact enchanted instance");
    row.sequence = first;
    Check(DescribeStoreItem(host, view, row).properties == stats, "sibling equipment not enchanted");
    row.sequence = 0;
    Check(!DescribeStoreItem(host, view, row).equipment, "missing sale must not fall back to the definition");

    auto table = std::make_shared<OriginalTable>();
    table->fields = {{"PRA_DESCRIPTION", 2u, {}}, {"ID", 1u, {}}, {"PRA_PROPERTY", 2u, {}}};
    table->rows = {{std::string("图谱"), 8001u, std::string("效果<br>说明")}};
    host.forge_prescriptions = table;
    row.id = 8001;
    row.product_id = item.id;
    view.category = 2;
    view.buying = true;
    for (unsigned i = 0; i < 3; ++i) {
        row.subtype = i;
        details = DescribeStoreItem(host, view, row);
        Check(details.description == "图谱" && details.properties == (i ? "效果\n说明" : stats) &&
                  !details.equipment && details.model == "zza" &&
                  details.texture == "ZZA" + std::to_string(i + 1),
              "recipe product stats, direct attributes and preview");
    }
    row.id = 0;
    Check(DescribeStoreItem(host, view, row).description.empty(), "unknown recipe");
}

void ObjectLight() {
    using namespace pal4::vulkan;
    struct Color { unsigned char red,green,blue,alpha; };
    Color colors[]={{0,0,0,255},{0,0,0,255}};
    const auto eligible=[&]{return NeedsObjectAmbient(std::span<const Color>(colors));};
    Check(eligible() && !NeedsObjectAmbient(std::span<const Color>{}), "ambient-only prop");
    colors[1].green=1;
    Check(!eligible(), "preserve authored prelight");
    colors[1]={0,0,0,0};
    Check(!eligible(), "preserve invisible vertices");
    AtomicMesh m;
    m.vertices.resize(2);m.batches.resize(1);
    m.vertices[0].color=m.vertices[1].color={0,0,0,1};
    ApplyAtomicAmbient(m,{.7f,.6f,.5f,1.f},[](auto){return 1.f;});
    Check(m.vertices[1].color==std::array{.7f,.6f,.5f,1.f}, "prop uses tinted scene light");
}

void PreviewLight() {
    using namespace pal4::vulkan;
    AtomicMesh mesh;
    mesh.batches.resize(2);
    mesh.vertices.resize(1);
    mesh.vertices[0].color = {0.f, .25f, .9f, .5f};
    const std::array light{1.f, 1.f, 1.f, 1.f};
    Check(!ScopedAtomicAmbient::Active(), "preview light leaked into scene");
    {
        ScopedAtomicAmbient scope;
        Check(ScopedAtomicAmbient::Active(), "preview lighting disabled");
        ApplyAtomicAmbient(mesh, light, [](auto i){return i ? 1.f : .5f;});
        Check(mesh.vertices[0].color[0] == 0.f, "different material coefficients cannot share a bake");
        ApplyAtomicAmbient(mesh, light, [](auto){return .5f;});
        Check(mesh.vertices[0].color == std::array{.5f, .75f, 1.f, .5f}, "preview colour and alpha");
    }
    Check(!ScopedAtomicAmbient::Active(), "preview light not restored");
    mesh.batches[1].environment = true;
    ApplyAtomicAmbient(mesh, light, [](auto){return 1.f;});
    Check(mesh.vertices[0].color[0] == .5f, "do not light environment batches twice");
}

void PreviewFraming() {
    const pal4::vulkan::SystemBackgroundCamera camera(Scene{});
    const auto authored = camera.RenderPose(800, 600);
    Check(authored.viewWindow == std::array{.5f, .375f}, "original BJ framing");
    // Pixels per unit at a fixed camera depth must be isotropic. Also keep
    // the authored vertical coverage, not just the correct aspect ratio.
    for (const auto [width, height] : {std::array{1920, 1080}, std::array{2400, 1080},
                                      std::array{2340, 1080}, std::array{2560, 1080}}) {
        auto pose = camera.RenderPose(width, height);
        Check(std::abs(width / pose.viewWindow[0] - height / pose.viewWindow[1]) < .001f,
              "preview and lotus stretched horizontally");
        pose.viewWindow[0] = authored.viewWindow[0];
        Check(pose == authored, "BJ camera changed beyond horizontal coverage");
    }
    Check(camera.RenderPose(1440, 1080) == authored, "4:3 viewport after resize");
}

void PreviewPose() {
    using pal4::vulkan::ItemPreviewPose;
    for (const auto scale : {Point3{1,1,1}, Point3{2,3,4}}) {
        const auto base = ItemPreviewPose(0, scale);
        for (float angle : {90.f, 180.f, 270.f, 360.f}) {
            const auto pose = ItemPreviewPose(angle, scale);
            for (unsigned i = 0; i < 3; ++i) {
                Check(pose[12+i] == base[12+i], "item orbiting preview origin");
                Check(pose[4+i] == base[4+i], "item tilts with spin");
                if (angle == 90.f)
                    Check(std::abs(pose[i]+base[8+i]) < 1e-5f, "wrong local rotation direction");
            }
        }
    }
}

void Original(const char *root) {
    auto owner = std::make_unique<ChapterHost>();
    auto &host = *owner;
    auto db = ReadOriginalDatabasePackage(root);
    auto shops = ReadOriginalShopDatabasePackage(root);
    host.equipment_catalog = ReadOriginalPlayerData(db).equipment;
    host.interaction_text = std::move(db.game_strings);
    host.property_catalog = std::move(db.properties);
    host.forge_prescriptions = std::make_shared<const OriginalTable>(std::move(db.prescription_table));
    host.player_equipment = std::make_unique<PlayerEquipment>(host.players, host.equipment_catalog);
    ScriptGlobals globals{};
    globals[0] = 20600;
    unsigned checked[3]{};
    for (auto shop : {"shop010", "shop020", "shop031", "shop014", "shop024"}) {
        const auto catalog =
            ReadTradeCatalog(shops.at("ShopProperty"), shops.at("Good"), host.equipment_catalog,
                             db.property_table, globals, shop, host.forge_prescriptions.get());
        for (const auto &product : catalog.goods) {
            TradeView view;
            view.buying = true;
            view.category = product.category;
            TradeRow row;
            row.id = product.id;
            row.subtype = product.subtype;
            row.product_id = product.product_id;
            const auto details = DescribeStoreItem(host, view, row);
            Check(details.description.find("<colour") == std::string::npos &&
                      details.properties.find("<br") == std::string::npos,
                  "raw original markup");
            if (view.category == 0)
                Check(details.equipment && !details.properties.empty(), "original gear");
            if (view.category == 2)
                Check(details.model == "zza" && !details.texture.empty(), "original recipe");
            if (!details.description.empty() || !details.properties.empty())
                ++checked[view.category];
        }
    }
    Check(checked[0] && checked[1] && checked[2], "expected original equipment, property and recipe details");
    std::cout << "original detail rows: " << checked[0] << " equipment, " << checked[1] << " properties, "
              << checked[2] << " recipes\n";
}
} // namespace

int main(int argc, char **argv) try {
    Check(argc <= 2, "usage: store_item_details_tests [original gamedata]");
    Fixture();
    ObjectLight();
    PreviewLight();
    PreviewFraming();
    PreviewPose();
    if (argc == 2)
        Original(argv[1]);
    std::cout << "store item details passed\n";
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
