#pragma once
#include <cstring>
#include <string>

namespace copvr::r8 {
// The producer can already be encoding the following stereo pair when
// xrEndFrame completes. Both sides key off the immutable frame number.
enum class Mode { off, play, trial };
inline bool has(const char* args, const char* flag)
{
    if (!args || !flag || !*flag) return false;
    const auto len = std::strlen(flag);
    for (auto p = args; (p = std::strstr(p, flag)); p += len)
        if ((p == args || p[-1] == ' ' || p[-1] == '\t') &&
            (!p[len] || p[len] == ' ' || p[len] == '\t')) return true;
    return false;
}
// Lightweight timing leaves COPVR_PROFILE_DIR unset. Check the actual
// app-data alias loaded from the temporary fsltx, not a tracing option.
inline bool isolatedRoot(const char* root)
{
    if (!root || !*root) return false;
    std::string path(root);
    for (auto& ch : path) if (ch == '\\') ch = '/';
    if (path.back() != '/') path += '/';
    constexpr char prefix[] = "/_copvr_benchmarks/";
    const auto at = path.find(prefix);
    if (at == std::string::npos || path.find("/../") != std::string::npos ||
        path.find("/./") != std::string::npos || path.front() != '/') return false;
    const auto session = at + sizeof(prefix) - 1;
    const auto end = path.find('/', session);
    return end != std::string::npos && end > session && path.compare(end, std::string::npos, "/userdata/") == 0;
}
inline Mode selectMode(const char* args, bool isolated)
{
    if (has(args, "-copvr_r8_off")) return Mode::off;
    if (isolated && has(args, "-copvr_r8_ab") && has(args, "-copvr_pace_stats"))
        return Mode::trial;
    return Mode::play;
}
inline constexpr unsigned start = 768, blocks = 12, length = 168, settle = 8;
inline constexpr unsigned finish = start + length * blocks;
inline constexpr bool measuring(unsigned frame) { return frame >= start && frame < finish; }
inline constexpr unsigned block(unsigned frame) { return (frame - start) / length; }
inline constexpr bool use(Mode mode, unsigned frame)
{
    if (mode != Mode::trial) return mode == Mode::play;
    if (frame < start) return frame >= start / 2; // Warm both programs before ABBA.
    if (frame >= finish) return true;
    constexpr char order[] = "ABBA" "BAAB" "ABBA";
    static_assert(sizeof(order) == blocks + 1);
    return order[block(frame)] == 'B';
}
extern "C" int copvr_r8_mode();
inline Mode mode() { return static_cast<Mode>(copvr_r8_mode()); }
inline bool comparing() { return mode() == Mode::trial; }
inline bool enabled(unsigned frame) { return use(mode(), frame); }
} // namespace copvr::r8
