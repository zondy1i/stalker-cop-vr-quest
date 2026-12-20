#include "copvr/navigation_gate.hpp"
#include "copvr/vr_navigation_mapping.hpp"
#include <cassert>
#include <cstdio>
#include <limits>

struct Controller
{
    struct Pose { bool valid = true; } grip, aim;
    float stickX{}, stickY{}, trigger{}, squeeze{};
    unsigned buttons{};
};

int main()
{
    for (int dominant = 0; dominant < 2; ++dominant)
    {
        copvr::NavigationGate gate;
        Controller hands[2]{};
        auto& move = hands[1 - dominant];
        auto& turn = hands[dominant];
        CopVrNavigation nav{};
        auto frame = [&](bool active = true, bool allowClick = true) {
            copvr::mapNavigation(nav, hands, dominant, active);
            nav.timestampMs += 11;
            return gate.update(active, nav, allowClick);
        };
        // No click on startup if the stick is already held.
        move.buttons = 4;
        move.stickY = .95f;
        assert(!frame().requestSprint && !gate.sprintEnabled());
        move.buttons = 0;
        move.stickY = 0;
        frame();
        // Click at rest and hold across a long idle period.
        move.buttons = 4;
        for (int i = 0; i < 10000; ++i)
            assert(!frame().requestSprint && gate.sprintEnabled());
        move.stickY = .95f;
        for (int i = 0; i < 10000; ++i)
            assert(frame().requestSprint && gate.sprintEnabled());
        move.buttons = 0;
        turn.buttons = 4;
        assert(frame().requestSprint); // Crouch button cannot toggle sprint.
        turn.buttons = 0;
        move.stickY = 0;
        move.stickX = 1.f;
        assert(!frame().requestSprint && gate.sprintEnabled());
        move.stickX = 0;
        move.stickY = -1.f;
        assert(!frame().requestSprint && gate.sprintEnabled());
        move.stickX = -.61f;
        move.stickY = .78f;
        assert(frame().requestSprint);
        move.stickX = std::numeric_limits<float>::quiet_NaN();
        assert(!frame().requestSprint && gate.sprintEnabled());
        move.stickX = .30f;
        for (int i = 0; i < 10000; ++i)
            assert(!frame(false).requestSprint && gate.sprintEnabled());
        // Recover with a held stick, release it, then click while another
        // button remains held. Only the deliberate next click switches off.
        move.buttons = 4;
        turn.buttons = 1;
        assert(frame().requestSprint && gate.sprintEnabled());
        move.buttons = 0;
        assert(frame().requestSprint);
        move.buttons = 4;
        assert(!frame().requestSprint && !gate.sprintEnabled());
        for (int i = 0; i < 5000; ++i)
            assert(!frame().requestSprint && !gate.sprintEnabled());
        move.buttons = 0;
        frame();
        move.buttons = 4;
        assert(!frame(true,false).requestSprint);
        assert(!frame().requestSprint && !gate.sprintEnabled());
        // Release and click rapidly, with no delay between successive edges.
        for (int i = 0; i < 1000; ++i)
        {
            move.buttons = 0;
            frame();
            move.buttons = 4;
            const bool enabled = i % 2 == 0;
            assert(frame().requestSprint == enabled);
            assert(gate.sprintEnabled() == enabled);
        }
    }
    std::puts("PASS: sprint toggle, both hands, idle, hold, strafe, reverse, UI, signal loss and repeated clicks");
}
