#pragma once
#include "perf_ab_experiment.hpp"
#include "vr_profile.hpp"

namespace copvr::sunbatch
{
// Render thread only. No deferred work is kept alive across frames.
enum class Check { off, candidate, reference };
struct Replay
{
    Check phase{};
    bool markSaved{}, volumeSaved{}, volume{}, cloudSaved{};
    unsigned clearMark{}, marker{};
    float cloud{};
    void accumulator(unsigned& clear, unsigned& light)
    {
        if (phase==Check::candidate && !markSaved)
        {
            clearMark=clear; marker=light; markSaved=true;
        }
        else if (phase==Check::reference && markSaved)
        {
            clear=clearMark; light=marker; markSaved=false;
        }
    }
    void volumetric(bool& flag)
    {
        if (phase==Check::candidate && !volumeSaved) { volume=flag; volumeSaved=true; }
        else if (phase==Check::reference && volumeSaved) { flag=volume; volumeSaved=false; }
    }
    void clouds(float& shift)
    {
        if (phase==Check::candidate && !cloudSaved) { cloud=shift; cloudSaved=true; }
        else if (phase==Check::reference && cloudSaved) { shift=cloud; cloudSaved=false; }
    }
};
inline Replay replay;
inline bool faulted{};
inline unsigned checkCount{}, checkFrame=~0u;
inline bool select(unsigned frame,bool ab)
{
    if (!ab) return true;
    static PerfABBlocks blocks;
    if (blocks.update(profileClockMs()/2.))
    {
        char text[160];
        std::snprintf(text,sizeof text,"frame=%u block=%llu control=%u block_ms=16000",frame,
            static_cast<unsigned long long>(blocks.block()),unsigned(blocks.control()));
        profileEvent("optimization","sun_batch_ab_block",text);
    }
    return !blocks.control();
}
inline void report(unsigned frame,bool enabled,unsigned maps,unsigned reason)
{
    if (!profileDetailedFrame(frame)) return;
    char text[200];
    std::snprintf(text,sizeof text,"frame=%u enabled=%u faulted=%u maps=%u reason=%u switches_saved=%u",
        frame,unsigned(enabled),unsigned(faulted),maps,reason,enabled?4u:0u);
    profileEvent("optimization","sun_batch_submission",text);
}
}
