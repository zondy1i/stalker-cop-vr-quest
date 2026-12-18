#pragma once
#include <cmath>

namespace copvr_game {
// Rendering-only clock override. In single player the Level environment time
// SETTERS redirect to ALife, so benchmark code must never call those setters.
// The Level hook substitutes these values only for CEnvironment::SetGameTime.
struct BenchmarkEnvironmentClock {
    const void* owner=nullptr;
    bool active=false;
    float seconds=0.f,factor=0.f,gameplayAnchor=0.f;
    void set(const void* level,float time,float rate,float now) {
        owner=level;active=true;seconds=time;factor=rate;gameplayAnchor=now;
    }
    void clear(const void* level) { if(owner==level) { owner=nullptr;active=false; } }
    bool sample(const void* level,float now,float& time,float& rate) const {
        if(!active||owner!=level)return false;
        const float delta=now>=gameplayAnchor?now-gameplayAnchor:0.f;
        time=std::fmod(seconds+delta*factor,86400.f);if(time<0.f)time+=86400.f;
        rate=factor;return true;
    }
};
inline BenchmarkEnvironmentClock& benchmarkEnvironmentClock() { static BenchmarkEnvironmentClock value;return value; }
}
