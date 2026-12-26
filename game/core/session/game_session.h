#pragma once
#include "core/scene/native_arena_cache_save_section.h"
#include "core/resources/game_config_initializer.h"

#include "core/scene/game_scene_renderer.h"
#include "core/session/shadow_frame.h"
#include "core/session/graphics_handoff.h"

#include "core/characters/actor.h"
#include "core/effects/atomic_distance.h"
#include "core/session/jump.h"
#include "core/session/weather.h"
#include "core/session/ui_countdown.h"
#include "core/scene/world.h"
#include "core/characters/movement.h"
#include "core/scripting/script.h"
#include "core/scripting/script_stack.h"
#include "core/session/game_services.h"
#include "core/session/jigsaw_puzzle.h"
#include "core/scripting/time_script.h"
#include "core/scripting/script_module_cache.h"
#include "core/characters/monster_scene_scripts.h"
#include "core/combat/scripts.h"
#include "core/scene/application_states.h"
#include "core/session/monster_gameplay.h"
#include "core/characters/player_scene_scripts.h"
#include "core/characters/player_blend.h"
#include "core/session/monster_scene_owner.h"
#include "core/objects/game_object_orientation_updater.h"
#include "core/effects/screen_effect.h"
#include "media/media.h"
#include "media/audio/sound.h"
#include "core/resources/original_action_metadata_cache.h"
#include "core/base/gbk.h"

#include "core/scripting/story_choice.h"
#include "core/scene/world_map.h"
#include "core/inventory/portable_trade.h"
#include "core/inventory/portable_forge.h"
#include "core/inventory/portable_enchantment.h"
#include "core/inventory/portable_strengthening.h"
#include "core/scripting/quest_dialog.h"
#include "core/saves/settings.h"
#include "core/scripting/game_console.h"
#include "core/session/status_windows.h"
#include "core/session/damage_feedback.h"
#include "core/resources/original_database.h"
#include "core/characters/role.h"
#include "core/characters/player.h"
#include "core/characters/controller.h"
#include "core/scene/arena.h"
#include "core/scene/arena_skill_state.h"
#include "core/scene/arena_source.h"
#include "core/scene/scene_objects.h"
#include "core/characters/movement_secondary_helpers.h"
#include "core/base/local_float_player_carrier.h"
#include "core/scene/machine_services.h"
#include "core/scene/scene_events.h"
#include "core/scene/scene_collision.h"
#include "core/characters/player_free_movement.h"
#include "core/characters/movement_input_gate.h"
#include "core/session/direction_input.h"
#include "core/characters/actor_control_idle.h"
#include "core/scene/scene_npcs.h"
#include "core/characters/monster_scene_runtime.h"
#include "core/characters/monster_scene_graphics.h"
#include "core/scene/scene_interaction.h"
#include "core/session/interaction_hints.h"
#include "core/inventory/inventory_services.h"
#include "core/characters/npc_action.h"
#include "core/characters/npc_walk.h"
#include "core/characters/npc_flight.h"
#include "core/characters/npc_blend.h"
#include "core/effects/effect_cylinder.h"
#include "core/effects/effect_particle.h"
#include "core/effects/effect_sequence.h"
#include "core/effects/effect_playback.h"
#include "media/audio/effect_audio.h"
#include "core/scene/gob_effect_instance.h"
#include "core/characters/controller_flash.h"
#include "core/characters/controller_invincibility.h"
#include "core/session/gameplay_crt_random.h"
#include "core/base/random_number_generator.h"
#include "core/scene/arena_services.h"
#include "core/resources/package.h"
#include "core/objects/game_camera.h"
#include "core/session/pet_owner.h"
#include "core/session/pal_object_owner.h"
#include "core/scene/camera_follow.h"
#include "core/characters/player_lock.h"
#include "core/characters/player_placement.h"
#include "core/scene/player_gob_attachment.h"
#include "core/session/npc_gob_attachment.h"
#include "core/characters/player_rotation.h"
#include "core/scene/arena_ready.h"
#include "core/session/system_ui.h"
#include "core/resources/text_catalog.h"
#include "core/session/game_clock.h"
#include "core/session/save.h"
#include "core/characters/player_action.h"
#include "core/characters/player_turn.h"
#include "core/characters/player_walk.h"
#include "core/characters/player_equipment.h"
#include "core/scene/camera_tracks.h"
#include "core/scene/floor_attributes.h"
#include "core/effects/temperature_floor_selection.h"
#include <chrono>
#include <fstream>
#include <set>
#include <map>
#include <stdexcept>
namespace pal4 { class NativeDialogSettingsSnapshot; class DialogManagerState; }
namespace pal4::portable {
class DialogAssets;
class DialogServices;
class TutorialServices;
struct TutorialView;
struct TutorialPresentation;
struct TutorialPresentationDeleter { void operator()(TutorialPresentation*) const noexcept; };
class IChapterCg;
using ChapterClock=std::chrono::steady_clock;
class ChapterGraphicsServices;
class IChapterCombatHost;
class EffectSystemRegistry;
class ChapterRewardDiscovery;
struct ChapterHost {
    bool save_point_active{};
    bool jump_key_held{},jump_key_released{},jump_key_suppressed{};
    ChapterJumpAudio jump_audio;
private:
    std::unique_ptr<ChapterGraphicsServices> graphics_;
public:
    ChapterHost();
    // Composition may replay the original CRT time() inputs for strict frame
    // comparisons. Empty source retains the real clock; do not reseed here.
    explicit ChapterHost(GameplayCrtRandom::TimeSource);
    ~ChapterHost();
    ChapterGraphicsServices* Graphics() noexcept {return graphics_.get();}
    const ChapterGraphicsServices* Graphics() const noexcept {return graphics_.get();}
    // Bind once; replacing a live resource owner requires explicit retirement.
    void BindGraphics(std::unique_ptr<ChapterGraphicsServices>);
    std::unique_ptr<ChapterSceneRenderer> scene_renderer;
    std::shared_ptr<WorldUvAnimations> scene_uv;
    std::unique_ptr<ChapterGraphicsHandoff> graphics_handoff;
    bool graphics_abandoned{};
    // Platform composition selects its current render target before the shared
    // renderer starts a frame. No native framebuffer ID enters game state.
    std::function<void(int,int)> prepare_scene_target;
    std::unique_ptr<IChapterCg> scene_cg;
    float render_scene_seconds{};
    // Borrowed from the actual gameplay UI; its destructor revokes the binding.
    IChapterStatusWindows* status_windows{};
    IChapterDamageFeedback* damage_feedback{};
    IChapterDamageProjection* damage_projection{};
    std::function<std::unique_ptr<std::istream>(std::string_view)> open_cache;
    std::string directory, name, requested_scene, error, gl_version;
    std::string game_data;
    SoundReader sound_archive;
    std::vector<std::uint8_t> ReadSound(std::string_view path) const;
    // Original database CombatArea table retained for the real floor resolver.
    std::vector<OriginalCombatArea> combat_areas;
    // An actual platform System owner may bind this write. Empty rejects a
    // nonempty battle request before it can leave the current Scene state.
    std::function<void(std::uint32_t)> set_combat_property_110;
    // Readiness/cleanup callbacks must inspect the actual Combat providers;
    // unbound callbacks reject BindRuntime and fault cleanup respectively.
    std::function<void()> validate_combat_services;
    std::function<void()> validate_combat_cleanup;
    // Called synchronously for an encounter before its Combat configuration
    // write; the platform must publish the real runtime or throw.
    std::function<void()> prepare_combat_application;
    // The platform retires its bound Combat application before StopGame
    // releases the chapter owners borrowed by that application.
    std::function<void()> stop_combat_application;
    EffectObjectCounts effect_preview_counts;
    std::shared_ptr<EffectSystemRegistry> effect_system_registry;
    std::unique_ptr<std::ifstream> effect_preview_stream;
    std::unique_ptr<PackageReader> effect_preview_package;
    std::unique_ptr<EffectDocuments> effect_preview_documents;
    std::unique_ptr<EffectTextures> effect_preview_textures;
    ParticleCounts particle_counts;
    // Original global Mersenne Twister shared by Help and Combat.
    pal4::RandomNumberGenerator game_random;
    GameplayCrtRandom crt_random;
    EffectRangeRandom effect_range_random;
    // Platform composition binds before any scene/preview EffectPlayback exists.
    // Shared readers outlive cached and nested Dialogs through their own owners.
    EffectTaskClock effect_task_clock;
    // On fatal unwind StopGame may not run. Nested dialogs stop voices while
    // playback is destroyed, so both audio owners must outlive all effects.
    std::unique_ptr<SoundServices> sound_services;
    std::unique_ptr<EffectAudio> effect_audio;
    std::unique_ptr<EffectParticle> particle_preview;
    std::unique_ptr<EffectSequence> effect_sequence;
    std::uint32_t effect_camera_object_count{};
    std::unique_ptr<EffectCameraObjectFactoryProxy> effect_camera_hosts;
    std::unique_ptr<EffectPlayback> effect_playback;
    std::unique_ptr<SceneWeather> weather;
    std::unique_ptr<ControllerFlash> controller_flash;
    std::unique_ptr<ControllerInvincibility> controller_invincibility;
    std::unique_ptr<GobEffectInstance> gob_effect_preview;
    std::ofstream playback_frames;
    unsigned playback_capture_remaining{};
    std::string playback_action;
    std::ofstream scene_effect_frames;
    unsigned scene_effect_capture_remaining{};
    std::ofstream sequence_frames;
    unsigned sequence_capture_remaining{};
    std::ofstream particle_frames;
    unsigned particle_capture_remaining{};
    std::unique_ptr<EffectCylinder> effect_preview;
    std::unique_ptr<EffectTasks> effect_preview_tasks;
    std::ofstream effect_task_frames;
    unsigned effect_preview_triangles{};
    std::unique_ptr<GameCameraSystem> game_camera;
    std::unique_ptr<CameraFollow> camera_follow;
    // A display preference, retained when loading a save recreates the scene.
    unsigned render_distance_multiplier{1};
    void SetRenderDistanceMultiplier(unsigned multiplier);
    std::unique_ptr<DistanceOptimization> distance;
    std::unique_ptr<EnvironmentDistanceState> environment_distance;
    std::array<std::unique_ptr<AtomicDistanceInstance>,4> player_distance;
    std::vector<std::unique_ptr<AtomicDistanceInstance>> object_distance,npc_distance;
    std::vector<Matrix> player_pose_frames;
    std::unique_ptr<CameraTracks> camera_tracks;
    std::ofstream camera_frames;
    std::ofstream trace;
    std::string last_diagnostic_error;
    bool capture_frame_traces{true}; // 平台可关闭高频JSONL；原脚本调用与错误日志仍保留。
    Scene scene;
    Scene instance_scene;
    std::optional<LevelDefinition> level;
    CollisionMesh collision;
    std::optional<FloorHit> floor;
    std::optional<MovementState> movement;
    MovementConfig movement_config;
    float input_x{},input_y{};MovementInputGate movement_input_gate;
    DirectionInput direction_input;
    float camera_yaw_input{},camera_pitch_input{};
    int camera_distance_steps{};
    bool camera_relative_keyboard{};
    bool modern_movement_active{};
    bool input_confirm{},confirm_pending{},confirm_suppressed{};
    ChapterClock::time_point movement_frame=ChapterClock::now();
    std::optional<ScriptContract> script_probe;
    std::optional<ScriptContract> chapter_script_probe;
    std::optional<ChapterStackContract> chapter_stack_probe;
    ScriptGlobals game_globals{};
    Settings settings;
    RoleCatalog roles;
    std::vector<UpgradeRecord> upgrades;
    EquipmentCatalog equipment_catalog;
    std::unique_ptr<PlayerEquipment> player_equipment;
    PlayerRoster players;
    ActorController controller;
    SceneUi scene_ui;
    GameConsole console;
    std::unique_ptr<FloorAttributes> floor_attributes;
    std::array<std::uint32_t,5> temperature_floor_colors{};
    std::uint32_t temperature_floor_selection{4};
    bool minimap_absence_verified{};
    std::unique_ptr<SceneMovement> game_movement;
    std::unique_ptr<MovementSecondaryHelpers> local_float_helpers;
    std::unique_ptr<LocalFloatPlayerCarrier> local_float_carrier;
    std::unique_ptr<IPlayerPlacementServices> placement_services;
    std::unique_ptr<PlayerPlacement> game_placement;
    std::unique_ptr<PlayerNotifications> player_notifications;
    std::unique_ptr<PlayerRotation> player_rotation;
    std::unique_ptr<IControllerResetServices> ready_input;
    std::shared_ptr<SceneHudMovementBinding> hud_movement=std::make_shared<SceneHudMovementBinding>();
    std::unique_ptr<IArenaReadyServices> ready_services;
    std::unique_ptr<ArenaReady> arena_ready;
    std::uint32_t pet_stored_source{};
    std::unique_ptr<ChapterPetOwner> pet_owner;
    std::unique_ptr<ChapterPalObjectOwner> pal_object_owner;
    std::uint32_t pet_show{}; // GameData entry69; distinct from the pet source token.
    std::array<std::uint32_t,4> player_valid_words{};
    NativeArenaCacheSection saved_arena_cache;
    GameDataEntries game_entries;
    GameClock game_clock;
    std::unique_ptr<ChapterRecovery> recovery;
    std::unique_ptr<ChapterUiCountdown> ui_countdown;
    std::optional<std::pair<std::string,std::string>> ui_countdown_expiry; // source world, entry
    std::unique_ptr<SystemUiPermissions> system_ui_permissions;
    std::unique_ptr<PlayerActions> player_actions;
    std::unique_ptr<ChapterJump> chapter_jump;
    std::unique_ptr<PlayerTurns> player_turns;
    std::unique_ptr<PlayerWalks> player_walks;
    std::unique_ptr<PlayerSceneScripts> player_scene;
    std::unique_ptr<PlayerBlends> player_blends;
    std::ofstream walk_frames;
    std::unique_ptr<std::ifstream> actor_package_stream;
    std::unique_ptr<PackageReader> actor_package;
    OriginalActionMetadataCache actor_action_metadata;
    std::ofstream action_frames;
    std::unique_ptr<FileSettingsStore> settings_store;
    std::unique_ptr<GameServices> game_services;
    std::unique_ptr<ArenaSignpostBackend> arena_signpost_backend;
    std::unique_ptr<ArenaSkillState> arena_skill_state;
    std::unique_ptr<TimeScript> time_script;
    ScriptModuleCache game_script_bytes;
    std::set<std::string> time_script_modules;
    std::unique_ptr<SettingsServices> game_settings;
    std::unique_ptr<ArenaServices> game_arena;
    std::unique_ptr<ArenaResources> arena;
    std::unique_ptr<MonsterSceneRuntime> monster_scene_runtime;
    std::unique_ptr<MonsterSceneRuntime> staged_monster_scene_runtime;
    std::shared_ptr<MonsterRenderResources> staged_monster_render_resources;
    std::unique_ptr<MonsterSceneGraphics> monster_graphics;
    // Borrowed registered state/Combat composition; must outlive active arenas.
    IChapterCombatHost* combat_host{};
    std::unique_ptr<ChapterGridIdentifiers> monster_grid_identifiers;
    std::array<pal4::GameObjectOrientationGlobals,2> npc_behavior_orientation{};
    std::unique_ptr<ChapterMonsterGameplay> monster_gameplay;
    // Composition owns the script handoff in scenes without ambient monsters.
    bool script_only_combat_bound{};
    MonsterSceneRenderResult monster_render_result;
    // Original initialized ordinary shadow globals; actual actor-camera state
    // still owns enable/disable lifetime. No native render state in this owner.
    ShadowGroundSettings shadow_ground{true,1,69,0};
    ChapterShadowFrameStats shadow_frame;
    unsigned monster_draws{},monster_triangles{};
    // Synchronous loading presentation only; nullopt closes the UI. Callbacks
    // must not pump input, advance game/script/RNG clocks or retain UI owners.
    std::function<void(std::optional<float>)> present_loading;
    bool loading_visible{};
    float loading_progress{};
    std::uint64_t loading_presentations{};
    std::shared_ptr<ArenaSource> arena_source;
    std::unique_ptr<SceneMinimap> minimap;
    // Declaration order keeps collision and distance owners alive during GOB teardown.
    std::vector<OriginalSceneDefinition> original_scenes;
    std::vector<OriginalMission> missions;
    std::vector<OriginalStoryDescription> story_descriptions;
    PropertyCatalog property_catalog;
    TextCatalog item_messages;
    std::unique_ptr<Inventory> inventory;
    std::unique_ptr<InventoryServices> inventory_services;
    TextCatalog interaction_text;
    std::unique_ptr<InteractionHints> interaction_hints;
    std::unique_ptr<ISceneEventScripts> event_scripts;
    std::unique_ptr<SceneCollision> scene_collision;
    std::unique_ptr<SceneEvents> scene_events;
    // Borrowed process owners, which outlive all chapter and combat sessions.
    pal4::GameRenderState* global_game{};
    pal4::GameConfigWords* global_config{};
    pal4::DialogManagerState* global_settings{};
    pal4::NativeDialogSettingsSnapshot* global_snapshot{};
    std::function<void()> save_global_settings;
    std::unique_ptr<ChapterRewardDiscovery> reward_discovery;
    // Fallback for standalone portable hosts without process settings.
    std::vector<std::uint32_t> opened_object_events;
    std::unique_ptr<MachineServices> machine_services;
    std::unique_ptr<SceneObjects> scene_objects;
    std::unique_ptr<ChapterPlayerGobAttachment> player_gob_attachment;
    std::unique_ptr<ChapterNpcGobAttachment> npc_gob_attachment;
    std::unique_ptr<PlayerFreeMovement> free_movement;
    pal4::ActorControlIdleState free_idle;
    bool free_control_active{};
    std::unique_ptr<SceneNpcs> scene_npcs;
    std::unique_ptr<SceneInteraction> scene_interaction;
    std::unique_ptr<NpcActions> npc_actions;
    std::unique_ptr<NpcWalks> npc_walks;
    std::unique_ptr<NpcFlights> npc_flights;
    std::unique_ptr<NpcBlends> npc_blends;
    std::ofstream npc_walk_frames;
    std::ofstream npc_action_frames;
    unsigned environment_draws{},environment_triangles{},sky_triangles{};
    unsigned object_draws{},object_triangles{};
    unsigned npc_draws{},npc_triangles{};
    std::set<std::string> game_modules;
    unsigned scene_initializers{};
    std::unique_ptr<MediaServices> game_media;
    std::unique_ptr<std::ifstream> ui_package_stream;
    std::unique_ptr<PackageReader> ui_package;
    std::unique_ptr<DialogAssets> dialog_assets;
    std::unique_ptr<DialogServices> dialog;
    TradeOwner trade;
    std::shared_ptr<const OriginalTable> forge_prescriptions;
    std::unique_ptr<PortableForge> forge;
    std::unique_ptr<PortableStrengthening> strengthening;
    std::unique_ptr<PortableEnchantment> enchantment;
    std::function<void()> draw_trade;
    QuestDialog quest_dialog;
    std::function<void(float)> draw_quest_dialog;
    StoryChoice story_choice;
    VulkanSlidingPuzzle sliding_puzzle;
    JigsawPuzzle jigsaw_puzzle;
    ChapterWorldMap world_map;
    std::vector<std::uint8_t> world_map_script;
    std::function<void()> draw_world_map;
    bool tutorial_ui_available{};
    TextCatalog tutorial_catalog;
    std::vector<OriginalHelpTopic> help_topics;
    std::vector<OriginalHelpTip> help_tips;
    std::uint64_t scene_update_frames{},modal_render_frames{};
    std::uint64_t scene_load_generation{};
    std::unique_ptr<TutorialServices> tutorial;
    std::unique_ptr<TutorialPresentation, TutorialPresentationDeleter> tutorial_presentation;
    std::uint64_t tutorial_presentation_id{};
    std::uint64_t dialog_revision{};
    bool dialog_clear_pending{};
    std::ofstream dialog_frames;
    std::unique_ptr<ScreenEffectServices> game_effect;
    std::unique_ptr<ScriptStack> game;
    std::unique_ptr<MonsterSceneScripts> monster_scripts;
    // palScriptExe/Combat configuration persist across NewGame/scene changes.
    std::unique_ptr<ChapterCombatScripts> combat_scripts;
    bool requested_new_game{},game_reported{},overlay_verified{};
    std::optional<std::uint64_t> script_logo_context;
    unsigned game_frame{};
    unsigned game_recorded_calls{};
    std::uint64_t media_generation{};
    bool media_cancel_pending{};
    std::ofstream game_frames;
    std::unique_ptr<Actor> actor;
    ActorClipLease player_render_clip;
    int clip{-1};
    std::string requested_action;
    float animation_seconds{};
    double pose_checksum{};
    ChapterClock::time_point animation_start=ChapterClock::now();
    OrbitCamera camera;
    // Match the original single-sample path; smoothing is an explicit option.
    int scene_samples_requested{0};
    int width{},height{};
    unsigned frames{},gl_error{},context_generation{};
    float fps{};
    bool ready{},depth_verified{};
    const Scene& DisplayedScene() const { return arena ? arena->world : scene; }
    const CollisionMesh& DisplayedCollision() const { return arena ? arena->collision : collision; }
    ChapterClock::time_point report=ChapterClock::now();
    // Declared last so its destructor can retire the state registry while all
    // ChapterHost owners referenced by the Scene state are still alive.
    std::unique_ptr<ChapterApplicationStates> application_states;
};
// Platform supplies resource streams, media and input; chapter logic is shared.
template<class T> T ReadAsset(ChapterHost& host,const std::string& member,T(*reader)(std::istream&)) {
    if(!host.open_cache)throw std::logic_error("cache reader is not bound");
    auto input=host.open_cache(member);if(!input || !*input)throw std::runtime_error("missing user cache "+member);
    return reader(*input);
}
void InitializeChapterHost(ChapterHost&);
void EnsureChapterInventory(ChapterHost&);
PortableForge& EnsureChapterForge(ChapterHost&);
PortableStrengthening& EnsureChapterStrengthening(ChapterHost&);
PortableEnchantment& EnsureChapterEnchantment(ChapterHost&);
// Creates scene objects with Machine services ready before initial visibility.
void CreateChapterSceneObjects(ChapterHost&);
void StopGame(ChapterHost&);
void BeginNewGame(ChapterHost&);
// Creates the same live game/script/media owners without invoking NewGame.
// A save loader must restore every saved subsystem before allowing updates.
void InitializeChapterGameSession(ChapterHost&);
TutorialView ChapterTextWindowView(const ChapterHost&);
bool CloseChapterTextWindow(ChapterHost&,std::uint64_t generation,std::uint64_t id);
void SetChapterJumpInput(ChapterHost&,bool held) noexcept;
const TutorialPresentation* ChapterTextWindowPresentation(ChapterHost&);
void SetChapterInteractionInput(ChapterHost&,bool pressed);
void SetChapterMonsterPursuitStopped(ChapterHost&,bool stopped);
void BindChapterMonsterPursuitService(ChapterHost&);
bool StartChapterMonsterScript(ChapterHost&,std::string_view function);
void AdvanceArenaLoad(ChapterHost&);
// Explicit cold-load entry: no script65 wait token is created or completed.
// Cache restoration occurs before initial scene effects and init-script entry.
void LoadChapterSavedScene(ChapterHost&,std::string world,std::string area,
    std::string diff,const std::function<void()>& restore_cache);
void InitializeChapterSavedPlayerScene(ChapterHost&);
void ProcessChapterLoadedControlInput(ChapterHost&,bool clear_vector);
void ResetChapterLoadedControl(ChapterHost&);
void SetChapterLoadedControlMode(ChapterHost&,std::uint32_t mode);
// Destination scene type is explicit during loading; it must not be fetched
// from the previous ChapterHost::arena before the new owner is published.
void BindChapterPlayerActor(ChapterHost&,std::uint32_t index,std::uint32_t scene_type);
void StageMonsterSceneRuntime(ChapterHost&,std::uint64_t generation,
    std::span<const SceneMonster> monsters,std::span<const ScenePath> paths);
void PrepareArenaGameplayOwners(ChapterHost&,const ArenaResources&,std::uint64_t generation);
void EnsureEffectResources(ChapterHost&);
void ReleaseEnvironmentGraphics(ChapterHost&);
void UploadEnvironmentGraphics(ChapterHost&);
void DrawEnvironmentGraphics(ChapterHost&,const Matrix&,bool sky);
void ReleaseMonsterGraphics(ChapterHost&);
void UploadMonsterGraphics(ChapterHost&);
std::size_t ChapterNativeMonsterConsumerCount(const ChapterHost&);
void ReleaseNpcGraphics(ChapterHost&);
void UploadNpcGraphics(ChapterHost&);
void ReleaseObjectGraphics(ChapterHost&);
void UploadObjectGraphics(ChapterHost&);
void SelectGameAnimation(ChapterHost&,std::uint32_t,std::string_view);
std::optional<std::vector<std::uint8_t>> ReadActorMember(ChapterHost&,std::string_view);
std::optional<std::vector<std::uint8_t>> ReadUiMember(ChapterHost&,std::string_view);
std::vector<std::uint8_t> ReadBytes(std::istream&);
void AdvanceChapterFreeControl(ChapterHost&,float elapsed);
void SampleChapterDirectionInput(ChapterHost&,float elapsed);
bool ChapterInvincibilityEffectActive(ChapterHost&,std::uint32_t* handle);
void StopChapterInvincibilityEffect(ChapterHost&,std::uint32_t* handle);
void RefreshChapterInvincibility(ChapterHost&,float seconds);
void ClearChapterInvincibility(ChapterHost&);
struct ChapterFrame {bool camera_frame{},action_completed{};bool present_frame{true};};
// The live ArenaReady owner is the world-update/render gate (WorldState
// 0x58EFD0/0x58EF50). Script and camera progression remain outside this gate.
bool ChapterWorldReady(const ChapterHost&) noexcept;
ChapterFrame AdvanceChapterHost(ChapterHost&,float elapsed);
bool TakeChapterScriptLogoRequest(ChapterHost&);
void AdvanceChapterWorldMap(ChapterHost&, float elapsed);
bool QueueChapterEarthBall(ChapterHost&);
void AdvanceChapterMonsters(ChapterHost&,float elapsed);
// Compatibility uploads/retirement are implemented by the graphics adapter;
// no concrete native renderer enters shared chapter code.
void UploadChapterWorldGraphics(ChapterHost&,const Scene&);
void UploadChapterPlayerGraphics(ChapterHost&,const Scene&);
void ReleaseChapterPlayerGraphics(ChapterHost&);
void ReleaseChapterPlaybackGraphics(ChapterHost&);
void ReleaseChapterSequenceGraphics(ChapterHost&);
}
