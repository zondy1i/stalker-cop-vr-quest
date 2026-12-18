#pragma once
#include <luabind/wrapper_base.hpp>
#include <luabind/function.hpp>
#include <luabind/detail/call_member.hpp>
#include <luabind/detail/class_rep.hpp>

namespace copvr {
inline char relcaseNoopDefaultKey;

// Capture the exact native default while registering its C++ class. Keeping a
// registry reference also prevents address reuse after a Lua class mutation.
inline void rememberLuaNoopDefault(lua_State* L, const char* className, const char* name)
{
    lua_getglobal(L, className);
    auto* crep = static_cast<luabind::detail::class_rep*>(lua_touserdata(L, -1));
    crep->get_default_table(L);
    lua_getfield(L, -1, name);
    lua_pushlightuserdata(L, &relcaseNoopDefaultKey);
    lua_pushvalue(L, -2);
    lua_rawset(L, LUA_REGISTRYINDEX);
    lua_pop(L, 3);
}
// For a virtual whose registered native default is known to do nothing.
// Perform the ORIGINAL dynamic lookup every time (including Lua inheritance
// and instance/class replacement), but omit argument conversion and pcall when
// dispatch selects that native default. Lua overrides still run immediately.
template<class... Args>
bool callLuaWithNoopDefault(const luabind::wrap_base& wrapper, const char* name, Args&&... args)
{
    const auto& self = luabind::detail::wrap_access::ref(wrapper);
    lua_State* L = self.state();
    self.get(L);
    assert(!lua_isnil(L, -1));
    luabind::detail::do_call_member_selection(L, name);
    if (lua_isnil(L, -1))
    {
        lua_pop(L, 1);
        throw luabind::unresolved_name("Attempt to call nonexistent function", name);
    }
    // Compare identity, not merely the luabind default-scope tag: scripts may
    // assign another native virtual's (nonempty) default to this method.
    lua_pushlightuserdata(L, &relcaseNoopDefaultKey);
    lua_rawget(L, LUA_REGISTRYINDEX);
    const bool noop = lua_isfunction(L, -1) && lua_rawequal(L, -1, -2);
    lua_pop(L, 1);
    if (noop)
    {
        lua_pop(L, 1);
        return false;
    }
    self.get(L);
    luabind::detail::call_member_impl<void>(L, std::true_type(),
        luabind::meta::index_range<1, sizeof...(Args) + 1>(), std::forward<Args>(args)...);
    return true;
}
}
