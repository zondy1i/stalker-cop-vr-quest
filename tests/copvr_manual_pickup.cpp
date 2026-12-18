#include "copvr/manual_pickup.hpp"
#include "copvr/held_item.hpp"
#include "copvr/trigger_gate.hpp"
#include "copvr/vr_preferences.hpp"
#include <cassert>
#include <limits>

int main() {
    using namespace copvr;
    const auto lost=std::numeric_limits<float>::quiet_NaN();
    assert(!drawAfterPull(false,false,false,1.f));
    assert(!drawAfterPull(true,true,false,1.f));
    assert(!drawAfterPull(true,false,true,1.f));
    assert(!drawAfterPull(true,false,false,.24f));
    assert(!drawAfterPull(true,false,false,lost));
    for(unsigned flags=0;flags<16;++flags) for(int side=0;side<2;++side) {
        preferenceBits=flags;
        assert(drawAfterPull(true,false,false,.25f));
        assert(drawAfterPull(true,false,false,1.f));
        assert(pickupAction(false,true,1.f,false)==PickupAction::Wait);
        assert(pickupAction(true,false,0.f,false)==PickupAction::Wait);
        assert(pickupAction(true,true,lost,false)==PickupAction::Wait);
        assert(pickupAction(true,true,1.f,true)==PickupAction::Wait);
        assert(pickupAction(true,true,.2f,false)==PickupAction::KeepInBag);
        assert(pickupAction(true,true,.7f,false)==PickupAction::Equip);
        // A draw is an explicit Grip, not a restored automatic hold.
        AutomaticEquip restore;
        restore.slotted(74);
        restore.unslotted(74);
        assert(!restore.take(74,false));
        HeldItem hold;
        hold.squeezed=true;
        HoldInput hands[2]{{true,true,false,0.f},{true,true,false,0.f}};
        hands[side].squeeze=.9f;
        hold.update(side,hands,false,16,autoReturnEnabled());
        assert(hold.phase==HeldItem::Primary);
        TriggerGate gate;
        assert(gate.update(true,1.f)==0);
        assert(gate.update(true,0.f)==0);
        assert(gate.update(true,1.f)==1);
        hands[side].squeeze=0;
        hold.update(side,hands,false,16,autoReturnEnabled());
        assert(hold.phase==HeldItem::Grace);
        hold.update(side,hands,false,400,autoReturnEnabled());
        assert(hold.phase==(autoReturnEnabled()?HeldItem::Stowing:HeldItem::Dropping));
    }
}
