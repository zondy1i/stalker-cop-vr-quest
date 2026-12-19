#pragma once
#include "vr_profile.hpp"
#include "xrEngine/Engine.h"
#include <typeinfo>

namespace copvr {
// One writer owned/exported by xrEngine, including non-static Windows builds.
// Separate inline statics in game/physics DLLs must not truncate the same CSV.
ENGINE_API ProfileTrace& cpuSubsystemTrace();

class GameCpuSpan {
    ProfileTrace* trace_=nullptr;
    const char* stage_;
    uint64_t frame_;
    double start_=0.0;
public:
    GameCpuSpan(const char* stage,uint64_t frame,bool detailed=false):stage_(stage),frame_(frame) {
        if(!profileMayRecord()||(detailed&&!profileDetailedFrame(frame)))return;
        const char* directory=std::getenv("COPVR_PROFILE_DIR");
        if(!directory||!directory[0])return;
        auto& stream=cpuSubsystemTrace();
        if(stream.enabled()) { trace_=&stream;start_=profileClockMs(); }
    }
    ~GameCpuSpan() {
        if(trace_)trace_->record(stage_,frame_,start_,profileClockMs()-start_);
    }
    GameCpuSpan(const GameCpuSpan&)=delete;
    GameCpuSpan& operator=(const GameCpuSpan&)=delete;
};

// Capture the dynamic type BEFORE a callback can unregister/delete its object.
// Type names are bounded and CSV-safe; no object names or string-pool insertions.
// Detailed callback timing is sampled with the existing diagnostic frame mask.
class GameCpuObjectSpan {
    ProfileTrace* trace_=nullptr;
    char stage_[256]; // Filled and terminated before arming trace_.
    uint64_t frame_{};
    double start_=0.;
public:
    template<class Object>
    GameCpuObjectSpan(const char* prefix,const Object& object,uint64_t frame,bool detailed=true):frame_(frame) {
        if(!profileMayRecord()||(detailed&&!profileDetailedFrame(frame)))return;
        const char* directory=std::getenv("COPVR_PROFILE_DIR");
        if(!directory||!directory[0])return;
        auto& stream=cpuSubsystemTrace();
        if(!stream.enabled())return;
        unsigned written=0;
        for(const char* text=prefix;*text&&written+2<sizeof(stage_);++text)stage_[written++]=*text;
        stage_[written++]='.';
        for(const char* text=typeid(object).name();*text&&written+1<sizeof(stage_);++text) {
            const char c=*text;
            stage_[written++]=((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_')?c:'_';
        }
        stage_[written]=0;
        trace_=&stream;start_=profileClockMs();
    }
    ~GameCpuObjectSpan() { if(trace_)trace_->record(stage_,frame_,start_,profileClockMs()-start_); }
    GameCpuObjectSpan(const GameCpuObjectSpan&)=delete;
    GameCpuObjectSpan& operator=(const GameCpuObjectSpan&)=delete;
};
}
