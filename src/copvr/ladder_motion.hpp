#pragma once
#include <cmath>

namespace copvr::ladder
{
// X-Ray sorts a climbable box by length. On wide panels the shorter
// in-plane dimension points up. Never climb along the thin face normal.
inline bool manual(float axisY, float sideY = 0.f)
{
    return std::fabs(axisY) >= .75f || std::fabs(sideY) >= .75f;
}

inline bool reachable(float along, float length, float side, float width, float depth,
    float bodyGap, float bodySide)
{
    return along >= -.16f && along <= length + .12f &&
        std::fabs(side) <= width + .12f && std::fabs(depth) <= .32f &&
        bodyGap >= -.04f && bodyGap <= 1.15f && std::fabs(bodySide) <= width + .3f;
}

// Shrink only the ladder contact, keeping the character capsule intact
// against the deck, walls, and other objects.
inline float contactDepth(float penetration, float radius)
{
    const float inset = radius > .14f ? radius - .14f : 0.f;
    return penetration > inset ? penetration - inset : 0.f;
}

inline float smooth(float t)
{
    if (t <= 0.f) return 0.f;
    if (t >= 1.f) return 1.f;
    return t * t * (3.f - 2.f * t);
}

struct Hand
{
    bool armed = false;
    bool held = false;
    float height = 0.f;
    float lost = 0.f;

    // A briefly occluded controller may return still squeezed. Rebase it
    // so the motion we couldn't observe never becomes a sudden pull.
    bool sample(bool free, bool tracked, float squeeze, float y, float dt)
    {
        if (free && !tracked && held && (lost += dt) <= .14f)
            return false;
        if (lost > 0.f && tracked && held) height = y;
        lost = 0.f;
        return press(free && tracked, squeeze);
    }

    bool press(bool available, float squeeze)
    {
        if (!available || squeeze < .25f)
        {
            held = false;
            armed = available;
        }
        if (!armed || squeeze < .7f) return false;
        armed = false;
        return true;
    }
};

struct Pull
{
    Hand hands[2];
    int driver = -1;
    float unheld = 1.f;

    void grab(int side, float y)
    {
        hands[side].held = true;
        hands[side].height = y;
        driver = side;
        unheld = 0.f;
    }

    bool step(float dt, const float (&y)[2], float& rise)
    {
        rise = 0.f;
        if (driver < 0 || !hands[driver].held)
            driver = hands[0].held ? 0 : (hands[1].held ? 1 : -1);
        if (driver < 0)
        {
            // Allow one natural hand-over-hand transition. Keep gravity
            // disabled only for this short interval after an actual grip.
            unheld += dt;
            return unheld <= .18f;
        }
        if (hands[driver].lost > 0.f && hands[1-driver].held && hands[1-driver].lost == 0.f)
            driver = 1-driver;
        // The newest grip leads. Rebase the other hand every frame so
        // releasing the leading hand cannot replay an earlier stroke.
        for (int i = 0; i < 2; ++i)
        {
            if (!hands[i].held || hands[i].lost > 0.f) continue;
            const float dy = hands[i].height - y[i];
            if (i != driver || std::fabs(dy) > .25f)
                hands[i].height = y[i];
            else if (std::fabs(dy) > .002f)
            {
                const float limit = 3.2f * dt;
                rise = dy < -limit ? -limit : (dy > limit ? limit : dy);
                hands[i].height -= rise;
            }
        }
        return true;
    }
};

inline bool canFinish(float rise, float climbed, float remaining)
{
    // Some volumes extend well above a side platform. The floor probe
    // independently limits how far the player can actually be lifted.
    return rise > 0.f && climbed > .08f && remaining <= 2.15f;
}

inline bool landingHeight(float delta) { return delta >= -.04f && delta <= 1.22f; }

// Clear the lip before moving over it. Zero velocity at both endpoints.
inline float lift(float t) { return smooth(t / .54f); }
inline float across(float t) { return smooth((t - .54f) / .46f); }
inline float overLip(float t) { return lift(t) - smooth((t - .83f) / .17f); }
inline float duration(float up, float acrossDistance)
{
    return .78f + .26f * std::fabs(up) + .22f * acrossDistance;
}
}
