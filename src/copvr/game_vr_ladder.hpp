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
    float initialY = 0.f, exitTime = -1.f, exitDuration = 1.f, lip = 0.f, retry = 0.f;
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
    if (!Level().ObjectSpace.RayPick(p, Fvector().set(0,-1,0), 2.25f, collide::rqtStatic, hit, &actor))
        return false;
    p.y -= hit.range;
    return true;
}

inline bool climbPath(CActor& actor, const Climb& c, const Fvector& goal, float height, float lip)
{
    Fvector path;
    path.sub(goal,c.feet);
    path.y = 0.f;
    path.normalize_safe();
    Fvector side;
    side.set(path.z,0.f,-path.x);
    for (float offset : {0.f, -.2f, .2f})
    {
        Fvector from = c.feet, to = goal;
        from.mad(side,offset);
        to.mad(side,offset);
        from.y += height;
        to.y += .06f;
        Fvector above = from, head = to;
        above.y = head.y = goal.y + height + lip;
        if (!climbClear(actor,from,above) || !climbClear(actor,to,head)) return false;
        for (float h : {.07f, .58f, 1.13f, height})
        {
            from.y = to.y = goal.y + lip + h;
            if (!climbClear(actor,from,to)) return false;
        }
    }
    return true;
}

inline bool climbLanding(CActor& actor, Climb& c, float height)
{
    // A real deck may start several decimetres behind the ladder marker.
    // Require support on both sides and clearance through the whole exit.
    // Try straight exits first, then offset decks and side catwalks.
    auto tryExit = [&](float depth, float lateral)
    {
        Fvector goal = c.top;
        goal.mad(c.forward, depth);
        goal.mad(c.side, lateral);
        if (!climbFloor(actor, goal) || goal.y <= c.initialY + .15f ||
            !copvr::ladder::landingHeight(goal.y - c.feet.y)) return false;
        Fvector horizontal;
        horizontal.sub(goal,c.feet);
        horizontal.y = 0.f;
        const float distance = horizontal.magnitude();
        if (distance < .1f || distance > 1.85f) return false;
        for (float offset : {0.f, -.18f, .18f})
        {
            Fvector foot = goal;
            foot.mad(c.side, offset);
            for (float edge : {-.18f, .18f})
            {
                Fvector probe = foot;
                probe.mad(c.forward, edge);
                if (!climbFloor(actor, probe) || _abs(probe.y - goal.y) > .14f) return false;
            }
        }
        c.lip = 0.f;
        if (!climbPath(actor,c,goal,height,0.f))
        {
            // A low coaming can be higher than the platform behind it.
            if (goal.y - c.feet.y > .97f || !climbPath(actor,c,goal,height,.3f)) return false;
            c.lip = .3f;
        }
        c.landing = goal;
        c.landing.y += .035f;
        c.start = c.feet;
        c.exitDuration = copvr::ladder::duration(c.landing.y - c.start.y + c.lip, distance);
        c.exitTime = 0.f;
        return true;
    };
    for (float lateral : {0.f, -.1f, .1f, -.35f, .35f})
        for (float depth : {.58f, .4f, .76f, .94f, 1.06f})
            if (tryExit(depth,lateral)) return true;
    for (float offset : {.64f, .88f, 1.12f})
        for (float depth : {-.24f, -.48f, -.72f})
            if (tryExit(depth,offset) || tryExit(depth,-offset)) return true;
    return false;
}

inline bool grabLadder(CActor& actor, Climb& c, const Fvector& palm)
{
    float closest = .33f;
    CClimableObject* found = nullptr;
    Fvector bottom{}, top{};
    const auto& feet = actor.Position();
    for (auto* ladder : CClimableObject::vrLadders())
    {
        if (c.ladder && c.ladder != ladder) continue;
        Fvector up, normal, side, reach, body, low;
        float half = ladder->DDAxis(up);
        float width = ladder->DDSide(side);
        if (_abs(side.y) > _abs(up.y))
        {
            std::swap(up,side);
            std::swap(half,width);
        }
        if (up.y < 0.f) up.invert();
        ladder->DDNorm(normal);
        low.add(ladder->Position(),ladder->Norm());
        low.mad(up,-half);
        reach.sub(palm, low);
        body.sub(feet, low);
        const float signedDepth = normal.dotproduct(reach);
        const float depth = _abs(signedDepth);
        float lateral = side.dotproduct(body);
        if (depth >= closest || !copvr::ladder::reachable(up.dotproduct(reach),2.f*half,
                side.dotproduct(reach),width,signedDepth,normal.dotproduct(body),lateral))
            continue;
        const float limit = _max(0.f,width-.12f);
        clamp(lateral,-limit,limit);
        low.mad(side,lateral);
        Fvector high = low;
        high.mad(up,2.f*half);
        if (!c.ladder && feet.y >= high.y) continue;
        Fvector chest = feet, nearPalm = palm;
        chest.y += 1.2f;
        nearPalm.mad(normal, .08f - signedDepth);
        if (!climbClear(actor, chest, nearPalm)) continue;
        found = ladder;
        closest = depth;
        bottom = low;
        top = high;
    }
    if (!found) return false;
    if (!c.ladder)
    {
        c.owner = &actor;
        c.ladder = found;
        c.feet = feet;
        c.initialY = feet.y;
        c.bottom = bottom;
        c.top = top;
        found->DDNorm(c.forward);
        c.forward.y = 0.f;
        c.forward.normalize_safe();
        c.forward.invert();
        c.side.set(c.forward.z, 0.f, -c.forward.x);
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
    const Fmatrix& camera, bool allowed, bool interrupted)
{
    auto& c = climb();
    const auto& ladders = CClimableObject::vrLadders();
    if ((!allowed && !(interrupted && c.ladder)) || !movement.CharacterExist() || (c.ladder && (!c.active(actor) ||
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
        const bool available = !occupiedHands()[i] && !claimedHands()[i] &&
            !nativeHeldHands()[i] && !extraHand(i) && !(i == secondaryHand() && supportGrip().active());
        y[i] = input.gripPosition[1];
        const bool tracked = allowed && input.valid && _valid(y[i]) && _valid(input.squeeze);
        if (c.pull.hands[i].sample(available,tracked,input.squeeze,y[i],dt) && c.exitTime < 0.f)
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
        const float t = c.exitTime / c.exitDuration;
        c.feet.lerp(c.start, c.landing, copvr::ladder::across(t));
        c.feet.y = c.start.y + (c.landing.y - c.start.y) * copvr::ladder::lift(t) +
            c.lip * copvr::ladder::overLip(t);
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
        // Keep open grips armed so a new squeeze can catch the next frame.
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
    if (c.retry <= 0.f && copvr::ladder::canFinish(rise,c.feet.y-c.initialY,c.top.y-c.feet.y))
    {
        c.retry = .16f;
        if (climbLanding(actor, c, height)) pulse(c.pull.driver,.22f,45);
    }
}
}
