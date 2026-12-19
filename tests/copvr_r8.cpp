#include "copvr/r8_measure.hpp"
#include <cassert>
#include <limits>
#include <string>
#include <vector>

using namespace copvr::r8;
struct Stats { double cpuMs, gpuMs, gpuLoad, dropped, warpMode; };
int main()
{
    const char* both = "-copvr_pace_stats -copvr_r8_ab";
    assert(!isolatedRoot(nullptr) && !isolatedRoot("") && !isolatedRoot("/sdcard/game/_userdara/"));
    assert(isolatedRoot("/storage/emulated/0/stalker_cop/_copvr_benchmarks/r8-8732956e616a/userdata/"));
    assert(isolatedRoot("/sdcard/game\\_copvr_benchmarks\\test\\userdata"));
    assert(!isolatedRoot("/sdcard/game/_copvr_benchmarks/../userdata"));
    assert(!isolatedRoot("/sdcard/game/_copvr_benchmarks//userdata"));
    assert(!isolatedRoot("/sdcard/game/_copvr_benchmarks/r8-1/userdata/../logs"));
    assert(!isolatedRoot("/sdcard/game/_copvr_benchmarks/r8-2/userdata/savedgames"));
    assert(!isolatedRoot("relative/_copvr_benchmarks/run/userdata"));
    assert(selectMode(nullptr, true) == Mode::play);
    assert(selectMode("-copvr_r8_ab", true) == Mode::play);
    assert(selectMode(both, false) == Mode::play);
    assert(selectMode(both, true) == Mode::trial);
    assert(selectMode("-copvr_r8_ab2 -copvr_pace_stats", true) == Mode::play);
    assert(selectMode("-copvr_r8_ab\t-copvr_pace_stats -copvr_r8_off", true) == Mode::off);
    assert(!measuring(0) && !measuring(start - 1) && measuring(start) && measuring(finish - 1) && !measuring(finish));
    unsigned balance[2]{}, order[2]{};
    for (unsigned i = 0; i < finish + 100; ++i) {
        assert(use(Mode::play, i) && !use(Mode::off, i));
        if (measuring(i)) {
            const unsigned b = block(i);
            assert(b < blocks && use(Mode::trial, i) == ("ABBABAABABBA"[b] == 'B'));
            ++balance[use(Mode::trial,i)];
            order[use(Mode::trial,i)] += i;
        }
    }
    assert(balance[0] == balance[1] && order[0] == order[1] && balance[1] == 1008);
    assert(use(Mode::trial,finish) && use(Mode::trial,~0u));
    Measure test;
    std::vector<std::string> lines;
    auto log = [&](const char* s){ lines.emplace_back(s); };
    auto stats = []{ return Stats{11., 18., 95., 1000., 0.}; };
    float eye[16]{};
    eye[10] = 1.f;
    auto put = [&](unsigned id, double time){
        test.submit(id, time, 72., eye, true, false, stats, log);
    };
    for (unsigned i = 0; i <= finish + 10; ++i) {
        eye[12] = i * .0001f;
        put(i, 1000. + i * 22.226 + (i >= start + 9 ? 55. : 0.));
    }
    assert(lines.size() == blocks*4);
    assert(lines.front().find("frame=809 block=0 arm=A n=42 hz=72.00 direct=42 warp=0") != std::string::npos);
    assert(lines.front().find(",77226,") != std::string::npos);
    assert(lines.back().find("frame=2783 block=11 arm=A") != std::string::npos);
    lines.clear();
    test.reset();
    for(unsigned i=start-1;i<start+length;++i) {
        if(i==start+48) continue;
        if(i==start+85) test.reset();
        put(i,i==start+7 ? std::numeric_limits<double>::quiet_NaN() : 1.+i*24.);
    }
    assert(lines.size()==1 && lines[0].find("frame=935 block=0 arm=A") != std::string::npos);
}
