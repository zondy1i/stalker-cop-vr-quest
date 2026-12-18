#pragma once
#include <cmath>

namespace copvr {
// Only a completed pull of a regular weapon can request activation.
// Direct grabs, tools, quest items and quick slots keep their own paths.
inline bool drawAfterPull(bool weaponSlot, bool quest, bool blocked, float squeeze) {
    return weaponSlot && !quest && !blocked && std::isfinite(squeeze) && squeeze>=.25f;
}

// Ownership and the controller sample may arrive on different frames.
enum class PickupAction { Wait, KeepInBag, Equip };
inline PickupAction pickupAction(bool owned, bool inputReady, float squeeze, bool busy) {
    if (!inputReady || !std::isfinite(squeeze)) return PickupAction::Wait;
    if (squeeze < .25f) return PickupAction::KeepInBag;
    return owned && !busy ? PickupAction::Equip : PickupAction::Wait;
}

bool remoteDrawPending(unsigned id);
}
