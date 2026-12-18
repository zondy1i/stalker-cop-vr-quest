#pragma once
#include "game_vr_body.hpp"
#include "game_vr_interaction.hpp"
#include "game_vr_conformal_straps.hpp"
#include "game_vr_weapon_parts.hpp"
#include "game_vr_world_items.hpp"
#include "xrGame/Level.h"
#include "xrEngine/Environment.h"
#include "xrEngine/IGame_Persistent.h"
#include "Include/xrRender/UIRender.h"
#include "Include/xrRender/UIShader.h"
#include "xrUICore/ui_defs.h"
extern Flags32 copvrInteractionZoneFlags;
namespace copvr_game {
inline bool debugZonesEnabled() { return copvrInteractionZoneFlags.test(1u); }
inline void zoneLine(const Fvector& from,const Fvector& to,u32 color,float halfW=.0022f) {
    Fvector direction,view,width;
    direction.sub(to,from); view.sub(Device.vCameraPosition,from);
    width.crossproduct(direction,view); width.normalize_safe(); width.mul(halfW);
    Fvector points[4]; points[0].sub(from,width); points[1].add(from,width);
    points[2].sub(to,width); points[3].add(to,width);
    for(int j:{0,1,2,2,1,3}) GEnv.UIRender->PushPoint(points[j].x,points[j].y,points[j].z,color,0,0);
}
inline void beginZone(u32 vertices) {
    static ui_shader shader;
    if(!shader->inited()) shader->create("copvr_zones","$null");
    GEnv.UIRender->CacheSetXformWorld(Fidentity);
    GEnv.UIRender->SetShader(*shader);
    GEnv.UIRender->CacheSetCullMode(IUIRender::cmNONE);
    GEnv.UIRender->StartPrimitive(vertices,IUIRender::ptTriList,IUIRender::pttLIT);
}
inline void renderZoneSphere(const Fmatrix& frame,const Fvector& local,float radius,u32 color) {
    beginZone(3*32*6);
    for(int axis=0;axis<3;++axis) for(int segment=0;segment<32;++segment) {
        Fvector points[2];
        for(int end=0;end<2;++end) {
            const float angle=PI_MUL_2*(segment+end)/32;
            points[end]=local;
            points[end][(axis+1)%3]+=radius*cosf(angle); points[end][(axis+2)%3]+=radius*sinf(angle);
            frame.transform_tiny(points[end]);
        }
        zoneLine(points[0],points[1],color);
    }
    GEnv.UIRender->FlushPrimitive();
}
inline void renderZoneBox(const Fmatrix& frame,const Fvector& center,const Fvector& half,u32 color) {
    Fvector corners[8];
    for(int i=0;i<8;++i) {
        corners[i].set(center.x+((i&1)?half.x:-half.x),center.y+((i&2)?half.y:-half.y),center.z+((i&4)?half.z:-half.z));
        frame.transform_tiny(corners[i]);
    }
    beginZone(12*6);
    for(int i=0;i<8;++i) for(int bit:{1,2,4}) if(!(i&bit)) zoneLine(corners[i],corners[i|bit],color);
    GEnv.UIRender->FlushPrimitive();
}
// Both eyes use the same world anchor and head basis. Size is angular so
// the controller button stays readable over the full interaction range.
inline void renderUsePrompt(const Fmatrix& camera) {
    using namespace copvr::hint;
    const auto& hint=interactionPrompt();
    if(hint.icon==Icon::Hidden || Device.dwFrame-hint.frame>1 || Device.Paused()) return;
    if(hint.side>=0 && !interactionHand().available[hint.side]) return;
    Fvector to; to.sub(hint.point,camera.c);
    const float distance=to.magnitude();
    if(!copvr::hint::visible(distance,to.dotproduct(camera.k))) return;
    to.div(distance);
    Fvector right,up;
    right.crossproduct(camera.j,to); right.normalize_safe();
    if(right.square_magnitude()<.5f) return;
    up.crossproduct(to,right); up.normalize_safe();
    const float scale=distance*.00188f;
    const Fvector origin=hint.point;
    struct Segment { float x,y,a,b,radius; Ink ink; };
    Segment lines[40]; u32 count=0;
    strokes(hint.icon,hint.side,[&](float x,float y,float a,float b,float w,Ink ink){
        VERIFY(count<40);
        lines[count++]={x,y,a,b,w*.5f,ink};
    });
    if(!count) return;
    beginZone(count*2*strokeVertices);
    for(int pass=0;pass<2;++pass) for(u32 i=0;i<count;++i) {
        const auto& s=lines[i];
        const u32 color=!pass?color_rgba(12,13,10,180):
            s.ink==Ink::Amber?color_rgba(255,188,66,255):
            (s.ink==Ink::Grey?color_rgba(187,188,181,245):color_rgba(255,249,233,255));
        strokeMesh(s.x,s.y,s.a,s.b,s.radius+(pass?0.f:.95f),.68f,[&](float x,float y,bool solid) {
            Fvector p; p.mad(origin,right,x*scale); p.mad(up,-y*scale);
            GEnv.UIRender->PushPoint(p.x,p.y,p.z,solid?color:(color&0x00ffffffu),0,0);
        });
    }
    GEnv.UIRender->FlushPrimitive();
    GEnv.UIRender->CacheSetCullMode(IUIRender::cmCCW);
}
inline void renderRemoteLootMarkers() {
    for(int side=0;side<2;++side) {
        const auto& h=remoteLootHovers()[side];
        if(!h.valid) continue;
        // Refresh live object & hand positions at render time so remote-loot reticles stay locked while running
        Fvector liveItemPos=h.itemPos;
        if(g_pGameLevel) {
            if(auto* obj=Level().Objects.net_Find(h.id)) obj->Center(liveItemPos);
        }
        Fvector liveHandPos=h.handPos;
        const auto& tw=trackedWristWorld();
        if(tw.valid[side] && (Device.dwFrame - tw.frame[side]) <= 1) liveHandPos=tw.pose[side].c;

        Fvector toCam; toCam.sub(Device.vCameraPosition,liveItemPos);
        if(toCam.square_magnitude()<1e-5f) continue;
        toCam.normalize();
        // Screen-up stays continuous when looking straight down at floor loot.
        Fvector right,up;
        right.crossproduct(Device.vCameraTop,toCam); right.normalize_safe();
        if(right.square_magnitude()<.5f) right=Device.vCameraRight;
        up.crossproduct(toCam,right); up.normalize_safe();

        const float viewDist=Device.vCameraPosition.distance_to(liveItemPos);
        const float r=_max(.018f,_min(.066f,.017f*viewDist));
        const u32 ringCol=h.pulling?color_rgba(100,250,155,230):color_rgba(255,199,70,245);
        const u32 rayCol=h.pulling?color_rgba(100,250,155,165):color_rgba(245,195,65,80);
        // Keep the pickup glyph above the item so small props remain visible.
        Fvector badge=liveItemPos;
        if(!h.pulling) badge.mad(up,_min(.115f,h.radius*.7f)+1.4f*r);
        badge.mad(toCam,_min(.025f,.03f*viewDist));
        Fvector handToItem; handToItem.sub(liveItemPos,liveHandPos);
        const float dist=handToItem.magnitude();
        const bool drawRay=dist>(r+.06f);
        const bool duplicate=side==1 && remoteLootHovers()[0].valid && remoteLootHovers()[0].id==h.id;
        constexpr int segments=32;
        if(duplicate && !drawRay) continue;
        beginZone((duplicate?0:segments+(h.pulling?2:3))*copvr::hint::strokeVertices+(drawRay?6:0));
        if(!duplicate) {
            auto line=[&](float x,float y,float a,float b,float radius) {
                copvr::hint::strokeMesh(x,y,a,b,radius,.066f,[&](float u,float v,bool solid){
                    Fvector p=badge; p.mad(right,r*u); p.mad(up,r*v);
                    GEnv.UIRender->PushPoint(p.x,p.y,p.z,solid?ringCol:(ringCol&0x00ffffffu),0,0);
                });
            };
            float x=1.f,y=0.f;
            for(int s=1;s<=segments;++s) {
                const float a=PI_MUL_2*s/segments;
                const float nx=cosf(a),ny=sinf(a);
                line(x,y,nx,ny,.092f);
                x=nx; y=ny;
            }
            if(h.pulling) {
                line(-.46f,0.f,-.12f,-.35f,.12f);
                line(-.12f,-.35f,.5f,.34f,.12f);
            } else {
                line(0.f,.5f,0.f,-.48f,.115f);
                line(-.46f,-.02f,0.f,-.48f,.115f);
                line(.46f,-.02f,0.f,-.48f,.115f);
            }
        }
        if(drawRay) {
            Fvector dir=handToItem; dir.div(dist);
            Fvector rayStart,rayEnd;
            rayStart.mad(liveHandPos,dir,.04f);
            rayEnd.mad(liveItemPos,dir,-r);
            zoneLine(rayStart,rayEnd,rayCol);
        }
        GEnv.UIRender->FlushPrimitive();
    }
    GEnv.UIRender->CacheSetCullMode(IUIRender::cmCCW);
}
inline void renderStowFeedbackRing(const Fmatrix& /*camera*/) {
    // Disabled: haptic pulse on entering chest stow pocket provides clean tactile feedback without a distracting green ring!
}
// Boneworks-style minimalist white circle indicator on active weapon grip / magazine baseplate / charging handle
inline void renderWeaponGrabReticle() {
    const auto& h=weaponGrabHover();
    if(h.kind==WeaponGrabHover::None || (Device.dwFrame - h.frame) > 1) return;
    // Transform weapon-local anchor through the LIVE rendered hud->m_item_transform so the reticle
    // stays 100% locked onto the weapon mesh with zero lag while sprinting, jumping, or turning!
    // NOTE: CWeapon uses multiple inheritance (CHudItemObject : CInventoryItemObject, CHudItem), so
    // compare hud->m_parent_hud_item (CHudItem*) against h.hudItem (CHudItem*), NOT h.weapon (CWeapon*)!
    Fvector livePos=h.worldPos;
    if(h.hasLocal) {
        auto hud=g_player_hud?g_player_hud->attached_item(0):nullptr;
        if(hud && hud->m_parent_hud_item &&
           (static_cast<const void*>(hud->m_parent_hud_item)==h.hudItem ||
            static_cast<const void*>(smart_cast<CWeapon*>(hud->m_parent_hud_item))==h.weapon)) {
            hud->m_item_transform.transform_tiny(livePos, h.localPos);
        }
    }
    Fvector toCam; toCam.sub(Device.vCameraPosition, livePos);
    if(toCam.square_magnitude()<1e-5f) return;
    toCam.normalize();
    Fvector upRef; upRef.set(0.f,1.f,0.f);
    if(fabsf(toCam.dotproduct(upRef))>.95f) upRef.set(1.f,0.f,0.f);
    Fvector right,up;
    right.crossproduct(upRef,toCam); right.normalize_safe();
    up.crossproduct(toCam,right); up.normalize_safe();

    // Slightly nudge 8mm toward viewer so the crisp white ring sits cleanly on the surface without floating detached
    Fvector center=livePos;
    center.mad(toCam, 0.008f);

    const float pulse=1.f + 0.05f * sinf(Device.fTimeGlobal * 7.f);
    const float r=(h.kind==WeaponGrabHover::SupportGrip ? 0.0078f : 0.0068f) * pulse;
    const float dotR=0.0016f;
    // Crisp Boneworks white (warm-white hint on magazine baseplate so pistol grip vs mag is immediately unmistakable!)
    const u32 ringCol=(h.kind==WeaponGrabHover::Magazine)
        ? color_rgba(255,244,210,230)
        : color_rgba(255,255,255,230);
    const u32 dotCol=color_rgba(255,255,255,240);

    constexpr int kSegs=18;
    // Outer ring (kSegs quads = kSegs*6) + center dot fan (8 tris = 24 verts)
    beginZone(kSegs * 6 + 8 * 3);
    for(int s=0;s<kSegs;++s) {
        const float a0=PI_MUL_2*s/float(kSegs);
        const float a1=PI_MUL_2*(s+1)/float(kSegs);
        Fvector p0=center, p1=center;
        p0.mad(right, r*cosf(a0)); p0.mad(up, r*sinf(a0));
        p1.mad(right, r*cosf(a1)); p1.mad(up, r*sinf(a1));
        zoneLine(p0, p1, ringCol, 0.0010f);
    }
    for(int s=0;s<8;++s) {
        const float a0=PI_MUL_2*s/8.f;
        const float a1=PI_MUL_2*(s+1)/8.f;
        Fvector p0=center, p1=center;
        p0.mad(right, dotR*cosf(a0)); p0.mad(up, dotR*sinf(a0));
        p1.mad(right, dotR*cosf(a1)); p1.mad(up, dotR*sinf(a1));
        GEnv.UIRender->PushPoint(center.x,center.y,center.z,dotCol,0,0);
        GEnv.UIRender->PushPoint(p0.x,p0.y,p0.z,dotCol,0,0);
        GEnv.UIRender->PushPoint(p1.x,p1.y,p1.z,dotCol,0,0);
    }
    GEnv.UIRender->FlushPrimitive();
    GEnv.UIRender->CacheSetCullMode(IUIRender::cmCCW);
}
// Realistic 3D helical sterile bandage wrap around the player's forearm (live wrapping + 24s dressed sleeve!)
inline void renderBandageWrapMesh() {
    auto& bw=bandageWrapVisual();
    const bool liveWrap=bw.wrapping && (Device.dwFrame - bw.activeFrame) <= 2;
    if(!liveWrap) bw.wrapping=false;

    Fvector sunDir; sunDir.set(0.35f, 0.85f, 0.38f);
    Fvector envAmb; envAmb.set(0.45f, 0.46f, 0.44f);
    Fvector envSun; envSun.set(0.78f, 0.75f, 0.68f);
    if(g_pGamePersistent) {
        const auto& env=g_pGamePersistent->Environment().CurrentEnv;
        sunDir.set(env.sun_dir.x, -env.sun_dir.y, env.sun_dir.z);
        if(sunDir.square_magnitude()<1e-4f) sunDir.set(0.35f,0.85f,0.38f);
        else sunDir.normalize();
        envAmb.set(
            _max(0.38f,_min(0.86f,env.ambient.x*0.92f+0.34f)),
            _max(0.38f,_min(0.86f,env.ambient.y*0.92f+0.34f)),
            _max(0.38f,_min(0.86f,env.ambient.z*0.92f+0.34f)));
        envSun.set(
            _max(0.35f,_min(1.00f,env.sun_color.x*0.72f+0.30f)),
            _max(0.35f,_min(1.00f,env.sun_color.y*0.72f+0.30f)),
            _max(0.35f,_min(1.00f,env.sun_color.z*0.72f+0.30f)));
    }

    auto shadeCloth=[&](const Fvector& normal, float shadeMul, float bloodAmt) -> u32 {
        const float ndl=_max(0.f, normal.dotproduct(sunDir));
        const float hemi=0.64f + 0.36f * normal.y;
        const float lr=envAmb.x*hemi + envSun.x*ndl*0.65f;
        const float lg=envAmb.y*hemi + envSun.y*ndl*0.65f;
        const float lb=envAmb.z*hemi + envSun.z*ndl*0.65f;
        // Multiply white/blood tint against seamless woven Soviet cotton gauze texture (copvr\bandage_gauze.dds)!
        const float cr=(248.f*(1.f-bloodAmt) + 142.f*bloodAmt) * shadeMul * lr;
        const float cg=(246.f*(1.f-bloodAmt) +  28.f*bloodAmt) * shadeMul * lg;
        const float cb=(240.f*(1.f-bloodAmt) +  26.f*bloodAmt) * shadeMul * lb;
        return color_rgba(
            u32(_max(24.f,_min(255.f,cr))),
            u32(_max(22.f,_min(255.f,cg))),
            u32(_max(20.f,_min(255.f,cb))),
            255);
    };

    auto drawArmBandage=[&](int arm, float turnsSigned, float anchorTIn, bool drawTail, const Fvector& tailTarget, const Fvector& refUIn, float phaseRad, bool bloody) {
        const auto& fb=fullBodyWristSync();
        const auto& tw=trackedWristWorld();
        const bool useConformal=fb.valid[arm] && fb.hasSleeveHull[arm] && (Device.dwFrame - fb.frame[arm]) <= 2 && fb.sleeveLen[arm] > 0.08f;

        Fvector elbow, wrist;
        if(fb.valid[arm] && (Device.dwFrame - fb.frame[arm]) <= 2) {
            elbow=fb.elbowWorld[arm];
            wrist=fb.wristWorld[arm];
        } else if(tw.valid[arm] && (Device.dwFrame - tw.frame[arm]) <= 2) {
            wrist=tw.pose[arm].c;
            elbow=wrist; elbow.mad(tw.forearmFwd[arm], -0.26f);
        } else if(drawTail) {
            elbow=bw.fallbackElbow;
            wrist=bw.fallbackWrist;
        } else {
            return;
        }
        Fvector seg; seg.sub(wrist, elbow);
        const float segLen=seg.magnitude();
        if(segLen<0.08f) return;
        Fvector fDir=seg; fDir.div(segLen);

        // Starter anchor patch centered on contact angle (0) so bandage visibly sticks to sleeve immediately!
        const bool tinyStart=(drawTail && fabsf(turnsSigned)<0.14f);
        const float absTurns=tinyStart ? 0.16f : _max(0.16f, fabsf(turnsSigned));
        const float dirSign=(turnsSigned<0.f)?-1.f:1.f;
        const float angStart=tinyStart ? (-0.08f * PI_MUL_2) : 0.f;
        // High-poly smooth curved bandage: 64 segments per revolution (zero faceted look!)
        const int segs=_max(12, _min(144, int(ceilf(absTurns * 64.f))));
        // Realistic wide (4.6cm) and thin (1.0mm) woven cotton gauze!
        const float bandHalfW=0.023f;
        const float clothThick=0.0010f;
        const float pitchPerTurn=(arm==1) ? 0.014f : 0.018f;

        static ui_shader clothShaderClean, clothShaderBloody;
        if(!clothShaderClean->inited()) clothShaderClean->create("copvr_bandage","copvr\\bandage_gauze");
        if(!clothShaderBloody->inited()) clothShaderBloody->create("copvr_bandage","copvr\\bandage_gauze_bloody");
        GEnv.UIRender->CacheSetXformWorld(Fidentity);
        GEnv.UIRender->SetShader(bloody ? *clothShaderBloody : *clothShaderClean);
        GEnv.UIRender->CacheSetCullMode(IUIRender::cmNONE);
        // Each spiral seg = 4 quads (2 curved outer strips conforming to sleeve taper + thin top/bottom selvage rims) = 24 verts; tail = 4 quads = 24 verts
        GEnv.UIRender->StartPrimitive(u32(segs * 24 + (drawTail ? 24 : 0)), IUIRender::ptTriList, IUIRender::pttLIT);

        auto pushQuadUV=[&](const Fvector& a,const Fvector& b,const Fvector& c,const Fvector& d,
                            u32 ca,u32 cb,u32 cc,u32 cd,
                            float ua,float va,float ub,float vb,float uc,float vc,float ud,float vd) {
            GEnv.UIRender->PushPoint(a.x,a.y,a.z,ca,ua,va);
            GEnv.UIRender->PushPoint(b.x,b.y,b.z,cb,ub,vb);
            GEnv.UIRender->PushPoint(c.x,c.y,c.z,cc,uc,vc);
            GEnv.UIRender->PushPoint(a.x,a.y,a.z,ca,ua,va);
            GEnv.UIRender->PushPoint(c.x,c.y,c.z,cc,uc,vc);
            GEnv.UIRender->PushPoint(d.x,d.y,d.z,cd,ud,vd);
        };

        // Fallback world-space axes (only used if Full-Body IK is toggled OFF)
        Fvector uAxis{}, vAxis{};
        float angBaseLocal=phaseRad;
        if(useConformal) {
            if(drawTail && refUIn.square_magnitude()>0.5f) {
                Fmatrix invBone; invBone.invert(fb.forearmBoneWorld[arm]);
                Fvector refLoc; invBone.transform_dir(refLoc, refUIn);
                angBaseLocal=atan2f(refLoc.dotproduct(fb.sleeveAxY[arm]), refLoc.dotproduct(fb.sleeveAxX[arm]));
            }
        } else {
            if(drawTail && refUIn.square_magnitude()>0.5f) {
                uAxis=refUIn;
                uAxis.mad(fDir, -uAxis.dotproduct(fDir));
                if(uAxis.square_magnitude()<0.04f) { uAxis.set(0.f,1.f,0.f); uAxis.mad(fDir,-uAxis.dotproduct(fDir)); }
                if(uAxis.square_magnitude()<0.04f) { uAxis.set(1.f,0.f,0.f); uAxis.mad(fDir,-uAxis.dotproduct(fDir)); }
                uAxis.normalize();
            } else {
                static Fvector lastDorsal[2]{{0.f,1.f,0.f},{0.f,1.f,0.f}};
                Fvector dorsalProj{}; bool gotD=false;
                if(tw.valid[arm] && (Device.dwFrame - tw.frame[arm]) <= 2) {
                    dorsalProj=tw.dorsalUp[arm];
                    dorsalProj.mad(fDir, -dorsalProj.dotproduct(fDir));
                    if(dorsalProj.square_magnitude()>0.04f) { dorsalProj.normalize(); gotD=true; }
                }
                if(!gotD) {
                    dorsalProj=lastDorsal[arm];
                    dorsalProj.mad(fDir, -dorsalProj.dotproduct(fDir));
                    if(dorsalProj.square_magnitude()>1e-4f) dorsalProj.normalize();
                    else {
                        dorsalProj.set(0.f,1.f,0.f); dorsalProj.mad(fDir,-dorsalProj.dotproduct(fDir));
                        if(dorsalProj.square_magnitude()<1e-4f) { dorsalProj.set(1.f,0.f,0.f); dorsalProj.mad(fDir,-dorsalProj.dotproduct(fDir)); }
                        dorsalProj.normalize_safe();
                    }
                }
                lastDorsal[arm]=dorsalProj;
                Fvector dV; dV.crossproduct(fDir, dorsalProj); dV.normalize_safe();
                const float cp=cosf(phaseRad), sp=sinf(phaseRad);
                uAxis.set(dorsalProj.x*cp + dV.x*sp, dorsalProj.y*cp + dV.y*sp, dorsalProj.z*cp + dV.z*sp);
                uAxis.normalize_safe();
            }
            vAxis.crossproduct(fDir, uAxis); vAxis.normalize_safe();
        }

        auto sampleHull=[&](float t, float angRad) -> float {
            constexpr int kS=FullBodyWristSync::kSleeveSlices;
            constexpr int kA=FullBodyWristSync::kSleeveAngs;
            const float tc=_max(0.f, _min(1.f, t));
            const float fs=tc * float(kS - 1);
            const int s0=int(floorf(fs));
            const int s1=_min(kS - 1, s0 + 1);
            const float ws=fs - float(s0);

            float a=fmodf(angRad, PI_MUL_2);
            if(a<0.f) a+=PI_MUL_2;
            float fa=a * (float(kA) / PI_MUL_2) - 0.5f;
            if(fa<0.f) fa+=float(kA);
            const int a0=int(floorf(fa)) & (kA - 1);
            const int a1=(a0 + 1) & (kA - 1);
            const float wa=fa - floorf(fa);

            const float r00=fb.sleeveHullR[arm][s0][a0];
            const float r01=fb.sleeveHullR[arm][s0][a1];
            const float r10=fb.sleeveHullR[arm][s1][a0];
            const float r11=fb.sleeveHullR[arm][s1][a1];
            const float r0=r00*(1.f-wa) + r01*wa;
            const float r1=r10*(1.f-wa) + r11*wa;
            const float rBilin=r0*(1.f-ws) + r1*ws;
            const float rMax=_max(_max(r00,r01), _max(r10,r11));
            return _max(rBilin, 0.70f*rBilin + 0.30f*rMax);
        };

        // Strictly avoid overlapping Casio Watch on left wrist & 3D PDA on right forearm!
        const float axialLen=useConformal ? fb.sleeveLen[arm] : segLen;
        const float minCenter=(arm==1) ? (0.018f + bandHalfW) : (0.028f + bandHalfW);
        const float maxCenter=(arm==1)
            ? _max(minCenter, axialLen - 0.156f - bandHalfW)
            : _max(minCenter, axialLen - 0.058f - bandHalfW);
        const float clampedCenter=_max(minCenter, _min(maxCenter, anchorTIn * axialLen));

        // Dual-bone elbow flexion cushion ONLY near elbow (t < 0.34) when elbow bends sharply (> 55 deg)
        const float bendF=useConformal ? _max(0.f, _min(1.f, (fb.elbowBendRad[arm] - 0.95f) / 1.15f)) : 0.f;

        Fvector pOutA{}, pOutM{}, pOutB{}, pInA{}, pInB{}, tipN{}, tipTan{};
        u32 prevColA=0, prevColM=0, prevColB=0, prevTop=0, prevBot=0;
        float prevU=0.f;
        Fvector fDirNeg; fDirNeg.invert(fDir);
        for(int i=0;i<=segs;++i) {
            const float f0=float(i)/float(segs);
            const float rev=f0 * absTurns;
            const float alongPos=_max(minCenter, _min(maxCenter, clampedCenter + (rev - absTurns*0.5f)*pitchPerTurn));

            Fvector oA, oM, oB, iA, iB, radDir, tanDir;
            if(useConformal) {
                // Conformal bone-locked mesh in bip01_{l,r}_forearm bind-local space,
                // transformed by fb.forearmBoneWorld (= cachedWorld * solvedPose[bForearm], 1:1 with GPU skinning!)
                const float ang=angBaseLocal + angStart + dirSign * rev * PI_MUL_2;
                const float ca=cosf(ang), sa=sinf(ang);
                const Fvector& axX=fb.sleeveAxX[arm];
                const Fvector& axY=fb.sleeveAxY[arm];
                const Fvector& axZ=fb.sleeveAxZ[arm];
                Fvector radLoc, tanLoc;
                radLoc.set(axX.x*ca + axY.x*sa, axX.y*ca + axY.y*sa, axX.z*ca + axY.z*sa);
                tanLoc.set(dirSign*(-axX.x*sa + axY.x*ca), dirSign*(-axX.y*sa + axY.y*ca), dirSign*(-axX.z*sa + axY.z*ca));

                const float zA=alongPos - bandHalfW;
                const float zM=alongPos;
                const float zB=alongPos + bandHalfW;
                const float tA=zA / axialLen;
                const float tM=zM / axialLen;
                const float tB=zB / axialLen;

                const float flexA=0.0055f * bendF * _max(0.f, _min(1.f, (0.34f - tA) / 0.30f));
                const float flexM=0.0055f * bendF * _max(0.f, _min(1.f, (0.34f - tM) / 0.30f));
                const float flexB=0.0055f * bendF * _max(0.f, _min(1.f, (0.34f - tB) / 0.30f));

                const float hA=sampleHull(tA, ang);
                const float hM=_max(sampleHull(tM, ang), 0.5f*(hA + sampleHull(tB, ang)));
                const float hB=sampleHull(tB, ang);
                const float layerPad=0.0032f + rev * 0.0011f;

                const float rInA=hA + layerPad + flexA;
                const float rInM=hM + layerPad + flexM;
                const float rInB=hB + layerPad + flexB;

                auto toWorld=[&](float z, float r) -> Fvector {
                    Fvector loc, wrd;
                    loc.set(axZ.x*z + radLoc.x*r, axZ.y*z + radLoc.y*r, axZ.z*z + radLoc.z*r);
                    fb.forearmBoneWorld[arm].transform_tiny(wrd, loc);
                    return wrd;
                };
                oA=toWorld(zA, rInA + clothThick);
                oM=toWorld(zM, rInM + clothThick);
                oB=toWorld(zB, rInB + clothThick);
                iA=toWorld(zA, rInA);
                iB=toWorld(zB, rInB);

                fb.forearmBoneWorld[arm].transform_dir(radDir, radLoc); radDir.normalize_safe();
                fb.forearmBoneWorld[arm].transform_dir(tanDir, tanLoc); tanDir.normalize_safe();
            } else {
                const float ang=angStart + dirSign * rev * PI_MUL_2;
                const float ca=cosf(ang), sa=sinf(ang);
                radDir.set(uAxis.x*ca + vAxis.x*sa, uAxis.y*ca + vAxis.y*sa, uAxis.z*ca + vAxis.z*sa);
                tanDir.set(dirSign*(-uAxis.x*sa + vAxis.x*ca), dirSign*(-uAxis.y*sa + vAxis.y*ca), dirSign*(-uAxis.z*sa + vAxis.z*ca));
                const float taperT=_max(0.f, _min(1.f, alongPos/segLen));
                const float rIn=(0.0628f*(1.f-taperT) + 0.0448f*taperT) + rev*0.0012f;
                const float rOut=rIn + clothThick;
                Fvector cOut, cIn;
                cOut.mad(elbow, fDir, alongPos); cOut.mad(radDir, rOut);
                cIn.mad(elbow,  fDir, alongPos); cIn.mad(radDir,  rIn);
                oA=cOut; oM=cOut; oB=cOut; iA=cIn; iB=cIn;
                oA.mad(fDir, -bandHalfW); oB.mad(fDir, bandHalfW);
                iA.mad(fDir, -bandHalfW); iB.mad(fDir, bandHalfW);
            }

            // Repeat woven cotton weave cleanly; slightly lower repeat when bloody so soaked wound stain stays bold & natural!
            const float uCoord=rev * (bloody ? 1.55f : 2.2f);
            const float bloodPatch=bloody ? 0.06f : 0.f;
            const u32 curColA=shadeCloth(radDir, 0.94f, bloodPatch*0.70f);
            const u32 curColM=shadeCloth(radDir, 0.99f, bloodPatch);
            const u32 curColB=shadeCloth(radDir, 0.96f, bloodPatch*0.85f);
            const u32 curTop =shadeCloth(fDir,    0.84f, bloodPatch*0.50f);
            const u32 curBot =shadeCloth(fDirNeg, 0.84f, bloodPatch*0.50f);

            if(i>0) {
                // Conformal 2-strip outer textured cotton gauze face (v=0..0.5 and v=0.5..1.0 hug forearm taper!)
                pushQuadUV(pOutA, pOutM, oM, oA, prevColA, prevColM, curColM, curColA,
                           prevU, 0.f, prevU, 0.5f, uCoord, 0.5f, uCoord, 0.f);
                pushQuadUV(pOutM, pOutB, oB, oM, prevColM, prevColB, curColB, curColM,
                           prevU, 0.5f, prevU, 1.f, uCoord, 1.f, uCoord, 0.5f);
                // Thin 1mm top & bottom cloth rim edges
                pushQuadUV(pInB, pOutB, oB, iB, prevTop, prevTop, curTop, curTop,
                           prevU, 0.96f, prevU, 1.f, uCoord, 1.f, uCoord, 0.96f);
                pushQuadUV(pOutA, pInA, iA, oA, prevBot, prevBot, curBot, curBot,
                           prevU, 0.f, prevU, 0.04f, uCoord, 0.04f, uCoord, 0.f);
            }
            pOutA=oA; pOutM=oM; pOutB=oB; pInA=iA; pInB=iB; tipN=radDir; tipTan=tanDir;
            prevColA=curColA; prevColM=curColM; prevColB=curColB; prevTop=curTop; prevBot=curBot; prevU=uCoord;
        }
        if(drawTail) {
            // Smooth 4-segment textured gauze ribbon from live wrap tip out to held bandage roll!
            Fvector prevA=pOutA, prevB=pOutB;
            Fvector startMid; startMid.lerp(pOutA, pOutB, 0.5f);
            Fvector ctrlPt=startMid;
            ctrlPt.mad(tipN, 0.015f);
            ctrlPt.mad(tipTan, 0.022f);
            const u32 cTail=shadeCloth(tipN, 0.96f, 0.f);
            float tPrevU=prevU;
            for(int s=1;s<=4;++s) {
                const float t=float(s)/4.f;
                const float omt=1.f-t;
                Fvector mPt;
                mPt.set(
                    omt*omt*startMid.x + 2.f*omt*t*ctrlPt.x + t*t*tailTarget.x,
                    omt*omt*startMid.y + 2.f*omt*t*ctrlPt.y + t*t*tailTarget.y,
                    omt*omt*startMid.z + 2.f*omt*t*ctrlPt.z + t*t*tailTarget.z);
                const float w=bandHalfW * (1.f - 0.30f*t);
                Fvector nA=mPt, nB=mPt;
                nA.mad(fDir, -w); nB.mad(fDir, w);
                const float tCurU=prevU + t*1.1f;
                pushQuadUV(prevA, prevB, nB, nA, cTail, cTail, cTail, cTail,
                           tPrevU, 0.f, tPrevU, 1.f, tCurU, 1.f, tCurU, 0.f);
                prevA=nA; prevB=nB; tPrevU=tCurU;
            }
        }
        GEnv.UIRender->FlushPrimitive();
    };

    if(liveWrap) {
        drawArmBandage(bw.targetArm, bw.signedTurns, bw.anchorT, true, bw.handWorld, bw.refAxisWorld, 0.f, bw.wrappingBloody && bw.progress > 0.35f);
    }
    for(int arm=0;arm<2;++arm) {
        if(liveWrap && bw.targetArm==arm) continue;
        if(bw.dressedUntil[arm]>Device.dwTimeGlobal) {
            drawArmBandage(arm, 2.0f, bw.dressedAnchorT[arm], false, Fvector().set(0,0,0), bw.dressedRefU[arm], bw.dressedPhaseRad[arm], bw.dressedBloody[arm]);
        }
    }
    GEnv.UIRender->CacheSetCullMode(IUIRender::cmCCW);
}
inline void renderInteractionZones(CActor& actor,const Fmatrix& camera) {
    if(!actor.g_Alive()||actor.IsTalking()||!CurrentGameUI()||CurrentGameUI()->TopInputReceiver()||MainMenu()->IsActive()) return;
    renderRemoteLootMarkers();
    renderUsePrompt(promptView(camera));
    renderStowFeedbackRing(camera);
    renderWeaponGrabReticle();
    renderBandageWrapMesh();
    renderConformalBodyStraps();
    if(!debugZonesEnabled()) return;
    auto ini=equipmentConfig();
    const bool other=!(ini&&ini->line_exist("body","debug_other_zones"))||ini->r_bool("body","debug_other_zones");
    Fmatrix body; if(!bodyFrame(camera,body)) return;
    Fmatrix chest; if(!chestFrame(camera,chest)) return;
    const auto& zl = copvr::zones();
    renderZoneBox(chest,chestZoneCenter(),chestZoneHalf(),color_rgba(50,215,255,180));
    if(other) {
        renderZoneBox(body,backToolsCenter(),backToolsHalf(),color_rgba(255,165,50,180));
        renderZoneBox(body,Fvector().set(equipmentLayout().lateral(zl.ammo.cx),zl.ammo.cy,zl.ammo.cz),
            Fvector().set(zl.ammo.hx,zl.ammo.hy,zl.ammo.hz),color_rgba(80,255,120,180));
        renderZoneBox(body,Fvector().set(equipmentLayout().lateral(zl.knife.cx),zl.knife.cy,zl.knife.cz),
            Fvector().set(zl.knife.hx,zl.knife.hy,zl.knife.hz),color_rgba(255,85,85,180));
    }
    renderZoneBox(body,Fvector().set(equipmentLayout().lateral(zl.quick.cx),zl.quick.cy,zl.quick.cz),
        Fvector().set(zl.quick.hx,zl.quick.hy,zl.quick.hz),color_rgba(255,145,185,180));
    Fmatrix head;
    if(headGestureFrame(camera,head)) {
        renderZoneBox(head,Fvector().set(equipmentLayout().lateral(zl.weapon.cx),zl.weapon.cy,zl.weapon.cz),
            Fvector().set(zl.weapon.hx,zl.weapon.hy,zl.weapon.hz),color_rgba(185,90,255,170));
        if(other) for(float side:{-1.f,1.f}) renderZoneBox(head,Fvector().set(side*zl.templeSide,zl.temple.cy,zl.temple.cz),
            Fvector().set(zl.temple.hx,zl.temple.hy,zl.temple.hz),color_rgba(255,245,90,140));
    }
    // Show weapon-bound zones even before a reload proxy is held.
    if(other) {
        auto weapon=smart_cast<CWeapon*>(actor.inventory().ActiveItem());
        auto hud=g_player_hud?g_player_hud->attached_item(0):nullptr;
        const auto& profile=gripProfile();
        if(weapon&&hud&&hud->m_parent_hud_item==weapon&&profile.valid&&profile.weapon==weapon) {
            auto gun=weapon->cast_weapon_magazined();
            if(launcherProfile(weapon).size()) {
                Fvector local,world;if(launcherPort(weapon,local,world))renderZoneSphere(hud->m_item_transform,local,.075f,color_rgba(70,255,120,190));
            } else if(gun&&gun->VRInternalKind()) {
                for(int i=0;i<(gun->VRInternalKind()==2?2:1);++i) {
                    Fvector local,world;if(internalPort(*gun,i,local,world))
                        renderZoneSphere(hud->m_item_transform,local,gun->VRInternalKind()==3?.10f:.065f,color_rgba(70,255,120,190));
                }
            } else {
                Fvector port=copvr::weaponLocalPoint(profile.right,profile.modelMirrored),offset;offset.set(0,-.07f,.05f);
                if(pSettings->line_exist(weapon->cNameSect(),"copvr_reload_offset"))offset=pSettings->r_fvector3(weapon->cNameSect(),"copvr_reload_offset");
                port.add(offset);Fvector worldPort;magazinePort(weapon,port,worldPort);
                renderZoneSphere(hud->m_item_transform,port,copvr::reloadRadius,color_rgba(70,255,120,190));
            }
            if(gun&&gun->VRInternalKind()==5) {
                Fvector latch;internalBodyDelta(hud).transform_tiny(latch,ini->r_fvector3(gun->VRInternalProfile(),"latch"));
                renderZoneSphere(hud->m_item_transform,latch,.055f,color_rgba(255,200,70,200));
            }
            if(gun&&gun->VRInternalKind()==2) {
                Fvector contact;if(internalBreakContact(*gun,hud,contact))
                    renderZoneSphere(hud->m_item_transform,contact,.045f,color_rgba(255,200,70,200));
            }
            if(profile.supportEnabled) {
                const auto& part=articulatedSupport();
                if(profile.hasAlternate)renderZoneSphere(hud->m_item_transform,profile.alternatePoint,profile.alternateModule?.075f:.115f,color_rgba(80,230,200,160));
                renderZoneSphere(hud->m_item_transform,part.weapon==weapon&&part.pointValid?part.point:profile.foregrip,.11f,color_rgba(80,150,255,160));
            }
            if(hud->m_model) {
                u16 bone;Fvector contact,axis;float travel;
                if((!gun||gun->VRInternalKind()<2)&&handleContact(weapon,hud,bone,contact,axis,travel))
                    renderZoneSphere(hud->m_item_transform,contact,.065f,color_rgba(255,240,120,150));
            }
        }
    }
    GEnv.UIRender->CacheSetCullMode(IUIRender::cmCCW);
}
}
