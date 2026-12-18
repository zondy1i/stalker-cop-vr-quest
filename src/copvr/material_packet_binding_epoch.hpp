#pragma once
#include <cstdint>
namespace copvr::materialpacket {
// Render-producer state: native fallback can clear a stale array RT binding
// even though its current pass only samples 2D textures.
inline std::uint64_t arrayCleanupEpoch{};
}
