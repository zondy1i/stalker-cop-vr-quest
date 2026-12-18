#include "copvr/detail_visibility.hpp"
#include <cassert>
#include <cstdio>

int main()
{
    copvr::DetailVisibility visibility;
    int level = 0, otherLevel = 0;
    // Periphery is outside the optical frustum but visible to the headset.
    bool periphery = false;
    int builds = 0;
    const auto install = [&](unsigned frame, int view) {
        const bool optics = view >= 2;
        if (visibility.needsUpdate(&level, frame, optics)) {
            ++builds;
            periphery = !optics;
        }
        assert(periphery == !optics);
    };
    install(0, 0);
    install(0, 1);
    assert(builds == 1);
    install(1, 2);
    install(1, 3);
    install(1, 0);
    install(1, 1);
    install(1, 0); // multiview re-install
    install(1, 1);
    assert(builds == 3);
    install(2, 3); // one lens only
    install(2, 0);
    install(2, 1);
    assert(builds == 5);
    install(3, 0);
    install(3, 2);
    install(3, 1); // returning to a pair needs its list rebuilt
    assert(builds == 8);
    assert(visibility.needsUpdate(&otherLevel, 3, false));
    std::puts("PASS: main and lens grass visibility, stereo reuse, interrupted passes, level switch");
}
