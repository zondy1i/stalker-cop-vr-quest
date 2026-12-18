#pragma once
#include "game_vr_controls.hpp"

namespace copvr_game {
// Fitted to the middle phalanx of the posed glove. Each row is a rigid
// transform from the recentered OGF to the tracked palm (i,j,k,center).
// Different loop planes and radii on the two meshes. Left, then right.
constexpr float pinFit[4][12]={
    {.5977711f,-.7021439f,.3868639f,-.0962033f,.4162576f,.9041430f,-.7958735f,-.5776881f,.1812782f,.02878f,.02122f,.06953f},
    {-.8876477f,.4542591f,-.0756985f,.1087003f,.3663978f,.9240871f,.4475107f,.8120353f,-.3746102f,-.02878f,.02122f,.06953f},
    {.5964939f,-.6355774f,.4901392f,-.2585905f,.4259287f,.8670154f,-.7598197f,-.6439148f,.0897096f,.02938f,.02233f,.07270f},
    {-.8761472f,.4800413f,.0438906f,.2644525f,.4025379f,.8763721f,.4030272f,.7794380f,-.4796306f,-.02938f,.02233f,.07270f}
};
inline Fmatrix pinInPalm(int model,int side) {
    const auto& a=pinFit[(model==1?2:0)+side];
    Fmatrix frame; frame.identity();
    frame.i.set(a[0],a[1],a[2]); frame.j.set(a[3],a[4],a[5]);
    frame.k.set(a[6],a[7],a[8]); frame.c.set(a[9],a[10],a[11]);
    return frame;
}

// Anatomical rotation vectors. Hook the index through the loop, tuck the
// remaining fingers into the palm and rest the thumb across the fist.
constexpr float pinFinger[15][3]={
    {.265f,.08f,.16f},{-.135f,.305f,.221f},{-.134f,.305f,.221f},
    {-.23f,-.20f,.065f},{.84f,0,0},{.68f,0,0},
    {.87f,0,0},{.94f,0,0},{.59f,0,0},
    {.83f,0,0},{.96f,0,0},{.58f,0,0},
    {.82f,0,0},{.95f,0,0},{.58f,0,0}
};

struct GrenadePin {
    u16 id=u16(-1);
    int owner=-1, model=-1;
    bool socketValid=false, pulling=false, removed=false;
    Fmatrix socket{}; // cached HUD loop relative to the primary controller
    Fvector drag{};
    int heldBy=-1;
    u32 detachedAt=0, droppedAt=0;
    bool falling=false;
    Fmatrix handLocal{}, dropPose{};

    void detach(const Fmatrix& primary,const Fmatrix* other) {
        removed=true;
        pulling=false;
        if(!socketValid) return;
        Fmatrix world;
        world.mul_43(primary,socket);
        Fvector offset; primary.transform_dir(offset,drag);
        world.c.add(offset);
        if(other) {
            heldBy=1-owner;
            Fmatrix inverse; inverse.invert(*other);
            handLocal=pinInPalm(model,heldBy);
            inverse.transform_tiny(handLocal.c,world.c);
            detachedAt=Device.dwTimeGlobal;
            claimedHands()[heldBy]=true;
        } else drop(world);
    }

    void drop(const Fmatrix& pose) {
        heldBy=-1;
        falling=true;
        droppedAt=Device.dwTimeGlobal;
        dropPose=pose;
    }

    Fmatrix carried(const Fmatrix& palm) const {
        Fmatrix pose; pose.mul_43(palm,handLocal);
        // Ease the grab tolerance out after separation, in controller space.
        const float t=_min(1.f,float(Device.dwTimeGlobal-detachedAt)/120.f);
        Fvector contact; palm.transform_tiny(contact,pinInPalm(model,heldBy).c);
        pose.c.lerp(pose.c,contact,t*t*(3.f-2.f*t));
        return pose;
    }

    void updateLoose(const CopVrControls& controls,const Fmatrix& camera) {
        if(falling&&Device.dwTimeGlobal-droppedAt>420) falling=false;
        const int side=heldBy;
        if(side<0) return;
        Fmatrix palm; Fvector grip;
        if(occupiedHands()[side]||nativeHeldHands()[side]||!hand(controls,side,camera,palm,grip)) {
            heldBy=-1;
            return;
        }
        palm.c=trackedPalm(palm,grip,side);
        if(_max(controls.hands[side].trigger,controls.hands[side].squeeze)<.25f)
            drop(carried(palm));
        else claimedHands()[side]=true;
    }
};
inline GrenadePin& grenadePin() { static GrenadePin pin; return pin; }

// Derived afresh for each HUD update and render pass. These transforms must
// never advance the input state (both eyes and shadow passes share it).
struct GrenadeDraw {
    int model=-1, hand=-1;
    bool bodyVisible=false, pinVisible=false;
    Fmatrix body{}, pin{};
};
inline GrenadeDraw& grenadeDraw() { static GrenadeDraw draw; return draw; }
}
