#include "core/inventory/portable_trade.h"
#include "core/inventory/portable_forge.h"
#include "core/inventory/portable_strengthening.h"
#include "core/session/gameplay_crt_random.h"
#include "core/inventory/equipment_inventory.h"
#include "core/characters/player_equipment.h"
#include "core/characters/original_player_data.h"
#include "core/resources/original_database.h"
#include <iostream>
#include <algorithm>
#include <stdexcept>
#include <bit>
#include <map>
#include <source_location>
using namespace pal4::portable;
static void Check(bool passed, std::source_location at=std::source_location::current()) {
    if(!passed)throw std::runtime_error("portable trade contract failed at line "+std::to_string(at.line()));
}
static void CheckStrengthening(const OriginalDatabaseCatalogs& database,const EquipmentCatalog& catalog){
 const auto& table=database.prescription_table;
 const auto column=[&](const char* name){auto it=std::find_if(table.fields.begin(),table.fields.end(),[&](const auto& f){return f.name==name;});Check(it!=table.fields.end());return static_cast<std::size_t>(it-table.fields.begin());};
 const auto id=column("ID"),type=column("TYPE");
 const auto row=std::find_if(table.rows.begin(),table.rows.end(),[&](const auto& r){return std::get<std::uint32_t>(r.at(id))==8002;});
 Check(row!=table.rows.end() && std::get<std::uint32_t>(row->at(type))==1);
 std::map<std::uint32_t,std::uint32_t> materials;
 for(unsigned i=1;i<=4;++i){const auto prefix="P_MAT_"+std::to_string(i);const auto material=std::get<std::uint32_t>(row->at(column(prefix.c_str())));const auto count=std::get<std::uint32_t>(row->at(column((prefix+"_NUMBER").c_str())));if(std::bit_cast<std::int32_t>(count)>0)materials.emplace(material,count);}
 Check(!materials.empty());
 Inventory items(database.properties);items.AdjustMoney(400);PlayerRoster roster;PlayerEquipment players(roster,catalog);
 GameplayCrtRandom random([]{return 0u;});PortableStrengthening strengthen(table,items,players,random);
 Check(strengthen.LearnedRecipes().empty());
 Check(strengthen.Apply(8002,0,ForgeOrigin::shop).status==StrengthenStatus::not_learned);
 Check(items.LearnPrescription(1,8002));
 const auto recipes=strengthen.LearnedRecipes();Check(recipes.size()==1 && recipes[0].id==8002 && !recipes[0].name.empty() && recipes[0].required_potential==3);
 const auto definition=std::find_if(catalog.definitions.begin(),catalog.definitions.end(),[&](const auto& entry){return entry.second.type<7 && recipes[0].eligible_categories[entry.second.type]>0;});
 Check(definition!=catalog.definitions.end());const auto targetDefinition=definition->first;
 const auto target=players.Acquire(targetDefinition),other=players.Acquire(targetDefinition);Check(target && other && target!=other);
 const auto original=players.Instances().front().snapshot.stats;
 Check(players.SetUnequippedStrengthenedStats(target,original,3));
 Check(strengthen.Apply(8002,target,ForgeOrigin::shop).status==StrengthenStatus::missing_material);
 for(const auto& [material,count]:materials){Check(items.HasDefinition(material));items.Add(material,static_cast<std::int32_t>(count*2));}
 const auto* identity=&players.Instances().front();const auto beforeRandom=random.Snapshot();
 const auto preview=strengthen.Evaluate(8002,target,ForgeOrigin::shop);
 Check(preview.status==StrengthenStatus::ready && preview.current_potential==3 && preview.result_potential==0 && preview.chance==100 && preview.fee==80);
 Check(random.Snapshot().draws==beforeRandom.draws && items.Money()==400);
 const auto success=strengthen.Apply(8002,target,ForgeOrigin::shop);
 Check(success.status==StrengthenStatus::success && success.potential==0 && items.Money()==320);
 Check(&players.Instances().front()==identity && players.Instances().back().sequence==other);
 const auto& after=players.Instances().front().snapshot.stats;
 // The original 8002 trace changes equipment record offset 52 only
 // (CA_ATTACK_PHYSICAL_ADDITIONAL), not the character attack base.
 Check(after.core==original.core && after.attack[0]-original.attack[0]==80);
 Check(players.Instances().back().snapshot.stats.core==original.core && players.Instances().back().snapshot.stats.attack==original.attack);
 for(const auto& [material,count]:materials)Check(items.Count(material)==count);
 const auto afterRandom=random.Snapshot();Check(afterRandom.time_reads==beforeRandom.time_reads+1 && afterRandom.seeds==beforeRandom.seeds+1 && afterRandom.draws==beforeRandom.draws+1);
 Check(strengthen.Apply(8002,target,ForgeOrigin::shop).status==StrengthenStatus::no_potential);
 Check(players.SetUnequippedStrengthenedStats(target,after,1));
 const auto risky=strengthen.Evaluate(8002,target,ForgeOrigin::system);
 Check(risky.status==StrengthenStatus::ready && risky.current_potential==1 && risky.result_potential==-2 && risky.chance==9 && risky.fee==0);
 const auto beforeFailure=players.Instances().front().snapshot.stats;
 const auto failure=strengthen.Apply(8002,target,ForgeOrigin::system);
 Check(failure.status==StrengthenStatus::failed && failure.potential==std::bit_cast<std::uint32_t>(-2) && items.Money()==320);
 const auto& failedStats=players.Instances().front().snapshot.stats;
 Check(failedStats.core==beforeFailure.core && failedStats.attack==beforeFailure.attack && failedStats.rates==beforeFailure.rates && failedStats.react==beforeFailure.react && failedStats.extract==beforeFailure.extract && failedStats.elements==beforeFailure.elements);
 for(const auto& [material,count]:materials){(void)count;Check(items.Count(material)==0);}
 // Explicit synthetic duplicate: the original map keeps the first quantity.
 auto duplicate=table;
 auto duplicateRow=std::find_if(duplicate.rows.begin(),duplicate.rows.end(),[&](const auto& r){return std::get<std::uint32_t>(r.at(id))==8002;});
 const auto first=materials.begin()->first;
 for(unsigned i=1;i<=4;++i){const auto prefix="P_MAT_"+std::to_string(i);duplicateRow->at(column(prefix.c_str()))=first;duplicateRow->at(column((prefix+"_NUMBER").c_str()))=i==1?1u:i==2?3u:0u;}
 Inventory duplicateItems(database.properties);duplicateItems.Add(first,2);Check(duplicateItems.LearnPrescription(1,8002));
 PlayerRoster duplicateRoster;PlayerEquipment duplicatePlayers(duplicateRoster,catalog);const auto duplicateTarget=duplicatePlayers.Acquire(targetDefinition);
 Check(duplicatePlayers.SetUnequippedStrengthenedStats(duplicateTarget,duplicatePlayers.Instances().front().snapshot.stats,3));
 GameplayCrtRandom duplicateRandom([]{return 0u;});PortableStrengthening duplicateStrengthen(duplicate,duplicateItems,duplicatePlayers,duplicateRandom);
 Check(duplicateStrengthen.Apply(8002,duplicateTarget,ForgeOrigin::system).status==StrengthenStatus::success && duplicateItems.Count(first)==1);
}
static void CheckWornForge(const OriginalDatabaseCatalogs& database,const OriginalPlayerData& data){
 // Recipe 8137 consumes one specific silk cloak (3604), not every copy.
 PlayerRoster roster;
 roster.Prepare(data.roles,data.upgrades,[](std::string_view){
    Actor actor;actor.frames.resize(1);actor.mesh.vertices.resize(1);return actor;
 });
 PlayerEquipment players(roster,data.equipment);
 Inventory items(database.properties);items.InitializeGameDataCategories({});items.AdjustMoney(400);
 PortableForge forge(database.prescription_table,items,players);
 Check(items.LearnPrescription(0,8137));
 items.Add(3172,18);items.Add(3173,2);
 Check(forge.Evaluate(8137,ForgeOrigin::shop).status==ForgeStatus::missing_material);
 players.Add(2,3604);
 const auto inactive=players.Instances().back().sequence;
 Check(!players.CanUseForgeMaterial(inactive));
 Check(forge.Evaluate(8137,ForgeOrigin::shop).status==ForgeStatus::missing_material);
 Check(forge.Craft(8137,ForgeOrigin::shop,inactive).status==ForgeStatus::material_owner_unavailable);
 Check(players.ChangePartyMembership(1,true));
 players.Add(1,3604);
 const auto selected=players.Instances().back().sequence;
 const auto spare=players.Acquire(3604);
 const auto slot=data.equipment.classes.at(data.equipment.definitions.at(3604).type);
 const auto unchanged=[&]{
    Check(items.Money()==400 && items.Count(3172)==18 && items.Count(3173)==2);
    Check(players.Instances().size()==3 && players.CanUseForgeMaterial(spare));
    Check(roster.Slots()[1].equipment.at(slot)==selected && roster.Slots()[2].equipment.at(slot)==inactive);
    Check(players.CanUseForgeMaterial(selected));
 };
 Check(forge.Craft(8137,ForgeOrigin::shop).status==ForgeStatus::material_selection_required);
 Check(forge.Evaluate(8137,ForgeOrigin::shop,selected).status==ForgeStatus::ready);
 unchanged(); // Cancel after preview.
 struct RefreshError {};
 players.BindSceneRefresh([](auto,auto&,auto&,const auto&,auto){throw RefreshError{};});
 try{(void)forge.Craft(8137,ForgeOrigin::shop,selected);Check(false);}catch(const RefreshError&){}
 players.BindSceneRefresh({});
 unchanged();
 const auto result=forge.Craft(8137,ForgeOrigin::shop,selected);
 Check(result.status==ForgeStatus::ready && result.product_sequence!=0);
 Check(roster.Slots()[1].equipment.at(slot)==result.product_sequence && roster.Slots()[2].equipment.at(slot)==inactive);
 Check(!players.CanUseForgeMaterial(selected) && players.CanUseForgeMaterial(spare));
 Check(std::ranges::any_of(players.Instances(),[&](const auto& item){
    return item.sequence==result.product_sequence && item.definition==3607;
 }));
 Check(items.Count(3172)==0 && items.Count(3173)==0 && items.Money()==320);
 items.Add(3172,18);items.Add(3173,2);
 const auto loose=forge.Craft(8137,ForgeOrigin::system,spare);
 Check(loose.status==ForgeStatus::ready && !players.IsEquipped(loose.product_sequence));
 Check(roster.Slots()[1].equipment.at(slot)==result.product_sequence && !players.CanUseForgeMaterial(spare));
 Check(items.Money()==320 && players.Instances().size()==3);
}
int main(int argc,char** argv)try{
 if(argc!=2)throw std::invalid_argument("usage: portable_trade_tests <original gamedata>");
 auto database=ReadOriginalDatabasePackage(argv[1]);auto shops=ReadOriginalShopDatabasePackage(argv[1]);
 auto player_data=ReadOriginalPlayerData(database);ScriptGlobals globals{};globals[0]=20600;
 CheckStrengthening(database,player_data.equipment);
 CheckWornForge(database,player_data);
 // Good.OPEN_CONDITION 28 is an index into the original shop pointer table,
 // not the script array index. Moonstone quest progress actually lives at 38.
 const auto moonstoneOffer=[&](std::uint32_t script28,std::uint32_t quest){
    ScriptGlobals state{};
    state[0]=70900;state[28]=script28;state[38]=quest;
    return ReadTradeCatalog(shops.at("ShopProperty"),shops.at("Good"),player_data.equipment,
                            database.property_table,state,"shop025",&database.prescription_table);
 };
 const auto beforeMoonstone=moonstoneOffer(2,1);
 const auto afterMoonstone=moonstoneOffer(0,2);
 const auto available=[](const TradeCatalog& catalog,std::uint32_t id){
    return std::any_of(catalog.goods.begin(),catalog.goods.end(),[=](const auto& item){
        return item.id==id && item.eligible;
    });
 };
 for(const auto id:{3132u,3152u})Check(available(beforeMoonstone,id) && available(afterMoonstone,id));
 for(const auto id:{3142u,3130u,3151u,3140u})Check(!available(beforeMoonstone,id) && available(afterMoonstone,id));
 auto catalog020=ReadTradeCatalog(shops.at("ShopProperty"),shops.at("Good"),player_data.equipment,database.property_table,globals,"shop020");
 const auto& products=catalog020.goods;
 Check(products.size()==3 && products[0].id==3501 && products[0].price==300 && products[1].id==3502 && products[1].price==750 && products[2].id==3503 && products[2].price==1350);
 Inventory inventory(database.properties);inventory.AdjustMoney(680);PlayerRoster roster;PlayerEquipment players(roster,player_data.equipment);TradeOwner trade;ScriptToken token{1,2};
 trade.Open(token,"shop020",inventory,players.Stock(),players,std::move(catalog020),{});Check(trade.View().visible && !trade.TakeCompletion());
 Check(trade.SelectCategory(0,true) && trade.SelectRow(1) && trade.RequestConfirm() && trade.Confirm(true));
 Check(inventory.Money()==680 && players.Instances().empty() && trade.View().prompt==45);Check(trade.DismissResult());
 Check(trade.SelectRow(0) && trade.RequestConfirm() && trade.Confirm(true));Check(inventory.Money()==380 && players.Instances().size()==1 && trade.View().prompt==0x108);Check(trade.DismissResult());
 Check(trade.Cancel() && trade.View().visible && !trade.View().list_visible);Check(trade.Cancel() && !trade.View().visible);Check(trade.TakeCompletion()==token);
 auto catalog010=ReadTradeCatalog(shops.at("ShopProperty"),shops.at("Good"),player_data.equipment,database.property_table,globals,"shop010");
 Check(std::count_if(catalog010.goods.begin(),catalog010.goods.end(),[](const auto& x){return x.category==0;})==7);
 Check(std::count_if(catalog010.goods.begin(),catalog010.goods.end(),[](const auto& x){return x.category==1;})==11);
 auto catalog031=ReadTradeCatalog(shops.at("ShopProperty"),shops.at("Good"),player_data.equipment,database.property_table,globals,"shop031");
 Check(catalog031.goods.size()==2 && catalog031.goods[0].id==3012 && catalog031.goods[0].price==15 && catalog031.goods[1].id==3018 && catalog031.goods[1].price==15);
 TradeOwner items;items.Open({3,4},"shop031",inventory,players.Stock(),players,std::move(catalog031),"Buiness_Q02_5003");
 Check(items.View().categories[1] && !items.View().categories[0] && items.View().quest_visible);
 Check(items.SelectCategory(1,true) && items.View().rows.size()==2 && items.SetQuantity(0,2) && items.SetQuantity(1,1) && items.View().total_price==45);
 Check(items.RequestConfirm() && items.Confirm(true) && inventory.Count(3012)==2 && inventory.Count(3018)==1 && inventory.Money()==335 && items.View().prompt==0x108);
 Check(items.DismissResult() && items.Cancel() && items.SelectCategory(1,false));
 const auto sold=std::find_if(items.View().rows.begin(),items.View().rows.end(),[](const auto& row){return row.id==3012;});
 Check(sold!=items.View().rows.end());const auto sellIndex=static_cast<std::size_t>(sold-items.View().rows.begin());
 Check(items.SetQuantity(sellIndex,2) && items.View().total_price==6 && items.RequestConfirm() && items.Confirm(true));
 Check(inventory.Count(3012)==0 && inventory.Money()==341 && items.DismissResult() && items.Cancel());
 Check(items.RequestQuest() && !items.View().visible && items.TakeQuestRequest()==std::optional<std::string>{"Buiness_Q02_5003"});
 Check(items.TakeCompletion()==ScriptToken{3,4});

 // A smith starts on materials when buying; selling starts on the first
 // populated stock page. Crossing empty pages must discard unconfirmed counts.
 auto pagedCatalog=ReadTradeCatalog(shops.at("ShopProperty"),shops.at("Good"),player_data.equipment,
     database.property_table,globals,"shop023",&database.prescription_table);
 Inventory pagedInventory(database.properties);
 pagedInventory.Add(3001,2);
 pagedInventory.Add(3131,2);
 PlayerRoster pagedRoster;
 PlayerEquipment pagedPlayers(pagedRoster,player_data.equipment);
 TradeOwner paged;
 paged.Open({5,6},"shop023",pagedInventory,pagedPlayers.Stock(),pagedPlayers,std::move(pagedCatalog),{});
 Check(paged.SelectCategory(1,true) && paged.View().page==3u && !paged.View().multiple_pages);
 Check(!paged.View().rows.empty() && !paged.ChangePage(true));
 Check(paged.Cancel() && paged.SelectCategory(1,false) && paged.View().page==0u && paged.View().multiple_pages);
 Check(paged.View().rows.size()==1 && paged.View().rows.front().id==3001u && paged.SetQuantity(0,1));
 Check(paged.View().total_price>0 && paged.ChangePage(true) && paged.View().page==3u);
 Check(paged.View().rows.size()==1 && paged.View().rows.front().id==3131u && paged.View().total_price==0);
 Check(paged.ChangePage(true) && paged.View().page==0u && paged.View().rows.front().quantity==0u);
 Check(paged.ChangePage(false) && paged.View().page==3u && pagedInventory.Count(3001)==2 && pagedInventory.Count(3131)==2);

 auto recipes=ReadTradeCatalog(shops.at("ShopProperty"),shops.at("Good"),player_data.equipment,
     database.property_table,globals,"shop014",&database.prescription_table);
 auto smith=ReadTradeCatalog(shops.at("ShopProperty"),shops.at("Good"),player_data.equipment,
     database.property_table,globals,"shop024",&database.prescription_table);
 Check(!recipes.has_foundry && smith.has_foundry);
 trade.Open(token,"shop014",inventory,players.Stock(),players,std::move(recipes),{});
 Check(!trade.EnterFoundry(true) && trade.Cancel() && trade.TakeCompletion()==token);
 trade.Open(token,"shop024",inventory,players.Stock(),players,std::move(smith),{});
 Check(!trade.EnterFoundry(false) && trade.EnterFoundry(true) && !trade.EnterFoundry(true));
 Check(trade.FoundryActive() && !trade.TakeCompletion() && !trade.SelectCategory(0,true) && !trade.Cancel());

 PortableForge forge(database.prescription_table,inventory,players);
 constexpr std::uint32_t silver_comb=8131;
 Check(forge.Evaluate(silver_comb,ForgeOrigin::shop).status==ForgeStatus::not_learned);
 Check(inventory.LearnPrescription(0,silver_comb));
 Check(forge.Craft(silver_comb,ForgeOrigin::shop).status==ForgeStatus::missing_material);
 Check(inventory.Money()==341 && inventory.Count(3132)==0 && players.Instances().size()==1);
 inventory.Add(3132,2);inventory.Add(3135,1);
 Check(forge.Evaluate(silver_comb,ForgeOrigin::system).fee==0);
 const auto crafted=forge.Craft(silver_comb,ForgeOrigin::shop);
 Check(crafted.status==ForgeStatus::ready && crafted.product_sequence!=0 && players.Instances().back().definition==3577);
 Check(inventory.Money()==261 && inventory.Count(3132)==0 && inventory.Count(3135)==0);
 Check(trade.LeaveFoundry() && trade.View().visible && trade.View().money==261 && !trade.TakeCompletion());
 Check(trade.Cancel() && trade.TakeCompletion()==token);
 std::cout<<"original shop catalog, trade, foundry handoff and silver comb recipe verified\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
