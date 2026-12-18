#pragma once
#include "hand_basis.hpp"
#include "hand_rig_metadata_cache.hpp"
#include <cstring>

namespace copvr_game {
inline copvr::Vec3 handRigPoint(const Fvector& v) { return {v.x,v.y,v.z}; }
inline Fvector handRigVector(copvr::Vec3 v) { Fvector r;r.set(v.x,v.y,v.z);return r; }
struct HandRigRetarget {
    bool valid=false;
    u16 source=BI_NONE,sourceParent=BI_NONE;
    Fmatrix inverseParentMap{},boneMap{};
};
struct HandRigFinger {
    u16 bone=BI_NONE,parent=BI_NONE;
    bool index=false,thumb=false,proximal=false,middle=false;
    unsigned digit=0,joint=0;
    HandRigRetarget retarget[2];
};
struct HandRigSide {
    u16 wrist=BI_NONE,middleKnuckle=BI_NONE;
    copvr::PalmBasis basis{};
    Fmatrix calibration{},roll{},socketWristFromGrip{};
    Fvector socketBoneLocal{},socketNormal{};
    xr_vector<HandRigFinger> fingers;
};
struct HandRigOpposite {
    bool valid=false;
    Fmatrix toAnatomical{},fromAnatomical{};
};
struct HandRigMetadata {
    xr_vector<Fmatrix> bind,inverseBind,rest;
    xr_vector<u16> parents;
    xr_vector<xr_string> names;
    xr_vector<unsigned char> descendants[2],nearestHand;
    u16 canonicalWrist[2]{BI_NONE,BI_NONE};
    HandRigSide sides[2];
    HandRigOpposite opposite[2][2];
};
struct HandRigMetadataKey {
    const void* boneNames=nullptr;
    const void* rootData=nullptr;
    std::uint64_t generation=0;
    u16 count=0,root=BI_NONE,leftFallback=BI_NONE,rightFallback=BI_NONE;
    bool operator==(const HandRigMetadataKey& b) const {
        return boneNames==b.boneNames&&rootData==b.rootData&&generation==b.generation&&
            count==b.count&&root==b.root&&leftFallback==b.leftFallback&&rightFallback==b.rightFallback;
    }
};
inline auto& handRigMetadataCache() {
    static copvr::HandRigMetadataCache<HandRigMetadataKey,HandRigMetadata,4> cache;return cache;
}
inline std::uint64_t& handRigMetadataGeneration() { static std::uint64_t generation=1;return generation; }
// Call before the HUD model is deleted/reloaded and at HUD/level teardown.
// CKinematics clones share the name table and bone data; Release() destroys
// those shared resources. The epoch prevents address-reuse ABA after Release.
inline void clearHandRigMetadataCache() { handRigMetadataCache().clear();++handRigMetadataGeneration(); }
inline u16 handRigFindBone(const HandRigMetadata& rig,const char* name) {
    for(u16 i=0;i<rig.names.size();++i)if(rig.names[i]==name)return i;
    return BI_NONE;
}
inline copvr::PalmBasis handRigPalm(const HandRigMetadata& rig,u16 wrist,int side) {
    if(wrist==BI_NONE||wrist>=rig.bind.size())return {};
    u16 knuckles[3]={BI_NONE,BI_NONE,BI_NONE};const char* names[]={"finger1","finger2","finger4"};
    for(u16 bone=0;bone<rig.bind.size();++bone)if(rig.parents[bone]==wrist)
        for(int i=0;i<3;++i)if(strstr(rig.names[bone].c_str(),names[i]))knuckles[i]=bone;
    if(knuckles[0]==BI_NONE||knuckles[1]==BI_NONE||knuckles[2]==BI_NONE)return {};
    return copvr::palmBasis(handRigPoint(rig.bind[wrist].c),handRigPoint(rig.bind[knuckles[0]].c),
        handRigPoint(rig.bind[knuckles[1]].c),handRigPoint(rig.bind[knuckles[2]].c),side);
}
inline Fmatrix handRigFrame(copvr::PalmBasis basis,const Fvector& position) {
    Fmatrix result;result.set(handRigVector(basis.x),handRigVector(basis.y),handRigVector(basis.z),position);return result;
}
inline HandRigMetadata buildHandRigMetadata(IKinematics* model,u16 leftFallback,u16 rightFallback) {
    HandRigMetadata rig;model->LL_GetBindTransform(rig.bind);const auto count=rig.bind.size();
    rig.inverseBind.resize(count);rig.rest.resize(count);rig.parents.resize(count);rig.names.resize(count);rig.nearestHand.resize(count);
    for(u16 bone=0;bone<count;++bone) {
        rig.parents[bone]=model->GetBoneData(bone).GetParentID();
        const char* name=model->LL_BoneName_dbg(bone);rig.names[bone]=name?name:"";
        rig.inverseBind[bone].invert(rig.bind[bone]);
    }
    for(u16 bone=0;bone<count;++bone) {
        if(rig.parents[bone]!=BI_NONE)rig.rest[bone].mul_43(rig.inverseBind[rig.parents[bone]],rig.bind[bone]);
        else rig.rest[bone]=rig.bind[bone];
    }
    for(int side=0;side<2;++side) {
        auto wrist=handRigFindBone(rig,side==0?"l_hand":"r_hand");
        if(wrist==BI_NONE)wrist=handRigFindBone(rig,side==0?"bip01_l_hand":"bip01_r_hand");
        rig.canonicalWrist[side]=wrist;
        auto& hand=rig.sides[side];hand.wrist=wrist==BI_NONE?(side==0?leftFallback:rightFallback):wrist;
        if(hand.wrist>=count)hand.wrist=BI_NONE;
        hand.basis=handRigPalm(rig,hand.wrist,side);
        rig.descendants[side].resize(count,0);
        for(u16 bone=0;bone<count;++bone) {
            auto ancestor=bone;
            for(u16 depth=0;ancestor!=BI_NONE&&depth<count;++depth) {
                if(ancestor==hand.wrist) { rig.descendants[side][bone]=1;break; }
                ancestor=rig.parents[ancestor];
            }
        }
        if(!hand.basis.valid)continue;
        const Fmatrix anatomical=handRigFrame(hand.basis,rig.bind[hand.wrist].c);Fmatrix inverseAnatomical;
        inverseAnatomical.invert(anatomical);hand.calibration.mul_43(inverseAnatomical,rig.bind[hand.wrist]);
        hand.roll.rotateZ(side==0?PI_DIV_2:-PI_DIV_2);hand.socketWristFromGrip.mul_43(hand.roll,hand.calibration);
        hand.socketNormal.invert(hand.roll.j);
        for(u16 bone=0;bone<count;++bone)if(rig.parents[bone]==hand.wrist&&strstr(rig.names[bone].c_str(),"finger2")) { hand.middleKnuckle=bone;break; }
        if(hand.middleKnuckle!=BI_NONE) {
            Fvector center;center.lerp(rig.bind[hand.wrist].c,rig.bind[hand.middleKnuckle].c,.6f);
            rig.inverseBind[hand.wrist].transform_tiny(hand.socketBoneLocal,center);
        }
        for(u16 bone=0;bone<count;++bone) {
            const auto parent=rig.parents[bone];const auto* name=rig.names[bone].c_str();
            if(parent==BI_NONE||!rig.descendants[side][parent]||!strstr(name,"finger"))continue;
            HandRigFinger f;f.bone=bone;f.parent=parent;
            f.index=strstr(name,"finger1")||strstr(name,"index");f.thumb=strstr(name,"finger0")!=nullptr;
            f.proximal=parent==hand.wrist;f.middle=!f.proximal&&rig.parents[parent]==hand.wrist;
            f.digit=f.thumb?0:(f.index?1:(strstr(name,"finger2")?2:(strstr(name,"finger3")?3:4)));
            f.joint=f.proximal?0:(f.middle?1:2);hand.fingers.push_back(f);
        }
    }
    for(u16 bone=0;bone<count;++bone) {
        const auto a=rig.sides[0].wrist,b=rig.sides[1].wrist;unsigned char side=0;
        if(a==BI_NONE)side=1;
        else if(b!=BI_NONE&&rig.bind[bone].c.distance_to(rig.bind[b].c)<rig.bind[bone].c.distance_to(rig.bind[a].c))side=1;
        rig.nearestHand[bone]=side;
    }
    for(int from=0;from<2;++from)for(int to=0;to<2;++to) {
        const auto sourceWrist=rig.canonicalWrist[from],targetWrist=rig.canonicalWrist[to];
        const auto a=handRigPalm(rig,sourceWrist,from),b=handRigPalm(rig,targetWrist,to);
        if(sourceWrist==BI_NONE||targetWrist==BI_NONE||!a.valid||!b.valid)continue;
        Fvector zero;zero.set(0,0,0);
        Fmatrix bindA=rig.bind[sourceWrist],bindB=rig.bind[targetWrist],inverseA,inversePalmB;
        bindA.c=bindB.c=zero;
        const auto palmA=handRigFrame(a,zero),palmB=handRigFrame(b,zero);
        inverseA.invert(bindA);inversePalmB.invert(palmB);
        auto& opposite=rig.opposite[from][to];opposite.valid=true;
        opposite.toAnatomical.mul_43(inverseA,palmA);opposite.fromAnatomical.mul_43(inversePalmB,bindB);
        if(from==to)continue;
        const auto sourceFrame=handRigFrame(a,rig.bind[sourceWrist].c),targetFrame=handRigFrame(b,rig.bind[targetWrist].c);
        Fmatrix inverseTarget,reflection,temp,mapping;inverseTarget.invert(targetFrame);reflection.identity();reflection._11=-1.f;
        temp.mul_43(sourceFrame,reflection);mapping.mul_43(temp,inverseTarget);
        for(auto& finger:rig.sides[to].fingers) {
            xr_string name=rig.names[finger.bone];auto marker=name.find(to==0?"_l_":"_r_");
            if(marker!=xr_string::npos)++marker;
            else if(name.size()>1&&name[0]==(to==0?'l':'r')&&name[1]=='_')marker=0;
            else continue;
            name[marker]=from==0?'l':'r';const auto source=handRigFindBone(rig,name.c_str());if(source==BI_NONE)continue;
            const auto sourceParent=rig.parents[source];if(sourceParent==BI_NONE)continue;
            auto& retarget=finger.retarget[from];Fmatrix parentMap;
            retarget.source=source;retarget.sourceParent=sourceParent;
            temp.mul_43(rig.inverseBind[sourceParent],mapping);parentMap.mul_43(temp,rig.bind[finger.parent]);
            temp.mul_43(rig.inverseBind[source],mapping);retarget.boneMap.mul_43(temp,rig.bind[finger.bone]);
            retarget.inverseParentMap.invert(parentMap);retarget.valid=true;
        }
    }
    return rig;
}
inline const HandRigMetadata& handRigMetadata(IKinematics* model,u16 leftFallback=BI_NONE,u16 rightFallback=BI_NONE) {
    const auto count=model->LL_BoneCount(),root=model->LL_GetBoneRoot();
    HandRigMetadataKey key;key.boneNames=model->LL_Bones();key.count=count;key.root=root;
    key.rootData=root<count?&model->GetBoneData(root):nullptr;key.generation=handRigMetadataGeneration();
    key.leftFallback=leftFallback;key.rightFallback=rightFallback;
    return handRigMetadataCache().get(key,[&]() { return buildHandRigMetadata(model,leftFallback,rightFallback); });
}
inline bool retargetHandRigFinger(IKinematics* model,const HandRigMetadata& rig,const HandRigFinger& finger,int from,int to,Fmatrix& local) {
    if(from==to) {
        Fmatrix inverse;inverse.invert(model->LL_GetTransform(finger.parent));local.mul_43(inverse,model->LL_GetTransform(finger.bone));return true;
    }
    if(from<0||from>1)return false;const auto& retarget=finger.retarget[from];if(!retarget.valid)return false;
    Fmatrix animatedInverse,animatedLocal,posed;animatedInverse.invert(model->LL_GetTransform(retarget.sourceParent));
    animatedLocal.mul_43(animatedInverse,model->LL_GetTransform(retarget.source));
    posed.mul_43(retarget.inverseParentMap,animatedLocal);local.mul_43(posed,retarget.boneMap);
    local.c=rig.rest[finger.bone].c;return true;
}
}
