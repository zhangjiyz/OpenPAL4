#pragma once
#include "core/characters/actor_playback.h"
#include "core/characters/player.h"
#include "core/characters/player_graphics_resume.h"
#include "core/scripting/script_stack.h"
namespace pal4::portable {
class ArenaSource;
using PlayerPoseConsumerFactory=std::function<ActorPoseConsumer(std::uint32_t,const Actor&)>;
struct PlayerActionCompletion {ScriptToken token;std::string error;};
class PlayerActions {
public:
    using Footstep=std::function<void(std::uint32_t,unsigned)>;
    PlayerActions(PlayerRoster& players,ActorMemberReader read,PlayerPoseConsumerFactory pose_factory={},Footstep footstep={});
    ~PlayerActions();
    PlayerActions(const PlayerActions&)=delete;
    PlayerActions& operator=(const PlayerActions&)=delete;
    ScriptResponse Start(ScriptToken token,std::int32_t index,std::string_view action,std::int32_t execute_flag,bool wait);
    void BindEquipmentVisuals(std::function<void(std::uint32_t,bool)>);
    // Freeze actual game producers before retiring graphics, retaining clocks,
    // waits and cached poses. Restore resources before transactional rebind.
    bool CanSuspendGraphics()const noexcept;
    void SuspendGraphics();
    void ResumeGraphics(PlayerPoseConsumerFactory);
    bool CanSuspendResourceGraphics()const noexcept;
    void SuspendResourceGraphics();
    std::unique_ptr<PlayerGraphicsResume> PrepareResourceGraphics(const PlayerResourceRestoreFactory&,PlayerPoseConsumerFactory);
    bool GraphicsSuspended()const noexcept;
    bool UsesPoseConsumer(std::uint32_t index)const;
    std::size_t PoseConsumerCount()const;
    void Unhold(std::int32_t index);
    bool SelectTaskAction(std::uint32_t index,std::string_view action,float blend=0);
    // Original519960 action selection followed by51B760's animation flag,
    // before enabling the actual scene resource. Does not bind ActorControl.
    bool SelectSceneAction(std::uint32_t index,std::string_view action);
    // Materialize the existing lazy resource without selecting a new action.
    void PrepareSceneResource(std::uint32_t index);
    void RetireModelPlayback(std::uint32_t index);
    void SetEmotion(std::int32_t index,std::string_view name,ArenaSource& source);
    void ResetEmotion(std::int32_t index);
    void SetLingshaLegs(std::string_view name,ArenaSource& source);
    void RestoreLingshaLegs();
    void SetTaskRestart(std::uint32_t index,bool enabled);
    void BindTaskMessage(std::uint32_t index,ActorMessageCallback);
    void UnbindTaskMessage(std::uint32_t index);
    void SetTaskSpeed(std::uint32_t index,float speed);
    void CleanupTaskWeaponEffects(std::uint32_t index);
    ScriptResponse End(ScriptToken token,std::int32_t index);
    std::vector<PlayerActionCompletion> Advance(float elapsed);
    const ActorPlayback* Playback(std::uint32_t index) const;
    void Sample(std::uint32_t index,std::vector<Vertex>& output,std::vector<Matrix>* frames=nullptr);
    void SampleFrames(std::uint32_t index,std::vector<Matrix>& frames);
    void WriteReport(std::ostream& output,bool include_source=true) const;
private:
    friend class PlayerGraphicsResume;
    struct Impl;std::unique_ptr<Impl> impl_;
};
}
