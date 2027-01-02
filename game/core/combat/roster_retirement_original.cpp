#include "core/combat/roster_retirement.h"
#include "core/combat/combat_actor_effect_owner.h"
#include "core/combat/combat_actor_start_factory.h"
#include "core/combat/combat_actor_start_motion.h"

namespace pal4::portable {
ChapterCombatRosterRetirement::ChapterCombatRosterRetirement(CombatStartOwner& start,Resolve resolver,
    CombatActorEffectOwner& effects):ChapterCombatRosterRetirement(start,std::move(resolver)){
    SetEffectRetirement([&effects]{effects.RetireAll();});
}
ChapterCombatRosterRetirement::ChapterCombatRosterRetirement(CombatStartOwner& start,
    CombatActorStartFactory& factory,CombatActorEffectOwner& effects)
    :ChapterCombatRosterRetirement(start,[&factory,&effects](std::uint32_t actor){
        const auto image=factory.Motion().RegisteredImage(actor);
        return CombatRetirementEffectOwner{image,&effects.Cleanup(actor,image)};
    },effects){}
}
