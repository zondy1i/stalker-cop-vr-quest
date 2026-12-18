#pragma once
#include "consumable_interaction.hpp"

namespace copvr {
// Contact-fitted corrections to the native, already curled glove bind pose.
// Rotation vectors use anatomical X/Y/Z; runtime mirrors axial Y/Z signs.
// Thumb MCP/IP follow their native oblique hinge axes rather than hand X.
struct ConsumableFingerPose { bool active=false; float x=0.f,y=0.f,z=0.f; };
struct ConsumableGripFit {
    bool active=false;
    float normalDistance=0.f,forward=0.f,height=0.f,yawRadians=0.f;
};
inline ConsumableGripFit consumableGripFit(ConsumableProp kind) {
    if(kind==ConsumableProp::Conserva)return {true,0.080016044f,0.025444645f,0.019434400f,1.570796327f};
    if(kind==ConsumableProp::Bottle)return {true,0.067295117f,0.012000000f,0.110000000f,0.000000000f};
    if(kind==ConsumableProp::Energy)return {true,0.067297632f,0.012000000f,0.085000000f,3.141592654f};
    return {};
}
inline ConsumableFingerPose consumableFingerPose(ConsumableProp kind,unsigned finger,unsigned joint) {
    if(finger>4||joint>2)return {};
    // thumb, index, middle, ring, little; MCP / PIP / DIP corrections.
    static constexpr float can[5][3][3]={
        {{0.970283655f,0.271263621f,-0.129784485f},{-0.151971555f,-0.343753687f,-0.248952307f},{0.033973511f,0.076380657f,0.055013155f}},
        {{-0.058420186f,-0.165738100f,0.136841121f},{-0.059153904f,-0.002005334f,0.001135730f},{0.025159653f,-0.002320888f,0.000854785f}},
        {{0.008176638f,-0.248401300f,0.335084304f},{-0.081292901f,-0.003802125f,0.002494868f},{-0.038364280f,-0.004408890f,0.001498861f}},
        {{0.231525525f,0.000670704f,0.113071967f},{-0.095922926f,0.018304840f,0.012554449f},{-0.016904137f,0.022911542f,0.028696195f}},
        {{0.218383815f,0.243178346f,0.399999987f},{-0.100000000f,-0.100000000f,-0.091205872f},{-0.100000000f,-0.080000000f,-0.080000000f}},
    };
    static constexpr float bottle[5][3][3]={
        {{1.135557522f,0.359566099f,0.230574741f},{-0.370786836f,-0.838904555f,-0.608081426f},{0.034728308f,0.076799955f,0.054117266f}},
        {{0.127979556f,-0.192376352f,0.139414491f},{0.134354948f,-0.002470116f,0.001220648f},{0.044964636f,-0.002405324f,0.001024058f}},
        {{0.154171068f,-0.335897788f,0.217244239f},{0.099384631f,-0.003864687f,0.001995551f},{-0.017048020f,-0.003894890f,0.001552525f}},
        {{-0.005326511f,-0.323443306f,0.207358388f},{-0.000350012f,-0.003518610f,0.001913891f},{-0.100000000f,-0.003520419f,0.001176695f}},
        {{-0.103180201f,-0.061145715f,0.049679347f},{-0.100000000f,0.042295634f,-0.026626142f},{-0.100000000f,0.050142894f,-0.026846739f}},
    };
    static constexpr float energy[5][3][3]={
        {{1.118695972f,0.361544710f,0.226555015f},{-0.370733719f,-0.838917995f,-0.608176673f},{0.034827950f,0.076841283f,0.054029493f}},
        {{0.146113047f,-0.193116262f,0.137239196f},{0.138314279f,-0.002414768f,0.001221245f},{0.033834106f,-0.002312943f,0.001031132f}},
        {{0.169897519f,-0.337157365f,0.213933037f},{0.103529066f,-0.003766327f,0.001990026f},{-0.026216718f,-0.003755646f,0.001573656f}},
        {{0.015703934f,-0.324873933f,0.205009388f},{-0.007143552f,-0.003337491f,0.001917337f},{-0.099999998f,-0.003277551f,0.001265714f}},
        {{-0.085555725f,-0.069965492f,0.057184663f},{-0.100000000f,0.045879439f,-0.028404851f},{-0.100000000f,0.053996503f,-0.028804767f}},
    };
    const float* p=nullptr;
    if(kind==ConsumableProp::Conserva)p=can[finger][joint];
    else if(kind==ConsumableProp::Bottle)p=bottle[finger][joint];
    else if(kind==ConsumableProp::Energy)p=energy[finger][joint];
    return p?ConsumableFingerPose{true,p[0],p[1],p[2]}:ConsumableFingerPose{};
}
}
