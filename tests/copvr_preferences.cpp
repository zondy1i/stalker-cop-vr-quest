#include "copvr/vr_navigation_mapping.hpp"
#include "copvr/vr_preferences.hpp"
#include "copvr/navigation_gate.hpp"
#include <cassert>

struct Hand {
    struct { bool valid=true; } grip, aim;
    float stickX{},stickY{},trigger{},squeeze{};
    unsigned buttons{};
};

int main() {
    using namespace copvr;
    assert(dominantHand()==1 && autoReturnEnabled() && preference(MagazineReach));
    assert(!mirrorEquipmentEnabled() && !mirrorWeaponsEnabled());
    for(unsigned flags=0;flags<32;++flags) {
        preferenceBits=flags;
        const int mainSide=(flags & LeftHanded)?0:1, other=1-mainSide;
        assert(dominantHand()==mainSide && offHand()==other);
        assert(mirrorEquipmentEnabled()==bool(flags & MirrorEquipment));
        assert(mirrorWeaponsEnabled()==bool(flags & MirrorWeapons));
        assert(autoReturnEnabled()==bool(flags & AutoReturn));
        assert(preference(MagazineReach)==bool(flags & MagazineReach));

        Hand hands[2]{};
        auto& move=hands[other];
        auto& turn=hands[mainSide];
        CopVrNavigation nav{};
        move.stickX=-.6f; move.stickY=.45f; move.buttons=1|4;
        turn.stickX=.25f; turn.stickY=1.f; turn.buttons=2;
        hands[0].buttons|=8;
        mapNavigation(nav,hands,mainSide,true);
        assert(nav.tracked==3 && nav.moveX==-.6f && nav.moveY==.45f);
        assert(nav.turnX==.25f && nav.scrollY==1.f);
        assert(nav.buttons==(COPVR_X|COPVR_LSTICK|COPVR_RELOAD|COPVR_MENU|upperButton(mainSide)));
        assert(preferredPointer(hands,mainSide,-1)==mainSide);
        move.trigger=1.f;
        turn.stickY=-1.f;
        move.buttons=2; turn.buttons=1|4;
        mapNavigation(nav,hands,mainSide,true);
        assert(nav.buttons==(COPVR_A|COPVR_RSTICK|COPVR_HOLSTER|COPVR_USE|upperButton(other)));
        assert(preferredPointer(hands,mainSide,-1)==other);
        assert(preferredPointer(hands,mainSide,mainSide)==mainSide);
        move.trigger=0.f; move.squeeze=.8f;
        assert(preferredPointer(hands,mainSide,-1)==other);
        turn.trigger=.8f;
        assert(preferredPointer(hands,mainSide,-1)==mainSide);
        mapNavigation(nav,hands,mainSide,false);
        assert(!(nav.buttons&(COPVR_RELOAD|COPVR_HOLSTER|COPVR_USE)));
    }
}
