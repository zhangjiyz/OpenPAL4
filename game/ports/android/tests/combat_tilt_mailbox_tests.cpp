#include "../combat_tilt_mailbox.h"
#include <cassert>

int main(){
    pal4::android::CombatTiltMailbox gate;
    assert(!gate.SetActive(false));
    const auto first=gate.SetActive(true).value();
    assert(first && !gate.SetActive(true));
    gate.Submit(first,-1);
    gate.Submit(first,1);
    assert(gate.Take()==-1 && gate.Take()==0);
    gate.Submit(first,1);
    assert(gate.SetActive(false).value()==0 && gate.Take()==0);
    const auto second=gate.SetActive(true).value();
    gate.Submit(first,-1);
    gate.Submit(second,28);
    assert(gate.Take()==0);
    gate.Submit(second,1);
    gate.Submit(second,0); // app pause
    assert(gate.Take()==0);
    gate.Submit(second,1);
    assert(gate.Take()==1 && gate.Take()==0);
}
