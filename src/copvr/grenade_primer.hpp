#pragma once
#include "interaction.hpp"
namespace copvr {
// A fresh trigger press OR an offhand pinch-and-pull (Grip or Trigger) primes the native grenade.
// Entering gameplay while buttons are held must never prime it immediately.
class GrenadePrimer {
    bool triggerReady_{},offReady_{},pulling_{},requested_{};
    Vec3 start_{}, drag_{};
    bool pulled_{};
public:
    bool isPulling() const { return pulling_; }
    bool pulled() const { return pulled_; }
    Vec3 drag() const { return drag_; }
    bool update(float grip,float trigger,bool offAvailable,float offPinch,Vec3 relative) {
        if(requested_) return false;
        drag_={};
        if(trigger<.25f) triggerReady_=true;
        if(grip>.25f&&triggerReady_&&trigger>.7f) { pulling_=false; requested_=true; return true; }
        if(!offAvailable) { offReady_=pulling_=false; return false; }
        if(offPinch<.25f) { offReady_=true; pulling_=false; }
        if(grip>.25f&&offReady_&&offPinch>.62f) {
            offReady_=false;
            // Generous 22cm radius between offhand fingertip pinch and grenade pin
            if(relative.length()<.22f) { start_=relative; pulling_=true; }
        }
        if(pulling_&&offPinch>.25f&&grip>.25f) {
            drag_=relative-start_;
            if(drag_.length()>.068f) {
                pulling_=false; pulled_=requested_=true; return true;
            }
        }
        return false;
    }
};
}
