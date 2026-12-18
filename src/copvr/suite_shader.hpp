#pragma once
#include "suite_chunks.hpp"
#include "alpha_reject_source.hpp"
#include <cstring>

namespace copvr::suite {
enum : unsigned { depth=1,terrain=2,detail=4,post=8 };
inline std::string adapt(unsigned mode,const std::string& input){
    using namespace alphareject::detail;
    auto tokens=lex(input);
    if(tokens.empty())return {};
    const auto defined=[&](std::string_view flag){
        return find(tokens,{"#","define",flag},0,tokens.size())!=tokens.size();
    };
    if(defined("USE_MSAA")||defined("ATOC")||!defined("GBUFFER_OPTIMIZATION"))return {};
    const char* original=nullptr;
    const char* replacement=nullptr;
    switch(mode){
    case terrain:
        if(!defined("USE_TDETAIL")||!defined("USE_4_DETAIL")||!defined("USE_4_BUMP"))return {};
        original=chunks::terrain;replacement=chunks::paired;break;
    case detail:
        // Detail coordinates are independent of simple parallax, but can
        // change during true steep parallax. Never move a fetch across that.
        if(!defined("USE_TDETAIL_BUMP")||!defined("USE_TDETAIL")||
           !defined("USE_PARALLAX")||defined("USE_STEEPPARALLAX")||defined("ALLOW_STEEPPARALLAX"))return {};
        if(find(tokens,{"I",".","tcdh","=","new_tc",";","}"},0,tokens.size())==tokens.size())return {};
        original=chunks::bump;replacement=chunks::scheduled;break;
    case post:
        if(!defined("USE_DISTORT")||input.find("copvr_fxaa311")==input.npos||
           find(tokens,{"#","define","tex2D","texture"},0,tokens.size())==tokens.size())return {};
        original=chunks::post;replacement=chunks::neutral;break;
    default:return {};
    }
    const std::string signature(original);
    std::vector<std::string_view> needle;
    for(const auto& token:lex(signature))needle.push_back(token.text);
    if(needle.empty())return {};
    auto n=find(tokens,needle,0,tokens.size());
    if(n==tokens.size()||find(tokens,needle,n+1,tokens.size())!=tokens.size())return {};
    const auto end=tokens[n+needle.size()-1].end;
    return input.substr(0,tokens[n].begin)+"\n"+replacement+input.substr(end);
}
}

