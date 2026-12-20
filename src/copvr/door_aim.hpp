#pragma once
#include <cmath>
#include <string_view>

namespace copvr::hint
{
// The Door icon also covers vehicles, access cards and scripted puzzles.
// Only assist the two ordinary door actions.
inline bool doorAction(const char* tip)
{
    if (!tip) return false;
    const std::string_view key(tip);
    return key == "tip_door_open" || key == "tip_door_close";
}

// Find a point just inside the moving panel near the controller ray.
// Alternating projections handle oblique views and thin, rotated doors.
template<class Vec, class Box>
Vec doorAimPoint(const Vec& origin, const Vec& dir, const Box& box)
{
    const auto& axes = box.m_rotate;
    const auto& half = box.m_halfsize;
    Vec point = box.m_translate;
    for (int i = 0; i < 3; ++i)
    {
        Vec offset, delta;
        offset.sub(point, origin);
        delta.mad(origin, dir, offset.dotproduct(dir));
        delta.sub(box.m_translate);
        auto inset = [&](const Vec& axis, float extent) {
            const float edge = extent > .04f ? extent - .02f : extent * .5f;
            const float value = delta.dotproduct(axis);
            return value < -edge ? -edge : (value > edge ? edge : value);
        };
        point = box.m_translate;
        point.mad(axes.i, inset(axes.i, half.x));
        point.mad(axes.j, inset(axes.j, half.y));
        point.mad(axes.k, inset(axes.k, half.z));
    }
    return point;
}

// Accept a small angular correction close up and cap the lateral miss at
// 24 cm. A slightly recessed panel may sit behind the edge of its frame.
inline bool doorScore(float cosine, float range, float directRange, float reach, float& best)
{
    if (!(cosine > .94f && range > 0.f && range < reach && range <= directRange + .15f))
        return false;
    const float miss = range * std::sqrt(cosine < 1.f ? 1.f - cosine * cosine : 0.f);
    if (miss > .24f || miss > .10f + .08f * range) return false;
    const float score = miss + .02f * range;
    if (score >= best) return false;
    best = score;
    return true;
}
}
