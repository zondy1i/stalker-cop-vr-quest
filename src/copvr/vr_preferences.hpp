#pragma once
#include <atomic>

namespace copvr {
enum Preference : unsigned {
    LeftHanded = 1u,
    MirrorEquipment = 2u,
    MirrorWeapons = 4u,
    AutoReturn = 8u,
    MagazineReach = 16u
};

// Quest links the XR bridge and xrGame into libmain. Publish console
// changes as one snapshot for the input thread.
inline std::atomic<unsigned> preferenceBits{AutoReturn | MagazineReach};
inline bool preference(Preference flag) {
    return (preferenceBits.load(std::memory_order_relaxed) & flag) != 0;
}
inline bool leftHandedEnabled() { return preference(LeftHanded); }
inline bool mirrorEquipmentEnabled() { return preference(MirrorEquipment); }
inline bool mirrorWeaponsEnabled() { return preference(MirrorWeapons); }
inline bool autoReturnEnabled() { return preference(AutoReturn); }
inline int dominantHand() { return leftHandedEnabled() ? 0 : 1; }
inline int offHand() { return 1 - dominantHand(); }
}
