#include "core/session/android_party_debug.h"

#include <stdexcept>

namespace {
void Check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
}

int main() {
    pal4::portable::PartyDebugQueue queue;
    auto actions = queue.Take();
    Check(!actions.stats && !actions.lock_health && !actions.no_chase &&
          !actions.one_hit_kill && !actions.money, "debug options must default off");
    for (int action : {1, 2, 3, 4, 7, 7, 8, 10}) queue.Submit(action);
    actions = queue.Take();
    Check(actions.stats == 7 && actions.money == 2000 && actions.no_chase &&
          actions.one_hit_kill && actions.lock_health, "combined debug input or repeated money tap lost");
    actions = queue.Take();
    Check(!actions.stats && !actions.money && actions.no_chase && actions.one_hit_kill &&
          actions.lock_health, "one-shot and persistent actions confused");
    for (int action : {5, 9, 11}) queue.Submit(action);
    actions = queue.Take();
    Check(!actions.lock_health && !actions.no_chase && !actions.one_hit_kill, "toggle did not clear");
    queue.Submit(7);
    queue.Submit(10);
    queue.Reset();
    actions = queue.Take();
    Check(!actions.money && !actions.one_hit_kill, "debug state leaked across sessions");
    using pal4::portable::PartyDebugHealthTarget;
    Check(PartyDebugHealthTarget(40, 250) == 100,
          "living party member is raised to the debug floor");
    Check(PartyDebugHealthTarget(140, 250) == 140,
          "healthy party member is not lowered");
    Check(PartyDebugHealthTarget(40, 80) == 80,
          "debug floor respects a maximum below 100");
    Check(PartyDebugHealthTarget(0, 250) == 0,
          "debug floor does not revive a dead party member");
    Check(PartyDebugHealthTarget(40, 0) == 40,
          "invalid maximum does not rewrite current health");
}
