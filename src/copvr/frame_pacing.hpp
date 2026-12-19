#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace copvr {
// Monotonic wall-clock boundaries for one submission. These are elapsed
// intervals, not a split of GPU time. The GL consumer may overlap recording.
struct PacingTimeline {
    double entered{},begun{},sealed{},consumer{},present{};
    bool asynchronous{};
};
struct PacingBreakdown {
    double pre{},begin{},draw{},queue{},resolve{},end{};
    bool valid{},asynchronous{};
    static PacingBreakdown measure(double previous,double now,PacingTimeline t){
        if(!t.asynchronous)t.sealed=t.consumer=t.present;
        if(!(previous<=t.entered && t.entered<=t.begun && t.begun<=t.sealed &&
             t.sealed<=t.consumer && t.consumer<=t.present && t.present<=now))return {};
        return {t.entered-previous,t.begun-t.entered,t.sealed-t.begun,t.consumer-t.sealed,
            t.present-t.consumer,now-t.present,true,t.asynchronous};
    }
};
struct PacingStats {
    unsigned intervals{},over35{},over50{},predictedGaps{},warpPairs{},skipFlags{},directPairs{},lastFrame{};
    double hz{},target{},fps{},p95{},p99{},peak{};
    unsigned peakFrame{};
    PacingBreakdown slow{};
};

// Elapsed time between completed xrEndFrame calls, not render time or
// compositor FPS. Predicted display times are an independent cadence check.
class FramePacing {
public:
    static constexpr unsigned window=180;
private:
    std::array<double,window> intervals{};
    PacingStats stats{};
    double previous{},sum{};
    std::int64_t predicted{};
    bool warp{};
    template<class Report> void publish(Report report){
        if(stats.intervals){
            const auto n=stats.intervals;
            std::sort(intervals.begin(),intervals.begin()+n);
            stats.p95=intervals[(n*95+99)/100-1];
            stats.p99=intervals[(n*99+99)/100-1];
            stats.peak=intervals[n-1];
            stats.fps=1000.*n/sum;
            report(stats);
        }
        stats={};sum=0.;
    }
public:
    template<class Report> void pause(Report report){
        // Keep short combat segments, and even an isolated long stall.
        if(stats.intervals>=30 || stats.over50)publish(report);
        stats={};sum=previous=0.;predicted=0;
    }
    template<class Report> void submit(unsigned id,double endMs,std::int64_t displayNs,
        double hz,bool wantsWarp,bool paired,bool skip,bool direct,Report report,PacingTimeline timing={}){
        if(!(hz>0.) || !std::isfinite(hz) || !std::isfinite(endMs) || endMs<=0.){
            pause(report);return;
        }
        if(previous && (id!=stats.lastFrame+1 || endMs<=previous || warp!=wantsWarp ||
                        std::abs(stats.hz-hz)>.1))pause(report);
        if(previous){
            const auto duration=endMs-previous;
            if(duration>stats.peak){
                stats.peak=duration;
                stats.peakFrame=id;
                stats.slow=PacingBreakdown::measure(previous,endMs,timing);
            }
            sum+=duration;
            intervals[stats.intervals++]=duration;
            stats.over35+=duration>35.;
            stats.over50+=duration>50.;
            stats.warpPairs+=paired;
            stats.skipFlags+=paired && skip;
            stats.directPairs+=direct;
            if(predicted>0 && displayNs>predicted)
                stats.predictedGaps+=double(displayNs-predicted)*hz>(wantsWarp?2.5e9:1.5e9);
        }
        warp=wantsWarp;previous=endMs;predicted=displayNs;
        stats.hz=hz;stats.target=hz/(warp?2.:1.);stats.lastFrame=id;
        if(stats.intervals==window){
            publish(report);
            // Preserve the boundary. The next interval starts at this frame.
            stats.hz=hz;stats.target=hz/(warp?2.:1.);stats.lastFrame=id;
        }
    }
};
} // namespace copvr
