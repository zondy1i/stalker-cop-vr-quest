#pragma once
#include <cstddef>
#include <charconv>
#include <cstring>
#include <string>
#include "sound_series.hpp"

namespace copvr::npc_audio {
// Only the matching stock script and its npc_sound:init_npc registration
// are eligible. No script is written to the game directory.
inline bool prepare(const char* src,size_t size,unsigned crc,std::string& buffer,bool common=false){
    if(size!=25649 || crc!=0x5909261bu)return false;
    const std::string source(src,size);
    const auto init=source.find("function npc_sound:init_npc(npc)\r\n");
    const auto start=source.find("\tlocal f = getFS()\r\n\tif f:exist(\"$game_sounds$\",npc:sound_prefix()..self.path..\".ogg\")",init);
    const auto stop=source.find("\tif self.npc[npc_id].max < 0 then",start);
    if(init==std::string::npos||start==std::string::npos||stop==std::string::npos)return false;
    buffer="local copvr_fill_paths=...; ";
    buffer.append(source,0,start);
    buffer+="\tif not copvr_fill_paths(self.sound_path[npc_id],npc:sound_prefix(),self.path) then ";
    buffer.append(source,start,stop-start);
    buffer+="end; ";
    buffer.append(source,stop,std::string::npos);
    if(common){
        // Keep the stock line count. The only ID generator eligible is
        // the one defined by this exact script. Other prefix modes, Lua
        // stand-ins and alternate generators retain the original block.
        const auto klass=buffer.find("class \"npc_sound\"");
        const auto body=buffer.find("function npc_sound:init_npc(npc)",klass);
        constexpr const char* declaration="\tlocal character_prefix\r\n";
        const auto prefix=buffer.find(declaration,body);
        const auto fill=buffer.find("\tif not copvr_fill_paths",prefix);
        const auto group=buffer.find("\tif self.group_snd then",fill);
        if(group==std::string::npos)return true; // Keep ordinary fill on mismatch.
        std::string script;
        script.append(buffer,0,klass);
        script+="local copvr_sound_id=id; ";
        const auto normal=prefix+std::strlen(declaration);
        script.append(buffer,klass,normal-klass);
        script+="local common=self.prefix==false and id==copvr_sound_id and nstl==64 "
            "and type(npc)=='userdata' and type(self)=='userdata' and type(self.path)=='string' "
            "and npc.copvr_add_common_theme; "
            "if common then local item=self.npc[npc_id]; item.id=id(); "
            "item.max=common(npc,self.path,nstl,snd_type.talk,item.id,not not self.is_combat_sound)-1; "
            "if item.max<0 or not copvr_fill_paths(self.sound_path[npc_id],'characters_voice\\\\',self.path) then "
            "common=nil; character_prefix=npc:sound_prefix(); npc:sound_prefix('characters_voice\\\\') end "
            "else ";
        script.append(buffer,normal,fill-normal);
        // Missing banks and out-of-range name lists use the exact stock
        // diagnostics and fallback enumeration, without registering twice.
        script+="end; if not common then ";
        script.append(buffer,fill,group-fill);
        script+="end; ";
        script.append(buffer,group,std::string::npos);
        buffer.swap(script);
    }
    return true;
}

// The destination is allocated by the stock script. Keep the script's
// unnumbered-first rule and first hole, not the audio player's 0..63 scan.
// No cached files or userdata: changes to the virtual FS remain observable.
struct NoSeries {
    bool operator()(const char*,SoundSeries&)const{return false;}
};
template<class Lookup,class Scan=NoSeries>
int fill(lua_State* L,Lookup exists,Scan scan={}){
    if(lua_gettop(L)!=3||!lua_istable(L,1)||lua_type(L,2)!=LUA_TSTRING||lua_type(L,3)!=LUA_TSTRING){
        lua_pushboolean(L,0);return 1;
    }
    size_t a{},b{};
    const char* voice=lua_tolstring(L,2,&a);
    const char* path=lua_tolstring(L,3,&b);
    if(a>220||b>220||a+b>220||std::memchr(voice,0,a)||std::memchr(path,0,b)){
        lua_pushboolean(L,0);return 1;
    }
    char key[256];
    std::memcpy(key,voice,a);std::memcpy(key+a,path,b);
    const auto base=a+b;
    key[base]=0;
    SoundSeries files;
    const bool scanned=scan(key,files);
    // Do not truncate unusually long lists. The guarded stock path resumes
    // from the beginning and fills the same table if the limit is reached.
    for(unsigned n=0;n<=4096;++n){
        size_t len=base;
        if(n){
            // At most four digits. Leave space for the suffix and its NUL.
            const auto digits=std::to_chars(key+base,key+sizeof(key)-5,n);
            if(digits.ec!=std::errc{}){lua_pushboolean(L,0);return 1;}
            len=size_t(digits.ptr-key);
        }
        std::memcpy(key+len,".ogg",5);
        const bool present=scanned && n<files.limit ? (n ? files.has(n) : files.plain) : exists(key);
        if(!present){
            if(!n)continue;
            lua_pushboolean(L,1);return 1;
        }
        lua_pushlstring(L,key,len);
        lua_rawseti(L,1,n?int(n):1);
        if(!n){lua_pushboolean(L,1);return 1;}
    }
    lua_pushboolean(L,0);return 1;
}
}
