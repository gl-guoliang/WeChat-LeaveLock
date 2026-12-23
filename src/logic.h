#pragma once
#include <stdbool.h>
#include <stdint.h>
enum { RELEASE_MS=650, FOCUS_MS=1550, SETTLE_MS=160, GRACE_MS=600, LIMIT_MS=2500 };
enum Result { NO_CLIENT, HELD, WRONG_DESKTOP, NO_FOCUS, INPUT_ERROR, SENT, EXPIRED, START_ERROR, MULTIPLE };
typedef struct { bool busy, both; uint64_t since; } Job;
static bool begin(Job *j,bool both,uint64_t now) {
    if(j->busy) {
        if(both) j->both=true;
        return false;
    }
    *j=(Job){true,both,now};
    return true;
}
static bool due(Job *j,uint64_t now,bool finished) {
    if(!j->busy || !j->both || (!finished && now-j->since<LIMIT_MS)) return false;
    j->both=false;
    return true;
}
static bool idleTrigger(unsigned minutes,uint32_t elapsed,bool *armed) {
    if(!minutes || elapsed<minutes*60000U) { *armed=true; return false; }
    if(!*armed) return false;
    *armed=false;
    return true;
}
static bool ready(bool correct,bool released,uint64_t elapsed,uint64_t stable) {
    return correct && released && elapsed<FOCUS_MS && stable>=SETTLE_MS;
}

/* Per lock/unlock cycle: do not treat a UI request as evidence of a lock. */
enum BgResult { UNAVAILABLE, MENU_OPENED, INVOKED, CONFIRMED, AMBIGUOUS, NOT_RUNNING };
typedef struct { bool pending, waitDesktop; uint64_t until; } Cycle;
static void onLock(Cycle *c,bool enabled,bool paired) {
    *c=(Cycle){.pending=enabled&&!paired};
}
static void bgResult(Cycle *c,enum BgResult result) {
    if(result==CONFIRMED || result==NOT_RUNNING || result==AMBIGUOUS)c->pending=false;
}
static void onReturn(Cycle *c,uint64_t now) {
    c->waitDesktop=c->pending;
    c->pending=false;
    c->until=now+4500;
}
enum Task { SKIP, RETRY, GIVE_UP };
static enum Task recovery(Cycle *c,bool enabled,bool available,uint64_t now){
    if(!enabled)c->waitDesktop=false;
    if(!c->waitDesktop)return SKIP;
    if(now>=c->until){c->waitDesktop=false;return GIVE_UP;}
    if(!available)return SKIP;
    c->waitDesktop=false;
    return RETRY;
}
