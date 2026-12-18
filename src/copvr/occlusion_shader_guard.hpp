#pragma once
#include <cctype>
#include <cstdint>
#include <string>
#include "occlusion_shader_allowlist.hpp"

namespace copvr::occlusion {
// Match audited native position bodies, rather than assuming every MT_NORMAL
// or every shader with a familiar filename has an undeformed world-space box.
inline std::string positionBody(const std::string& source)
{
    std::string text;bool line=false,block=false;
    for(size_t n=0;n<source.size();++n){const char c=source[n],next=n+1<source.size()?source[n+1]:0;
        if(line){if(c=='\n')line=false;else continue;}
        if(block){if(c=='*'&&next=='/'){block=false;++n;}continue;}
        if(c=='/'&&next=='/'){line=true;++n;continue;}
        if(c=='/'&&next=='*'){block=true;++n;continue;}
        text+=c;
    }
    for(size_t at=0;(at=text.find("_main",at))!=text.npos;++at){
        if(at&&(std::isalnum(static_cast<unsigned char>(text[at-1]))||text[at-1]=='_'))continue;
        size_t end=at+5;unsigned nesting=0;
        while(end<text.size()&&std::isspace(static_cast<unsigned char>(text[end])))++end;
        if(end>=text.size()||text[end]!='(')continue;
        for(;end<text.size();++end){if(text[end]=='(')++nesting;else if(text[end]==')'&&!--nesting){++end;break;}}
        while(end<text.size()&&std::isspace(static_cast<unsigned char>(text[end])))++end;
        if(end>=text.size()||text[end]!='{')continue;
        const auto first=end;nesting=0;
        for(;end<text.size();++end){if(text[end]=='{')++nesting;else if(text[end]=='}'&&!--nesting){++end;break;}}
        if(nesting)return {};
        std::string body;for(size_t n=first;n<end;++n)if(!std::isspace(static_cast<unsigned char>(text[n])))body+=text[n];
        // The GLES source loader widens scalar zero in vector constructors.
        for(const char* type:{"float2","float3","float4","vec2","vec3","vec4"})
            for(const char* value:{"0","1"}){
                const std::string from=std::string(type)+"("+value+".0)",to=std::string(type)+"("+value+")";
                for(size_t p=0;(p=body.find(from,p))!=body.npos;p+=to.size())body.replace(p,from.size(),to);
            }
        return body;
    }
    return {};
}
inline uint64_t positionBodyHash(const std::string& source)
{
    const auto body=positionBody(source);if(body.empty())return 0;
    uint64_t hash=14695981039346656037ull;for(unsigned char c:body){hash^=c;hash*=1099511628211ull;}return hash;
}
inline bool knownPositionBody(const std::string& source,bool tree)
{
    const auto hash=positionBodyHash(source);if(!hash)return false;
    if(tree){for(auto allowed:stationaryTreeBodies)if(hash==allowed)return true;}
    else for(auto allowed:nativeStaticBodies)if(hash==allowed)return true;
    return false;
}
}
