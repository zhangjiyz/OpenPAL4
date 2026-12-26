#include "vulkan_player_options.h"
#include "core/saves/native_dialog_settings_snapshot.h"
#include "core/effects/dialog_manager_settings.h"
#include "core/session/game_session.h"
#include "ui/game/dialog.h"
#include "core/effects/atomic_distance.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace pal4::sdl_game {
namespace {
std::vector<std::string> Percent(int maximum){
    std::vector<std::string> result;result.reserve(static_cast<std::size_t>(maximum)+1);
    for(int n=0;n<=maximum;++n)result.push_back(std::to_string(n)+"%");
    return result;
}
int Level(float value){
    if(!std::isfinite(value))throw std::runtime_error("invalid saved audio level");
    return std::clamp(static_cast<int>(std::lround(std::clamp(value,0.f,1.f)*100.f)),0,100);
}
portable::PlayerSettingOption RenderOption(const char* id,const char* label,const auto& levels,
                                           std::uint32_t value,const char* first,const char* suffix){
    portable::PlayerSettingOption row{id,"Display",label,{first}};
    for(std::size_t i=1;i<levels.size();++i)row.choices.push_back(std::to_string(levels[i])+suffix);
    row.value=static_cast<int>(std::find(levels.begin(),levels.end(),value)-levels.begin());
    return row;
}
}
VulkanPlayerOptions::VulkanPlayerOptions(portable::ChapterHost& host,ApplyAudio audio,std::string backend)
    :host_(host),audio_(std::move(audio)),controller_backend_(std::move(backend)){}

void VulkanPlayerOptions::ConfigureRendering(vulkan::RenderPreferences prefs,
                                             std::function<void(vulkan::RenderPreferences)> save){
    rendering_=prefs.Normalized();
    host_.SetRenderDistanceMultiplier(rendering_.renderDistance);
    save_rendering_=std::move(save);
}

void VulkanPlayerOptions::ConfigureVirtualPad(bool force,std::function<void(bool)> save){
    force_virtual_pad_=force;
    save_virtual_pad_=std::move(save);
}

std::vector<portable::PlayerSettingOption> VulkanPlayerOptions::Read() const {
    const bool global=host_.global_snapshot && host_.global_settings && bool(host_.save_global_settings);
    const bool live_audio=global && bool(audio_);
    const bool voice=global && bool(host_.settings_store);
    auto* snapshot=host_.global_snapshot;
    const std::vector<std::string> toggle{"关闭","开启"};
    std::vector<portable::PlayerSettingOption> rows{
        {"GraphicsQuality","Display","画质档",{"完整远景","流畅远景"},
            host_.settings.ReduceDistantDetail()?1:0,bool(host_.settings_store)},
        {"MusicVolume","Audio","音乐音量",Percent(100),snapshot?Level(snapshot->AudioLevel(0)):100,live_audio,false},
        {"SoundVolume","Audio","音效音量",Percent(100),snapshot?Level(snapshot->AudioLevel(1)):100,live_audio,false},
        {"VoiceEnabled","Audio","剧情配音",toggle,host_.settings.dialogue_voice_enabled?1:0,voice},
        {"Sequence","Game","行动条显示",{"我方","敌方","全部"},host_.global_settings?int(std::min(host_.global_settings->Word(4u),2u)):0,false},
        {"AutoSave","Game","自动存档",{"关闭","开启","询问"},host_.global_settings?int(std::min(host_.global_settings->Word(0u),2u)):0,false},
        {"ClipDistance","Game","场景视距",{"远","近"},host_.global_settings?int(std::min(host_.global_settings->Word(12u),1u)):0,global},
        {"Tutorial","Game","游戏引导",toggle,host_.settings.tutorials_enabled?1:0,false},
        {"FieldBattleMusicResume","Game","增强功能：野外遇怪后续播场景音乐",toggle,
            host_.settings.field_battle_music_resume?1:0,bool(host_.settings_store)},
        {"ControllerEnabled","Controller","现代手柄操作",{"未支持调整"},0,false},
        {"LeftDeadzone","Controller","左摇杆死区",{"未支持调整"},0,false},
        {"RightDeadzone","Controller","右摇杆死区",{"未支持调整"},0,false},
        {"InvertCameraX","Controller","反转镜头水平轴",{"未支持调整"},0,false},
        {"InvertCameraY","Controller","反转镜头垂直轴",{"未支持调整"},0,false},
        {"ControllerBackend","Controller","连接方式",{controller_backend_.empty()?"未检测到手柄":controller_backend_},0,false}
    };
    if(save_virtual_pad_){
        const auto first=std::find_if(rows.begin(),rows.end(),[](const auto& row){return row.section=="Controller";});
        rows.insert(first,portable::PlayerSettingOption{
            "ForceVirtualPad","Controller","强制开启虚拟按键",toggle,force_virtual_pad_?1:0,true});
    }
    if(save_rendering_){
        rows.insert(rows.begin()+1,{
            RenderOption("FrameRateLimit","帧率上限",vulkan::FrameRateLimits,rendering_.frameRateLimit,"不限制"," FPS"),
            RenderOption("Anisotropy","各向异性过滤",vulkan::AnisotropyLevels,rendering_.anisotropy,"关闭","×"),
            RenderOption("RenderDistance","渲染距离",vulkan::RenderDistanceLevels,rendering_.renderDistance,"1×","×")
        });
    }
    return rows;
}

void VulkanPlayerOptions::Apply(const std::vector<portable::PlayerSettingOption>& requested){
    const auto before=Read();std::unordered_set<std::string> ids;
    auto pending=host_.settings;
    auto rendering=rendering_;
    bool forceVirtualPad=force_virtual_pad_;
    bool voiceChanged=false,audioChanged=false,clipChanged=false;
    int music=0,sound=0,clip=0;
    for(const auto& option:requested){
        const auto old=std::find_if(before.begin(),before.end(),[&](const auto& row){return row.id==option.id;});
        if(old==before.end() || !ids.insert(option.id).second || option.value<0 ||
           static_cast<std::size_t>(option.value)>=old->choices.size() || (!old->enabled && option.value!=old->value))
            throw std::invalid_argument("invalid player options request");
        const bool changed=old->value!=option.value;
        if(option.id=="MusicVolume"){music=option.value;audioChanged|=changed;}
        else if(option.id=="SoundVolume"){sound=option.value;audioChanged|=changed;}
        else if(option.id=="VoiceEnabled"){pending.dialogue_voice_enabled=option.value!=0;voiceChanged=changed;}
        else if(option.id=="FieldBattleMusicResume")pending.field_battle_music_resume=option.value!=0;
        else if(option.id=="GraphicsQuality" && changed)pending.reduce_distant_detail_override=option.value!=0;
        else if(option.id=="FrameRateLimit")rendering.frameRateLimit=vulkan::FrameRateLimits[option.value];
        else if(option.id=="Anisotropy")rendering.anisotropy=vulkan::AnisotropyLevels[option.value];
        else if(option.id=="RenderDistance")rendering.renderDistance=vulkan::RenderDistanceLevels[option.value];
        else if(option.id=="ForceVirtualPad")forceVirtualPad=option.value!=0;
        else if(option.id=="ClipDistance"){clip=option.value;clipChanged=changed;}
    }
    if(ids.size()!=before.size())throw std::invalid_argument("incomplete player options request");
    if(forceVirtualPad!=force_virtual_pad_){
        save_virtual_pad_(forceVirtualPad);
        force_virtual_pad_=forceVirtualPad;
    }
    if(rendering!=rendering_){
        save_rendering_(rendering);
        rendering_=rendering;
        host_.SetRenderDistanceMultiplier(rendering_.renderDistance);
    }
    // Commit portable preferences together. A graphics-only or enhancement-only edit
    // must not rewrite the original global data or touch mixer levels.
    if(pending!=host_.settings){
        host_.settings_store->Save(pending);host_.settings=pending;
    }
    if(!voiceChanged && !audioChanged && !clipChanged)return;
    if(voiceChanged)host_.global_settings->SetByte(20u,pending.dialogue_voice_enabled);
    if(audioChanged){
        host_.global_snapshot->SetAudioLevel(0,music/100.f);
        host_.global_snapshot->SetAudioLevel(1,sound/100.f);
        host_.global_snapshot->SetAudioLevel(2,sound/100.f);
        audio_(music/100.f,sound/100.f);
    }
    if(clipChanged){
        host_.global_settings->SetWord(12u,static_cast<std::uint32_t>(clip));
        if(host_.distance)host_.distance->SetScaleOption(static_cast<unsigned>(clip));
    }
    host_.save_global_settings();
}
}
