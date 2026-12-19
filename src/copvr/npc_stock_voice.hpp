#pragma once
#include <cstddef>
#include <cstring>
#include <string>

// Include after luabind and Lua 5.1. Only used for the stock CoP scripts.
namespace copvr::npc_voice
{
inline unsigned char globalAnchor;
inline constexpr const char* globals[] = {
    "character_community", "IsStalker", "get_clsid", "pairs", "type", "getmetatable"
};

inline bool stockGlobal(std::size_t length, unsigned crc)
{
    return length == 23086 && crc == 0xbc168927u;
}

// Remember the original closures after a successful load of _g.script.
// They are VM-local. An override or a different script disables reuse.
inline void remember(lua_State* L, bool original)
{
    lua_pushlightuserdata(L, &globalAnchor);
    if (!original)
        lua_pushnil(L);
    else
    {
        lua_createtable(L, int(sizeof(globals) / sizeof(globals[0])), 0);
        int i = 0;
        for (const char* name : globals)
        {
            lua_pushstring(L, name);
            lua_rawget(L, LUA_GLOBALSINDEX);
            lua_rawseti(L, -2, ++i);
        }
    }
    lua_rawset(L, LUA_REGISTRYINDEX);
}

inline bool eligible(lua_State* L)
{
    if (lua_type(L, 1) != LUA_TUSERDATA || !lua_istable(L, 2))
        return false;
    const auto* actor = luabind::detail::get_instance(L, 1);
    if (!actor || !actor->crep() || !actor->crep()->name() || std::strcmp(actor->crep()->name(), "game_object"))
        return false;

    const int top = lua_gettop(L);
    // Stock CoP uses a plain namespace that inherits from _G. A custom
    // __index or a local helper can change the result between two themes.
    if (!lua_getmetatable(L, 2))
        return false;
    lua_pushliteral(L, "__index");
    lua_rawget(L, -2);
    const bool inheritsGlobals = lua_rawequal(L, -1, LUA_GLOBALSINDEX) != 0;
    lua_settop(L, top);
    if (!inheritsGlobals)
        return false;
    lua_pushliteral(L, "theme");
    lua_rawget(L, 2);
    const bool plain = lua_istable(L, -1) && !lua_getmetatable(L, -1);
    lua_settop(L, top);
    if (!plain)
        return false;
    lua_pushlightuserdata(L, &globalAnchor);
    lua_rawget(L, LUA_REGISTRYINDEX);
    bool stock = lua_istable(L, -1);
    int i = 0;
    for (const char* name : globals)
    {
        if (!stock)
            break;
        lua_pushstring(L, name);
        lua_rawget(L, 2);
        stock = lua_isnil(L, -1);
        lua_pop(L, 1);
        if (!stock)
            break;
        lua_pushstring(L, name);
        lua_rawget(L, LUA_GLOBALSINDEX);
        lua_rawgeti(L, -2, ++i);
        stock = lua_isfunction(L, -1) && lua_rawequal(L, -1, -2);
        lua_pop(L, 2);
    }
    if (stock)
    {
        for (const char* name : {"id", "clsid", "character_community", "copvr_add_common_theme",
            "add_sound", "add_combat_sound", "sound_prefix"})
        {
            lua_getfield(L, 1, name);
            stock = lua_iscfunction(L, -1);
            lua_pop(L, 1);
            if (!stock)
                break;
        }
    }
    lua_settop(L, top);
    return stock;
}

// Called after npc_audio::prepare(..., true). Keep the existing registration
// and path lookup, ID allocation and callback order. Only reuse the three
// pure getters within a single stock init loop. From the first custom init
// onward, use the original dispatch even when it changes the NPC's faction.
inline bool specialize(std::string& code)
{
    std::string script = code;
    auto change = [&](const char* needle, const char* replacement)
    {
        const auto at = script.find(needle);
        if (at == std::string::npos || script.find(needle, at + 1) != std::string::npos)
            return false;
        script.replace(at, std::strlen(needle), replacement);
        return true;
    };
    if (!change("local copvr_fill_paths=...; ",
        "local copvr_fill_paths,copvr_begin_voice,copvr_end_voice=...; local copvr_token={}; ") ||
        !change("function npc_sound:init_npc(npc)", "function npc_sound:init_npc(npc,token,key,adder)") ||
        !change("local npc_id = npc:id()", "local npc_id = token==copvr_token and key or npc:id()") ||
        !change("function init_npc_sound(npc)\r\n\tfor k,v in pairs(theme) do\r\n\t\tif v.init_npc then",
            "local copvr_init=npc_sound.init_npc; function init_npc_sound(npc)\r\n"
            "\tlocal fast=copvr_begin_voice(npc,this) and id==copvr_sound_id and nstl==64; local group,who; "
            "local adder=fast and npc.copvr_add_common_theme; "
            "for k,v in pairs(theme) do\r\n"
            "\t\tlocal call=v.init_npc; if fast and (type(v)~='userdata' or (call and "
            "(call~=copvr_init or getmetatable(v.avail_communities) or getmetatable(v.npc) or "
            "getmetatable(v.sound_path) or getmetatable(v.can_play_sound)))) then fast=false end; "
            "if call and fast then "
            "group=group or character_community(npc); if v.avail_communities[group]~=nil then "
            "who=who or npc:id(); call(v,npc,copvr_token,who,adder) end "
            "elseif call then fast=false;"))
        return false;
    constexpr const char* tail = "\t\t\t\tv:init_npc(npc)\r\n\t\t\tend\r\n\t\tend\r\n\tend\r\nend";
    if (!change(tail, "\t\t\t\tv:init_npc(npc)\r\n\t\t\tend\r\n\t\tend\r\n\tend; copvr_end_voice()\r\nend"))
        return false;
    // Keep direct calls, extra arguments and the original fallback block
    // intact. Only the private token grants access to the cached references.
    if (!change("self.npc[npc_id] = {}\r\n\tself.sound_path[npc_id] = {}",
            "local entry,paths; if token==copvr_token then entry,paths={},{}; "
            "self.npc[npc_id]=entry; self.sound_path[npc_id]=paths else self.npc[npc_id]={}\r\n"
            "\tself.sound_path[npc_id]={} end") ||
        !change("local common=self.prefix==false and id==copvr_sound_id and nstl==64 ",
            "local clip,common; if token==copvr_token then clip=self.path; "
            "common=self.prefix==false and type(clip)=='string' and adder else "
            "common=self.prefix==false and id==copvr_sound_id and nstl==64 ") ||
        !change("and npc.copvr_add_common_theme; if common then local item=self.npc[npc_id];",
            "and npc.copvr_add_common_theme end; if common then local item=entry or self.npc[npc_id];") ||
        !change("item.max=common(npc,self.path,nstl", "item.max=common(npc,clip or self.path,nstl") ||
        !change("or not copvr_fill_paths(self.sound_path[npc_id],'characters_voice\\\\',self.path)",
            "or not copvr_fill_paths(paths or self.sound_path[npc_id],'characters_voice\\\\',clip or self.path)"))
        return false;
    code.swap(script);
    return true;
}
}
