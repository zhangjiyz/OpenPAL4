#include "ui/rmlui/recipe_product_cells.h"
#include "ui/rmlui/forge_recipe_details.h"
#include "core/characters/original_player_data.h"
#include "core/session/gameplay_crt_random.h"
#include "core/inventory/equipment_inventory.h"
#include "core/inventory/portable_forge.h"
#include "core/inventory/portable_trade.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>

using namespace pal4::portable;

static std::size_t Column(const OriginalTable& table,std::string_view name){
    for(std::size_t i=0;i<table.fields.size();++i)if(table.fields[i].name==name)return i;
    throw std::runtime_error("missing column "+std::string(name));
}

static void CheckForgeAttributes(const OriginalDatabaseCatalogs& db,PlayerEquipment& players){
    const auto& table=db.prescription_table;
    const auto type=Column(table,"TYPE"),id=Column(table,"ID"),property=Column(table,"PRA_PROPERTY");
    Inventory inventory(db.properties);
    for(const auto& row:table.rows){
        const auto category=std::get<std::uint32_t>(row[type]);
        if(category==1 || category==2)inventory.LearnPrescription(category,std::get<std::uint32_t>(row[id]));
    }
    GameplayCrtRandom random;
    PortableStrengthening strengthening(table,inventory,players,random);
    PortableEnchantment enchantment(table,inventory,players);
    pal4::sdl_game::ForgePresentationCallbacks callbacks;
    callbacks.material_name=[&](auto key){return db.properties.at(key).name;};
    callbacks.material_count=[&](auto key){return inventory.Count(key);};
    const auto check=[&](const auto& recipes,std::size_t expected){
        if(recipes.size()!=expected)throw std::runtime_error("unexpected learned recipe count");
        for(const auto& recipe:recipes){
            const auto it=std::find_if(table.rows.begin(),table.rows.end(),[&](const auto& row){
                return std::get<std::uint32_t>(row[id])==recipe.id;
            });
            if(it==table.rows.end())throw std::runtime_error("missing original recipe");
            const auto& effect=std::get<std::string>((*it)[property]);
            const auto text=pal4::sdl_game::ForgeRecipeAttributes(recipe,callbacks);
            if(effect.empty() || !text.starts_with(effect+"\n") || std::count(text.begin(),text.end(),'\n')>2)
                throw std::runtime_error("missing or displaced recipe property: "+std::to_string(recipe.id));
            for(const auto& material:recipe.materials)
                if(text.find(callbacks.material_name(material.id)+" 0/"+std::to_string(material.quantity))==text.npos)
                    throw std::runtime_error("missing recipe material");
        }
    };
    check(strengthening.LearnedRecipes(),44);
    check(enchantment.LearnedRecipes(),52);
}

int main(int argc,char** argv)try{
    if(argc!=2)throw std::invalid_argument("usage: pal4-recipe-product-contract <gamedata>");
    auto db=ReadOriginalDatabasePackage(argv[1]);
    auto shops=ReadOriginalShopDatabasePackage(argv[1]);
    const auto data=ReadOriginalPlayerData(db);
    Inventory inventory(db.properties);
    PlayerRoster roster;
    PlayerEquipment players(roster,data.equipment);
    CheckForgeAttributes(db,players);
    PortableForge forge(db.prescription_table,inventory,players);
    if(forge.Recipes().size()!=54)throw std::runtime_error("unexpected original recipe count");

    // Stock all real foundry recipes in one in-memory shop; never change the
    // installed database or a save. Exercise trade parsing and page filtering.
    auto& goods=shops.at("Good");
    const auto sample=goods.rows.at(0);
    goods.rows.clear();
    for(const auto& recipe:forge.Recipes()){
        auto row=sample;
        row[Column(goods,"SHOP_ID")]=std::string("shop024");
        row[Column(goods,"GOODS_ID")]=recipe.id;
        row[Column(goods,"GOODS_TYPE")]=2u;
        row[Column(goods,"OPEN_CONDITION")]=0u;
        row[Column(goods,"OPEN_NUM")]=0u;
        goods.rows.push_back(std::move(row));
    }
    auto catalog=ReadTradeCatalog(shops.at("ShopProperty"),goods,data.equipment,db.property_table,
                                  ScriptGlobals{},"shop024",&db.prescription_table);
    TradeOwner trade;
    trade.Open({1,1},"shop024",inventory,players.Stock(),players,std::move(catalog),{});
    if(!trade.SelectCategory(2,true) || trade.View().rows.size()!=forge.Recipes().size())
        throw std::runtime_error("foundry shop rows missing");
    std::array<unsigned,6> counts{};
    for(const auto& recipe:forge.Recipes()){
        const auto& rows=trade.View().rows;
        const auto item=std::find_if(rows.begin(),rows.end(),[&](const auto& r){return r.id==recipe.id;});
        if(item==rows.end() || item->product_id!=recipe.product || item->subtype!=0)
            throw std::runtime_error("shop recipe identity mismatch");
        ControlListRow smith,buy;
        smith.key=recipe.id;buy.key=item->id;
        pal4::rmlui::AppendRecipeProductCells(smith,data.equipment,recipe.product);
        pal4::rmlui::AppendRecipeProductCells(buy,data.equipment,item->product_id);
        for(unsigned i=0;i<2;++i){
            const auto& cell=smith.cells.at(i);
            if(cell.text.empty() || cell.key!=recipe.id || cell.text!=buy.cells.at(i).text ||
               buy.cells.at(i).key!=item->id)throw std::runtime_error("invalid recipe display cells");
        }
        ++counts.at(data.equipment.definitions.at(recipe.product).type);
        std::cout<<recipe.id<<','<<recipe.product<<','<<smith.cells[0].text<<','<<smith.cells[1].text<<'\n';
    }
    if(counts!=std::array<unsigned,6>{13,9,8,6,12,6})throw std::runtime_error("unexpected EquipType counts");
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
