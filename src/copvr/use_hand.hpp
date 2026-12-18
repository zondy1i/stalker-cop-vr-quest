#pragma once
#include "game_vr_controls.hpp"
#include "use_poses.hpp"
namespace copvr_game {
struct UseHand {
    UseId kind=NoUse;
    u16 id=u16(-1);
    unsigned count=0,tear=0;
    bool empty=false,pending=false,button=true,pinching=false,opened=false;
    float angular=0,previousAngle=0,drink=0,startDistance=0;
    bool twist=false;
    u32 mouth=0,frame=0,soundAt=0;
    MotionHistory throwMotion{};
    Fmatrix lastRigid{};
};
inline UseHand* useHands(){static UseHand pair[2];return pair;}
struct SpentPack {
    UseId kind=NoUse;
    unsigned count=0;
    float scale=1.f;
    u32 until=0;
    Fmatrix pose{};
    NativeDiscardedPhysicsHandle physics;
};
constexpr unsigned spentPackSlots=16;
inline auto& spentPacks(){static SpentPack pool[spentPackSlots];return pool;}
inline bool useFresh(const UseHand& u){return u.kind!=NoUse && Device.dwFrame-u.frame<=2;}
inline UseId useKind(const char* sect){
    if(sect)for(int k=Loaf;k<=Ana;k++)if(!std::strcmp(sect,useNames[k]))return static_cast<UseId>(k);
    return NoUse;
}
inline UseId useGrip(int side){
    const auto& u=useHands()[side];const auto& other=useHands()[1-side];
    if(useFresh(u))return u.kind;
    if(useFresh(other)&&!other.empty&&!other.pending){
        if(other.count)return Receiving;
        if(other.pinching)return other.kind==Hercules?SmallCap:Tearing;
    }
    return NoUse;
}
inline Fmatrix useLocal(const UseTransform& x) {
    Fmatrix a;a.identity();
    a.i.set(x.m[0],x.m[1],x.m[2]);a.j.set(x.m[3],x.m[4],x.m[5]);
    a.k.set(x.m[6],x.m[7],x.m[8]);a.c.set(x.m[9],x.m[10],x.m[11]);return a;
}
inline Fmatrix useWorld(const Fmatrix& palm,const UseTransform& x) {
    Fmatrix r;r.mul_43(palm,useLocal(x));return r;
}
// Centre of the removable strip in the original sachet's object space.
inline Fvector stripCenter(const Fmatrix& model) {
    Fvector point;model.transform_tiny(point,Fvector().set(-.085344f,.005651f,.000526f));return point;
}
inline Fvector tearPinch(const Fmatrix& palm,int side) {
    return stripCenter(useWorld(palm,usePose[FoilStrip][side]));
}
inline bool nearTear(const Fmatrix& pack,const Fmatrix& handPose,int side) {
    const Fvector edge=stripCenter(pack);
    return edge.distance_to(tearPinch(handPose,side))<.085f||edge.distance_to(handPose.c)<.10f;
}
inline Fmatrix useCapPose(const Fmatrix& bottle,float radians) {
    Fmatrix c,r;c.rotateY(radians);c.c.set(.000144075f,.252692f+.0064f*radians/PI_MUL_2,-.000109f);
    r.mul_43(bottle,c);return r;
}
inline bool usePalm(const CopVrControls& controls,int side,const Fmatrix& camera,Fmatrix& palm){
    Fvector wrist;if(!hand(controls,side,camera,palm,wrist))return false;
    palm.c=trackedPalm(palm,wrist,side);return true;
}
inline void useModelPath(char* path,size_t size,UseId kind,const char* suffix) {
    xr_sprintf(path,size,"copvr\\use\\%s_%s",useNames[kind],suffix);
}
inline bool useReady(UseId kind) {
    static int checked[Ana+1]{};
    if(kind<Loaf||kind>Ana)return false;
    if(!checked[kind]){
        auto exists=[&](const char* suffix){
            string_path base,file;useModelPath(base,sizeof(base),kind,suffix);xr_sprintf(file,"%s.ogf",base);
            return !!FS.exist("$game_meshes$",file);
        };
        bool ok=exists("full");
        if(kind==Hercules)ok=ok&&exists("body")&&exists("cap");
        if(kind>=Coagulant)ok=ok&&exists("pill0");
        if(kind==Ana)ok=ok&&exists("notch")&&exists("strip")&&exists("torn")&&exists("spent");
        else for(unsigned i=1;i<=doseCount[kind];i++){string32 suffix;xr_sprintf(suffix,"left%u",i);ok=ok&&exists(suffix);}
        checked[kind]=ok?1:-1;Msg("* CoPVR: use models %s ready=%d",useNames[kind],int(ok));
    }
    return checked[kind]>0;
}
}
