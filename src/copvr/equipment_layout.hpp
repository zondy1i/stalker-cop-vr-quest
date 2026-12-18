#pragma once

namespace copvr_game {
enum BeltIndex { BeltKnife,BeltBinocular,BeltDetector,BeltBolt,BeltAmmo,BeltQuick0,BeltQuick1,BeltQuick2,BeltQuick3,BeltGrenade,BeltHolster,BeltCount };

// Mirror in torso space. Keep the inventory and quick-slot IDs stable and
// sample the opposite suit surface so mounts still follow each moving leg.
struct EquipmentLayout {
    bool mirrored;

    constexpr float lateral(float value) const { return mirrored ? -value : value; }
    constexpr int side(int index) const { return mirrored ? 1 - index : index; }
    constexpr int holsterThigh() const { return side(1); }
    constexpr int binocularThigh() const { return side(0); }

    template<class Body, class Frame>
    bool mount(const Body& body, int index, Frame& frame) const {
        switch (index) {
        case BeltDetector:  return body.evalChestFrame(0.32f, lateral(-0.50f), 0.030f, frame);
        case BeltKnife:     return body.evalChestFrame(0.34f, lateral(+0.50f), 0.028f, frame);
        case BeltGrenade:   return body.evalChestFrame(0.24f, lateral(+0.98f), 0.022f, frame);
        case BeltQuick0:    return body.evalChestFrame(-0.02f, lateral(-0.50f), 0.032f, frame);
        case BeltQuick1:    return body.evalChestFrame(-0.02f, lateral(+0.50f), 0.032f, frame);
        case BeltAmmo:      return body.evalWaistFrame(lateral(-0.88f), +0.015f, 0.044f, frame);
        case BeltQuick2:    return body.evalWaistFrame(lateral(-0.28f),  0.000f, 0.038f, frame);
        case BeltQuick3:    return body.evalWaistFrame(lateral(+0.28f),  0.000f, 0.038f, frame);
        case BeltBolt:      return body.evalWaistFrame(lateral(+1.00f), +0.015f, 0.042f, frame);
        case BeltBinocular: return body.evalThighFrame(binocularThigh(), 0.46f, lateral(-1.42f), 0.040f, frame);
        case BeltHolster:   return body.evalThighFrame(holsterThigh(), 0.48f, lateral(+1.46f), 0.034f, frame);
        default: return false;
        }
    }
};
}
