#pragma once
#include "interaction.hpp"
#include "physical_posture.hpp"
#include <algorithm>

namespace copvr {
inline float roomYaw(Quaternion q) {
    const auto f=rotate(q,{0,0,-1});
    if(f.x*f.x+f.z*f.z<.01f) {
        const auto right=rotate(q,{1,0,0});
        return std::atan2(-right.z,right.x);
    }
    return std::atan2(-f.x,-f.z);
}
// xrPollEvent may run before xrWaitFrame. Consume only changes that the
// predicted pose samples already include, even after losing focus.
class LocalRecenters {
    std::vector<std::int64_t> pending;
    std::int64_t applied=0;
    bool haveApplied=false;
public:
    void schedule(std::int64_t time) {
        if(haveApplied && time<=applied) return;
        auto it=std::lower_bound(pending.begin(),pending.end(),time);
        if(it==pending.end() || *it!=time) pending.insert(it,time);
    }
    bool due(std::int64_t time) const { return !pending.empty() && pending.front()<=time; }
    std::optional<std::int64_t> consume(std::int64_t time,bool valid) {
        if(!valid || !due(time)) return {};
        const auto first=pending.front();
        const auto end=std::upper_bound(pending.begin(),pending.end(),time);
        applied=*(end-1);
        haveApplied=true;
        pending.erase(pending.begin(),end);
        return first;
    }
};

// Keep the gaze from BEFORE the first change, even if xrPollEvent arrives
// after several poses already use the new LOCAL basis. Values exclude the
// game camera's independent stick yaw, which remains in the engine.
class LookHistory {
    struct Sample {
        std::int64_t time{};
        float gaze{};
        std::optional<float> stage;
    };
    std::array<Sample,32> history{};
    unsigned next=0,count=0;
public:
    void record(std::int64_t time,float gaze,std::optional<float> stage) {
        history[next]={time,gaze,stage};
        next=(next+1)%history.size();
        if(count<history.size()) ++count;
    }
    float before(std::int64_t change,std::int64_t now,std::optional<float> stage) const {
        if(!count) return 0.f;
        const Sample* prior=nullptr;
        for(unsigned i=1;i<=count;++i) {
            prior=&history[(next+history.size()-i)%history.size()];
            if(prior->time<change) break;
        }
        // The STAGE sample can carry real head motion over the frame
        // boundary. A reset of STAGE itself must never turn the player.
        if(stage && prior->stage && now>=prior->time && now-prior->time<=100000000) {
            const float delta=std::remainder(*stage-*prior->stage,6.28318530718f);
            if(std::abs(delta)<.25f) return prior->gaze+delta;
        }
        return prior->gaze;
    }
};

struct RoomCalibration {
    Vec3 origin{};
    Quaternion inverseYaw{};
    float standingEyeHeight=1.65f;
    bool floorValid=false;
};

inline RoomCalibration centerRoom(const Frame& input,bool system,float gaze) {
    RoomCalibration room;
    // The full current pose becomes neutral, even when physically seated.
    room.origin=input.head.position;
    const float mapping=(system ? gaze : 0.f)-roomYaw(input.head.orientation);
    room.inverseYaw={0,std::sin(mapping*.5f),0,std::cos(mapping*.5f)};
    if(!system && input.floorValid) {
        room.standingEyeHeight=input.floorEyeHeight;
        room.floorValid=true;
    }
    return room;
}
}
