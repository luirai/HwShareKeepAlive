#pragma once
#include "common.h"

struct Policy {
    static constexpr ULONGLONG none = ~0ull;
    static constexpr DWORD debounce = 150, stable = 2200, normal = 15000, fallback = 1500;
    ULONGLONG offSince = none, eligible = none, firstOn = none, retry = 0;
    int lastSwitch = -1;
    DWORD backoff = 10;

    void reset() { retry = 0; backoff = 10; }

    DWORD failure(ULONGLONG now) {
        DWORD wait = backoff;
        retry = now + wait * 1000;
        if (backoff < 120) backoff = backoff < 60 ? backoff * 2 : 120;
        return wait;
    }

    bool observe(State s, ULONGLONG now) {
        if (!s.canOpen()) eligible = none;
        else if (eligible == none || lastSwitch != s.current) eligible = now;
        lastSwitch = s.current;
        if (!s.enabled()) {
            firstOn = none;
            if (s.off() && offSince == none) offSince = now;
            return false;
        }
        if (firstOn == none) firstOn = now;
        if (now - firstOn < stable) return false;
        offSince = none;
        reset();
        return true;
    }

    DWORD delay(State s, ULONGLONG now, bool paused, bool once, bool watching) const {
        DWORD ms = watching ? normal : fallback;
        if (s.enabled() && firstOn != none && now - firstOn < stable) {
            DWORD remaining = stable - static_cast<DWORD>(now - firstOn);
            return remaining < ms ? remaining : ms;
        }
        if (s.enabled() || (paused && !once)) return ms;
        if (!s.canOpen() || eligible == none) return once ? 500 : (watching ? 4000 : fallback);
        ULONGLONG ready = eligible + debounce;
        if (!once && retry > ready) ready = retry;
        if (ready <= now) return 0;
        return ready - now < ms ? static_cast<DWORD>(ready - now) : ms;
    }
};
