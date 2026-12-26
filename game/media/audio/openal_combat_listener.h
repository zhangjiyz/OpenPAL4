#pragma once
#include "core/combat/combat_start_ready_owner.h"
namespace pal4::portable {
class OpenAlSound3d;
// Borrows the selected live OpenAL context.
class OpenAlCombatListener final:public ICombatStartSpatialListener {
public:
    explicit OpenAlCombatListener(OpenAlSound3d& sound) noexcept:sound_(sound){}
    [[nodiscard]] bool Available() const noexcept override{return true;}
    void SetPosition(const std::array<float,3>&) override;
    void SetFieldListener(const std::array<float,3>& position,const std::array<float,3>& forward,float gain);
private:OpenAlSound3d& sound_;
};
}
