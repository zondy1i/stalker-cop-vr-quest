#pragma once
#include <cmath>

namespace copvr::ladder
{
inline bool manual(float axisY) { return std::fabs(axisY) >= .75f; }

// Shrink only the ladder contact, keeping the character capsule intact
// against the deck, walls, and other objects.
inline float contactDepth(float penetration, float radius)
{
    const float inset = radius > .14f ? radius - .14f : 0.f;
    return penetration > inset ? penetration - inset : 0.f;
}

// Zaton, Skadovsk upper deck. Measured from the rendered mesh in level.geom.
// The climb volume includes the empty span above the eighth rung.
inline bool deckRung(float y, float side, float depth)
{
    const float index = std::round((y - .291f) / .30f);
    if (index < 0.f || index > 7.f || std::fabs(side) > .62f) return false;
    const float dy = y - (.291f + index * .30f);
    const float dz = depth + .034f;
    return dy * dy / (.113f * .113f) + dz * dz / (.155f * .155f) <= 1.f;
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

    void grab(int side, float y)
    {
        hands[side].held = true;
        hands[side].height = y;
        driver = side;
    }

    bool step(float dt, const float (&y)[2], float& rise)
    {
        rise = 0.f;
        if (driver < 0 || !hands[driver].held)
            driver = hands[0].held ? 0 : (hands[1].held ? 1 : -1);
        if (driver < 0) return false;
        // The newest grip leads. Rebase the other hand every frame so
        // releasing the leading hand cannot replay an earlier stroke.
        for (int i = 0; i < 2; ++i)
        {
            if (!hands[i].held) continue;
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

// Clear the lip before moving over it. Zero velocity at both endpoints.
inline float lift(float t) { return smooth(t / .56f); }
inline float across(float t) { return smooth((t - .47f) / .53f); }
}
