#pragma once
#include <cmath>

namespace copvr {
// Measured between the rendered object and its original socket, in metres.
// A stationary hand must never reattach an object just because time elapsed.
class ReturnZone {
    bool outsideLastSample = false;
    bool cleared = false;
public:
    bool update(float distance) {
        if (!std::isfinite(distance) || distance < 0.f) {
            *this = {};
            return false;
        }
        if (!cleared) {
            const bool outside = distance >= .08f;
            cleared = outside && outsideLastSample;
            outsideLastSample = outside;
            return false;
        }
        return distance <= .045f;
    }
};
}
