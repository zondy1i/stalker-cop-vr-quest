#pragma once
#include "ladder_motion.hpp"
#include "xrGame/ClimableObject.h"

namespace copvr_game
{
struct Climb
{
    CActor* owner = nullptr;
    CClimableObject* ladder = nullptr;
    copvr::ladder::Pull pull;
    Fvector feet{}, bottom{}, top{}, forward{}, side{}, start{}, landing{};
    float lateral = 0.f, initialY = 0.f, exitTime = -1.f, retry = 0.f;
    bool active(CActor& actor) const { return ladder && owner == &actor; }
};

inline Climb& climb()
{
    static Climb state;
    return state;
}

inline bool climbClear(CActor& actor, Fvector a, const Fvector& b)
{
    Fvector ray;
    ray.sub(b, a);
    const float distance = ray.magnitude();
    if (distance < .01f) return true;
    ray.div(distance);
    collide::rq_result hit;
    return !Level().ObjectSpace.RayPick(a, ray, distance, collide::rqtStatic, hit, &actor);
}

inline bool climbFloor(CActor& actor, Fvector& p)
{
    collide::rq_result hit;
    p.y += .55f;
    if (!Level().ObjectSpace.RayPick(p, Fvector().set(0,-1,0), 1.65f, collide::rqtStatic, hit, &actor))
        return false;
    p.y -= hit.range;
    return true;
}

inline bool climbLanding(CActor& actor, Climb& c, float height)
{
    // A real deck may start several decimetres behind the ladder marker.
    // Require support on both sides and clearance through the whole exit.
    for (float distance : {.58f, .8f, 1.02f})
    {
        Fvector goal = c.top;
        goal.mad(c.forward, distance);
        goal.mad(c.side, c.lateral);
        if (!climbFloor(actor, goal) || goal.y < c.feet.y - .15f) continue;
        bool clear = true;
        for (float offset : {0.f, -.22f, .22f})
        {
            Fvector foot = goal;
            foot.mad(c.side, offset);
            Fvector probe = foot;
            probe.mad(c.forward, offset == 0.f ? .22f : -.22f);
            if (!climbFloor(actor, probe) || _abs(probe.y - goal.y) > .14f)
            {
                clear = false;
                break;
            }
            Fvector head = foot;
            head.y += height;
            foot.y += .06f;
            Fvector from = c.feet;
            from.mad(c.side, offset);
            from.y += height;
            Fvector above = from;
            above.y = head.y;
            if (!climbClear(actor, foot, head) || !climbClear(actor, from, above))
                clear = false;
            for (float h : {.07f, .58f, 1.13f, height})
            {
                from.y = head.y = goal.y + h;
                if (!climbClear(actor, from, head)) clear = false;
            }
            if (!clear) break;
        }
        if (!clear) continue;
        c.landing = goal;
        c.landing.y += .035f;
        c.start = c.feet;
        c.exitTime = 0.f;
        return true;
    }
    return false;
}

inline bool skadovskDeck(const Fvector& low, const Fvector& high)
{
    // Match world anchors rather than the transient object ID in a save.
    return low.distance_to_sqr(Fvector().set(101.742f, -1.339f, 183.431f)) < .01f &&
        high.distance_to_sqr(Fvector().set(101.742f, 1.361f, 183.431f)) < .01f;
}

inline bool grabLadder(CActor& actor, Climb& c, const Fvector& palm)
{
    float closest = .30f;
    CClimableObject* found = nullptr;
    const auto& feet = actor.Position();
    for (auto* ladder : CClimableObject::vrLadders())
    {
        if (c.ladder && c.ladder != ladder) continue;
        Fvector low, high, normal, side, reach, body;
        ladder->LowerPoint(low);
        ladder->UpperPoint(high);
        if (palm.y < low.y - .15f || palm.y > high.y + .32f || feet.y >= high.y) continue;
        ladder->DDNorm(normal);
        const float width = ladder->DDSide(side);
        reach.sub(palm, low);
        body.sub(feet, low);
        const float signedDepth = normal.dotproduct(reach);
        if (skadovskDeck(low, high) &&
            !copvr::ladder::deckRung(reach.y, side.dotproduct(reach), signedDepth))
            continue;
        const float depth = _abs(signedDepth);
        const float gap = normal.dotproduct(body);
        if (depth >= closest || gap < .04f || gap > 1.15f ||
            _abs(side.dotproduct(reach)) > width + .09f || _abs(side.dotproduct(body)) > width + .25f)
            continue;
        Fvector chest = feet, nearPalm = palm;
        chest.y += 1.2f;
        nearPalm.mad(normal, .12f);
        if (!climbClear(actor, chest, nearPalm)) continue;
        found = ladder;
        closest = depth;
    }
    if (!found) return false;
    if (!c.ladder)
    {
        c.owner = &actor;
        c.ladder = found;
        c.feet = feet;
        c.initialY = feet.y;
        found->LowerPoint(c.bottom);
        found->UpperPoint(c.top);
        found->DDNorm(c.forward);
        c.forward.y = 0.f;
        c.forward.normalize_safe();
        c.forward.invert();
        c.side.set(c.forward.z, 0.f, -c.forward.x);
        Fvector delta;
        delta.sub(feet, c.bottom);
        c.lateral = c.side.dotproduct(delta);
        clamp(c.lateral, -.16f, .16f);
        Msg("* CoPVR: ladder grip id=%u", unsigned(found->ID()));
    }
    return true;
}

inline void applyClimb(CActor& actor, CPHMovementControl& movement)
{
    actor.Position() = climb().feet;
    movement.SetPosition(climb().feet);
    movement.SetVelocity(0.f, 0.f, 0.f);
}

inline void endClimb(CActor& actor, CPHMovementControl& movement)
{
    auto& c = climb();
    // SetPosition + a zero velocity can move a sleeping physics body off
    // the floor without activating it. Resume simulation on this frame,
    // even if the player is still and no acceleration input follows.
    if (c.active(actor) && movement.CharacterExist() && actor.g_Alive())
    {
        const bool asleep = !movement.IsCharacterEnabled();
        movement.EnableCharacter();
        Msg("* CoPVR: ladder release asleep=%u", unsigned(asleep));
    }
    c = Climb{};
}

inline void updateClimb(CActor& actor, CPHMovementControl& movement, const CopVrControls& controls,
    const Fmatrix& camera, bool allowed)
{
    auto& c = climb();
    const auto& ladders = CClimableObject::vrLadders();
    if (!allowed || !movement.CharacterExist() || (c.ladder && (!c.active(actor) ||
        c.feet.distance_to_sqr(actor.Position()) > .64f ||
        std::find(ladders.begin(), ladders.end(), c.ladder) == ladders.end())))
    {
        endClimb(actor, movement);
        return;
    }
    const float dt = _min(.05f, Device.fTimeDelta);
    float y[2]{};
    for (int i = 0; i < 2; ++i)
    {
        const auto& input = controls.hands[i];
        const bool available = input.valid && !occupiedHands()[i] && !claimedHands()[i] &&
            !nativeHeldHands()[i] && !extraHand(i) && !(i == secondaryHand() && supportGrip().active());
        y[i] = input.gripPosition[1];
        if (c.pull.hands[i].press(available && _valid(y[i]), input.squeeze) && c.exitTime < 0.f)
        {
            Fmatrix aim;
            Fvector wrist;
            if (hand(controls, i, camera, aim, wrist) && grabLadder(actor, c, trackedPalm(aim, wrist, i)))
            {
                c.pull.grab(i, y[i]);
                pulse(i, .32f, 32);
            }
        }
        if (c.pull.hands[i].held || (c.ladder && c.exitTime >= 0.f && available))
            claimedHands()[i] = true;
    }
    if (!c.ladder) return;
    if (c.exitTime >= 0.f)
    {
        c.exitTime += dt;
        const float t = c.exitTime / .94f;
        c.feet.lerp(c.start, c.landing, copvr::ladder::across(t));
        c.feet.y = c.start.y + (c.landing.y - c.start.y) * copvr::ladder::lift(t);
        applyClimb(actor, movement);
        if (t >= 1.f)
        {
            Msg("* CoPVR: ladder exit");
            endClimb(actor, movement);
        }
        return;
    }

    float rise;
    if (!c.pull.step(dt, y, rise))
    {
        // Release immediately. Keep the sampled open grips armed so a
        // new squeeze on the very next frame is a valid catch.
        const auto released = c.pull;
        endClimb(actor, movement);
        c.pull = released;
        return;
    }
    const Fbox& box = movement.Box();
    const float height = _max(1.7f, box.vMax.y - box.vMin.y) + .08f;
    const float nextY = _max(_min(c.bottom.y, c.initialY), _min(c.feet.y + rise, c.top.y));
    // Preserve the actual grip distance and lateral position. Only move
    // horizontally by the incline travelled during a vertical stroke.
    Fvector incline;
    incline.sub(c.top, c.bottom);
    Fvector next = c.feet;
    next.mad(incline, (nextY - c.feet.y) / incline.y);
    next.y = nextY;
    Fvector before = c.feet, after = next;
    before.y += rise >= 0 ? height : .04f;
    after.y += rise >= 0 ? height : .04f;
    if (climbClear(actor, before, after)) c.feet = next;
    applyClimb(actor, movement);

    c.retry -= dt;
    // Allow finishing from the real top rung, 31 cm below the deck.
    const float exitReach = skadovskDeck(c.bottom, c.top) ? 1.19f : .88f;
    if (rise > 0.f && c.feet.y > c.initialY + .08f && c.top.y - c.feet.y < exitReach && c.retry <= 0.f)
    {
        c.retry = .16f;
        climbLanding(actor, c, height);
    }
}
}
