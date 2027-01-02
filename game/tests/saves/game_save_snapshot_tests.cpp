#include "core/saves/game_save_snapshot.h"
#include "core/inventory/inventory_save.h"
#include "core/resources/original_database.h"
#include "core/characters/original_player_data.h"
#include "core/saves/save_catalog.h"
#include "core/saves/save_validation.h"
#include "ui/game/minimap.h"
#include "core/resources/package.h"
#include <fstream>
#include <algorithm>
#include <bit>
#include <charconv>
#include <chrono>
#include <cctype>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>

using namespace pal4::portable;
namespace {
void TestPlayerPreflight(const std::filesystem::path& root, std::span<const char> data,
                         const PropertyCatalog& properties, const EquipmentCatalog& equipment) {
    // Keep the real archive prefix, including its valid slot summary. Only
    // rewrite the decoded payload of a temporary copy, never the source.
    pal4::NativeGameSaveArchiveReader input;
    pal4::GameSaveHeader header;
    if(!input.OpenSlot(root,1) || !input.ReadMarker() || !input.ReadHeader(header))
        throw std::runtime_error("player preflight: missing private slot");
    (void)ReadGameDataSaveSection(input);
    Inventory inventory(properties);
    EquipmentInventory stock(equipment);
    ReadInventorySaveSection(input,inventory,stock);
    const auto prefix=input.Position();
    auto state=ReadGameSaveAfterInventory(input);
    auto& role=state.player_manager.roles.back();
    const auto change=[&](std::string_view field,auto replacement,std::optional<SaveIssue> expected,
                          bool basic=false){
        auto& fields=basic?role.basic_fields:role.player_fields;
        const auto item=std::find_if(fields.begin(),fields.end(),[&](const auto& entry){
            return entry.name==field;
        });
        if(item==fields.end())throw std::runtime_error("player preflight: missing test field");
        const auto previous=item->value;
        item->value=replacement;
        pal4::NativeGameSaveArchiveBuffer suffix;
        WriteGameSaveAfterInventory(suffix,state);
        item->value=previous;
        std::ofstream out(root/"save"/"2.dat",std::ios::binary);
        out.write(data.data(),static_cast<std::streamsize>(prefix));
        out.write(reinterpret_cast<const char*>(suffix.Bytes().data()),
                  static_cast<std::streamsize>(suffix.Bytes().size()));
        out.close();
        if(!out || !SaveCatalog(root).ReadSlot(2).header)
            throw std::runtime_error("player preflight: invalid test summary");
        try {
            (void)ReadGameSaveSnapshot(root,2,properties,equipment);
        } catch(const SaveValidationError& error) {
            if(expected==error.issue)return;
            throw;
        }
        if(expected)throw std::runtime_error("invalid Player body passed load preflight");
    };
    auto missing=std::numeric_limits<std::int32_t>::max();
    while(std::any_of(stock.Instances().begin(),stock.Instances().end(),[&](const auto& instance){
        return instance.sequence==static_cast<std::uint32_t>(missing);
    }))--missing;
    change("ERES_WEAPON",std::to_string(missing)+" item",SaveIssue::equipment);
    change("PLAYER_TYPE",std::int32_t{0},SaveIssue::identity);
    change("CA_LEVEL",std::int32_t{100},SaveIssue::level);
    change("CA_LEVEL",std::int32_t{0},SaveIssue::level,true);
    change("CA_LEVEL",std::int32_t{99},{});
    change("RA_MODEL",std::string{},SaveIssue::model);
    change("AI_TYPE",std::int32_t{-1},{});
    change("ERES_WEAPON",std::string("0..."),{});
    if(!stock.Instances().empty())
        change("ERES_WEAPON",std::to_string(stock.Instances().front().sequence)+" alternate name",{});
}

void TestRecoveryArchive(const std::filesystem::path& source,int slot,
                         const GameSaveSnapshot& save,const PropertyCatalog& properties,
                         const EquipmentCatalog& equipment) {
    namespace fs=std::filesystem;
    struct Scratch {
        fs::path root=fs::temp_directory_path()/("pal4-recovery-"+
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        Scratch(){if(!fs::create_directory(root))throw std::runtime_error("recovery scratch collision");}
        ~Scratch(){std::error_code ec;fs::remove_all(root,ec);}
    } scratch;
    const auto& root=scratch.root;
    fs::create_directory(root/"save");
    std::ofstream(root/"save"/"0.dat",std::ios::binary)<<"manual";
    // A regular file blocks the old cross-directory staging layout. Also leave
    // both new sibling temporaries behind as if the preceding process died.
    const auto recovery=root/".resume";
    fs::create_directories(recovery/"save");
    std::ofstream(recovery/"stage",std::ios::binary)<<"unrelated";
    const auto stagedDat=recovery/"save"/"0.dat.tmp";
    const auto stagedRuntime=recovery/"runtime.bin.tmp";
    std::ofstream(stagedDat,std::ios::binary)<<"partial";
    std::ofstream(stagedRuntime,std::ios::binary)<<"partial";
    std::ifstream input(source/"save"/(std::to_string(slot)+".dat"),std::ios::binary);
    std::vector<char> file((std::istreambuf_iterator<char>(input)),{});
    const auto bytes=std::as_bytes(std::span(file));
    RecoveryRuntime state;
    state.crt=9;state.distance=812.5f;state.mt.index=13;state.mt.words[622]=123456789u;
    if(!PublishRecoveryArchive(root,bytes,properties,equipment,state) || ReadRecoveryRuntime(root)!=state ||
       fs::exists(stagedDat) || fs::exists(stagedRuntime) || fs::file_size(recovery/"stage")!=9)
        throw std::runtime_error("recovery runtime did not round-trip");
    ++state.crt;
    if(!PublishRecoveryArchive(root,bytes,properties,equipment,state) || ReadRecoveryRuntime(root)!=state)
        throw std::runtime_error("recovery runtime was not replaced");
    bool rejected=false;
    try {PublishRecoveryArchive(root,bytes.first(bytes.size()-1),properties,equipment,state);}
    catch(const std::exception&) {rejected=true;}
    const auto recovered=ReadGameSaveSnapshot(root/".resume",0,properties,equipment);
    if(!rejected || ReadRecoveryRuntime(root)!=state || recovered.game_data.mvar!=save.game_data.mvar ||
       recovered.header.game_key!=save.header.game_key ||
       fs::file_size(root/"save"/"0.dat")!=6 || fs::exists(root/".resume"/"save"/"0.png") ||
       fs::exists(stagedDat) || fs::exists(stagedRuntime))
        throw std::runtime_error("recovery publication did not preserve previous or manual archive");
    const auto dat=root/".resume"/"save"/"0.dat";
    const auto manualStage=root/"save"/".pal4-stage-slot.tmp";
    fs::copy_file(dat,manualStage);
    const auto preflight=ReadGameSaveSnapshotFile(manualStage,properties,equipment);
    if(preflight.game_data!=recovered.game_data || preflight.marker!=recovered.marker)
        throw std::runtime_error("file and slot preflight disagree");
    fs::rename(manualStage,root/"save"/"1.dat"); // preflight must release the file
    TestPlayerPreflight(root,file,properties,equipment);
    std::fstream(dat,std::ios::binary|std::ios::in|std::ios::out).put(static_cast<char>(file.front()^1));
    if(ReadRecoveryRuntime(root))throw std::runtime_error("stale recovery overlay accepted");
    std::fstream(dat,std::ios::binary|std::ios::in|std::ios::out).put(file.front());
    const auto sidecar=root/".resume"/"runtime.bin";
    std::fstream(sidecar,std::ios::binary|std::ios::in|std::ios::out).seekp(12).put(0);
    if(ReadRecoveryRuntime(root))throw std::runtime_error("damaged recovery overlay accepted");
    fs::remove(sidecar);
    if(ReadRecoveryRuntime(root))throw std::runtime_error("missing recovery overlay accepted");
    (void)ReadGameSaveSnapshot(root/".resume",0,properties,equipment);
}

void DumpInventory(const std::filesystem::path& root,
                   const PropertyCatalog& properties,const EquipmentCatalog& equipment,
                   std::optional<int> requested_slot) {
    SaveCatalog catalog(root);
    bool found=false;
    for(int slot=requested_slot.value_or(0);slot<=requested_slot.value_or(99);++slot) {
        if(!catalog.ReadSlot(slot).header)continue;
        auto save=ReadGameSaveSnapshot(root,slot,properties,equipment);
        auto& records=save.inventory.records;
        std::ranges::sort(records,{},&InventoryRecord::id);
        std::cout<<"{\"slot\":"<<slot<<",\"story\":"<<save.game_data.mvar
                 <<",\"money\":"<<save.inventory.money<<",\"items\":{";
        bool first=true;
        for(const auto& record:records) {
            if(!first)std::cout<<',';
            first=false;
            std::cout<<'"'<<record.id<<"\":"<<record.count;
        }
        std::map<std::uint32_t,std::size_t> equipment_counts;
        for(const auto& entry:save.equipment.instances)++equipment_counts[entry.definition];
        std::cout<<"},\"equipment\":{";
        first=true;
        for(const auto& [definition,count]:equipment_counts) {
            if(!first)std::cout<<',';
            first=false;
            std::cout<<'"'<<definition<<"\":"<<count;
        }
        std::cout<<"},\"equipment_skills\":{";
        first=true;
        for(const auto& item:save.equipment.instances){
            if(!item.skill)continue;
            if(!first)std::cout<<',';
            first=false;
            std::cout<<'"'<<item.sequence<<"\":"<<item.skill;
        }
        std::cout<<"},\"recipes\":[";
        for(std::size_t category=0;category<save.inventory.game_data_categories.size();++category){
            if(category)std::cout<<',';
            const auto& ids=save.inventory.game_data_categories[category];
            std::cout<<'[';
            for(std::size_t i=0;i<ids.size();++i){
                if(i)std::cout<<',';
                std::cout<<ids[i];
            }
            std::cout<<']';
        }
        std::cout<<"]}\n";
        found=true;
    }
    if(!found)throw std::runtime_error("no readable save slot for inventory dump");
}
std::uint32_t UnsignedArgument(std::string_view input) {
    std::uint32_t value{};
    const auto [end,error]=std::from_chars(input.data(),input.data()+input.size(),value);
    if(error!=std::errc{} || end!=input.data()+input.size())throw std::runtime_error("invalid unsigned argument");
    return value;
}
void DumpEquipmentInstance(const GameSaveSnapshot& save,std::uint32_t sequence) {
    const auto& instances=save.equipment.instances;
    const auto instance=std::ranges::find(instances,sequence,&EquipmentInventorySaveEntry::sequence);
    if(instance==instances.end())throw std::runtime_error("equipment sequence not present in save");
    const auto potential=std::ranges::find(instance->fields,"EA_FORGE_POTENTIAL",&RoleField::name);
    if(potential==instance->fields.end())throw std::runtime_error("equipment potential missing from save");
    const auto worn=std::ranges::any_of(save.after_inventory.player_manager.roles,[sequence](const auto& role){
        return std::ranges::any_of(role.player_fields,[sequence](const auto& field){
            if(!field.name.starts_with("ERES_"))return false;
            const auto* slot=std::get_if<std::string>(&field.value);
            if(!slot)return false;
            std::uint32_t savedSequence{};
            const auto parsed=std::from_chars(slot->data(),slot->data()+slot->size(),savedSequence);
            return parsed.ec==std::errc{} && savedSequence==sequence;
        });
    });
    std::cout<<"{\"sequence\":"<<instance->sequence<<",\"definition\":"<<instance->definition
             <<",\"type\":"<<instance->type<<",\"skill\":"<<instance->skill
             <<",\"potential\":"<<std::bit_cast<std::int32_t>(std::get<std::uint32_t>(potential->value))
             <<",\"physical\":"<<instance->stats.core[3]<<",\"physical_additional\":"<<instance->stats.attack[0]
             <<",\"equipped\":"<<(worn?"true":"false")<<"}\n";
}
std::string Text(const pal4::BinaryXmlNode& node, std::string_view name) {
    const auto* attr=node.FindAttribute(name);
    if(!attr)throw std::runtime_error("missing saved scene attribute: "+std::string(name));
    const auto* value=std::get_if<std::string>(&attr->value);
    if(!value)throw std::runtime_error("saved scene attribute is not text");
    return *value;
}
void Dump(const pal4::BinaryXmlNode& node,unsigned depth=0) {
    std::cout<<std::string(depth,' ')<<node.name;
    for(const auto& attribute:node.attributes){
        std::cout<<' '<<attribute.name<<'=';
        std::visit([](const auto& value){if constexpr(requires{std::cout<<value;})std::cout<<value;else std::cout<<"<binary-or-empty>";},attribute.value);
    }
    std::cout<<'\n';for(const auto& child:node.children)Dump(child,depth+1);
}
std::int32_t& Stat(PlayerRoleSaveState& role,std::string_view name) {
    const auto field=std::find_if(role.player_fields.begin(),role.player_fields.end(),
        [name](const auto& candidate){return candidate.name==name;});
    if(field==role.player_fields.end())throw std::runtime_error("rest fixture: missing player field");
    return std::get<std::int32_t>(field->value);
}
void RestFixture(const std::filesystem::path& source,const std::filesystem::path& destination,
                 const PropertyCatalog& properties,const EquipmentCatalog& equipment) {
    constexpr int source_slot=2;
    pal4::NativeGameSaveArchiveReader archive;
    pal4::GameSaveHeader header;
    if(!archive.OpenSlot(source,source_slot) || !archive.ReadMarker() || !archive.ReadHeader(header))
        throw std::runtime_error("rest fixture: unreadable source slot 2");
    const auto game=ReadGameDataSaveSection(archive);
    Inventory inventory(properties);EquipmentInventory equipped(equipment);
    ReadInventorySaveSection(archive,inventory,equipped);
    const auto prefix_size=archive.Position();
    auto state=ReadGameSaveAfterInventory(archive);
    if(game.mvar!=11500 || Text(state.arena,"world")!="Q01" || Text(state.arena,"area")!="N02" ||
       state.player_manager.metadata.leading!=0u)
        throw std::runtime_error("rest fixture: source must be Q01/N02 story 11500 with leader slot zero");
    auto& leader=state.player_manager.roles[0];
    if(Stat(leader,"CA_HP")!=352 || Stat(leader,"CA_MAX_HP")!=357 ||
       Stat(leader,"CA_MP")!=39 || Stat(leader,"CA_MAX_MP")!=39)
        throw std::runtime_error("rest fixture: unexpected original leader vitality");
    Stat(leader,"CA_MP")=24;
    pal4::NativeGameSaveArchiveBuffer suffix;
    WriteGameSaveAfterInventory(suffix,state);
    std::ifstream original(source/"save"/"2.dat",std::ios::binary);
    std::vector<char> prefix(static_cast<std::size_t>(prefix_size));
    if(!original.read(prefix.data(),static_cast<std::streamsize>(prefix.size())))
        throw std::runtime_error("rest fixture: cannot copy validated save prefix");
    if(!std::filesystem::create_directory(destination))
        throw std::runtime_error("rest fixture: destination must be a fresh directory");
    std::filesystem::create_directory(destination/"save");
    std::ofstream output(destination/"save"/"0.dat",std::ios::binary);
    output.write(prefix.data(),static_cast<std::streamsize>(prefix.size()));
    output.write(reinterpret_cast<const char*>(suffix.Bytes().data()),static_cast<std::streamsize>(suffix.Bytes().size()));
    output.close();
    if(!output)throw std::runtime_error("rest fixture: cannot write private slot");
    auto readback=ReadGameSaveSnapshot(destination,0,properties,equipment);
    if(readback.game_data.mvar!=game.mvar ||
       readback.after_inventory.player_manager!=state.player_manager ||
       Text(readback.after_inventory.arena,"area")!="N02")
        throw std::runtime_error("rest fixture: serializer round trip mismatch");
    std::cout<<"rest fixture ready: "<<destination<<" leader HP=352/357 MP=24/39\n";
}
}
int main(int argc,char** argv) try {
    const bool rest_fixture=argc==5 && std::string_view(argv[3])=="--make-q01-rest-fixture";
    const bool dump_inventory=(argc==4 || argc==5) && std::string_view(argv[3])=="--dump-inventory";
    const bool dump_equipment_instance=argc==6 && std::string_view(argv[3])=="--dump-equipment-instance";
    if(argc!=3 && argc!=4 && !rest_fixture && !dump_inventory && !dump_equipment_instance)
        throw std::runtime_error("usage: game_save_snapshot_tests GAME_DATA GAME_ROOT "
                                 "[--dump-slot0 | --inspect-slot0 | --dump-inventory [SLOT] "
                                 "| --dump-equipment-instance SLOT SEQUENCE "
                                 "| --make-q01-rest-fixture NEW_ROOT]");
    std::optional<int> inventory_slot;
    if(dump_inventory && argc==5) {
        const std::string_view input=argv[4];
        int slot{};
        const auto [end,error]=std::from_chars(input.data(),input.data()+input.size(),slot);
        if(error!=std::errc{} || end!=input.data()+input.size() || slot<0 || slot>99)
            throw std::runtime_error("inventory dump slot must be a storage slot number from 0 to 99");
        inventory_slot=slot;
    }
    const auto database=ReadOriginalDatabasePackage(argv[1]);
    const auto players=ReadOriginalPlayerData(database);
    if(rest_fixture){RestFixture(argv[2],argv[4],database.properties,players.equipment);return 0;}
    if(dump_inventory){DumpInventory(argv[2],database.properties,players.equipment,inventory_slot);return 0;}
    if(dump_equipment_instance){
        const auto slot=UnsignedArgument(argv[4]);
        if(slot>99)throw std::runtime_error("equipment instance dump slot must be from 0 to 99");
        DumpEquipmentInstance(ReadGameSaveSnapshot(argv[2],static_cast<int>(slot),database.properties,players.equipment),
                              UnsignedArgument(argv[5]));
        return 0;
    }
    const bool inspect=argc==4 && std::string_view(argv[3])=="--inspect-slot0";
    SaveCatalog catalog(argv[2]);
    unsigned read{},q01{};
    for(int slot=0;slot<100;++slot) {
        if(!catalog.ReadSlot(slot).header)continue;
        const auto save=ReadGameSaveSnapshot(argv[2],slot,database.properties,players.equipment);
        if(argc==3 && !read)TestRecoveryArchive(argv[2],slot,save,database.properties,players.equipment);
        const auto world=Text(save.after_inventory.arena,"world");
        const auto area=Text(save.after_inventory.arena,"area");
        if(argc==4 && slot==0){
            if(inspect){
                std::ifstream input(std::filesystem::path(argv[1])/"scenedata.cpk",std::ios::binary);
                if(!input)throw std::runtime_error("scene package is unavailable");
                PackageReader package(input);
                const auto diff=Text(save.after_inventory.arena,"diff");
                SceneMinimap map(world,diff.empty()?area:diff,[&](auto name)->std::optional<std::vector<std::uint8_t>>{
                    if(!package.Find(name))return {};
                    return package.Read(name);
                });
                const auto sameName=[](std::string_view lhs,std::string_view rhs){
                    return std::equal(lhs.begin(),lhs.end(),rhs.begin(),rhs.end(),[](unsigned char a,unsigned char b){
                        return std::toupper(a)==std::toupper(b);
                    });
                };
                const auto definition=std::find_if(database.scenes.begin(),database.scenes.end(),[&](const auto& scene){
                    return sameName(scene.world,world) && sameName(scene.scene,area);
                });
                if(definition!=database.scenes.end())map.SetSceneType(definition->type);
                for(const auto& entry:save.after_inventory.arena_cache.entries)
                    if(entry.names[0]==world && entry.names[1]==area){
                        // Fully revealed town maps have images but save no exploration masks.
                        if(map.LayerCount()!=entry.minimap_elements.size() &&
                           (!entry.minimap_elements.empty() || map.DisplayMode()==2u))
                            throw std::runtime_error("saved minimap layers differ from scene resources");
                        map.RestoreSaveSnapshot(entry.minimap_header,entry.minimap_elements);
                        std::size_t explored=0;
                        for(std::size_t i=0;i<entry.minimap_elements.size();++i){
                            map.SelectLayer(i);const auto* image=map.ActiveImage();
                            const auto stride=(image->width+31u)/32u;
                            const auto& words=entry.minimap_elements[i];
                            for(unsigned y=0;y<image->height;++y)for(unsigned x=0;x<image->width;++x){
                                const auto word=words.at(std::size_t(y)*stride+x/32u);
                                if((word & (1u<<(x%32u)))!=0u){
                                    ++explored;
                                    if(image->rgba[(std::size_t(y)*image->width+x)*4+3]!=254u)
                                        throw std::runtime_error("saved minimap center was not restored");
                                }
                            }
                        }
                        std::cout<<"minimap_header="<<entry.minimap_header<<" minimap_layers="<<entry.minimap_elements.size()<<" explored_centers="<<explored<<'\n';
                    }
                for(unsigned i=0;i<save.after_inventory.player_manager.roles.size();++i){
                    const auto& role=save.after_inventory.player_manager.roles[i];
                    for(const auto& [label,fields]:{std::pair{"basic",&role.basic_fields},std::pair{"player",&role.player_fields}})for(const auto& a:*fields){
                        std::cout<<"role="<<i<<" group="<<label<<' '<<a.name<<'=';
                        std::visit([](const auto& value){if constexpr(requires{std::cout<<value;})std::cout<<value;else std::cout<<"<binary-or-empty>";},a.value);
                        std::cout<<'\n';
                    }
                }
            } else {
            Dump(save.after_inventory.arena);Dump(save.after_inventory.camera_manager);Dump(save.after_inventory.actor_control);
            for(const auto& entry:save.after_inventory.arena_cache.entries){
                std::cout<<"cache "<<entry.names[0]<<'/'<<entry.names[1]<<" minimap="<<entry.minimap_header<<'\n';
                for(unsigned group=0;group<2;++group)for(const auto& child:entry.groups[group]){
                    std::cout<<"group="<<group<<" id="<<child.id<<'\n';Dump(child.document.Root());
                }
            }
            }
        }
        std::cout<<"slot="<<slot<<" world="<<world<<" area="<<area
                 <<" diff="<<Text(save.after_inventory.arena,"diff")
                 <<" story="<<save.game_data.mvar
                 <<" leader="<<save.after_inventory.player_manager.metadata.leading
                 <<" caches="<<save.after_inventory.arena_cache.entries.size()<<'\n';
        ++read;
        if(world=="Q01")++q01;
    }
    if(!read || (!inspect && !q01))throw std::runtime_error("no complete original Q01 saves found");
    std::cout<<"complete_original_saves="<<read<<" q01_saves="<<q01<<'\n';
    return 0;
} catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
