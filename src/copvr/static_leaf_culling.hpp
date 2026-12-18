#pragma once
#include <cstdint>

namespace copvr
{
struct StaticLeafCounters
{
    std::uint64_t calls{}, markedLeaves{}, skips{}, sideEffectGuards{};
    std::uint64_t frustumChecks{}, homCalls{}, diagnosticRechecks{}, verifiedHomCallsSaved{};
};
// GLES explicitly disables parallel calculate/draw in CRender::Calculate:
// these traversals run on the owning EGL thread. Avoid an emulated-TLS lookup
// for every static node on older Android API targets. Scope restores nesting.
inline StaticLeafCounters* activeStaticLeafCounters{};
}
