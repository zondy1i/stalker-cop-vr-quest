// Run from the repository root or pass a shaders/gl directory.
#include "../src/copvr/post_resolve.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

int main(int argc,char** argv){
    const std::filesystem::path root(argc>1 ? argv[1] : "res/gamedata/shaders/gl");
    auto read=[&](const char* path){
        std::ifstream in(root/path);
        assert(in);
        return std::string(std::istreambuf_iterator<char>(in),{});
    };
    const auto common=read("shared/common.h")+read("common_functions.h");
    const auto body=read("combine_2_naa.ps");
    const auto reject=[](std::string code){
        const auto initial=code;
        assert(!copvr::post::specialize(code) && code==initial);
    };
    for(bool distort:{true,false}){
        std::string code="#define GBUFFER_OPTIMIZATION 1\n";
        if(distort)code+="#define USE_DISTORT\n";
        code+=common+body;
        auto candidate=code;
        assert(copvr::post::specialize(candidate));
        assert(candidate.find("copvr_post_aa.y")<candidate.find("tex2D(s_bloom"));
        assert((candidate.find("any(notEqual(center,I.Tex0))")!=candidate.npos)==distort);
        reject(candidate);
        reject("#define USE_MSAA\n"+code);
        reject(code+body);
        reject(code.replace(code.find("high.rgb*high.a"),15,"high.rgb"));
    }
    reject(common+body);
    std::cout<<"PASS stock post resolve, distortion, MSAA and custom shader fallback\n";
}
