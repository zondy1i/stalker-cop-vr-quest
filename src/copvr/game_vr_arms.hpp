#pragma once
#include "arm_ik.hpp"
#include "hand_basis.hpp"
#include "consumable_hand_pose.hpp"
#include "game_vr_controls.hpp"
#include "xrCore/Animation/Bone.hpp"
#include "game_vr_hand_rig.hpp"
#include "use_hand.hpp"
#include "game_vr_grenade.hpp"
namespace copvr_game {
inline copvr::Vec3 vec(const Fvector& v) { return {v.x,v.y,v.z}; }
inline Fvector vec(copvr::Vec3 v) { Fvector r; r.set(v.x,v.y,v.z); return r; }
inline Fmatrix rotateSegment(const Fmatrix& source,copvr::Vec3 oldDirection,copvr::Vec3 newDirection,copvr::Vec3 position) {
    auto q=copvr::rotationBetween(oldDirection,newDirection);
    Fmatrix result=source;
    result.i=vec(copvr::rotate(q,vec(source.i)));
    result.j=vec(copvr::rotate(q,vec(source.j)));
    result.k=vec(copvr::rotate(q,vec(source.k)));
    result.c=vec(position); return result;
}
struct TrackedHandPalette {const IKinematics* owner=nullptr;u32 frame=0;xr_vector<Fmatrix> matrices;};
inline TrackedHandPalette& trackedHandPalette(){static TrackedHandPalette value;return value;}
struct TrackedWristWorld {
    Fmatrix pose[2]{};
    Fvector forearmFwd[2]{};
    Fvector dorsalUp[2]{};
    Fvector pinkyDir[2]{};
    u32 frame[2]{u32(-1),u32(-1)};
    bool valid[2]{false,false};
};
inline TrackedWristWorld& trackedWristWorld() { static TrackedWristWorld value; return value; }
struct BoneOverride {
    CBoneInstance* bone{}; Fmatrix target;
    BoneCallback previous{}; void* parameter{}; u32 type{}; BOOL overwrite{};
    static void apply(CBoneInstance* bone) { bone->mTransform=*static_cast<Fmatrix*>(bone->callback_param()); }
    void set(CBoneInstance& b,const Fmatrix& matrix) {
        bone=&b; target=matrix; previous=b.callback(); parameter=b.callback_param();
        type=b.callback_type(); overwrite=b.callback_overwrite();
        b.set_callback(type,apply,&target,TRUE);
    }
    ~BoneOverride() { if(bone) bone->set_callback(type,previous,parameter,overwrite); }
};
inline u16 wristBone(IKinematics* model,int side,u16 anchor) {
    auto id=model->LL_BoneID(side==0?"l_hand":"r_hand");
    if(id==BI_NONE) id=model->LL_BoneID(side==0?"bip01_l_hand":"bip01_r_hand");
    return id==BI_NONE?anchor:id;
}
inline copvr::PalmBasis palm(IKinematics* model,const xr_vector<Fmatrix>& bind,u16 wrist,int side) {
    u16 knuckles[3]={BI_NONE,BI_NONE,BI_NONE};
    const char* names[]={"finger1","finger2","finger4"};
    for(u16 bone=0;bone<model->LL_BoneCount();++bone) {
        if(model->GetBoneData(bone).GetParentID()!=wrist) continue;
        for(int i=0;i<3;++i) if(strstr(model->LL_BoneName_dbg(bone),names[i])) knuckles[i]=bone;
    }
    if(knuckles[0]==BI_NONE||knuckles[1]==BI_NONE||knuckles[2]==BI_NONE) return {};
    return copvr::palmBasis(vec(bind[wrist].c),vec(bind[knuckles[0]].c),vec(bind[knuckles[1]].c),vec(bind[knuckles[2]].c),side);
}
inline bool oppositeWrist(IKinematics* model,const Fmatrix& source,int from,int to,Fmatrix& target) {
    const auto& rig=handRigMetadata(model);const auto& map=rig.opposite[from][to];
    if(!map.valid)return false;
    Fmatrix canonical,mirrored;canonical.mul_43(source,map.toAnatomical);
    const auto reflected=copvr::mirrorContactBasis(vec(canonical.i),vec(canonical.j),vec(canonical.k));
    mirrored.set(vec(reflected.x),vec(reflected.y),vec(reflected.z),vec(copvr::mirrorContactPoint(vec(canonical.c))));
    target.mul_43(mirrored,map.fromAnatomical);
    if(palmSockets()[from].valid&&palmSockets()[to].valid) {
        Fvector sourcePalm,targetPalm,expected,shift;
        source.transform_tiny(sourcePalm,palmSockets()[from].boneLocal);
        target.transform_tiny(targetPalm,palmSockets()[to].boneLocal);
        expected=vec(copvr::mirrorContactPoint(vec(sourcePalm)));
        shift.sub(expected,targetPalm);target.c.add(shift);
    }
    return true;
}
inline bool retargetFinger(IKinematics* model,const xr_vector<Fmatrix>&,u16 bone,int from,int to,Fmatrix& local) {
    if(from==to) {
        const auto parent=model->GetBoneData(bone).GetParentID();if(parent==BI_NONE)return false;
        Fmatrix inverse;inverse.invert(model->LL_GetTransform(parent));local.mul_43(inverse,model->LL_GetTransform(bone));return true;
    }
    const auto& rig=handRigMetadata(model);
    for(const auto& finger:rig.sides[to].fingers)if(finger.bone==bone)return retargetHandRigFinger(model,rig,finger,from,to,local);
    return false;
}
inline void configurePalms(IKinematics* model) {
    const auto& rig=handRigMetadata(model);
    for(int side=0;side<2;++side) {
        auto& socket=palmSockets()[side];socket.valid=false;const auto& hand=rig.sides[side];
        if(!hand.basis.valid||hand.middleKnuckle==BI_NONE)continue;
        socket.boneLocal=hand.socketBoneLocal;socket.wristFromGrip=hand.socketWristFromGrip;
        Fvector zero;zero.set(0,0,0);
        socket.aimOffset=equipmentVector("hands",side==0?"left_palm":"right_palm",zero);
        socket.normal=hand.socketNormal;socket.valid=true;
    }
}
// Retarget the gallery poses through anatomical coordinates so different HUD
// skeletons keep their own wrist calibration, joint pivots and bone lengths.
inline Fmatrix supportRotation(const copvr::support_pose::Rotation& r,int side) {
    const auto& v=r.v;
    const float s=side==0?1.f:-1.f;
    Fmatrix result;result.identity();
    result.i.set(v[0],s*v[1],s*v[2]);
    result.j.set(s*v[3],v[4],v[5]);
    result.k.set(s*v[6],v[7],v[8]);
    return result;
}
inline void fitSupportWrist(GripProfile& profile,const copvr::support_pose::Set& set,
                            const HandRigSide& hand,int side) {
    profile.fitted=&set;
    profile.fittedSide=side;
    profile.hasAlternate=profile.alternateModule=true;
    profile.mirrored=true;
    for(int i=0;i<2;++i) {
        const auto& pose=set.pose[i];
        auto axes=supportRotation(pose.axes,side);
        axes.c.set(side==0?pose.wrist[0]:-pose.wrist[0],pose.wrist[1],pose.wrist[2]);
        profile.fittedWrist[i].mul_43(axes,hand.calibration);
        auto& contact=i==0?profile.foregrip:profile.alternatePoint;
        contact.set(pose.contact[0],pose.contact[1],pose.contact[2]);
    }
}
inline Fmatrix supportFinger(const copvr::support_pose::Pose& pose,int side,
    const HandRigFinger& finger,const HandRigMetadata& rig,const Fmatrix& anatomical) {
    const auto& rest=rig.rest[finger.bone];
    const auto delta=supportRotation(pose.joints[3*finger.digit+finger.joint],side);
    Fmatrix axes,inverseAxes,t,correction,local;
    axes.mul_43(rig.inverseBind[finger.parent],anatomical);
    axes.c.set(0,0,0);
    inverseAxes.invert(axes);
    t.mul_43(axes,delta);
    correction.mul_43(t,inverseAxes);
    local.mul_43(correction,rest);
    local.c=rest.c;
    return local;
}
struct FingerOverride {
    BoneOverride saved; IKinematics* model{}; u16 parent{}; Fmatrix local;
    static void apply(CBoneInstance* bone) {
        auto self=static_cast<FingerOverride*>(bone->callback_param());
        bone->mTransform.mul_43(self->model->LL_GetTransform(self->parent),self->local);
    }
    void set(IKinematics* k,u16 bone,u16 rigParent,const Fmatrix& value) {
        model=k;parent=rigParent;local=value;
        auto& b=k->LL_GetBoneInstance(bone); saved.set(b,b.mTransform);
        b.set_callback(b.callback_type(),apply,this,TRUE);
    }
};
// Overrides exist only during synchronous CalculateBones; no stack pointer is
// retained by the renderer or by the next simulation frame.
inline bool arms(IKinematics* model,const Fmatrix& modelWorld,const Fmatrix& camera,
    const CopVrControls& controls,u16 rightAnchor,u16 leftAnchor) {
    if(!model) return false;
    Fmatrix inverseModel; inverseModel.invert(modelWorld);
    BoneOverride overrides[2]; bool changed=false;
    std::array<FingerOverride,128> fingers; size_t fingerCount=0;
    const auto& rig=handRigMetadata(model,leftAnchor,rightAnchor);const auto& bind=rig.bind;
    u16 wrists[2]={BI_NONE,BI_NONE}; Fvector targets[2];
    for(int side=0;side<2;++side) {
        // The HUD section defines attachment bones for its own skeleton.
        // Stock CoP uses different names from the world actor skeleton.
        const auto& handRig=rig.sides[side];const auto wrist=handRig.wrist;
        if(wrist==BI_NONE) continue;
        Fmatrix aim; Fvector grip;
        // Restore the previously validated neutral pointing frame for free
        // hands. Raw grip axes are not the bind-pose finger axes.
        if(!hand(controls,side,camera,aim,grip)) { model->LL_SetBoneVisible(wrist,FALSE,TRUE); continue; }
        const auto basis=handRig.basis;
        if(!basis.valid) { if(Device.dwFrame%300==0) Msg("! CoPVR: missing palm basis hand=%d",side); continue; }
        Fmatrix desiredWorld,desiredLocal;const auto& calibration=handRig.calibration;
        // Neutral Touch grip: thumbs up and palms facing inward. Opposite
        // rolls are a mirrored anatomical convention, independent of bone axes.
        const auto& roll=handRig.roll;Fmatrix palmAim;
        palmAim.mul_43(aim,roll);
        desiredWorld.mul_43(palmAim,calibration);
        Fvector palmPosition=trackedPalm(aim,grip,side),palmOffset;
        const auto& ring=grenadeDraw();
        const bool hooked=ring.hand==side;
        if(hooked) {
            // Solve the wrist from the same rigid fit used to draw the ring.
            // This also updates the sleeve target through trackedWristWorld.
            Fmatrix inverseFit,palm;
            inverseFit.invert(pinInPalm(ring.model,side));
            palm.mul_43(ring.pin,inverseFit);
            palmPosition=palm.c;
            desiredWorld.mul_43(palm,palmSockets()[side].wristFromGrip);
        }
        const UseId custom=useGrip(side);
        const auto& bottle=useHands()[1-side];
        if(custom==SmallCap && bottle.kind==Hercules && bottle.pinching && !bottle.opened) {
            // While twisting, bring the pinch point to the attached cap.
            // Keep the controller orientation and limit the positional correction.
            Fmatrix owner;
            if(usePalm(controls,1-side,camera,owner)) {
                const auto body=useWorld(owner,usePose[Hercules][1-side]);
                Fmatrix tracked=aim;tracked.c=palmPosition;
                const auto pinch=useWorld(tracked,usePose[SmallCap][side]);
                Fvector delta;delta.sub(useCapPose(body,bottle.angular).c,pinch.c);
                const float distance=delta.magnitude();
                if(distance>.045f)delta.mul(.045f/distance);
                palmPosition.add(delta);
            }
        }
        desiredWorld.transform_dir(palmOffset,palmSockets()[side].boneLocal);
        desiredWorld.c.sub(palmPosition,palmOffset); grip=desiredWorld.c;
        if(nativeWrists()[side].valid) {
            desiredWorld=nativeWrists()[side].pose; grip=desiredWorld.c;
        }
        // A supported offhand is a rigid weapon attachment, including roll;
        // the raw Touch rotation only applies again after releasing support.
        if(side==secondaryHand()) {
            Fmatrix locked;
            if(lockedSupport(locked)) { desiredWorld=locked; grip=locked.c; }
        }
        if(partGripAnchor().active&&partGripAnchor().side==side) {
            Fvector offset;desiredWorld.transform_dir(offset,palmSockets()[side].boneLocal);
            desiredWorld.c.sub(partGripAnchor().palm,offset);grip=desiredWorld.c;
        }
        desiredLocal.mul_43(inverseModel,desiredWorld);
        const auto& gp=gripProfile();
        const auto* fitted=side==secondaryHand() && supportGrip().active() && gp.locked &&
            gp.fitted && gp.fittedSide==side ? &gp.fitted->pose[gp.alternateHeld?1:0] : nullptr;
        const auto anatomical=handRigFrame(basis,bind[wrist].c);
        for(const auto& fingerData:handRig.fingers) {
            if(fingerCount>=fingers.size())break;
            const auto bone=fingerData.bone,parent=fingerData.parent;
            const auto& inv=rig.inverseBind[parent];const auto& rest=rig.rest[bone];
            const bool indexFinger=fingerData.index;
            const bool supported=side==secondaryHand()&&supportGrip().active();
            const bool worldHeld=occupiedHands()[side];
            const bool nativeHeld=nativeHeldHands()[side];
            if(fitted && fingerData.digit<5 && fingerData.joint<3) {
                const auto local=supportFinger(*fitted,side,fingerData,rig,anatomical);
                fingers[fingerCount++].set(model,bone,parent,local);
                continue;
            }
            if(nativeHeld||supported) {
                // Primary poses come from the authored right weapon hand;
                // foregrip poses from the authored left. Retarget bone axes
                // for the opposite hand instead of replacing the grip by curl.
                Fmatrix authored;
                if(retargetHandRigFinger(model,rig,fingerData,supported?0:nativeWrists()[side].source,side,authored)) {
                    fingers[fingerCount++].set(model,bone,parent,authored);
                    continue;
                }
            }
            if((hooked||custom!=NoUse) && fingerData.digit<5 && fingerData.joint<3){
                const auto index=fingerData.digit*3+fingerData.joint;
                const auto& f=hooked?pinFinger[index]:useFinger[custom][index];
                const float mirror=side==1?1.f:-1.f;
                const auto correction=basis.x*f[0]+basis.y*(f[1]*mirror)+basis.z*(f[2]*mirror);
                Fvector axis;inv.transform_dir(axis,vec(correction));const float angle=axis.magnitude();
                Fmatrix rotation,local;rotation.identity();
                if(angle>.000001f){axis.div(angle);rotation.rotation(axis,angle);}
                local.mul_43(rotation,rest);local.c=rest.c;
                fingers[fingerCount++].set(model,bone,parent,local);continue;
            }
            float curl=indexFinger?controls.hands[side].trigger:controls.hands[side].squeeze;
            // A grip wraps the index too; releasing the trigger while holding a
            // box or foregrip must not straighten that finger through the mesh.
            if(worldHeld||supported) curl=_max(curl,controls.hands[side].squeeze*.85f);
            if(nativeHeld) curl=_max(curl,indexFinger?.12f:.65f);
            const bool thumb=fingerData.thumb;
            bool allowExtend=false;
            bool ai2ThumbPose=false;
            if(worldHeld) {
                const auto& ai2=heldAi2Visuals()[side];
                const bool holdingAi2=ai2.active&&(Device.dwFrame-ai2.activeFrame)<=2;
                const auto& bnd=heldBandageVisuals()[side];
                const bool holdingBandage=bnd.active&&(Device.dwFrame-bnd.activeFrame)<=2;
                const auto& food=heldConsumableVisuals()[side];
                const bool holdingConsumable=food.active&&(Device.dwFrame-food.activeFrame)<=2;
                if(holdingAi2) {
                    // Dedicated flat open-tray hold pose for the Soviet AI-2 medkit case:
                    // Extend 4 fingers flat under the box, and swing thumb OUT & BACK dorsally clear of the lid!
                    allowExtend=true;
                    const bool prox=fingerData.proximal;
                    const bool mid=fingerData.middle;
                    if(thumb) {
                        ai2ThumbPose=true;
                        curl=prox?0.72f:(mid?0.22f:0.10f);
                    } else {
                        curl=prox?-0.30f:(mid?-0.24f:-0.16f);
                    }
                } else if(holdingBandage) {
                    // Dedicated clean palm cradle for the compact 0.48x bandage roll:
                    // Gentle curl around outer circumference + abducted thumb so nothing pokes inside!
                    allowExtend=true;
                    const bool prox=fingerData.proximal;
                    const bool mid=fingerData.middle;
                    if(thumb) curl=-0.26f;
                    else curl=prox?0.14f:(mid?0.28f:0.24f);
                } else if(holdingConsumable) {
                    // Same fit for full and empty bodies. The old squeeze-driven
                    // fist intersected the lid even after moving the item outwards.
                    const bool prox=fingerData.proximal;
                    const bool mid=fingerData.middle;
                    const unsigned finger=fingerData.digit;
                    const auto fitted=copvr::consumableFingerPose(food.kind,finger,prox?0:(mid?1:2));
                    if(fitted.active) {
                        // A contact-fitted 3D correction in anatomical axes.
                        // Axial vectors reflect with Y/Z sign changes, preserving
                        // thumb opposition and native oblique MCP/IP hinges.
                        const float mirror=side==0?1.f:-1.f;
                        const auto correction=basis.x*fitted.x+basis.y*(fitted.y*mirror)+basis.z*(fitted.z*mirror);
                        Fvector axis;inv.transform_dir(axis,vec(correction));
                        const float angle=axis.magnitude();Fmatrix rotation,local;
                        if(angle>.000001f) { axis.div(angle);rotation.rotation(axis,angle); }
                        else rotation.identity();
                        local.mul_43(rotation,rest);local.c=rest.c;
                        fingers[fingerCount++].set(model,bone,parent,local);
                        continue;
                    } else {
                        const float limit=_max(.4f,_min(.95f,1.05f-heldObjectRadius()[side]*4.f));
                        curl=_min(curl,limit);
                    }
                } else {
                    const float limit=_max(.4f,_min(.95f,1.05f-heldObjectRadius()[side]*4.f));
                    curl=_min(curl,limit);
                }
            }
            clamp(curl,allowExtend?-0.60f:0.f,1.f);
            Fvector axis;
            if(ai2ThumbPose) {
                // Dorsal-radial abduction axis: moves thumb both OUTWARD past the AI-2 edge AND BACK toward dorsal +basis.y!
                const copvr::Vec3 zSign=basis.z*(side==0?1.f:-1.f);
                const copvr::Vec3 thumbOut={zSign.x*0.90f-basis.x.x*0.44f, zSign.y*0.90f-basis.x.y*0.44f, zSign.z*0.90f-basis.x.z*0.44f};
                inv.transform_dir(axis,vec(thumbOut));
            } else {
                inv.transform_dir(axis,vec(thumb?basis.y*(side==0?-1.f:1.f):basis.x));
            }
            axis.normalize_safe();
            const bool proximal=fingerData.proximal;
            const bool middle=fingerData.middle;
            const float jointLimit=ai2ThumbPose?1.0f:(thumb?.50f:proximal?1.0f:middle?1.1f:.75f);
            Fmatrix rotation,local; rotation.rotation(axis,curl*jointLimit);
            local.mul_43(rotation,rest); local.c=rest.c;
            fingers[fingerCount++].set(model,bone,parent,local);
        }
        overrides[side].set(model->LL_GetBoneInstance(wrist),desiredLocal);
        wrists[side]=wrist; targets[side]=grip;
        {
            auto& tw=trackedWristWorld();
            tw.pose[side]=desiredWorld;
            // Compute anatomical forearm axes (k=fingers, j=dorsal back-of-hand, pinky=ulnar edge)
            // for natural Full-Body forearm twist (pronation/supination) and ulnar elbow swivel IK!
            Fvector fwdAxis = aim.k;
            Fvector dorsalAxis = aim.i;
            if (side == 0) dorsalAxis.invert();
            Fvector pinkyAxis = aim.j;
            pinkyAxis.invert();
            if(palmSockets()[side].valid) {
                Fmatrix invSock, rollM, invCal, anat;
                invSock.invert(palmSockets()[side].wristFromGrip);
                rollM.rotateZ(side==0?PI_DIV_2:-PI_DIV_2);
                invCal.mul_43(invSock,rollM);
                anat.mul_43(desiredWorld,invCal);
                fwdAxis = anat.k;
                dorsalAxis = anat.j;
                pinkyAxis = anat.i;
                if (side == 0) pinkyAxis.invert(); // left: -i is pinky; right: +i is pinky
            }
            fwdAxis.normalize_safe();
            dorsalAxis.normalize_safe();
            pinkyAxis.normalize_safe();
            tw.forearmFwd[side]=fwdAxis;
            tw.dorsalUp[side]=dorsalAxis;
            tw.pinkyDir[side]=pinkyAxis;
            tw.frame[side]=Device.dwFrame;
            tw.valid[side]=true;
        }
        changed=true;
    }
    if(changed) {
        model->CalculateBones_Invalidate(); model->CalculateBones(TRUE);
        // Collapse only the sleeve skinning palette to the nearest wrist.
        // Keep bone transforms intact for item attachments and next animation
        // evaluation; never zero a parent transform of the tracked fingers.
        for(u16 bone=0;bone<bind.size();++bone) {
            const bool glove=(wrists[0]!=BI_NONE&&rig.descendants[0][bone])||(wrists[1]!=BI_NONE&&rig.descendants[1][bone]);
            if(glove)continue;
            int side=wrists[0]==BI_NONE?1:(wrists[1]==BI_NONE?0:rig.nearestHand[bone]);
            if(wrists[side]==BI_NONE) continue;
            auto& render=model->LL_GetBoneInstance(bone).mRenderTransform;
            render.scale(0.f,0.f,0.f); render.c=model->LL_GetTransform(wrists[side]).c;
        }
    }
    if(changed) {
        auto& palette=trackedHandPalette();palette.owner=model;palette.frame=Device.dwFrame;palette.matrices.resize(bind.size());
        for(u16 bone=0;bone<bind.size();++bone)palette.matrices[bone]=model->LL_GetBoneInstance(bone).mRenderTransform;
    }
    if(changed && Device.dwFrame%300==0) for(int side=0;side<2;++side) {
        if(wrists[side]==BI_NONE) continue;
        Fvector actual; modelWorld.transform_tiny(actual,model->LL_GetTransform(wrists[side]).c);
        Msg("* CoPVR: IK hand=%d wrist=%s error_m=%.5f",side,model->LL_BoneName_dbg(wrists[side]),actual.distance_to(targets[side]));
    }
    return changed;
}
}
