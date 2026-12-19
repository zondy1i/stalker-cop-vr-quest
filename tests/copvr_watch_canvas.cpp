#include "copvr/casio_oled_512.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <random>

using namespace copvr_watch_oled;

int main()
{
    // The alpha cutoff for additive glow is safe under separate and fused
    // products. Verify all 8-bit source and destination pairs at its limit.
    for (unsigned source = 0; source < 256; ++source)
    {
        for (unsigned target = 0; target < 256; ++target)
        {
            const float alpha = 1.f / 256.f;
            assert(uint8_t(float(target) + float(source) * alpha) == target);
            assert(uint8_t(std::fma(float(source), alpha, float(target))) == target);
        }
    }

    static Canvas512 expected, actual;
    static GlassCache cache;
    constexpr size_t bytes = size_t(kSize) * kSize * 4;
    for (int step = 0; step <= 10; ++step)
    {
        expected.clearGlass(step / 10.f);
        actual.clearGlass(step / 10.f, true);
        assert(!std::memcmp(expected.data(), actual.data(), bytes));
    }

    std::mt19937 random(0xb723u);
    WatchState state;
    for (int i = 0; i < 198; ++i)
    {
        if (i % 6 == 0)
        {
            state.litStep = (i / 6) % 11;
            state.hour = random() % 24;
            state.minute = random() % 60;
            state.hasWeapon = random() % 2;
        }
        state.blinkFast = random() % 2;
        state.blinkSlow = random() % 2;
        if (i % 2) state.stamPct = random() % 101;
        if (i % 3) state.hpPct = random() % 101;
        if (i % 4) state.bleeding = random() % 2;
        if (i % 7) state.radPct = random() % 100;
        if (i % 9) state.ammoElapsed = random() % 40;
        if (i % 17 == 0) cache.invalidate();
        expected.render(state);
        actual.render(state, &cache);
        assert(!std::memcmp(expected.data(), actual.data(), bytes));
    }
    std::puts("OLED 11 glass levels and 198 region updates match full RGBA.");
}
