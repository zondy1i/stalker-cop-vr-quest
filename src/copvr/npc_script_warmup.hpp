#pragma once
#include <cstddef>
#include <cstring>

// Include after the project's lua.h and lauxlib.h.
namespace copvr::npc_script
{
// Plain namespaces reached by xr_motivator and the stalker branch of
// xr_logic.enable_generic_schemes. Never execute, auto-load or export a
// module during preparation. The actual loader still reads the live VFS.
inline constexpr const char* modules[] = {
    "xr_reach_task", "xr_meet", "xr_wounded", "xr_corpse_detection",
    "xr_danger", "xr_help_wounded", "xr_abuse", "xr_combat_ignore",
    "post_combat_idle", "xr_combat", "xr_death", "xr_gather_items",
    "stalker_generic", "xr_info", "state_mgr", "move_mgr", "xr_motivator"
};
inline constexpr unsigned count = sizeof(modules) / sizeof(modules[0]);
inline constexpr std::size_t moduleLimit = 64 * 1024;
inline constexpr std::size_t sourceLimit = 256 * 1024;
struct Progress
{
    unsigned cursor{}, ready{};
    std::size_t bytes{};
};
struct Stats
{
    unsigned hits{}, parses{}, voiceDepth{};
    double binderMs{}, voiceMs{}, voiceStart{};
};

#if defined(__ANDROID__)
XRSCRIPTENGINE_API void prepareNext(lua_State* L, Progress& progress);
XRSCRIPTENGINE_API Stats*& active();
struct SpawnScope
{
    Stats*& slot;
    Stats* previous;
    explicit SpawnScope(Stats* stats) : slot(active()), previous(slot) { slot = stats; }
    ~SpawnScope()
    {
        if (slot)
            slot->voiceDepth = 0; // A script error can bypass its closing marker.
        slot = previous;
    }
    SpawnScope(const SpawnScope&) = delete;
    SpawnScope& operator=(const SpawnScope&) = delete;
};
#endif

namespace detail
{
inline unsigned char anchor;
inline bool pushTable(lua_State* L, bool create)
{
    lua_pushlightuserdata(L, &anchor);
    lua_rawget(L, LUA_REGISTRYINDEX);
    if (lua_istable(L, -1))
        return true;
    lua_pop(L, 1);
    if (!create)
        return false;
    lua_createtable(L, 0, count);
    lua_pushlightuserdata(L, &anchor);
    lua_pushvalue(L, -2);
    lua_rawset(L, LUA_REGISTRYINDEX);
    return true;
}
inline bool matches(lua_State* L, int slot, const char* text, std::size_t length)
{
    lua_rawgeti(L, -1, slot);
    std::size_t bytes{};
    const char* old = lua_type(L, -1) == LUA_TSTRING ? lua_tolstring(L, -1, &bytes) : nullptr;
    const bool match = old && bytes == length && !std::memcmp(old, text, length);
    lua_pop(L, 1);
    return match;
}
}

inline void clear(lua_State* L)
{
    if (!L || !lua_checkstack(L, 2))
        return;
    lua_pushlightuserdata(L, &detail::anchor);
    lua_pushnil(L);
    lua_rawset(L, LUA_REGISTRYINDEX);
}

inline bool unloaded(lua_State* L, const char* name)
{
    if (!L || !name || !*name || !lua_checkstack(L, 8))
        return false;
    lua_pushstring(L, name);
    lua_rawget(L, LUA_GLOBALSINDEX); // Do not invoke XRAY_AutoLoadMetaTable.
    const bool missing = lua_isnil(L, -1);
    lua_pop(L, 1);
    return missing;
}

inline bool prepare(lua_State* L, const char* name, const char* chunk, const char* text, std::size_t size)
{
    if (!chunk || !text || !size || size > moduleLimit || !unloaded(L, name))
        return false;
    const int top = lua_gettop(L);
    if (luaL_loadbuffer(L, text, size, chunk))
    {
        // Match normal syntax errors only if the script is actually requested.
        lua_settop(L, top);
        return false;
    }
    detail::pushTable(L, true);
    lua_pushstring(L, name);
    lua_createtable(L, 3, 0);
    lua_pushstring(L, chunk);
    lua_rawseti(L, -2, 1);
    lua_pushlstring(L, text, size);
    lua_rawseti(L, -2, 2);
    lua_pushvalue(L, top + 1);
    lua_rawseti(L, -2, 3);
    lua_rawset(L, -3);
    lua_settop(L, top);
    return true;
}

// One use only. The caller has already read today's bytes and generated its
// namespace header. Any mismatch takes the original parser and error path.
inline bool consume(lua_State* L, const char* name, const char* chunk, const char* text, std::size_t size)
{
    if (!L || !name || !chunk || !text || !lua_checkstack(L, 8))
        return false;
    const int top = lua_gettop(L);
    if (!detail::pushTable(L, false))
        return false;
    lua_pushstring(L, name);
    lua_rawget(L, -2);
    if (!lua_istable(L, -1))
    {
        lua_settop(L, top);
        return false;
    }
    lua_pushstring(L, name);
    lua_pushnil(L);
    lua_rawset(L, top + 1);
    if (detail::matches(L, 1, chunk, std::strlen(chunk)) && detail::matches(L, 2, text, size))
    {
        lua_rawgeti(L, -1, 3);
        if (lua_isfunction(L, -1) && !lua_iscfunction(L, -1))
        {
            lua_getfenv(L, -1);
            const bool sameGlobals = lua_rawequal(L, -1, LUA_GLOBALSINDEX) != 0;
            lua_pop(L, 1);
            if (sameGlobals)
            {
                lua_replace(L, top + 1);
                lua_settop(L, top + 1);
                return true;
            }
        }
    }
    lua_settop(L, top);
    return false;
}
}
