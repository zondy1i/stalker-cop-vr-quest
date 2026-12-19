#pragma once
#include "vr_profile.hpp"
#include "xrEngine/Engine.h"

namespace copvr {
struct SpawnProfileContext {
    uint64_t sequence=0;
    uint16_t id=uint16_t(-1),parent=uint16_t(-1);
    std::string section;
};
// Both context and writer are owned by xrEngine, also in DLL builds.
ENGINE_API SpawnProfileContext& spawnProfileContext();
class SpawnProfileTrace {
    FILE* file_=nullptr;
    std::mutex mutex_;
    std::atomic<uint64_t> sequence_{0};
    bool initialized_=false;
    unsigned rows_=0;
    double lastFlush_=0.;
public:
    ~SpawnProfileTrace() { if(file_)std::fclose(file_); }
    bool enabled() {
        if(!profileMayRecord())return false;
        const char* dir=std::getenv("COPVR_PROFILE_DIR");
        if(!dir||!*dir)return false;
#if defined(_WIN32)
        if(!std::strstr(GetCommandLineA(),"-copvr_profile"))return false;
#endif
        const std::lock_guard<std::mutex> lock(mutex_);
        if(!initialized_) {
            file_=std::fopen((std::string(dir)+"/spawn_resources.csv").c_str(),"wb");
            if(file_) {
                std::setvbuf(file_,nullptr,_IOFBF,256*1024);
                std::fprintf(file_,"frame,spawn_sequence,id,parent,section,stage,resource,outcome,bytes,start_qpc_ms,duration_ms\n");
                std::fflush(file_);
            }
            initialized_=true;
        }
        return file_!=nullptr;
    }
    uint64_t nextSequence() { return ++sequence_; }
    void flushIfDue() {
        if(!profileMayRecord()||!std::getenv("COPVR_PROFILE_DIR"))return;
        const std::lock_guard<std::mutex> lock(mutex_);
        const double now=profileClockMs();
        if(file_&&now-lastFlush_>=1000.) { std::fflush(file_);lastFlush_=now; }
    }
    void record(uint64_t frame,const SpawnProfileContext& owner,const char* stage,const char* resource,
        const char* outcome,uint64_t bytes,double start,double duration) {
        const std::lock_guard<std::mutex> lock(mutex_);
        if(!file_)return;
        std::fprintf(file_,"%llu,%llu,%u,%u,",static_cast<unsigned long long>(frame),
            static_cast<unsigned long long>(owner.sequence),unsigned(owner.id),unsigned(owner.parent));
        profileCsvCell(file_,owner.section.c_str());std::fputc(',',file_);
        profileCsvCell(file_,stage);std::fputc(',',file_);
        profileCsvCell(file_,resource);std::fputc(',',file_);
        profileCsvCell(file_,outcome);
        std::fprintf(file_,",%llu,%.6f,%.6f\n",static_cast<unsigned long long>(bytes),start,duration);
        ++rows_;
        if(duration>=100.||(rows_%128==0&&start-lastFlush_>=1000.)) {
            std::fflush(file_);lastFlush_=start;
        }
    }
};
ENGINE_API SpawnProfileTrace& spawnProfileTrace();

// Inclusive spans: nested stage durations must never be added together.
class ResourceProfileSpan {
    SpawnProfileTrace* trace_=nullptr;
    SpawnProfileContext owner_;
    uint64_t frame_=0,bytes_=0;
    std::string stage_,resource_,outcome_;
    double start_=0.;
public:
    ResourceProfileSpan(const char* stage,const char* resource,uint64_t frame,uint64_t bytes=0) {
        auto& trace=spawnProfileTrace();
        if(!trace.enabled())return;
        trace_=&trace;owner_=spawnProfileContext();frame_=frame;bytes_=bytes;
        stage_=stage?stage:"";resource_=resource?resource:"";start_=profileClockMs();
    }
    void bytes(uint64_t value) { if(trace_)bytes_=value; }
    void outcome(const char* value) { if(trace_)outcome_=value?value:""; }
    ~ResourceProfileSpan() {
        if(trace_)trace_->record(frame_,owner_,stage_.c_str(),resource_.c_str(),outcome_.c_str(),
            bytes_,start_,profileClockMs()-start_);
    }
    ResourceProfileSpan(const ResourceProfileSpan&)=delete;
    ResourceProfileSpan& operator=(const ResourceProfileSpan&)=delete;
};
class SpawnOperationScope {
    bool enabled_=false;
    SpawnProfileContext previous_;
    uint64_t frame_=0;
    double start_=0.;
public:
    SpawnOperationScope(uint64_t frame,uint16_t id,uint16_t parent,const char* section) {
        auto& trace=spawnProfileTrace();
        if(!trace.enabled())return;
        enabled_=true;previous_=spawnProfileContext();
        auto& current=spawnProfileContext();
        current.sequence=trace.nextSequence();current.id=id;current.parent=parent;
        current.section=section?section:"";frame_=frame;start_=profileClockMs();
    }
    ~SpawnOperationScope() {
        if(!enabled_)return;
        const double duration=profileClockMs()-start_;
        spawnProfileTrace().record(frame_,spawnProfileContext(),"spawn.total","","",0,start_,duration);
        spawnProfileContext()=previous_;
    }
    SpawnOperationScope(const SpawnOperationScope&)=delete;
    SpawnOperationScope& operator=(const SpawnOperationScope&)=delete;
};
}
