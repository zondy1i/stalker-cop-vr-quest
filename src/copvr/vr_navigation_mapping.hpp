#pragma once
#include "vr_bridge_api.h"
#include <cmath>

namespace copvr {
// Stick and lower-button bits represent actions. Upper buttons are read
// against the physical hand holding an item and must stay on that hand.
template <class Hands>
void mapNavigation(CopVrNavigation& nav, const Hands& hands, int dominant, bool gameplay)
{
    const auto& move = hands[1 - dominant];
    const auto& turn = hands[dominant];
    nav.tracked = (move.grip.valid && move.aim.valid ? 1u : 0u) |
        (turn.grip.valid && turn.aim.valid ? 2u : 0u);
    nav.moveX = move.stickX;
    nav.moveY = move.stickY;
    nav.turnX = turn.stickX;
    nav.scrollY = turn.stickY;
    nav.buttons = (move.buttons & 1 ? COPVR_X : 0) | (turn.buttons & 1 ? COPVR_A : 0) |
        (hands[0].buttons & 2 ? COPVR_Y : 0) | (hands[1].buttons & 2 ? COPVR_B : 0) |
        (move.buttons & 4 ? COPVR_LSTICK : 0) | (turn.buttons & 4 ? COPVR_RSTICK : 0) |
        (hands[0].buttons & 8 ? COPVR_MENU : 0) | (move.trigger >= .75f ? COPVR_USE : 0);
    if (gameplay && std::abs(turn.stickX) < .50f) {
        if (turn.stickY < -.78f) nav.buttons |= COPVR_HOLSTER;
        if (turn.stickY > .78f) nav.buttons |= COPVR_RELOAD;
    }
}

template <class Hands>
int preferredPointer(const Hands& hands, int dominant, int owner)
{
    if (owner >= 0) return owner;
    const auto& other = hands[1 - dominant];
    const auto& main = hands[dominant];
    if (other.trigger > .7f && main.trigger < .7f) return 1 - dominant;
    if (main.trigger > .7f && other.trigger < .7f) return dominant;
    if (other.squeeze > .7f && main.squeeze < .7f) return 1 - dominant;
    return dominant;
}
}
