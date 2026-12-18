#pragma once
#include "use_hand.hpp"
namespace copvr_game {
enum class PackCue { First,Second,Third,Tear,Rip,Drop,Swallow };
inline bool packSound(PackCue event,bool play=true){
    static ref_sound sounds[7];static int last=-1;
    static constexpr const char* names[]={"press","press2","press3","tear","rip","drop","swallow"};
    if(!GEnv.Sound)return false;
    const int index=int(event);auto& sound=sounds[index];
    if(!sound._handle()){
        string_path base,file;xr_sprintf(base,"copvr\\consumables\\use_%s",names[index]);xr_sprintf(file,"%s.ogg",base);
        if(!FS.exist("$game_sounds$",file))return false;
        sound.create(base,st_Effect,sg_SourceType);
    }
    if(!sound._handle())return false;
    if(play){
        if(last>=0&&sounds[last]._feedback())sounds[last].stop();
        sound.play(nullptr,sm_2D|sm_IgnoreTimeFactor);last=index;
    }
    return true;
}
// Bounds of the same leftN, spent and strip OGF variants drawn by UseVisuals.
// The last pressed cell changes the thickness of the collision shape.
inline NativeDiscardedDescriptor packDescriptor(UseId kind,unsigned count,float scale){
    NativeDiscardedDescriptor d;
    const bool flat=count==doseCount[kind];
    Fvector lo,hi;
    switch(kind){
    case Coagulant: case PsyBlock: case Antidote: case Radio:
        lo.set(-105.61f,0.f,-52.43f);
        hi.set(105.61f,flat?8.17f:(kind==Antidote?27.01f:kind==Radio?14.64f:12.43f),52.43f);
        break;
    case AntiRadPill:
        lo.set(-38.31f,2.51f,-60.22f);hi.set(38.31f,flat?3.64f:23.85f,60.22f);break;
    case Ana:
        lo.set(-81.89f,0.f,-51.64f);hi.set(95.26f,14.27f,52.70f);break;
    case FoilStrip:
        lo.set(-92.58f,0.f,-51.64f);hi.set(-78.11f,11.30f,52.70f);break;
    default:return d;
    }
    lo.mul(scale*.001f);hi.mul(scale*.001f);
    // Keep a thin foil collider stable on floors without shifting its centre.
    if(hi.y-lo.y<.003f){
        const float middle=(hi.y+lo.y)*.5f;
        lo.y=middle-.0015f;hi.y=middle+.0015f;
    }
    d.mass=kind==FoilStrip?.005f:.018f;
    Fmatrix frame;frame.identity();discardedBox(d,lo,hi,frame);
    return d;
}
inline void dropPack(CActor& actor,const UseHand& u,float scale,bool tracked){
    auto& pool=spentPacks();
    unsigned slot=0;
    for(unsigned i=0;i<spentPackSlots;i++){
        if(!pool[i].physics){slot=i;break;}
        if(static_cast<s32>(pool[i].until-pool[slot].until)<0)slot=i;
    }
    const Fvector zero=Fvector().set(0,0,0);
    auto physics=createNativeDiscardedPhysics(packDescriptor(u.kind,u.count,scale),u.lastRigid,
        tracked?u.throwMotion.throwLinear():zero,tracked?u.throwMotion.angular:zero,actor.ID());
    if(!physics)return;
    auto& p=pool[slot];p.kind=u.kind;p.count=u.count;p.pose=u.lastRigid;p.scale=scale;
    p.until=Device.dwTimeGlobal+copvr::discardedPropLifetimeMs;p.physics=std::move(physics);
}
inline void useExtras(CActor& actor,const CopVrControls& controls,const Fmatrix& camera,bool allowed){
    for(auto& p:spentPacks()){
        if(p.physics&&(copvr::discardedPropExpired(Device.dwTimeGlobal,p.until)||
            !sampleNativeDiscardedPhysics(p.physics,p.pose)))p=SpentPack{};
    }
    for(int s=0;s<2;s++){
        auto& u=useHands()[s];if(!u.empty&&!u.pending)continue;
        u.frame=Device.dwFrame;
        const bool pack=(u.kind>=Coagulant&&u.kind<=Ana)||u.kind==FoilStrip;
        if(u.empty&&pack&&(allowed||!actor.g_Alive())){
            Fmatrix palm;const bool tracked=allowed&&usePalm(controls,s,camera,palm);
            const auto local=useLocal(usePose[u.kind][s]);
            const float scale=local.i.magnitude();
            if(tracked){
                u.lastRigid.mul_43(palm,local);
                u.lastRigid.i.div(scale);u.lastRigid.j.div(scale);u.lastRigid.k.div(scale);
                u.throwMotion.update(unsmoothedHandPose(u.lastRigid,camera,s),Device.fTimeDelta);
            }
            if(!tracked||controls.hands[s].squeeze<.25f){
                if(u.throwMotion.valid)dropPack(actor,u,scale,tracked);
                u=UseHand{};worldGrips()[s].armed=false;occupiedHands()[s]=extraHand(s);heldObjectRadius()[s]=0.f;
                continue;
            }
        }
        if(u.empty&&!pack&&allowed&&controls.hands[s].valid&&controls.hands[s].squeeze<.25f){
            u=UseHand{};worldGrips()[s].armed=false;occupiedHands()[s]=extraHand(s);heldObjectRadius()[s]=0.f;
        }else occupiedHands()[s]=claimedHands()[s]=true;
    }
}
inline void useEmptyHand(int s,UseId kind){
    auto& p=useHands()[s];p=UseHand{};p.kind=kind;p.frame=Device.dwFrame;p.empty=true;
    occupiedHands()[s]=claimedHands()[s]=true;worldGrips()[s].armed=false;
}
inline bool useOtherBusy(int side){
    const auto& u=useHands()[1-side];
    return useFresh(u)&&!u.empty&&!u.pending&&(u.count||u.pinching);
}
inline bool handleUse(CActor& actor,CInventoryItem& item,int s,UseId kind,const CopVrControls& controls,
    const Fmatrix& camera,const Fmatrix& palm,bool weaponActive,bool secondaryActive){
    auto& u=useHands()[s];const int o=1-s;const u32 now=Device.dwTimeGlobal;
    if(u.id!=item.object().ID()||u.kind!=kind){
        u=UseHand{};u.id=item.object().ID();u.kind=kind;
        Msg("* CoPVR: custom grip %s side=%d id=%u",useNames[kind],s,u.id);
    }
    u.frame=Device.dwFrame;item.object().setVisible(FALSE);
    const auto body=useWorld(palm,usePose[kind][s]);
    auto nearFor=[&](const Fvector& point,u32 delay,float radius){
        if(!nearMouthZone(camera,point,radius)){u.mouth=0;return false;}
        if(!u.mouth){u.mouth=now;pulse(s,.14f,14);return false;}
        return now-u.mouth>=delay;
    };
    if(kind==Loaf||kind==Sausage) {
        Fvector center;item.object().Visual()->getVisData().box.getcenter(center);body.transform_tiny(center);
        return nearFor(nearMouthZone(camera,center)?center:palm.c,260,.135f);
    }
    Fmatrix other;
    auto& off=worldGrips()[o];
    const bool free=off.id==u16(-1)&&off.pending==u16(-1)&&!emptyConsumableHands()[o].held&&!emptyAi2Hands()[o].held&&
        !useHands()[o].empty&&!extraHand(o)&&!beltHandBusy(o)&&!(weaponActive&&o==primaryHand())&&
        !(secondaryActive&&o==secondaryHand())&&!supportGrip().active()&&usePalm(controls,o,camera,other);
    const float squeeze=controls.hands[o].squeeze;
    auto reserve=[&](){claimedHands()[o]=occupiedHands()[o]=true;off.armed=false;};
    if(kind==Hercules){
        if(!u.opened){
            const auto cap=useCapPose(body,u.angular);
            if(free&&squeeze>=(u.pinching?.25f:.70f)&&other.c.distance_to(cap.c)<(u.pinching?.17f:.09f)){
                reserve();u.pinching=true;
                Fvector axis=body.j;axis.normalize_safe();
                Fvector direction=other.k;
                if(!u.twist)worldGrips()[s].consumableRefK=_abs(direction.dotproduct(axis))<.8f;
                if(!worldGrips()[s].consumableRefK)direction=other.i;
                direction.mad(axis,-direction.dotproduct(axis));
                if(direction.square_magnitude()>.04f){
                    const float a=atan2f(-direction.dotproduct(body.k),direction.dotproduct(body.i))*copvr::bottleOpeningSign(s);
                    if(u.twist){
                        float delta=a-u.previousAngle;
                        if(delta>PI)delta-=PI_MUL_2;else if(delta<-PI)delta+=PI_MUL_2;
                        if(_abs(delta)<.75f){
                            // Keep the full threaded travel, but require only 100 degrees
                            // of controller motion. Re-gripping preserves the progress.
                            u.angular=_min(PI_MUL_2*2.5f,_max(0.f,u.angular+delta*9.f));
                            if(delta>.015f&&now-u.soundAt>220){
                                drinkBank().play(copvr::DrinkClip::Twist,&actor,&cap.c);u.soundAt=now;pulse(o,.12f,12);
                            }
                        }
                    }
                    u.twist=true;u.previousAngle=a;
                    if(u.angular>=PI_MUL_2*2.5f-.01f){
                        u.opened=true;u.pinching=false;useEmptyHand(o,SmallCap);pulse(o,.28f,25);
                    }
                }else u.twist=false;
            }else{
                if(u.pinching)releaseUseOffhand(s);
                u.pinching=false;u.twist=false;
            }
            return false;
        }
        Fvector lip;body.transform_tiny(lip,Fvector().set(.000144f,.259f,-.000109f));
        if(!nearMouthZone(camera,lip,.115f)||body.j.y>=.45f*body.j.magnitude())return false;
        const float dt=Device.fTimeDelta;
        if(dt>0.f && dt<=.1f){
            if(u.drink==0.f)drinkBank().play(copvr::DrinkClip::EnergyA);
            if(u.drink<.80f&&u.drink+dt>=.80f)drinkBank().play(copvr::DrinkClip::EnergyB);
            u.drink+=dt;
        }
        return u.drink>=copvr::fastDrinkSeconds;
    }
    if(kind==Ana&&!u.count){
        if(u.tear<2){
            if(free&&squeeze>=(u.pinching?.25f:.7f)&&(u.pinching||nearTear(body,other,o))){
                reserve();
                const float d=body.c.distance_to(tearPinch(other,o));
                if(!u.pinching){u.startDistance=d;u.pinching=true;}
                if(!u.tear&&d>u.startDistance+.025f){u.tear=1;packSound(PackCue::Tear);pulse(o,.18f,18);}
                else if(u.tear==1&&d>u.startDistance+.065f){
                    u.tear=2;u.pinching=false;useEmptyHand(o,FoilStrip);packSound(PackCue::Rip);pulse(o,.35f,30);
                }
            }else{
                if(u.pinching)releaseUseOffhand(s);
                u.pinching=false;
            }
            return false;
        }
        if(!free||squeeze>.4f||other.c.distance_to(body.c)>.31f||other.c.y>body.c.y+.035f)return false;
        u.count=1;packSound(PackCue::Drop);pulse(o,.12f,12);
    }else if(kind!=Ana){
        CopVrNavigation nav{};
        if(navigation(nav)){
            const bool down=(nav.buttons&(s==0?COPVR_Y:COPVR_B))!=0;
            if(down&&!u.button&&free&&u.count<doseCount[kind]){
                packSound(static_cast<PackCue>(u.count%3));++u.count;pulse(s,.21f,19);pulse(o,.12f,12);
                Msg("* CoPVR: dose %s count=%u receiving=%d",useNames[kind],u.count,o);
            }
            u.button=down;
        }
    }
    if(!u.count||!free){u.mouth=0;return false;}
    reserve();
    const auto tablet=useWorld(other,usePillPose[kind-Coagulant][0][o]);
    return nearFor(tablet.c,140,.118f);
}
}
