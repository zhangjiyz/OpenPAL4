#include "core/saves/save_catalog.h"
#include "core/saves/native_game_save_archive_buffer.h"
#include "ui/game/save_row_title.h"
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace pal4;using namespace pal4::portable;
namespace {
void Check(bool v){if(!v)throw std::runtime_error("save catalog contract");}
void Write(const std::filesystem::path& root,int slot,const std::vector<std::byte>& bytes){
    std::ofstream out(root/"save"/(std::to_string(slot)+".dat"),std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));Check(bool(out));
}
void Original(const std::filesystem::path& root){
    SaveCatalog catalog(root);unsigned found=0;
    for(unsigned page=0;page<SaveCatalog::pages;++page)for(const auto& row:catalog.ReadPage(page)){
        if(!row.header){Check(!std::filesystem::exists(root/"save"/(std::to_string(row.slot)+".dat")));continue;}
        NativeGameSaveArchiveBuffer output;Check(output.WritePrefix(row.header->marker,row.header->header));
        std::vector<std::byte> prefix(output.Bytes().size());
        std::ifstream in(root/"save"/(std::to_string(row.slot)+".dat"),std::ios::binary);
        in.read(reinterpret_cast<char*>(prefix.data()),static_cast<std::streamsize>(prefix.size()));
        Check(bool(in) && prefix==output.Bytes());++found;
    }
    Check(found>0);std::cout<<"original save headers rebuilt byte-for-byte: "<<found<<" slots\n";
}
}
int main(int argc,char** argv){try{
    const auto root=std::filesystem::temp_directory_path()/"pal4-save-catalog"/std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    std::filesystem::create_directories(root/"save");NativeGameSaveArchiveBuffer output;GameSaveHeader header;
    header.player_models={101,102,103,104};header.player_properties={3,4,5,6};header.game_global=10201;
    const std::string marker="\xb0\xd7";
    Check(output.WritePrefix(marker,header));for(int slot:{0,9,10,99})Write(root,slot,output.Bytes());
    auto broken=output.Bytes();const std::int32_t negative=-1;std::memcpy(broken.data(),&negative,4);Write(root,2,broken);
    SaveCatalog catalog(root);const auto first=catalog.ReadPage(0),second=catalog.ReadPage(1),last=catalog.ReadPage(9);
    Check(first[0].header && first[0].header->marker==marker && first[0].header->header.player_properties==header.player_properties);
    Check(!first[1].header && !first[1].error.empty() && !first[2].header && !first[2].error.empty());
    Check(first[9].header && first[9].slot==9 && second[0].header && second[0].slot==10 && last[9].header && last[9].slot==99);
    header.arena_record_id=235;
    const OriginalSceneDefinition scenes[]={{42,0,0,"Q01","1","其他"},{235,0,0,"M06","1","女萝岩一层"}};
    for(const std::string malformed:{"\xfe\xfe","\x81","\x81\x30"}){
        Check(output.WritePrefix(malformed,header));Write(root,0,output.Bytes());
        auto page=catalog.ReadPage(0);
        Check(page[0].header && page[0].error.empty() && page[0].header->marker==malformed);
        Check(SaveRowTitle(page[0],scenes)=="女萝岩一层" && SaveRowTitle(page[0],{}).empty());
        Check(page[0].problem==SaveSlotProblem::invalid_title);
        Check(page[9].header && SaveRowTitle(page[9],scenes)=="白" && page[9].problem==SaveSlotProblem::none);
        Check(catalog.ReadSlot(0).header->marker==malformed);
    }
    SaveSlotSummary embedded;
    embedded.header=NativeGameSaveSummary{std::string("ok\0\xfe\xfe",5),header};
    Check(SaveRowTitle(embedded,scenes)=="ok" && embedded.problem==SaveSlotProblem::none);
    Check(catalog.ReadSlot(3).problem==SaveSlotProblem::none);
    Check(catalog.ReadSlot(2).problem==SaveSlotProblem::unreadable);
    for(int slot:{-1,100}){bool rejected=false;try{catalog.ReadSlot(slot);}catch(const std::out_of_range&){rejected=true;}Check(rejected);}
    bool rejected=false;try{catalog.ReadPage(10);}catch(const std::out_of_range&){rejected=true;}Check(rejected);
    if(argc>1)Original(argv[1]);
    std::cout<<"read-only page mapping, raw CP936 markers, missing/corrupt rows and range checks passed\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
