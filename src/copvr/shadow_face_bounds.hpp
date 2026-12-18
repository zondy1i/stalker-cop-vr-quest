#pragma once
#include <cstring>

namespace copvr
{
// Reuse only the world AABB of the immutable OMNIPART volume mesh. A new eye or
// optic still performs its own frustum test against this exact same box.
template <typename Matrix, typename Box>
class ShadowFaceBounds
{
    Matrix transform{};
    float range{};
    Box bounds{};
    bool valid{};
public:
    template <typename Calculate>
    const Box& get(const Matrix& currentTransform, float currentRange, Calculate&& calculate, bool& hit)
    {
        hit = valid && std::memcmp(&transform, &currentTransform, sizeof(Matrix)) == 0 &&
            std::memcmp(&range, &currentRange, sizeof(float)) == 0;
        if (!hit)
        {
            bounds = calculate();
            transform = currentTransform;
            range = currentRange;
            valid = true;
        }
        return bounds;
    }
};
}
