#include "app/sdl/vulkan_player_options.h"
#include "app/sdl/render_preference_store.h"
#include "core/effects/dialog_manager_settings.h"
#include "core/saves/native_dialog_settings_snapshot.h"
#include "core/session/game_session.h"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <stdexcept>

using namespace pal4;
using namespace pal4::portable;
using namespace pal4::sdl_game;
namespace {
void Check(bool value,const char* why){if(!value)throw std::runtime_error(why);}
PlayerSettingOption& Row(std::vector<PlayerSettingOption>& rows,const char* id){
    const auto it=std::find_if(rows.begin(),rows.end(),[&](const auto& row){return row.id==id;});
    if(it==rows.end())throw std::runtime_error("missing settings row");return *it;
}
void CheckVirtualPad(){
    ChapterHost host;
    VulkanPlayerOptions options(host);
    const auto desktop=options.Read();
    Check(std::none_of(desktop.begin(),desktop.end(),[](const auto& row){return row.id=="ForceVirtualPad";}),
          "touch-only option on desktop");
    int writes{};
    options.ConfigureVirtualPad(false,[&](bool enabled){Check(enabled,"wrong force value");++writes;});
    auto rows=options.Read();
    auto& pad=Row(rows,"ForceVirtualPad");
    Check(pad.section=="Controller" && pad.enabled && pad.value==0,"virtual pad row");
    pad.value=1;options.Apply(rows);options.Apply(rows);
    Check(writes==1 && options.ForceVirtualPad(),"virtual pad was not persisted exactly once");
    options.ConfigureVirtualPad(true,[](bool){throw std::runtime_error("read only");});
    pad.value=0;
    bool rejected=false;
    try {options.Apply(rows);}catch(const std::runtime_error&){rejected=true;}
    Check(rejected && options.ForceVirtualPad(),"failed setting write changed active layout");
}
void CheckRendering(){
    ChapterHost host;
    host.distance=std::make_unique<DistanceOptimization>();
    const float baseThreshold=host.distance->Threshold();
    VulkanPlayerOptions options(host);
    const auto original=options.Read();
    Check(std::none_of(original.begin(),original.end(),[](const auto& row){
        return row.id=="FrameRateLimit" || row.id=="Anisotropy" || row.id=="RenderDistance";
    }),"render settings require platform persistence");
    int saves=0;
    vulkan::RenderPreferences saved;
    const auto save=[&](vulkan::RenderPreferences prefs){++saves;saved=prefs;};
    options.ConfigureRendering({45,3,9},save);
    auto defaults=options.Read();
    Check(Row(defaults,"FrameRateLimit").value==0 && Row(defaults,"Anisotropy").value==0 &&
        Row(defaults,"RenderDistance").value==0 && host.render_distance_multiplier==1,
        "invalid platform preferences were not normalized");
    options.ConfigureRendering({60,8,3},save);
    Check(host.render_distance_multiplier==3 && host.distance->Threshold()==baseThreshold*3,
        "loaded distance was not applied to the active scene");
    auto rows=options.Read();
    auto& fps=Row(rows,"FrameRateLimit");
    auto& af=Row(rows,"Anisotropy");
    auto& distance=Row(rows,"RenderDistance");
    Check(rows.size()==original.size()+3 && fps.section=="Display" && af.section=="Display" &&
        distance.section=="Display" && &distance==&af+1 && distance.enabled && distance.value==2 &&
        distance.choices==std::vector<std::string>{"1×","2×","3×","4×","5×","6×","7×","8×"} &&
        fps.enabled && af.enabled && fps.value==2 && af.value==3 &&
        fps.choices==std::vector<std::string>{"不限制","30 FPS","60 FPS","90 FPS","120 FPS"} &&
        af.choices==std::vector<std::string>{"关闭","2×","4×","8×","16×"},"render choices and selection");
    options.Apply(rows);
    Check(!saves,"unchanged preferences were saved");
    fps.value=3;af.value=5;
    bool rejected=false;
    try{options.Apply(rows);}catch(const std::invalid_argument&){rejected=true;}
    Check(rejected && !saves,"invalid filtering partially saved frame rate");
    af.value=4;
    distance.value=8;rejected=false;
    try{options.Apply(rows);}catch(const std::invalid_argument&){rejected=true;}
    Check(rejected && !saves && host.render_distance_multiplier==3,"invalid distance partially applied render preferences");
    distance.value=7;
    std::reverse(rows.begin(),rows.end());
    options.Apply(rows);
    auto current=options.Read();
    Check(saves==1 && saved==vulkan::RenderPreferences{90,16,8} && Row(current,"RenderDistance").value==7 &&
        Row(current,"FrameRateLimit").value==3 && Row(current,"Anisotropy").value==4,"combined render save");
    Row(current,"FrameRateLimit").value=0;
    options.Apply(current);
    Check(saves==2 && saved==vulkan::RenderPreferences{0,16,8},"frame limit reset affected other render preferences");
    Row(current,"RenderDistance").value=4;
    options.Apply(current);
    Check(saves==3 && saved==vulkan::RenderPreferences{0,16,5} && host.render_distance_multiplier==5 &&
        host.distance->Threshold()==baseThreshold*5,"distance-only edit did not apply independently");
    options.ConfigureRendering(saved,[](auto){throw std::runtime_error("save failed");});
    Row(current,"Anisotropy").value=0;
    Row(current,"RenderDistance").value=0;
    bool failed=false;
    try{options.Apply(current);}catch(const std::runtime_error&){failed=true;}
    auto retained=options.Read();
    Check(failed && Row(retained,"Anisotropy").value==4 && Row(retained,"RenderDistance").value==4 &&
        host.render_distance_multiplier==5 && host.distance->Threshold()==baseThreshold*5,
        "failed save changed displayed or active preferences");
    options.ConfigureRendering({},{});
    Check(options.Read().size()==original.size(),"removing save callback retained render rows");
}
}
int main(){
    CheckVirtualPad();
    CheckRendering();
    const auto stamp=std::chrono::steady_clock::now().time_since_epoch().count();
    const auto path=std::filesystem::temp_directory_path()/("pal4-vulkan-options-"+std::to_string(stamp)+".set");
    const auto root=path.parent_path()/path.stem();
    Check(vulkan::LoadRenderPreferences(root)==vulkan::RenderPreferences{},"missing render settings");
    for(auto rate:vulkan::FrameRateLimits)for(auto level:vulkan::AnisotropyLevels){
        const vulkan::RenderPreferences requested{rate,level};
        vulkan::SaveRenderPreferences(root,requested);
        Check(vulkan::LoadRenderPreferences(root)==requested,"render settings round trip");
    }
    for(auto distance:vulkan::RenderDistanceLevels){
        const vulkan::RenderPreferences requested{90,4,distance};
        vulkan::SaveRenderPreferences(root,requested);
        Check(vulkan::LoadRenderPreferences(root)==requested,"distance round trip");
    }
    for(const auto* suffix:{""," 0"," 9"," -1"," 2.5"," invalid"}){
        std::ofstream(root/"pal4-render.cfg")<<"PAL4Render1 60 8"<<suffix;
        Check(vulkan::LoadRenderPreferences(root)==vulkan::RenderPreferences{60,8,1},"legacy or invalid distance fallback");
    }
    std::ofstream(root/"pal4-render.cfg")<<"PAL4Render1 60 23";
    Check(vulkan::LoadRenderPreferences(root)==vulkan::RenderPreferences{60,1},"invalid filter fallback");
    std::ofstream(root/"pal4-render.cfg")<<"PAL4Render1 120";
    Check(vulkan::LoadRenderPreferences(root)==vulkan::RenderPreferences{},"truncated render settings");
    std::filesystem::remove(root/"pal4-render.cfg");
    std::filesystem::remove(root);
    ChapterHost host;DialogManagerState state{};NativeDialogSettingsSnapshot snapshot;snapshot.Reset(state);
    snapshot.SetAudioLevel(0,.8f);snapshot.SetAudioLevel(1,.6f);snapshot.SetAudioLevel(2,.6f);
    host.global_settings=&state;host.global_snapshot=&snapshot;
    host.settings_store=std::make_unique<FileSettingsStore>(path);
    int saves=0,audio_calls=0;float music=0,sound=0;
    host.save_global_settings=[&]{++saves;};
    VulkanPlayerOptions options(host,[&](float m,float s){++audio_calls;music=m;sound=s;},"SDL");
    auto rows=options.Read();
    const auto& quality=Row(rows,"GraphicsQuality");
    const int initial=Settings{}.ReduceDistantDetail()?1:0;
    Check(quality.enabled && quality.section=="Display" && quality.label=="画质档" && quality.value==initial &&
        quality.choices==std::vector<std::string>{"完整远景","流畅远景"},"quality defaults and choices");
    auto& resume=Row(rows,"FieldBattleMusicResume");
    Check(resume.enabled && resume.value==0 && resume.section=="Game" &&
        resume.label=="增强功能：野外遇怪后续播场景音乐","field battle music default");
    resume.value=1;
    Check(Row(rows,"MusicVolume").value==80 && Row(rows,"SoundVolume").value==60,"saved levels");
    Check(!Row(rows,"Tutorial").enabled && !Row(rows,"LeftDeadzone").enabled,"unsupported options disabled");
    Row(rows,"MusicVolume").value=25;Row(rows,"SoundVolume").value=40;Row(rows,"VoiceEnabled").value=0;
    Row(rows,"ClipDistance").value=1-Row(rows,"ClipDistance").value;
    const auto expectedClip=Row(rows,"ClipDistance").value;
    options.Apply(rows);
    Check(saves==1 && audio_calls==1 && music==.25f && sound==.4f,"live mixer and save");
    Check(snapshot.AudioLevel(0)==.25f && snapshot.AudioLevel(1)==.4f && snapshot.AudioLevel(2)==.4f,"native levels");
    Check(!host.settings.dialogue_voice_enabled && !host.settings_store->Load().dialogue_voice_enabled && !state.Byte(20u),"voice persistent");
    Check(host.settings.field_battle_music_resume && FileSettingsStore(path).Load().field_battle_music_resume,
        "voice and battle music did not persist together");
    Check(!FileSettingsStore(path).Load().reduce_distant_detail_override.has_value(),
        "unrelated apply should preserve platform quality defaults");
    for(int value:{1-initial,initial}){
        auto draft=options.Read();
        Row(draft,"GraphicsQuality").value=value;
        options.Apply(draft);
        const auto saved=FileSettingsStore(path).Load();
        Check(saved.reduce_distant_detail_override.has_value() && saved.ReduceDistantDetail()==(value!=0) &&
            saved==host.settings && saved.field_battle_music_resume && saves==1 && audio_calls==1,
            "graphics quality did not persist independently");
    }
    auto persisted=options.Read();
    Check(Row(persisted,"FieldBattleMusicResume").value==1,"field battle music not reflected in settings");
    Row(persisted,"FieldBattleMusicResume").value=0;
    std::reverse(persisted.begin(),persisted.end());
    options.Apply(persisted);
    Check(!host.settings.field_battle_music_resume && !FileSettingsStore(path).Load().field_battle_music_resume &&
        !host.settings.dialogue_voice_enabled && saves==1 && audio_calls==1,"portable toggle affected original settings");
    Check(state.Word(12u)==static_cast<std::uint32_t>(expectedClip),"distance setting persisted to original owner");
    auto invalid=options.Read();Row(invalid,"Tutorial").value=1-Row(invalid,"Tutorial").value;
    bool rejected=false;try{options.Apply(invalid);}catch(const std::invalid_argument&){rejected=true;}
    Check(rejected && saves==1 && audio_calls==1,"unsupported edit rejected before side effects");
    invalid=options.Read();Row(invalid,"GraphicsQuality").value=2;rejected=false;
    try{options.Apply(invalid);}catch(const std::invalid_argument&){rejected=true;}
    Check(rejected && FileSettingsStore(path).Load()==host.settings,"out-of-range quality accepted");
    invalid=options.Read();invalid.pop_back();rejected=false;
    try{options.Apply(invalid);}catch(const std::invalid_argument&){rejected=true;}
    Check(rejected && saves==1,"incomplete request rejected");
    std::filesystem::remove(path);
}
