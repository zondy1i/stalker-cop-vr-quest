#pragma once
#include <array>
#include <cstdint>
#include <cstring>

namespace copvr
{
struct SpotPreparationKey
{
    // Position, direction, right, range, virtual size, cone, RGB. Compare bits:
    // close lights, signed zero and tiny rotations must never alias.
    std::array<float, 15> values{};
    std::uint32_t type{};
    bool operator==(const SpotPreparationKey& other) const
    {
        return type == other.type &&
            std::memcmp(values.data(), other.values.data(), sizeof(values)) == 0;
    }
};

struct SpotPreparationStatistics
{
    bool enabled{};
    std::uint64_t attempts{}, hits{};
    void record(bool hit)
    {
        if (enabled)
        {
            ++attempts;
            hits += hit;
        }
    }
};
inline SpotPreparationStatistics spotPreparationStatistics;

// Own this cache with the light, not with a raw pointer map. It contains only
// camera-independent preparation. SSA, adaptive size/hysteresis, atlas layout,
// caster visibility, animation and draw submission are deliberately not cached.
template <typename Matrix>
struct SpotLightPreparation
{
    SpotPreparationKey key;
    Matrix view{}, project{}, combine{};
    float intensityFactor{}, rangeFactor{}, coneFactor{};
    bool valid{};

    bool matches(const SpotPreparationKey& input) const
    {
        const bool hit = valid && key == input;
        spotPreparationStatistics.record(hit);
        return hit;
    }
    void store(const SpotPreparationKey& input, const Matrix& viewInput,
        const Matrix& projectInput, const Matrix& combineInput,
        float intensityInput, float rangeInput, float coneInput)
    {
        key = input;
        view = viewInput;
        project = projectInput;
        combine = combineInput;
        intensityFactor = intensityInput;
        rangeFactor = rangeInput;
        coneFactor = coneInput;
        valid = true;
    }
};
}
