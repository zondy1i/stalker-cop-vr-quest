#pragma once
#include "copvr/alpha_reject_source.hpp"

namespace copvr::terrainocclusion {
// Exact audited static bump vertex program and opaque implementation fragment.
// Paired terrain layers and the stock version both write the default depth.
inline bool groundShader(const std::string& vs,const std::string& ps){
    using namespace copvr::alphareject::detail;
    auto body=[](const std::string& source)->std::uint64_t{
        const auto tokens=lex(source);
        const auto start=find(tokens,{"#","ifndef","COMMON_H"},0,tokens.size());
        if(start==tokens.size() ||
           find(tokens,{"precision","highp","float",";"},0,start)==tokens.size() ||
           find(tokens,{"#","define","GBUFFER_OPTIMIZATION"},0,start)==tokens.size() ||
           find(tokens,{"#","define","USE_TDETAIL"},0,start)==tokens.size())return 0;
        for(auto key:{"ATOC","USE_MSAA","USE_LM_HEMI","MSAA_ALPHATEST_DX10_1",
                      "MSAA_ALPHATEST_DX10_0_ATOC","MSAA_ALPHATEST_DX10_1_ATOC"})
            if(find(tokens,{"#","define",key},0,start)!=tokens.size())return 0;
        return hash(tokens,start,tokens.size());
    };
    if(body(vs)!=0x76981d0fba0ba601ull)return false;
    const auto pixel=body(ps);
    return pixel==0xcb31ac448b490dc2ull||pixel==0x7295cea8e0da3a9eull;
}
}
