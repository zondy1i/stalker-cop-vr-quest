#include "copvr/equipment_layout.hpp"
#include <cassert>

namespace {
struct Mount {
    int surface;
    float height, angle, clearance;
};
struct Suit {
    bool evalChestFrame(float height, float angle, float clearance, Mount& out) const {
        out = {2, height, angle, clearance};
        return true;
    }
    bool evalWaistFrame(float angle, float height, float clearance, Mount& out) const {
        out = {3, height, angle, clearance};
        return true;
    }
    bool evalThighFrame(int leg, float height, float angle, float clearance, Mount& out) const {
        out = {leg, height, angle, clearance};
        return true;
    }
};
}

int main() {
    using namespace copvr_game;
    constexpr EquipmentLayout original{false}, reflected{true};
    const Suit suit;
    for (int slot = 0; slot < BeltCount; ++slot) {
        Mount a{}, b{};
        assert(original.mount(suit, slot, a));
        assert(reflected.mount(suit, slot, b));
        assert(a.angle != 0 && a.angle == -b.angle);
        assert(a.height == b.height && a.clearance == b.clearance);
        if (slot == BeltHolster) {
            assert(a.surface == 1 && b.surface == 0 && b.angle < 0);
        } else if (slot == BeltBinocular) {
            assert(a.surface == 0 && b.surface == 1 && b.angle > 0);
        } else {
            assert(a.surface >= 2 && a.surface == b.surface);
        }
        // Positions and hits use the same conversion in opposite directions.
        assert(reflected.lateral(b.angle) == a.angle);
    }
    Mount unused{};
    assert(!original.mount(suit, -1, unused));
    assert(!reflected.mount(suit, BeltCount, unused));
}
