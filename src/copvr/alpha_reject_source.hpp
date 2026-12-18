#pragma once
#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace copvr::alphareject {
namespace detail {
struct Token {std::string_view text;std::size_t begin,end;};
inline bool word(char c){return std::isalnum(static_cast<unsigned char>(c))||c=='_';}
inline std::vector<Token> lex(const std::string& source){
    std::vector<Token> out;
    for(std::size_t at=0;at<source.size();){
        if(std::isspace(static_cast<unsigned char>(source[at]))){++at;continue;}
        if(source.compare(at,2,"//")==0){auto end=source.find('\n',at+2);at=end==source.npos?source.size():end;continue;}
        if(source.compare(at,2,"/*")==0){auto end=source.find("*/",at+2);if(end==source.npos)return {};at=end+2;continue;}
        auto begin=at++;if(word(source[begin]))while(at<source.size()&&word(source[at]))++at;
        out.push_back({std::string_view(source).substr(begin,at-begin),begin,at});
    }return out;
}
inline std::size_t find(const std::vector<Token>& tokens,const std::vector<std::string_view>& needle,std::size_t begin,std::size_t end){
    for(auto at=begin;at+needle.size()<=end;++at){std::size_t i{};while(i<needle.size()&&tokens[at+i].text==needle[i])++i;if(i==needle.size())return at;}return tokens.size();
}
inline std::uint64_t hash(const std::vector<Token>& tokens,std::size_t begin,std::size_t end){
    std::uint64_t value=14695981039346656037ull;
    for(auto at=begin;at<end;++at){for(unsigned char c:tokens[at].text)value=(value^c)*1099511628211ull;value*=1099511628211ull;}return value;
}
}
// Current Adreno-only experimental source reorder. This deliberately does NOT
// claim a GLSL derivative guarantee for mixed-alpha quads; engine registry must
// gate tested driver/shaders and require same-frame native image validation.
// Input: native include-expanded ESSL source, before ordinary multiview patch.
inline std::string adapt(const std::string& fragment){
    bool named=false;
    for(const char* name:{"// deffer_base_aref_bump-hq.","// deffer_base_aref_bump_d-hq.","// deffer_base_aref_bump_db-hq."})
        if(fragment.find(name)!=fragment.npos)named=true;
    if(!named||fragment.find("copvrEarlyAref")!=fragment.npos)return {};
    const auto tokens=detail::lex(fragment);if(tokens.empty())return {};
    // Fail closed on explicitly enabled MSAA/ATOC. Conditional references to
    // these names inside the original source are harmless and remain intact.
    for(std::size_t i=0;i+2<tokens.size();++i)if(tokens[i].text=="#"&&tokens[i+1].text=="define"){
        const auto name=tokens[i+2].text;
        if(name=="USE_MSAA"||name=="ATOC"||name.substr(0,15)=="MSAA_ALPHATEST_")return {};
    }
    const std::vector<std::string_view> signature={"surface_bumped","sload_i","(","p_bumped","I",")","{"};
    const auto start=detail::find(tokens,signature,0,tokens.size());if(start==tokens.size())return {};
    if(detail::find(tokens,signature,start+signature.size(),tokens.size())!=tokens.size())return {};
    const auto open=start+signature.size()-1;auto close=open+1;unsigned level=1;
    while(close<tokens.size()&&level){if(tokens[close].text=="{")++level;if(tokens[close].text=="}")--level;if(level)++close;}
    if(close==tokens.size()||detail::hash(tokens,open+1,close)!=0x3a5cd724ab3992b8ull)return {};
    const std::vector<std::string_view> threshold={"mediump","float2","copvrDuv","=","fwidth","(","I",".","tcdh",".","xy",")",";",
        "mediump","float","copvrMipBoost","=","saturate","(","max","(","copvrDuv",".","x",",","copvrDuv",".","y",")","*","56",".","0",")",";",
        "mediump","float","copvrAref","=","lerp","(","0",".","64",",","0",".","44",",","copvrMipBoost",")",";"};
    if(detail::find(tokens,threshold,close+1,tokens.size())==tokens.size())return {};
    const std::vector<std::string_view> update={"UpdateTC","(","I",")",";"};
    const std::vector<std::string_view> base={"S",".","base","=","tbase","(","I",".","tcdh",")",";"};
    const auto u=detail::find(tokens,update,open+1,close),b=detail::find(tokens,base,open+1,close);
    if(u==tokens.size()||b==tokens.size()||u>=b)return {};
    // Only a native pure tbase is supported. Preserve its implicit LOD/sampler
    // behavior exactly; no textureGrad or approximation is introduced here.
    const std::vector<std::string_view> tbase={"float4","tbase","(","float2","tc",")","{","return","tex2D","(","s_base",",","tc",")",";","}"};
    if(detail::find(tokens,tbase,0,start)==tokens.size())return {};
    auto result=fragment;
    result.erase(tokens[b].begin,tokens[b+base.size()-1].end-tokens[b].begin);
    result.insert(tokens[u+update.size()-1].end,
        "\n\tS.base = tbase(I.tcdh);\n\tclip(S.base.w - copvrEarlyAref);\n");
    result.insert(tokens[open].end,
        "\n\tmediump float2 copvrEarlyDuv = fwidth(I.tcdh.xy);\n"
        "\tmediump float copvrEarlyMipBoost = saturate(max(copvrEarlyDuv.x, copvrEarlyDuv.y) * 56.0);\n"
        "\tmediump float copvrEarlyAref = lerp(0.64, 0.44, copvrEarlyMipBoost);\n");
    return result;
}
}
