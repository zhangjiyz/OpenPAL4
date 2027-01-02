#include "../../app/sdl/sdl_global_state.h"
#include "core/resources/binary_xml_config.h"
#include "core/session/story_synchronizer.h"
#include "core/session/game_session.h"
#include <array>
#include <bit>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace {
void Check(bool condition,const char* text){if(!condition)throw std::runtime_error(text);}
std::vector<std::uint32_t> Values(pal4::NativeDialogSettingsSnapshot& snapshot,pal4::DialogManagerState& state,std::size_t offset){
    std::vector<std::uint32_t> result;
    for(auto node=snapshot.FirstNode(state,offset),end=state.Word(offset+4u);node!=end;node=snapshot.NextNode(node,false))
        result.push_back(snapshot.NodeValue(node));
    return result;
}
struct Temp final {
    std::filesystem::path path;
    Temp():path(std::filesystem::temp_directory_path()/("pal4-sdl-global-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))){
        if(!std::filesystem::create_directory(path))throw std::runtime_error("temporary settings directory exists");
    }
    ~Temp(){std::error_code error;std::filesystem::remove_all(path,error);}
};
}
int main(int argc,char** argv){
    try {
        if(argc!=2)throw std::invalid_argument("expected original game root");
        const std::filesystem::path root(argv[1]);Temp temp;
        std::filesystem::copy_file(root/"config.cfg",temp.path/"config.cfg");
        std::filesystem::copy_file(root/"pal4.set",temp.path/"pal4.set");
        pal4::DialogManagerState baseline;pal4::NativeDialogSettingsSnapshot baseline_snapshot;
        pal4::NativeDialogSettingsFileReader reader(temp.path,baseline_snapshot);
        pal4::DialogManagerSettings::Load(baseline,reader);
        pal4::BinaryXmlConfig config;if(!config.Load(temp.path/"config.cfg"))throw std::runtime_error("config unavailable");
        pal4::portable::ChapterHost host;
        std::ostringstream log;pal4::sdl_game::ChapterSdlGlobalState global(temp.path,log);
        global.BindHost(host);
        Check(host.global_game==&global.Game() && host.global_config==&global.Config() &&
              host.global_settings==&global.Settings() && host.global_snapshot==&global.Snapshot() &&
              static_cast<bool>(host.save_global_settings),"application global owners were not bound");
        bool duplicate_rejected{};
        try{global.BindHost(host);}catch(const std::logic_error&){duplicate_rejected=true;}
        Check(duplicate_rejected,"duplicate application global binding accepted");
        Check(&global.Snapshot().State()==&global.Settings(),"snapshot and live settings differ");
        const auto* width=config.Root().FindAttribute("width");
        Check(global.Config()[0]==(width?width->ToInt(800u):800u),"original config width differs");
        for(std::size_t offset=0;offset<=112u;offset+=4u)
            Check(global.Settings().Word(offset)==baseline.Word(offset),"original settings word differs");
        for(const auto offset:{116u,132u,148u,164u})
            Check(Values(global.Snapshot(),global.Settings(),offset)==Values(baseline_snapshot,baseline,offset),"original settings tree differs");
        global.Snapshot().RecordMonsterProgress(0x1234567);
        const auto story=global.Settings().Word(184u);
        global.Snapshot().WriteStoryWord(story,100u);
        global.Snapshot().WriteStoryWord(story+4u,std::bit_cast<std::uint32_t>(-3));
        global.Snapshot().WriteStoryWord(story+37u*4u,40u);
        {
            std::array<std::int32_t,48> globals{};bool active=true;
            globals[0]=170000;globals[11]=-2;globals[47]=50;
            pal4::portable::ChapterStorySynchronizer sync(global.Snapshot(),[&]()->std::span<const std::int32_t>{
                return active?std::span<const std::int32_t>(globals):std::span<const std::int32_t>{};
            });
            global.Save();
            Check(global.Snapshot().StoryWord(story)==170000u &&
                  global.Snapshot().StoryWord(story+4u)==std::bit_cast<std::uint32_t>(-2) &&
                  global.Snapshot().StoryWord(story+37u*4u)==50u,"live Story mapping or signed max differs");
            globals[0]=1;globals[11]=-4;globals[47]=1;global.Save();
            Check(global.Snapshot().StoryWord(story)==170000u &&
                  global.Snapshot().StoryWord(story+4u)==std::bit_cast<std::uint32_t>(-2) &&
                  global.Snapshot().StoryWord(story+37u*4u)==50u,"Story max regressed");
            active=false;global.Save();
        }
        host.save_global_settings();
        global.Close();
        Check(!host.global_game && !host.global_config && !host.global_settings &&
              !host.global_snapshot && !host.save_global_settings,"closed application global borrows retained");
        pal4::sdl_game::ChapterSdlGlobalState restored(temp.path,log);
        Check(restored.Snapshot().HasMonsterProgress(0x1234567),"saved monster progress was lost");
        const auto restored_story=restored.Settings().Word(184u);
        Check(restored.Snapshot().StoryWord(restored_story)==170000u &&
              restored.Snapshot().StoryWord(restored_story+4u)==std::bit_cast<std::uint32_t>(-2) &&
              restored.Snapshot().StoryWord(restored_story+37u*4u)==50u,"saved Story progress was lost");
        for(const auto offset:{116u,148u,164u})
            Check(Values(restored.Snapshot(),restored.Settings(),offset)==Values(baseline_snapshot,baseline,offset),"unmodified settings tree changed");
        restored.Snapshot().RecordMonsterProgress(0x1234567);
        restored.Snapshot().RecordMonsterProgress(0x1234568);
        restored.Snapshot().RecordEventKey(0x12345678u);
        restored.Snapshot().InsertTreeValue(restored.Settings(),148u,0x1234567u);
        restored.Snapshot().RecordEquipmentProgress(0x1234567);
        const auto expected_monsters=Values(restored.Snapshot(),restored.Settings(),132u);
        const auto expected_events=Values(restored.Snapshot(),restored.Settings(),116u);
        const auto expected_items=Values(restored.Snapshot(),restored.Settings(),148u);
        const auto expected_equipment=Values(restored.Snapshot(),restored.Settings(),164u);
        restored.Save();restored.Close();
        pal4::sdl_game::ChapterSdlGlobalState again(temp.path,log);
        Check(Values(again.Snapshot(),again.Settings(),132u)==expected_monsters &&
              Values(again.Snapshot(),again.Settings(),116u)==expected_events &&
              Values(again.Snapshot(),again.Settings(),148u)==expected_items &&
              Values(again.Snapshot(),again.Settings(),164u)==expected_equipment,
              "progress across repeated save and reopen changed");
        Check(again.Snapshot().HasMonsterProgress(0x1234567) && again.Snapshot().HasMonsterProgress(0x1234568),
              "monster progress across repeated sessions lost");
        again.Close();
        Temp empty;std::filesystem::copy_file(root/"config.cfg",empty.path/"config.cfg");
        pal4::sdl_game::ChapterSdlGlobalState defaults(empty.path,log);
        const auto expected=pal4::GlobalDataSettings::DefaultState();
        for(std::size_t i=0;i<expected.words.size();++i)
            Check(defaults.Settings().Word(i*4u)==expected.words[i],"missing settings default differs");
        Check(defaults.Settings().Byte(20u)==expected.byte_14,"missing settings default flag differs");
        defaults.Close();
        {
            Temp damaged;
            std::filesystem::copy_file(root/"config.cfg",damaged.path/"config.cfg");
            // Preserve a pre-existing backup and recover without overwriting it.
            const auto path=damaged.path/"pal4.set";
            const auto old=damaged.path/"pal4.set.corrupt-1.bak";
            { std::ofstream out(old,std::ios::binary);out<<"prior backup"; }
            { std::ofstream out(path,std::ios::binary);out<<"truncated"; }
            const auto read=[](const std::filesystem::path& file){
                std::ifstream in(file,std::ios::binary);
                return std::string(std::istreambuf_iterator<char>(in),{});
            };
            pal4::sdl_game::ChapterSdlGlobalState recovered(damaged.path,log);
            Check(recovered.SettingsRecoveryBackup().has_value() &&
                  *recovered.SettingsRecoveryBackup()==damaged.path/"pal4.set.corrupt-2.bak" &&
                  read(*recovered.SettingsRecoveryBackup())=="truncated" &&
                  read(old)=="prior backup" && read(path)=="truncated",
                  "damaged settings were not preserved before recovery");
            for(std::size_t i=0;i<expected.words.size();++i)
                Check(recovered.Settings().Word(i*4u)==expected.words[i],"recovery defaults differ");
            recovered.Save();recovered.Close();
            Check(read(*recovered.SettingsRecoveryBackup())=="truncated" && read(old)=="prior backup",
                  "saving recovered settings damaged a backup");
            pal4::sdl_game::ChapterSdlGlobalState reopened(damaged.path,log);
            Check(!reopened.SettingsRecoveryBackup(),"valid recovered settings were classified as corrupt");
            reopened.Close();
        }
        {
            Temp unreadable;
            std::filesystem::copy_file(root/"config.cfg",unreadable.path/"config.cfg");
            std::filesystem::create_directory(unreadable.path/"pal4.set");
            bool io_error=false;
            try { pal4::sdl_game::ChapterSdlGlobalState denied(unreadable.path,log); }
            catch(const std::filesystem::filesystem_error&) { io_error=true; }
            Check(io_error && std::filesystem::is_directory(unreadable.path/"pal4.set") &&
                  !std::filesystem::exists(unreadable.path/"pal4.set.corrupt-1.bak"),
                  "unreadable settings were mistaken for missing or corrupt");
        }
        {
            Temp malformed;
            std::filesystem::copy_file(root/"config.cfg",malformed.path/"config.cfg");
            std::filesystem::copy_file(root/"pal4.set",malformed.path/"pal4.set");
            const auto path=malformed.path/"pal4.set";
            const auto size=std::filesystem::file_size(path);
            Check(size>8,"original settings fixture too small");
            std::filesystem::resize_file(path,size-1);
            pal4::sdl_game::ChapterSdlGlobalState recovered(malformed.path,log);
            Check(recovered.SettingsRecoveryBackup() &&
                  std::filesystem::file_size(*recovered.SettingsRecoveryBackup())==size-1 &&
                  std::filesystem::file_size(path)==size-1,
                  "malformed XML settings were not preserved");
            recovered.Close();
            pal4::sdl_game::ChapterSdlGlobalState retry(malformed.path,log);
            Check(retry.SettingsRecoveryBackup()==recovered.SettingsRecoveryBackup() &&
                  !std::filesystem::exists(malformed.path/"pal4.set.corrupt-2.bak"),
                  "restart created redundant copies of the same broken settings");
            retry.Close();
        }
        {
            Temp hostile;
            std::filesystem::copy_file(root/"config.cfg",hostile.path/"config.cfg");
            const auto path=hostile.path/"pal4.set";
            { std::ofstream out(path,std::ios::binary);const char count[]{char(0xff),char(0xff),char(0xff),char(0x7f)};out.write(count,4); }
            pal4::sdl_game::ChapterSdlGlobalState recovered(hostile.path,log);
            Check(recovered.SettingsRecoveryBackup() &&
                  std::filesystem::file_size(*recovered.SettingsRecoveryBackup())==4,
                  "hostile settings count was not bounded and preserved");
            recovered.Close();
        }
        bool rejected{};try{(void)defaults.Snapshot();}catch(const std::logic_error&){rejected=true;}
        Check(rejected,"closed settings snapshot remained accessible");
        std::cout<<"original config and shared settings lifecycle passed\n";
        return 0;
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
