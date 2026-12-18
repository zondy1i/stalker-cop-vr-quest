#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

namespace copvr {
enum class ConsumableProp : std::uint8_t { None, Conserva, Bottle, Energy, BottleCap };
enum class CanStage : std::uint8_t { Closed, Cut, Open };
constexpr float fastCapRadians = 4.188790205f; // 240 degrees: two short twists with a regrip.
constexpr float fastDrinkSeconds = 1.6f;
constexpr float fastBiteSeconds = .22f;
constexpr float conservaModelScale = .68f; // 96 mm diameter, including native world visuals.
constexpr float bottleCapCenterY = .2524475f;
constexpr float bottleThreadTravel = .010f; // Visible progressive rise while the skirt still overlaps the neck.
constexpr float bottleCapSeatSeconds = .18f;
// The comfortable inward wrist twist is mirrored between the two opening
// hands. Progress remains unsigned and compatible with existing save tails.
inline float bottleOpeningSign(int ownerSide) { return ownerSide==1?1.f:-1.f; }
inline float bottleCapReach(int ownerSide) { return ownerSide==1?.112f:.09f; }
inline float bottleOpeningAngle(float measuredAngle,int ownerSide) {
    return measuredAngle*bottleOpeningSign(ownerSide);
}
inline float bottleCapHeight(float radians) {
    return bottleCapCenterY+bottleThreadTravel*(radians<0.f?0.f:(radians>fastCapRadians?1.f:radians/fastCapRadians));
}
inline float bottleCapSeatBlend(float seconds) {
    const float t=seconds<0.f?0.f:(seconds>bottleCapSeatSeconds?1.f:seconds/bottleCapSeatSeconds);
    return t*t*(3.f-2.f*t);
}
// Only the circular tin's orientation changes. Its contact-fitted position and
// finger pose stay identical; the lid folds toward the holding hand in either hand.
inline float consumableGripYaw(ConsumableProp kind,float fittedYaw,int ownerSide) {
    return kind==ConsumableProp::Conserva&&ownerSide==1?-fittedYaw:fittedYaw;
}
constexpr std::uint32_t consumableSaveMagic = 0x31524356; // VCR1, optional legacy-compatible tail.

inline float consumableClamp(float v,float lo,float hi) { return v<lo?lo:(v>hi?hi:v); }
inline ConsumableProp consumableSection(const char* name) {
    if(!name) return ConsumableProp::None;
    if(std::strstr(name,"conserva")) return ConsumableProp::Conserva;
    if(std::strstr(name,"vodka")) return ConsumableProp::Bottle;
    if(std::strstr(name,"energy_drink")||std::strstr(name,"drink_stalker")) return ConsumableProp::Energy;
    return ConsumableProp::None;
}
struct FastConsumableState {
    ConsumableProp kind=ConsumableProp::None;
    CanStage stage=CanStage::Closed;
    float capRadians=0.f;
    float drinkSeconds=0.f;
    void sanitize() {
        if(!std::isfinite(capRadians)) capRadians=0.f;
        if(!std::isfinite(drinkSeconds)) drinkSeconds=0.f;
        capRadians=consumableClamp(capRadians,0.f,fastCapRadians);
        drinkSeconds=consumableClamp(drinkSeconds,0.f,fastDrinkSeconds);
        if(static_cast<unsigned>(stage)>2) stage=CanStage::Closed;
        if(static_cast<unsigned>(kind)>3) kind=ConsumableProp::None;
    }
};
template<class Reader> bool readConsumableSaveTail(Reader& packet,FastConsumableState& state) {
    if(state.kind==ConsumableProp::None||packet.elapsed()<15)return false;
    const auto cursor=packet.tell();
    if(packet.r_u32()!=consumableSaveMagic||packet.r_u8()!=1) { packet.seek(cursor);return false; }
    const auto kind=static_cast<ConsumableProp>(packet.r_u8());
    const auto stage=static_cast<CanStage>(packet.r_u8());
    const float twist=packet.r_float(),drink=packet.r_float();
    if(kind==state.kind) {
        state.stage=stage;state.capRadians=twist;state.drinkSeconds=drink;state.sanitize();
    }
    return true;
}
template<class Writer> void writeConsumableSaveTail(Writer& packet,const FastConsumableState& state) {
    if(state.kind==ConsumableProp::None)return;
    packet.w_u32(consumableSaveMagic);packet.w_u8(1);
    packet.w_u8(static_cast<std::uint8_t>(state.kind));packet.w_u8(static_cast<std::uint8_t>(state.stage));
    packet.w_float(state.capRadians);packet.w_float(state.drinkSeconds);
}
// Transient contact latch belongs to the hand, while stage lives on the item.
struct CanKnifeGesture {
    bool touching=false,rearmed=false;
    float lowY=0.f;
    CanStage update(FastConsumableState& state,bool contact,float y,bool withdrawn=true) {
        const auto before=state.stage;
        if(!contact) { touching=false; if(withdrawn)rearmed=true; return before; }
        if(!touching) {
            touching=true; lowY=y;
            if(state.stage==CanStage::Closed&&rearmed) {
                state.stage=CanStage::Cut; rearmed=false;
            }
        }
        if(y<lowY) lowY=y;
        if(state.stage==CanStage::Cut&&rearmed&&y-lowY>=.006f) {
            state.stage=CanStage::Open; rearmed=false;
        }
        return before;
    }
};
struct CapTwistGesture {
    bool valid=false;
    float previous=0.f;
    void release() { valid=false; }
    bool update(FastConsumableState& state,float angle,int ownerSide=0) {
        if(!std::isfinite(angle)) { release(); return false; }
        if(!valid) { previous=angle; valid=true; return false; }
        float delta=angle-previous; previous=angle;
        while(delta>3.141592654f) delta-=6.283185307f;
        while(delta<-3.141592654f) delta+=6.283185307f;
        // Tracking discontinuities must not unscrew the cap.
        if(std::fabs(delta)>.75f) { release(); return false; }
        // Positive corresponds to CCW when viewed from above the bottle.
        // The left opening hand has less room. Amplify the unwrapped wrist
        // delta only, keeping the tracking guard and saved thread travel intact.
        const float gain=ownerSide==1?3.f:1.f;
        state.capRadians=consumableClamp(state.capRadians+gain*delta,0.f,fastCapRadians);
        if(state.capRadians>=fastCapRadians-.0001f) { state.stage=CanStage::Open; return true; }
        return false;
    }
};
inline bool advanceFastDrink(FastConsumableState& state,bool atMouth,bool tilted,float dt) {
    if(state.stage!=CanStage::Open||!atMouth||!tilted||!std::isfinite(dt)||dt<=0.f||dt>.1f) return false;
    state.drinkSeconds=consumableClamp(state.drinkSeconds+dt,0.f,fastDrinkSeconds);
    return state.drinkSeconds>=fastDrinkSeconds-.0001f;
}
}
