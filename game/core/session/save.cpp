#include "core/resources/game_path.h"
#include "core/saves/slot_publication.h"
#include "ui/game/minimap.h"
#include "ui/game/dialog.h"
#include "core/session/save.h"
#include "core/session/save_load.h"

#include "core/effects/dialog_manager_lifecycle.h"
#include "core/saves/game_save_thumbnail.h"
#include "core/saves/native_game_save_archive_buffer.h"
#include "core/characters/pal_actor_control.h"
#include "core/session/game_session.h"
#include "core/session/game_data_state.h"
#include "core/saves/game_save_snapshot.h"
#include "core/base/gbk.h"
#include "core/inventory/inventory_save.h"
#include <algorithm>
#include <bit>
#include <chrono>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace pal4::portable {
namespace {
constexpr std::uint32_t kMonsterStorageType=11;
void Require(bool valid,const char* message) {
    if(!valid)throw std::runtime_error(message);
}

bool StoresMonster(MonsterSceneRuntime& scene, MonsterSceneActor& actor) {
    if(!actor.State().words[0x654/4])return false;
    const auto& cache=scene.Monsters().Source(actor.Handle()).cache;
    const auto* attribute=cache.Root().FindAttribute("PAL4_MST_NEED_STORAGE");
    return attribute && std::bit_cast<std::int32_t>(attribute->ToInt(0))>0;
}

NativeArenaCacheSection CaptureArena(const ChapterHost& host) {
    auto cache=host.saved_arena_cache;
    NativeArenaCacheEntry current;
    const auto& arena=host.arena->description;
    current.names={arena.world,host.arena->runtime_scene.empty()?arena.scene:host.arena->runtime_scene};
    current.groups[0]=host.scene_objects->CaptureSaveChildren();
    if(auto* scene=host.monster_scene_runtime.get()) {
        for(std::size_t i=0;i<scene->ActorCount();++i) {
            auto& actor=scene->Actor(i);
            if(!StoresMonster(*scene,actor))continue;
            BinaryXmlNode root;
            root.name="soMonster";
            root.attributes={{"valName",3u,actor.Label()},
                {"valVisible",1u,std::bit_cast<std::int32_t>(actor.State().words[0x1f0/4])}};
            const auto bytes=BinaryXmlConfig::Serialize(root);
            BinaryXmlConfig document;
            Require(bytes && document.Parse(*bytes),"cannot encode live monster snapshot");
            current.groups[1].push_back({kMonsterStorageType,std::move(document)});
        }
    }
    auto minimap=host.minimap->CaptureSaveMasks();
    current.minimap_header=minimap.header;
    current.minimap_elements=std::move(minimap.elements);
    const auto existing=std::find_if(cache.entries.begin(),cache.entries.end(),
        [&](const auto& entry){return entry.names==current.names;});
    if(existing==cache.entries.end())cache.entries.push_back(std::move(current));
    else *existing=std::move(current);
    return cache;
}

PlayerManagerSaveBindings PlayerBindings(const ChapterHost& host) {
    PlayerManagerSaveBindings bindings;
    for(std::size_t i=0;i<bindings.roles.size();++i) {
        const auto& collections=host.players.Slots()[i].combat_source.Collections();
        bindings.roles[i]=PlayerManagerRoleSaveBindings{
            {collections.indexed,collections.properties,collections.learned},collections.forbidden};
        bindings.valid_words[i]=host.player_valid_words[i];
    }
    return bindings;
}

class SaveRuntime final : public IGameSaveWriterRuntime {
    ChapterHost& host_;
    std::int32_t slot_;
    std::string marker_;
    NativeGameSaveArchiveBuffer archive_;
    GameDataEntries entries_;
    NativeArenaCacheSection captured_cache_;
    bool open_{};
    static constexpr std::uint32_t file=1,stream=2,archive=3,game=0x1000,players=0x2000,
        arena=0x3000,record=0x4000,inventory=0x5000,cache=0x6000,cameras=0x7000,
        controller=0x8000,global=0x9000,pet=0xa000,playerBase=0xb000;
    static constexpr unsigned playerStride=0x1000;
    void Archive(std::uint32_t address) const {Require(open_ && address==archive,"invalid Chapter save archive");}
    static std::uint32_t PlayerToken(unsigned index) {return playerBase+index*playerStride;}
    void WriteConfig(const BinaryXmlNode& node) {Require(archive_.WriteConfig(node),"cannot encode Chapter save XML");}
    void WriteMarker(std::string_view marker) {Require(archive_.WriteMarker(marker),"cannot encode Chapter save marker");}
public:
    SaveRuntime(ChapterHost& host,std::int32_t slot):host_(host),slot_(slot),entries_(host.game_entries) {}
    const std::vector<std::byte>& Bytes() const {return archive_.Bytes();}
    const GameDataEntries& Entries() const {return entries_;}
    const NativeArenaCacheSection& CapturedCache() const {return captured_cache_;}
    std::string CurrentDirectory(std::uint32_t) override {return ".";}
    bool SetCurrentDirectory(std::string_view) override {return true;} // Filesystem ownership stays in the staged publisher.
    void CreateDirectory(std::string_view) override {throw std::logic_error("unexpected Chapter save directory operation");}
    std::uint32_t OpenWrite(std::string_view path) override {
        Require(!open_ && path=="save\\"+std::to_string(slot_)+".dat","invalid Chapter save slot");
        open_=true;return file;
    }
    std::uint32_t InitializeFileStream(std::uint32_t id) override {Require(id==file,"invalid Chapter save file");return stream;}
    std::uint32_t InitializeSaveArchive(std::uint32_t id) override {Require(id==stream,"invalid Chapter save stream");return archive;}
    void SetArchiveErrorFlag(std::uint32_t id,bool flag) override {Archive(id);Require(!flag,"unexpected Chapter archive flag");}
    void SetArchiveText(std::uint32_t id,std::string_view text) override {Archive(id);marker_=text;}
    std::uint32_t PlayerManager() override {return players;}
    std::uint32_t IsPlayer102Active(std::uint32_t id) override {
        Require(id==players,"invalid Chapter save roster");
        return host_.players.Slots()[0].role.Text("RA_MODEL")=="102";
    }
    std::uint32_t ReadWord(std::uint32_t address) override {
        if(address>=GameSaveWriter::kGlobalHeaderWord &&
           address<GameSaveWriter::kFirstGameDataWord+GameSaveWriter::kGameDataWordCount*4) {
            return std::bit_cast<std::uint32_t>(host_.game_globals[(address-GameSaveWriter::kGlobalHeaderWord)/4]);
        }
        if(address==game+4)return host_.game_clock.Offset();
        if(address==arena+0x108)return record;
        if(address==record)return host_.arena->description.id;
        if(address==arena+8 || address==arena+0xe0)return address;
        if(address==pet+0x654)return host_.pet_show;
        for(unsigned i=0;i<4;++i)
            if(address==PlayerToken(i)+0xb08)return host_.players.Slots()[i].inventory_enabled;
        throw std::logic_error("unexpected Chapter save word");
    }
    std::string ReadString(std::uint32_t address) override {
        Require(address==record+0x24,"invalid Chapter save title");
        return EncodeGbk(host_.arena->description.title);
    }
    std::uint32_t GameInstance() override {return game;}
    std::uint32_t ObjectInternalId(std::uint32_t id) override {Require(id==game,"invalid Chapter save game");return host_.game_clock.Elapsed();}
    std::uint32_t ArenaManager() override {return arena;}
    std::uint32_t PlayerByIndex(std::uint32_t id,std::uint32_t index) override {
        Require(id==players && index<4,"invalid Chapter save roster index");return PlayerToken(index);
    }
    std::uint32_t PlayerProperty(std::uint32_t component,std::uint32_t category) override {
        Require(category==4,"invalid Chapter save player property");
        for(unsigned i=0;i<4;++i)
            if(component==PlayerToken(i)+0x654)return host_.players.Slots()[i].progress.level;
        throw std::logic_error("invalid Chapter save player component");
    }
    void PrepareSaveData(std::uint32_t id) override {Archive(id);WriteMarker(marker_);}
    void WriteHeader(std::uint32_t id,const GameSaveHeader& header) override {
        Archive(id);Require(archive_.WriteBytes(std::as_bytes(std::span(&header,1))),"cannot encode Chapter save header");
    }
    void PlayMusic(std::string_view name,std::uint32_t count) override {Require(name=="wa11.wav" && count==1,"unexpected Chapter save sound");}
    void SetGameDataEntry(std::uint32_t id,std::uint32_t index,std::uint32_t value) override {
        Require(id==game,"invalid Chapter save game data");entries_.Set(index,value);
    }
    void SerializeGameData(std::uint32_t id,std::uint32_t target) override {
        Archive(target);Require(id==game,"invalid Chapter save GameData owner");
        WriteGameDataSaveSection(archive_,CaptureGameDataState({entries_,host_.game_globals,
            host_.game_clock,*host_.tutorial,host_.settings,host_.pet_show},
            host_.ui_countdown?host_.ui_countdown->Remaining():0u));
    }
    std::uint32_t Inventory() override {return inventory;}
    void SerializeInventory(std::uint32_t id,std::uint32_t target) override {
        Archive(target);Require(id==inventory,"invalid Chapter save inventory owner");
        WriteInventorySaveSection(archive_,*host_.inventory,host_.player_equipment->Stock());
    }
    void SerializePlayers(std::uint32_t id,std::uint32_t target) override {
        Archive(target);Require(id==players,"invalid Chapter save players owner");
        WritePlayerManagerSaveSection(archive_,CapturePlayerManagerSaveSection(
            host_.players,host_.player_equipment->Stock(),PlayerBindings(host_)));
    }
    std::uint32_t ArenaCache() override {return cache;}
    void SaveArenaCache(std::uint32_t id,std::uint32_t world,std::uint32_t scene,std::uint32_t target) override {
        Archive(target);Require(id==cache && world==arena+8 && scene==arena+0xe0,"invalid Chapter save scene cache owner");
        captured_cache_=CaptureArena(host_);
        Require(NativeArenaCacheSaveSection(archive_).Serialize(captured_cache_),"cannot encode Chapter save scene cache");
    }
    void SerializeArenaConfig(std::uint32_t id,std::uint32_t target) override {
        Archive(target);Require(id==arena,"invalid Chapter save arena owner");
        const auto& active=host_.arena->description;
        WriteMarker("ARENA_SERIALIZE_FLAG");
        WriteConfig({"ARENA",{{"area",3u,active.scene},{"diff",3u,host_.arena->runtime_scene.empty()?active.scene:host_.arena->runtime_scene},{"world",3u,active.world}},{}});
    }
    std::uint32_t CameraManager() override {return cameras;}
    void SaveCameraConfig(std::uint32_t id,std::uint32_t target) override {
        Archive(target);Require(id==cameras,"invalid Chapter save camera owner");
        const auto pose=host_.game_camera->Pose();
        WriteConfig({"CAM_MGR",{
            {"current-camera-mode",1u,std::bit_cast<std::int32_t>(host_.game_camera->Mode())},
            {"current-camera-YAW",2u,pose.angles[0]}, {"current-camera-PIT",2u,pose.angles[1]}},{}});
    }
    std::uint32_t ActorControl() override {return controller;}
    std::uint8_t SaveActorControlConfig(std::uint32_t id,std::uint32_t target) override {
        Archive(target);Require(id==controller,"invalid Chapter save ActorControl owner");
        WriteConfig({"Actor-Controller",{{"m_isNeedBlendTailAngle",1u,
            std::bit_cast<std::int32_t>(host_.controller.OriginalState().words[3])}},{}});
        return 1;
    }
    void CloseWrite(std::uint32_t id) override {Require(open_ && id==file,"invalid Chapter save close");open_=false;}
    void CaptureThumbnail(std::int32_t slot) override {Require(slot==slot_,"invalid Chapter save thumbnail slot");}
    std::uint32_t GlobalData() override {return global;}
    void SaveDialogSettings(std::uint32_t id) override {Require(id==global,"invalid Chapter save settings owner");}
    void ReleaseSaveArchive(std::uint32_t id) override {Require(!open_ && id==archive,"invalid Chapter save release");}
    std::uint32_t PetManager() override {return pet;}
};

void WriteFile(const std::filesystem::path& path,std::span<const std::byte> bytes) {
    std::ofstream out(path,std::ios::binary|std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));
    out.close();
    if(!out)throw std::runtime_error("could not stage Chapter save file");
}
}

void CaptureChapterArenaCache(ChapterHost& host) {
    if(!host.arena || !host.scene_objects || !host.minimap)
        throw std::logic_error("arena cache capture requires live scene owners");
    auto captured=CaptureArena(host);
    host.saved_arena_cache=std::move(captured);
}

void RestoreChapterMonsterCache(ChapterHost& host) {
    auto* scene=host.monster_scene_runtime.get();
    if(!scene || !scene->ActorsBound())return;
    const auto& arena=host.arena->description;
    const auto& entries=host.saved_arena_cache.entries;
    const auto entry=std::find_if(entries.begin(),entries.end(),[&](const auto& value){
        return value.names[0]==arena.world && value.names[1]==(host.arena->runtime_scene.empty()?arena.scene:host.arena->runtime_scene);
    });
    if(entry==entries.end())return;
    for(const auto& child:entry->groups[1]) {
        if(child.id!=kMonsterStorageType)continue;
        const auto& root=child.document.Root();
        const auto* name=root.FindAttribute("valName");
        const auto* label=name?std::get_if<std::string>(&name->value):nullptr;
        Require(root.name=="soMonster" && child.document.MajorVersion()==1u &&
            child.document.MinorVersion()==1u && label,"invalid saved monster snapshot");
        auto* actor=scene->FindActor(*label);
        if(!actor || !StoresMonster(*scene,*actor))continue;
        const auto* visible=root.FindAttribute("valVisible");
        actor->State().words[0x1f0/4]=visible?visible->ToInt(0):0;
    }
}

bool CanSaveChapterWithItem(const ChapterHost& host) noexcept {
    return host.game && host.controller.Initialized() && host.players.Prepared() && host.arena &&
        (host.arena->catalog.monsters.empty() || (host.monster_scene_runtime && host.monster_scene_runtime->ActorsBound())) &&
        host.scene_objects && host.minimap && host.game_camera && host.tutorial && host.inventory && host.player_equipment;
}
bool CanSaveChapter(const ChapterHost& host) noexcept {
    return CanSaveChapterWithItem(host) && (host.arena->description.type!=2 ||
        (host.save_point_active && host.scene_ui.game_state==9u));
}

namespace {
bool RecoveryReady(ChapterHost& host) {
    // The original archive contains neither the VM stack nor a combat state.
    // A finished base context (or an empty stack after load) is resumable.
    if(!host.application_states || host.application_states->CurrentStateId()!=1u ||
       !ChapterWorldReady(host) || !CanSaveChapterWithItem(host) ||
       !host.controller.State().enabled || host.script_logo_context ||
       (host.chapter_jump && host.chapter_jump->InFlight()) ||
       (host.dialog && host.dialog->Visible()) || host.story_choice.View().visible ||
       host.world_map.View().visible || host.quest_dialog.Visible() ||
       host.sliding_puzzle.visible() || host.jigsaw_puzzle.visible())return false;
    const auto depth=host.game->Depth();
    return depth==0 || (depth==1 && host.game->State()==ScriptState::finished);
}
}
ChapterRecovery::CheckpointData ChapterRecovery::Capture(ChapterHost& host) {
    SaveRuntime runtime(host,0);
    Require(GameSaveWriter::SaveSlot(0,runtime)!=0,"recovery serialization failed");
    return {runtime.Bytes(),{host.game_random.Capture(),host.crt_random.Snapshot().state,
        host.game_camera->Pose().requested_distance}};
}

void ChapterRecovery::Observe(ChapterHost& host) noexcept {
    if(std::chrono::steady_clock::now()<next_ && generation_==host.scene_load_generation)return;
    Checkpoint(host);
}

void ChapterRecovery::Checkpoint(ChapterHost& host) noexcept {
    try {
        if(!RecoveryReady(host))return;
        generation_=host.scene_load_generation;
        next_=std::chrono::steady_clock::now()+std::chrono::seconds(15);
        fallback_=Capture(host);
    } catch(const std::exception& error) {
        host.trace<<"recovery checkpoint skipped: "<<error.what()<<std::endl;
    }
}

bool ChapterRecovery::Save(ChapterHost& host,const std::filesystem::path& root) noexcept {
    const auto publish=[&](const CheckpointData& point) {
        if(!PublishRecoveryArchive(root,point.archive,host.property_catalog,host.equipment_catalog,point.runtime))
            host.trace<<"recovery saved without runtime overlay"<<std::endl;
    };
    try {
        if(RecoveryReady(host)) {
            auto live=Capture(host);
            publish(live);
            fallback_=std::move(live);
            host.trace<<"recovery saved current scene"<<std::endl;
            return true;
        }
    } catch(const std::exception& error) {
        host.trace<<"recovery live capture failed: "<<error.what()<<std::endl;
    }
    if(fallback_.archive.empty())return false;
    try {
        publish(fallback_);
        host.trace<<"recovery saved last safe scene"<<std::endl;
        return true;
    } catch(const std::exception& error) {
        host.trace<<"recovery fallback failed: "<<error.what()<<std::endl;
        return false;
    }
}

void ChapterRecovery::Load(ChapterHost& host,const std::filesystem::path& root) {
    Require(!root.empty(),"invalid recovery root");
    Reset();
    LoadChapterSave(host,root/".resume",0);
    // Ordinary load consumes random numbers and selects the default distance
    // for the saved camera mode. Restore only after that work is complete.
    if(const auto runtime=ReadRecoveryRuntime(root)) {
        if(host.game_random.Restore(runtime->mt))
            host.crt_random.Seed(runtime->crt,CrtRandomSite::game);
        if(host.game_camera && runtime->distance>0.f) {
            const auto pose=host.game_camera->Pose();
            host.game_camera->SetParameters(0,pose.target,pose.angles,runtime->distance);
        }
        host.trace<<"recovery runtime restored"<<std::endl;
    } else host.trace<<"recovery using base archive only"<<std::endl;
}

void SaveChapter(ChapterHost& host,const std::filesystem::path& root,std::int32_t slot,
                 std::span<const std::uint8_t> thumbnail, ChapterSaveOrigin origin) {
    Require(slot>=0 && slot<100 && !root.empty(),"invalid Chapter save slot or root");
    Require(host.game && host.controller.Initialized() && host.players.Prepared() &&
        host.arena && host.scene_objects && host.minimap && host.game_camera && host.tutorial &&
        host.inventory && host.player_equipment,"Chapter save requires the restored live Scene owners");
    Require(origin==ChapterSaveOrigin::item || host.arena->description.type!=2 ||
        (host.save_point_active && host.scene_ui.game_state==9u),"System Save is disabled in this scene");
    Require(host.arena->catalog.monsters.empty() ||
        (host.monster_scene_runtime && host.monster_scene_runtime->ActorsBound()),
        "Chapter save requires the live monster scene owner");
    constexpr std::array<std::uint8_t,8> signature{137,80,78,71,13,10,26,10};
    Require(thumbnail.size()>=33 && std::equal(signature.begin(),signature.end(),thumbnail.begin()),
        "Chapter save thumbnail must be PNG");
    const auto bigEndian=[&](unsigned i){return std::uint32_t(thumbnail[i])<<24 |
        std::uint32_t(thumbnail[i+1])<<16 | std::uint32_t(thumbnail[i+2])<<8 | thumbnail[i+3];};
    Require(bigEndian(16)==GameSaveThumbnail::kWidth && bigEndian(20)==GameSaveThumbnail::kHeight,
        "Chapter save thumbnail must be 98x75");
    SaveRuntime runtime(host,slot);
    Require(GameSaveWriter::SaveSlot(slot,runtime)!=0,"Chapter save archive serialization failed");
    SlotPublication files(AbsoluteGamePath(root)/"save",slot);
    WriteFile(files.Archive(),runtime.Bytes());
    WriteFile(files.Preview(),std::as_bytes(thumbnail));
    const auto saved=ReadGameSaveSnapshotFile(files.Archive(),host.property_catalog,host.equipment_catalog);
    Require(saved.header.game_key==saved.game_data.elapsed_time &&
        saved.header.game_key==host.game_clock.Offset()+host.game_clock.Elapsed(),
        "staged Chapter save did not round-trip the live game clock");
    Require(saved.header.game_global==std::bit_cast<std::uint32_t>(host.game_globals[0]) &&
        saved.after_inventory.player_manager.metadata==CapturePlayerManagerMetadata(host.players,host.player_valid_words),
        "staged Chapter save did not round-trip story or player navigation");
    NativeGameSaveArchiveBuffer expected_cache,decoded_cache;
    Require(NativeArenaCacheSaveSection(expected_cache).Serialize(runtime.CapturedCache()) &&
        NativeArenaCacheSaveSection(decoded_cache).Serialize(saved.after_inventory.arena_cache) &&
        expected_cache.Bytes()==decoded_cache.Bytes(),
        "staged Chapter save did not round-trip GOB, monster and minimap cache state");
    files.Commit();
    host.game_entries=runtime.Entries();
    if(host.global_settings)host.global_settings->SetWord(44u,static_cast<std::uint32_t>(slot));
    try {if(host.save_global_settings)host.save_global_settings();}
    catch(const std::exception& e){host.trace<<"Chapter slot committed but game settings could not be written: "<<e.what()<<'\n';}
    try {if(host.sound_services)(void)host.sound_services->PlayUiSound("wa11",1);}
    catch(const std::exception& e){host.trace<<"Chapter slot committed but save sound could not play: "<<e.what()<<'\n';}
}

namespace {
bool TakeChapterSavePointRequest(ChapterHost& host) {
    if(host.save_point_active || host.scene_ui.game_state!=1u || !host.scene_objects ||
       !host.scene_objects->TakeSavePointRequest())return false;
    host.save_point_active=true;
    return true;
}

void FinishChapterSavePoint(ChapterHost& host) {
    if(!std::exchange(host.save_point_active,false))return;
    host.players.RefillSavePointVitals();
    Require(host.effect_playback!=nullptr,"SavePoint requires the Scene effect owner");
    (void)host.effect_playback->CreateAt("H_XS027",host.players.Slots()[host.players.Leader()].position,1,false);
}
}

struct ChapterSavePointStateOwner::Impl final:IChapterState {
    ChapterHost& host;
    ChapterApplicationStates* application;
    ChapterStateRegistry& registry;
    ChapterSavePointPresentation presentation;
    ChapterClock::time_point entered_at{};
    bool active{},closed{};

    static ChapterApplicationStates& Application(ChapterHost& host) {
        Require(host.application_states!=nullptr,"SavePoint requires the initialized Chapter registry");
        return *host.application_states;
    }
    Impl(ChapterHost& host,ChapterSavePointPresentation presentation)
        :host(host),application(&Application(host)),registry(application->CombatComposition().States()),
         presentation(std::move(presentation)) {
        Require(this->presentation.open && this->presentation.visible && this->presentation.render &&
            this->presentation.close,"SavePoint requires the live SaveWindow presentation");
    }
    std::uint32_t Id() const noexcept override{return 9u;}
    bool Enter(std::uint32_t previous,std::uint32_t argument) override {
        Require(!closed && !active && previous==1u && argument==0u &&
                host.scene_ui.game_state==1u && host.save_point_active,"invalid SavePoint state entry");
        try{
            host.console.SetVisibilityWord(0u);
            host.scene_ui.game_state=9u;
            presentation.open();
            host.free_control_active=false;
            host.confirm_pending=false;
            host.confirm_suppressed=host.input_confirm;
            host.movement_input_gate.Arm(host.input_x,host.input_y);
            host.input_x=host.input_y=0;
            host.direction_input.Reset();
            entered_at=ChapterClock::now();
            active=true;
            return true;
        }catch(...){
            host.save_point_active=false;
            host.scene_ui.game_state=1u;
            presentation.close();
            throw;
        }
    }
    void Leave(std::uint32_t next) override {
        if(!active)return;
        active=false;
        host.animation_start+=ChapterClock::now()-entered_at;
        host.scene_ui.game_state=1u;
        if(next==1u && host.controller.State().enabled)host.scene_ui.OnWorldActorEvent(true);
        host.confirm_pending=false;
        host.confirm_suppressed=host.input_confirm;
        presentation.close();
        if(next==1u && !closed)FinishChapterSavePoint(host);
        else host.save_point_active=false;
    }
    std::uint32_t Update(float) override {
        Require(active,"SavePoint update outside Save state");
        if(!presentation.visible() && !registry.Transition(1u,0u))
            throw std::runtime_error("Scene rejected SavePoint return");
        return 1u;
    }
    void Render(std::uint32_t) override {
        Require(active,"SavePoint render outside Save state");
        presentation.render();
    }
    bool NeedsLeave() const noexcept override{return active;}
    bool CanRetire() const noexcept override{return !active;}
};

ChapterSavePointStateOwner::ChapterSavePointStateOwner(ChapterHost& host,ChapterSavePointPresentation presentation)
    :impl_(std::make_shared<Impl>(host,std::move(presentation))) {
    (void)impl_->registry.Register(impl_);
}
ChapterSavePointStateOwner::~ChapterSavePointStateOwner() {
    try{Close();}catch(...){std::terminate();}
}
bool ChapterSavePointStateOwner::OpenFromPoint() {
    auto& state=*impl_;
    if(state.closed || state.registry.CurrentStateId()!=1u || !TakeChapterSavePointRequest(state.host))return false;
    if(state.registry.Transition(9u,0u))return true;
    state.host.save_point_active=false;
    throw std::runtime_error("SavePoint state entry failed");
}
bool ChapterSavePointStateOwner::Active() const noexcept {return impl_->active;}
void ChapterSavePointStateOwner::Close() {
    auto& state=*impl_;
    if(state.closed)return;
    Require(state.host.application_states.get()==state.application,"SavePoint state must close before StopGame");
    state.closed=true;
    if(state.registry.CurrentStateId()==9u){
        if(state.registry.Faulted())state.registry.LeaveFaulted(1u);
        else if(!state.registry.Transition(1u,0u))throw std::runtime_error("Scene rejected SavePoint shutdown");
    }
    state.presentation={};
}
}
