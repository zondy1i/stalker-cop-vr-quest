#pragma once
#include "navigation_gate.hpp"
#include "vr_preferences.hpp"

namespace copvr {
enum class DeathChoice { None, Menu, Load };
struct DeathControls {
    ButtonEdges edges;
    bool canLoad = false;
    bool loading = false;
    DeathChoice update(bool valid, uint32_t buttons, bool leftHanded) {
        const auto pressed = edges.update(valid, buttons);
        // mapNavigation swaps the lower buttons in left-handed mode, but not B.
        if (pressed & (COPVR_B | COPVR_MENU)) return DeathChoice::Menu;
        if (canLoad && (pressed & (leftHanded ? COPVR_X : COPVR_A))) return DeathChoice::Load;
        return DeathChoice::None;
    }
};
inline DeathControls deathControls;
}
