#pragma once
#if defined(_WIN32)
#include <windows.h>
#endif
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <string>
#include <mutex>
#include <atomic>

namespace copvr {
// Android sets its launch environment after loading libmain. Do not cache
// a negative probe from a global constructor. Refresh on each engine frame,
// so disabled CPU spans skip their per-object environment lookups.
#if defined(__ANDROID__) || defined(COPVR_PROFILE_GATE_TEST)
inline std::atomic<bool> profileFrameDisabled{false};
inline bool profileMayRecord() { return !profileFrameDisabled.load(std::memory_order_relaxed); }
#else
inline bool profileMayRecord() { return true; }
#endif
inline double profileClockMs() {
#if defined(_WIN32)
    LARGE_INTEGER t,f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f);
    return double(t.QuadPart)*1000.0/double(f.QuadPart);
#else
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double, std::milli>(clock::now().time_since_epoch()).count();
#endif
}
class ProfileTrace {
    mutable FILE* file_{};
    mutable std::atomic<bool> initialized_{false};
    std::string component_;
    unsigned rows_{};
    double lastFlushMs_{};
    mutable std::mutex mutex_;
    bool open() const {
        if(!profileMayRecord())return false;
        if(initialized_.load(std::memory_order_acquire))return file_!=nullptr;
        // Android sets this AFTER loading libmain.so. Global constructors must
        // not permanently disable tracing before Activity.getArguments runs.
        const char* dir=std::getenv("COPVR_PROFILE_DIR");
        if(!dir||!dir[0])return false;
#if defined(_WIN32)
        if(!std::strstr(GetCommandLineA(),"-copvr_profile"))return false;
#endif
        const std::lock_guard<std::mutex> lock(mutex_);
        if(!initialized_.load(std::memory_order_relaxed)) {
            const std::string path=std::string(dir)+"/"+component_+".csv";
            file_=std::fopen(path.c_str(),"wb");
            if(file_) {
                std::setvbuf(file_,nullptr,_IOFBF,256*1024);
                std::fprintf(file_,"frame,stage,start_qpc_ms,duration_ms\n");
                std::fflush(file_);
            }
            initialized_.store(true,std::memory_order_release);
        }
        return file_!=nullptr;
    }
public:
    explicit ProfileTrace(const char* component):component_(component) {}
    ~ProfileTrace(){if(file_)std::fclose(file_);}
    bool enabled() const{return open();}
    void record(const char* stage,uint64_t frame,double start,double duration) {
        if(!open())return;
        const std::lock_guard<std::mutex> lock(mutex_);
        std::fprintf(file_,"%llu,%s,%.6f,%.6f\n",static_cast<unsigned long long>(frame),stage,start,duration);
        if(++rows_%128==0&&start-lastFlushMs_>=1000.) { std::fflush(file_);lastFlushMs_=start; }
    }
};
class ProfileSpan {
    ProfileTrace* trace_; const char* stage_; uint64_t frame_; double start_{};
public:
    ProfileSpan(ProfileTrace& trace,const char* stage,uint64_t frame):trace_(trace.enabled()?&trace:nullptr),stage_(stage),frame_(frame) {
        if(trace_)start_=profileClockMs();
    }
    ~ProfileSpan(){if(trace_)trace_->record(stage_,frame_,start_,profileClockMs()-start_);}
};

inline unsigned profileDetailStride() {
    static const unsigned value=[] {
        const char* text=std::getenv("COPVR_PROFILE_GPU_DETAIL_STRIDE");
        const unsigned n=text?static_cast<unsigned>(std::strtoul(text,nullptr,10)):30u;
        return n>=1&&n<=600?n:30u;
    }();
    return value;
}
inline bool profileDetailedFrame(uint64_t frame) { return frame%profileDetailStride()==0; }
inline void profileCsvCell(FILE* file,const char* value) {
    std::fputc('"',file);
    for(const char* p=value?value:"";*p;++p) {
        if(*p=='"')std::fputc('"',file);
        std::fputc(*p=='\n'||*p=='\r'?' ':*p,file);
    }
    std::fputc('"',file);
}
class ProfileSession {
    std::mutex mutex_;
    FILE* events_{};FILE* frames_{};
    std::string phase_="idle";
    uint64_t frame_{};
    double start_{},previous_{},interval_{};
    unsigned calls_{},polygons_{},states_{},views_{};
    bool focused_{},rendered_{};
    const char* mode_="loading";
    bool open() {
        if(events_&&frames_)return true;
        const char* dir=std::getenv("COPVR_PROFILE_DIR");if(!dir||!dir[0])return false;
        if(!events_) {
            events_=std::fopen((std::string(dir)+"/events.csv").c_str(),"wb");
            if(events_) { std::setvbuf(events_,nullptr,_IOFBF,64*1024);std::fprintf(events_,"monotonic_ms,category,name,detail\n");std::fflush(events_); }
        }
        if(!frames_) {
            frames_=std::fopen((std::string(dir)+"/frames.csv").c_str(),"wb");
            if(frames_) { std::setvbuf(frames_,nullptr,_IOFBF,128*1024);std::fprintf(frames_,"frame,bridge_frame,monotonic_ms,dt_ms,cpu_frame_ms,mode,focused,rendered,draw_calls,polygons,states,views,phase,gpu_detail\n");std::fflush(frames_); }
        }
        return events_&&frames_;
    }
public:
    ~ProfileSession() { if(events_)std::fclose(events_);if(frames_)std::fclose(frames_); }
    void event(const char* category,const char* name,const char* detail) {
        const std::lock_guard<std::mutex> lock(mutex_);if(!open())return;
        if(category&&name&&std::strcmp(category,"benchmark")==0)phase_=name;
        std::fprintf(events_,"%.6f,",profileClockMs());profileCsvCell(events_,category);std::fputc(',',events_);
        profileCsvCell(events_,name);std::fputc(',',events_);profileCsvCell(events_,detail);std::fputc('\n',events_);std::fflush(events_);
    }
    void begin(uint64_t frame) {
        const char* directory=std::getenv("COPVR_PROFILE_DIR");
#if defined(__ANDROID__) || defined(COPVR_PROFILE_GATE_TEST)
        profileFrameDisabled.store(!directory || !*directory,std::memory_order_relaxed);
#endif
        if(!directory || !*directory)return;
        const std::lock_guard<std::mutex> lock(mutex_);if(!open())return;
        frame_=frame;start_=profileClockMs();interval_=previous_?start_-previous_:0.;previous_=start_;
        calls_=polygons_=states_=views_=0;focused_=rendered_=false;mode_="loading";
    }
    void state(const char* mode,bool focused,bool rendered) {
        if(!profileMayRecord()||!std::getenv("COPVR_PROFILE_DIR"))return;
        const std::lock_guard<std::mutex> lock(mutex_);mode_=mode;focused_=focused;rendered_=rendered;
    }
    void counters(unsigned calls,unsigned polygons,unsigned states) {
        if(!profileMayRecord()||!std::getenv("COPVR_PROFILE_DIR"))return;
        const std::lock_guard<std::mutex> lock(mutex_);calls_+=calls;polygons_+=polygons;states_+=states;++views_;
    }
    void end() {
        if(!profileMayRecord()||!std::getenv("COPVR_PROFILE_DIR"))return;
        const std::lock_guard<std::mutex> lock(mutex_);if(!frames_||!frame_)return;
        std::fprintf(frames_,"%llu,%llu,%.6f,%.6f,%.6f,%s,%u,%u,%u,%u,%u,%u,%s,%u\n",
            static_cast<unsigned long long>(frame_),static_cast<unsigned long long>(frame_),start_,interval_,profileClockMs()-start_,
            mode_,unsigned(focused_),unsigned(rendered_),calls_,polygons_,states_,views_,phase_.c_str(),unsigned(profileDetailedFrame(frame_)));
        if(frame_%60==0)std::fflush(frames_);
    }
};
inline ProfileSession& profileSession() { static ProfileSession value;return value; }
inline void profileEvent(const char* category,const char* name,const char* detail="") { profileSession().event(category,name,detail); }
}
