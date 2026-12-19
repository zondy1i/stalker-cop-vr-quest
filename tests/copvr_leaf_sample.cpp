#include "../src/copvr/leaf_sample.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

int main(int argc,char** argv){
    const std::filesystem::path root(argc>1 ? argv[1] : "res/gamedata/shaders/gl");
    auto read=[&](const char* path){
        std::ifstream in(root/path);assert(in);
        return std::string(std::istreambuf_iterator<char>(in),{});
    };
    const auto body=read("sload.h")+read("deffer_base_aref_bump.ps");
    const std::string base="#define GBUFFER_OPTIMIZATION 1\n"+body;
    auto reject=[](std::string code){
        const auto initial=code;
        assert(!copvr::leaf::specialize(code)&&code==initial);
    };
    for(const char* variant:{"","#define USE_TDETAIL\n","#define USE_LM_HEMI\n",
                             "#define USE_LM_HEMI\n#define USE_TDETAIL\n"}){
        std::string code=variant+base;
        assert(copvr::leaf::specialize(code));
        const auto sample=code.find("float4 copvrLeafSample = tbase(I.tcdh);");
        const auto clip=code.find("clip(copvrLeafSample.w - copvrAref);");
        const auto use=code.find("S = copvrLeafLoad(I, copvrLeafSample, copvrDuv);");
        assert(sample<clip&&clip<use&&use!=code.npos);
        const auto helper=code.find("surface_bumped copvrLeafLoad");
        assert(helper!=code.npos&&code.find("S.base = copvrLeafSample;",helper)<code.find("return S;",helper));
        reject(code);
    }
    reject(body);
    for(const char* define:{"USE_MSAA","USE_PARALLAX","USE_STEEPPARALLAX","ATOC","MSAA_ALPHATEST_DX10_1"})
        reject(std::string("#define ")+define+"\n"+base);
    auto changed=base;
    changed.replace(changed.find("s_base, tc"),10,"s_base, tc + vec2(.1)");
    reject(changed);
    reject(base+body);
    std::cout<<"PASS single-sample foliage source and unmodified fallbacks\n";
}
