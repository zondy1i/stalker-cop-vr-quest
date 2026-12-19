#pragma once
#include "vr_profile.hpp"
namespace copvr {
struct RelcaseDispatchCounters { bool active{}; uint64_t checked{}, skipped{}, called{}; };
inline RelcaseDispatchCounters relcaseDispatch;
// Time only the tail of an already slow sweep. Thousands of fast no-op
// callbacks should not pay for two clock reads each. Restrict full timing
// to small batches like the seven-item in-game removals, never level teardown.
struct ReleaseTail {
    double start{}, tail{}, defaultsMs{}, overridesMs{};
    unsigned checks{}, measured{}, overrides{};
    template<class Clock> double begin(Clock clock) {
        if(!start)return 0;
        if(!tail && (++checks & 127u))return 0;
        const double now=clock();
        if(!tail && now-start>=8.)tail=now;
        return tail ? now : 0.;
    }
    void finish(double elapsed,bool called) {
        ++measured;
        if(called){++overrides;overridesMs+=elapsed;}
        else defaultsMs+=elapsed;
    }
};
#if defined(XR_PLATFORM_ANDROID)
inline thread_local ReleaseTail* releaseTail{};
class ReleaseWindow {
    ReleaseTail* previous;
public:
    ReleaseTail data{};
    explicit ReleaseWindow(unsigned n):previous(releaseTail) {
        releaseTail=n<=16 ? &data : nullptr;
        if(releaseTail)data.start=profileClockMs();
    }
    ~ReleaseWindow(){releaseTail=previous;}
};
#endif
class RelcaseBatchProfile {
    uint64_t frame_, active_, sleeping_, destroyed_, checked_, skipped_, called_;
    bool previous_;
public:
    RelcaseBatchProfile(uint64_t frame,uint64_t active,uint64_t sleeping,uint64_t destroyed)
        :frame_(frame),active_(active),sleeping_(sleeping),destroyed_(destroyed),
        checked_(relcaseDispatch.checked),skipped_(relcaseDispatch.skipped),called_(relcaseDispatch.called),previous_(relcaseDispatch.active)
    { relcaseDispatch.active = std::getenv("COPVR_PROFILE_DIR") != nullptr; }
    ~RelcaseBatchProfile() {
        if(relcaseDispatch.active) {
            char text[320];
            std::snprintf(text,sizeof(text),"frame=%llu active=%llu sleeping=%llu destroyed=%llu checked=%llu skipped=%llu called=%llu",
                (unsigned long long)frame_,(unsigned long long)active_,(unsigned long long)sleeping_,(unsigned long long)destroyed_,
                (unsigned long long)(relcaseDispatch.checked-checked_),(unsigned long long)(relcaseDispatch.skipped-skipped_),
                (unsigned long long)(relcaseDispatch.called-called_));
            profileSession().event("optimization","relcase_dispatch",text);
        }
        relcaseDispatch.active=previous_;
    }
};
}
