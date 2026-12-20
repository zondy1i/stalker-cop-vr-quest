#pragma once
#include "vr_bridge_api.h"
#include <cmath>
namespace copvr {
inline constexpr uint32_t upperButton(int hand) { return hand==0 ? COPVR_Y : COPVR_B; }
inline float movementFraction(float magnitude, bool sprint)
{
    // Let a forward push reach full sprint even on sticks that report less
    // travel when clicked. Preserve fine control at walking speed.
    const float full = sprint ? .85f : 1.f;
    return magnitude >= full ? 1.f : magnitude / full;
}
struct NavigationEdges {
    uint32_t pressed{},released{},held{};
    int snap{};
    float x{},y{},turnX{};

    // Keep analogue steering, but don't send the keyboard strafe command
    // (which cancels sprint) while the stick is predominantly forward.
    bool forwardRun() const { return y>0.f && std::abs(x)<=y; }
    bool requestSprint{};
};
class NavigationGate {
    bool armed_{},turnArmed_{}; uint32_t held_{};
    // The session preference is independent of the engine's per-tick mcSprint.
    // Focus changes disarm the button until release, never the preference.
    bool sprintEnabled_{}, sprintArmed_{};
public:
    bool sprintEnabled() const { return sprintEnabled_; }
    NavigationEdges update(bool allowed,const CopVrNavigation& n, bool allowSprintButton=true) {
        NavigationEdges out;
        const bool finite=std::isfinite(n.moveX)&&std::isfinite(n.moveY)&&std::isfinite(n.turnX);
        if(!allowed||!finite) { out.released=held_; held_=0; armed_=turnArmed_=sprintArmed_=false; return out; }
        // Never block smooth locomotion thumbstick after a brief stutter/focus blip!
        // Only gate discrete buttons behind armed_ so closing UI doesn't trigger a stray button press.
        out.x=std::abs(n.moveX)>.22f?n.moveX:0;
        out.y=std::abs(n.moveY)>.22f?n.moveY:0;
        if(std::abs(out.y)>.55f && std::abs(out.x)<.38f) out.x=0;
        if(std::abs(out.x)>.55f && std::abs(out.y)<.38f) out.y=0;
        // An unrelated held button must not block the next deliberate click.
        const bool down=(n.buttons&COPVR_LSTICK)!=0;
        if(allowSprintButton && down && sprintArmed_) sprintEnabled_=!sprintEnabled_;
        sprintArmed_=allowSprintButton && !down;
        out.requestSprint=sprintEnabled_ && out.forwardRun();
        out.turnX=std::abs(n.turnX)>.18f?n.turnX:0;
        if(std::abs(n.turnX)<.25f) turnArmed_=true;
        if(turnArmed_&&std::abs(n.turnX)>.7f) { out.snap=n.turnX>0?1:-1; turnArmed_=false; }
        if(!armed_&&n.buttons==0) armed_=true;
        if(!armed_) return out;
        out.pressed=n.buttons&~held_; out.released=held_&~n.buttons; held_=out.held=n.buttons;
        return out;
    }
};
class ButtonEdges {
    uint32_t held_{},armed_{};
public:
    uint32_t update(bool allowed,uint32_t buttons) {
        if(!allowed) { held_=armed_=0; return 0; }
        armed_|=~buttons;
        uint32_t pressed=buttons&~held_&armed_; held_=buttons; return pressed;
    }
};
}
