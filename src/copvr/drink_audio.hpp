#pragma once
#include "consumable_interaction.hpp"

namespace copvr {
enum class DrinkClip : unsigned { None, Inhale, SipA, SipB, Exhale, Tab, EnergyA, EnergyB, Twist, Count };
inline bool isVrDrink(ConsumableProp k) {return k==ConsumableProp::Bottle||k==ConsumableProp::Energy;}

// Transient gesture information only. Progress stays in FastConsumableState.
struct DrinkTiming {
    bool approached=false, tabStarted=false;
    std::uint32_t breathAt=0, tabAt=0, sipAt=0;
    unsigned sips=0;
    DrinkClip approach(const FastConsumableState& state, std::uint32_t now) {
        if (approached || state.stage!=CanStage::Open || state.kind!=ConsumableProp::Bottle || state.drinkSeconds>0.f)
            return DrinkClip::None;
        approached=true; breathAt=now;
        return DrinkClip::Inhale;
    }
    void opened(std::uint32_t now) {tabAt=now; tabStarted=true;}
    DrinkClip sip(const FastConsumableState& state, std::uint32_t now) {
        if (state.stage!=CanStage::Open || !isVrDrink(state.kind)) return DrinkClip::None;
        const bool vodka=state.kind==ConsumableProp::Bottle;
        if ((vodka && approached && now-breathAt<330u) || (!vodka && tabStarted && now-tabAt<810u))
            return DrinkClip::None;
        if (state.drinkSeconds<.47f && !sips) {
            sips=1; sipAt=now;
            return vodka?DrinkClip::SipA:DrinkClip::EnergyA;
        }
        // Avoid starting a long clip immediately before the final exhale.
        if (sips==1 && now-sipAt<(vodka?680u:650u))return DrinkClip::None;
        if (state.drinkSeconds>=(vodka?1.f:.80f) && sips<2 && state.drinkSeconds<(vodka?1.13f:1.38f)) {
            sips=2;
            return vodka?DrinkClip::SipB:DrinkClip::EnergyB;
        }
        return DrinkClip::None;
    }
};

// Only the synchronous physical Eat call owns this override. No config edits,
// no change to inventory consumption, no time window after Eat returns.
struct DrinkUseScope {
    static const char*& active() {static thread_local const char* section=nullptr; return section;}
    const char* previous;
    explicit DrinkUseScope(const char* section):previous(active()) {active()=section;}
    ~DrinkUseScope() {active()=previous;}
    DrinkUseScope(const DrinkUseScope&)=delete;
    DrinkUseScope& operator=(const DrinkUseScope&)=delete;
    static bool owns(const char* section) {
        return section && active() && std::strcmp(section,active())==0;
    }
};
}
