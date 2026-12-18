#pragma once
#include "beam_math.hpp"
#include <cstdint>
namespace copvr {
// Start on the first *observed* missing sample. The time spent blocked
// rendering the preceding frame is not evidence that the player let go.
class GripGap {
    std::uint32_t since_{};
    bool pending_{};
public:
    static constexpr std::uint32_t limitMs=220;
    bool retain(std::uint32_t now) {
        if(!pending_) { pending_=true; since_=now; }
        return now-since_<limitMs;
    }
    void clear() { pending_=false; }
};
class SupportGrip {
    bool active_{},armed_{};
    GripGap gap_;
public:
    void reset() { active_=armed_=false; gap_.clear(); }
    void interrupt(std::uint32_t now) {
        if(!active_||!gap_.retain(now)) reset();
    }
    bool active() const { return active_; }
    bool update(bool tracked,Vec3 primary,Vec3 support,Vec3 aim,float squeeze,bool nearForegrip=true,bool closeGrip=false,bool rearSupport=false,std::uint32_t now=0) {
        auto delta=support-primary; float distance=delta.length();
        if(!tracked||!std::isfinite(squeeze)||!std::isfinite(distance)) { reset(); return false; }
        if(squeeze<.25f) { active_=false; armed_=true; }
        // A tracking jump during a hitch cannot be used to aim. Reserve
        // the grip, but report no usable two-hand pose for this sample.
        if(active_ && (closeGrip ? (distance>.30f) : (distance<.04f||distance>.85f))) {
            interrupt(now); return false;
        }
        gap_.clear();
        if(!active_&&armed_&&squeeze>=.7f) {
            if(closeGrip) {
                if(nearForegrip&&distance<=.24f) active_=true;
            } else {
                float along=dot(delta,unit(aim));
                // The model-specific palm socket supplies the narrow acquisition
                // region. A second generic cone rejected short weapons entirely.
                if(nearForegrip&&(rearSupport ? distance>=.06f : along>=.03f)&&distance<=.75f) active_=true;
            }
            armed_=false; // a missed grab requires releasing before retrying
        }
        return active_;
    }
};
}
