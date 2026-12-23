#include "logic.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    Job j={0};
    assert(!due(&j,10000,true));
    assert(begin(&j,false,10));
    assert(!due(&j,11,true));
    assert(!due(&j,10000,false));
    j.busy=false;
    for(unsigned r=NO_CLIENT;r<=MULTIPLE;r++){
        assert(begin(&j,true,100));
        assert(!due(&j,200,false));
        assert(due(&j,201,true));
        assert(!due(&j,202,true));
        j.busy=false;
    }
    assert(begin(&j,true,5));
    assert(!begin(&j,true,1000));
    assert(!due(&j,LIMIT_MS+4,false));
    assert(due(&j,LIMIT_MS+5,false));
    assert(!due(&j,LIMIT_MS+6,true));
    j.busy=false;
    assert(begin(&j,false,0));
    assert(!begin(&j,true,100));
    assert(due(&j,101,true));
    bool armed=true;
    assert(!idleTrigger(0,900000,&armed));
    assert(!idleTrigger(3,179999,&armed));
    assert(idleTrigger(3,180000,&armed));
    assert(!idleTrigger(3,181000,&armed));
    assert(!idleTrigger(3,200,&armed));
    assert(idleTrigger(3,182000,&armed));
    assert(!ready(false,true,500,200));
    assert(!ready(true,false,500,200));
    assert(!ready(true,true,500,SETTLE_MS-1));
    assert(!ready(true,true,FOCUS_MS,SETTLE_MS));
    assert(ready(true,true,FOCUS_MS-1,SETTLE_MS));
    Cycle c={0};
    onLock(&c,true,false);
    assert(c.pending);
    onReturn(&c,500);
    assert(recovery(&c,true,false,501)==SKIP);
    assert(recovery(&c,true,true,600)==RETRY);
    assert(recovery(&c,true,true,620)==SKIP);
    for(int k=UNAVAILABLE;k<=NOT_RUNNING;k++){
        onLock(&c,true,false);
        bgResult(&c,k);
        onReturn(&c,200);
        assert(recovery(&c,true,true,300)==(k<=INVOKED?RETRY:SKIP));
    }
    onLock(&c,false,false);assert(!c.pending);
    onLock(&c,true,true);assert(!c.pending);
    onLock(&c,true,false);onReturn(&c,1000);
    assert(recovery(&c,true,true,5500)==GIVE_UP);
    assert(recovery(&c,true,true,5501)==SKIP);
    onLock(&c,true,false);onReturn(&c,6000);
    assert(recovery(&c,false,true,6050)==SKIP);
    onLock(&c,true,false);onReturn(&c,7000);
    onLock(&c,true,false);assert(!c.waitDesktop);
    Job repair={0};assert(begin(&repair,false,8000));
    assert(!due(&repair,9000,true));assert(!due(&repair,11000,false));
    puts("PASS: native lock, UIA result, one shot, timeout, re-lock, no Windows loop");
    puts("PASS: test-only, paired, timeout, duplicate, escalation, idle, focus");
}
