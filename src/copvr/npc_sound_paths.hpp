#pragma once
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>

namespace copvr::npc_audio {
// Keep the current script as the reference. Only the local enumeration inside
// npc_sound:init_npc is eligible. No script is written to the game directory.
inline bool prepare(const char* src,size_t size,unsigned crc,std::string& buffer){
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
    return true;
}

// The destination is allocated by the stock script. Keep the script's
// unnumbered-first rule and first hole, not the audio player's 0..63 scan.
// No cached files or userdata: changes to the virtual FS remain observable.
template<class Lookup>
int fill(lua_State* L,Lookup exists){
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
    // Do not truncate unusually long lists. The guarded stock path resumes
    // from the beginning and fills the same table if the limit is reached.
    for(unsigned n=0;n<=4096;++n){
        size_t len=base;
        if(n)len+=size_t(std::snprintf(key+base,sizeof(key)-base,"%u",n));
        std::memcpy(key+len,".ogg",5);
        if(!exists(key)){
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
