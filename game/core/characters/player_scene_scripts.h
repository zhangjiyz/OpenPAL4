#pragma once
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <memory>
namespace pal4::portable {
class PlayerRoster;
class PlayerActions;
class PlayerWalks;
class SceneCollision;
struct ArenaResources;
struct PlayerSceneGeometry {
    std::function<void(std::uint32_t,bool)> bind;
    std::function<bool(std::uint32_t)> registered;
};
// Scene-scoped borrower of the actual roster/resources and its shared motion
// owners. Close before replacing arena/actions/walks. Graphics may be retired
// and resumed while this borrower lives. Terminal Close after complete graphics
// retirement validates the real camera cleanup and clears remaining CPU binds.
class PlayerSceneScripts final {
public:
    PlayerSceneScripts(PlayerRoster&,PlayerActions&,PlayerWalks&,const ArenaResources&,PlayerSceneGeometry);
    ~PlayerSceneScripts();
    PlayerSceneScripts(const PlayerSceneScripts&)=delete;
    PlayerSceneScripts& operator=(const PlayerSceneScripts&)=delete;
    bool SetVisible(std::int32_t index,bool visible);
    bool SetCurrentVisible(bool visible);
    void BindCollision(SceneCollision&);
    bool AttachCollision(std::int32_t index);
    bool DetachCollision(std::int32_t index);
    void SyncCollision();
    void LeaveBlendPlayer(std::uint32_t index);
    void RestoreGarbActivity(std::uint32_t index,bool active);
    void EnterBlendPlayer(std::uint32_t index);
    void SetBlendPlayerActive(std::uint32_t index);
    void ValidateDraw(std::uint32_t player)const;
    void WriteReport(std::ostream&)const;
    void Close();
    // Terminal host teardown only. Scene changes must use checked Close().
    void Abandon() noexcept;
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
}
