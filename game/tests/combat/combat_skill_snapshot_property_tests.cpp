#include "core/combat/combat_skill_snapshot_property.h"
#include "core/combat/combat_skill_snapshot_branches.h"

#include <array>
#include <bit>
#include <iostream>
#include <stdexcept>

using namespace pal4;
using namespace pal4::portable;

struct BranchHost {
    ActorSkillActionSnapshot source,target;
    std::array<std::uint32_t,8> words{};
    unsigned dispatches{};std::uint32_t selected{},from{},to{};
    std::uint32_t ReadWord(std::uint32_t address) { return words.at((address-100u)/4u); }
    std::uint32_t RandomNumber() { return 0; }
    std::uint32_t LookupSkill(std::uint32_t id) { return id; }
    std::uint32_t LookupEvent(std::int32_t) { return 0; }
    ActorSkillActionSnapshot& Resolve(std::uint32_t id) { return id==1?source:target; }
    double SnapshotEventValue(std::uint32_t,std::uint32_t) { return 0; }
    void ProcessCopiedChain(std::uint32_t skill,std::uint32_t actor,std::uint32_t target) {
        ++dispatches;selected=skill;from=actor;to=target;
    }
    void ProcessNestedCopy(std::uint32_t,ActorSkillActionSnapshot&,ActorSkillActionSnapshot&) {}
};

int main() {
    try {
        std::array<std::uint8_t, 336u> primary{};
        std::array<std::uint32_t, 84u> conditions{};
        for (std::size_t i = 0; i < conditions.size(); ++i)
            conditions[i] = 0xa5000000u + static_cast<std::uint32_t>(i);
        const auto tail82 = conditions[82];
        const auto tail83 = conditions[83];

        SetCombatSkillSnapshotGroup4(primary, conditions, 0, 12.5f);

        if (conditions[61] != std::bit_cast<std::uint32_t>(12.5f) ||
            conditions[82] != tail82 || conditions[83] != tail83)
            throw std::runtime_error("GameManager snapshot mapping exceeded its 82 condition words");
        BranchHost branch;
        branch.words[5]=std::bit_cast<std::uint32_t>(17.f);
        branch.words[6]=std::bit_cast<std::uint32_t>(501.f);
        branch.words[7]=std::bit_cast<std::uint32_t>(502.f);
        CombatSnapshotBranches(branch).Process(0x581380u,100u,1u,2u);
        if(branch.dispatches!=1 || branch.selected!=502 || branch.from!=1 || branch.to!=2)
            throw std::runtime_error("snapshot 9134 missing-mutex branch differs");
        branch.target.active_skills={{17006u,17},{17007u,18},{17006u,17}};
        CombatSnapshotBranches(branch).Process(0x581380u,100u,1u,2u);
        if(branch.dispatches!=2 || branch.selected!=501 || branch.from!=1 || branch.to!=2)
            throw std::runtime_error("snapshot 9134 existing-mutex branch differs");
        branch.words[6]=0;
        CombatSnapshotBranches(branch).Process(0x581380u,100u,1u,2u);
        if(branch.dispatches!=2)throw std::runtime_error("snapshot 9134 zero branch dispatched");
        auto copy=branch.target;
        copy.RemoveSkill(17006);
        if(copy.HasMutex(17) || !copy.HasMutex(-1) || !copy.HasMutex(18) ||
           copy.active_skills.size()!=3 || !branch.target.HasMutex(17))
            throw std::runtime_error("9131 must clear only matching slots in the copy");
        std::cout << "Combat Skill snapshot 82/84 boundary passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
