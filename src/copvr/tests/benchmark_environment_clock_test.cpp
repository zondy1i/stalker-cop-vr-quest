#include "../benchmark_environment_clock.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>

int main() {
    copvr_game::BenchmarkEnvironmentClock clock;
    int levelA=0,levelB=0;
    float visual=123.f,rate=12.f;
    assert(!clock.sample(&levelA,100.f,visual,rate)&&visual==123.f&&rate==12.f);
    clock.set(&levelA,7200.f,0.f,100.f);
    assert(!clock.sample(&levelB,110.f,visual,rate)&&visual==123.f&&rate==12.f);
    assert(clock.sample(&levelA,110.f,visual,rate)&&visual==7200.f&&rate==0.f);
    assert(clock.sample(&levelA,10000.f,visual,rate)&&visual==7200.f);
    clock.clear(&levelB);assert(clock.active);
    // Paused gameplay time leaves the temporary story-effect clock unchanged.
    clock.set(&levelA,86390.f,12.f,100.f);
    assert(clock.sample(&levelA,100.f,visual,rate)&&visual==86390.f&&rate==12.f);
    assert(clock.sample(&levelA,102.f,visual,rate)&&std::fabs(visual-14.f)<.0001f);
    assert(clock.sample(&levelA,100.f,visual,rate)&&visual==86390.f);
    clock.clear(&levelA);visual=456.f;rate=10.f;
    assert(!clock.sample(&levelA,200.f,visual,rate)&&visual==456.f&&rate==10.f);
    std::puts("PASS: inactive/foreign-level bypass, frozen benchmark time, midnight wrap, paused gameplay clock, explicit restore");
}
