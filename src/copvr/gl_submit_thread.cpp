// Experimental same-eye GL producer/consumer path. Disabled unless requested.
#ifndef COPVR_GL_SUBMIT_TEST
#include "Layers/xrRenderPC_GL/stdafx.h"
#include "Layers/xrRenderGL/glHW.h"
#endif
#include "gl_submit_api.hpp"
#include "dual_frame_api.hpp"
#include "gl_submit_queue.hpp"
#include "tree_upload.hpp"
#include "vertex_array_cache.hpp"
#include "stereo_batch.hpp"
#ifndef COPVR_GL_SUBMIT_TEST
#include "vr_profile.hpp"
#include "perf_ab_experiment.hpp"
#endif
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <ctime>

#if defined(XR_PLATFORM_ANDROID) || defined(COPVR_GL_SUBMIT_TEST)
#include <pthread.h>
#ifndef COPVR_GL_SUBMIT_TEST
#include <android/log.h>
#endif
namespace copvr::glsubmit {
inline thread_local bool consumer{};
static thread_local unsigned invokeDepth{};
static std::atomic<bool> active{};
static Queue* queue{};
static std::thread::id producer;
static std::atomic<unsigned long long> asynchronous{},synchronous{},copiedBytes{};
static std::atomic<bool> foreignCaller{};
static double handoffMs{};
static double workerCpuBegin{},workerCpuMs{},eyeBegin{};
static unsigned currentFrame{},currentEye{},currentBlock{};
static bool selected{},sample{};
static bool streamTrial{},compact{},ahead{};
static unsigned long long recorded{},payloadBytes{};
static float eyePosition[3]{},eyeDirection[3]{};
static unsigned vaoChecks{};
static double threadCpuMs(){timespec t{};clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);return double(t.tv_sec)*1000.+double(t.tv_nsec)*.000001;}
static double clockMs(){return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();}
static bool recording(){return active.load(std::memory_order_acquire)&&!consumer;}
static bool queueInvalidate{};
static unsigned invalidations{};
#ifndef COPVR_GL_SUBMIT_TEST
static bool measureSync{};
// Producer only. Exclude start()'s ordinary handoff and any commands from
// the following simulation frame while the previous pair is still in flight.
struct SyncDelay {
    bool enabled{};
    unsigned frame{}, eye{}, calls{}, checks{}, pname{};
    double totalMs{}, longestMs{};
    const char* caller{};
};
static SyncDelay eyeDelay{}, pendingDelay{};
static unsigned lastDelayFrame{};
static void finishSyncDelay(){
    if(eyeDelay.enabled){
        eyeDelay.enabled=false;
        if(eyeDelay.totalMs>=5. && eyeDelay.totalMs>pendingDelay.totalMs){
            eyeDelay.checks=vaoChecks;
            pendingDelay=eyeDelay;
        }
    }
    // Defer until the GL owner has returned the context. At most one
    // Android log line per 36 frames. No file writes or GL calls here.
    if(pendingDelay.calls && !recording()){
        const auto& d=pendingDelay;
        if(!lastDelayFrame || d.frame-lastDelayFrame>=36){
            lastDelayFrame=d.frame;
            __android_log_print(ANDROID_LOG_INFO,"OpenXRay",
                "* CoPVR XR_SYNC frame=%u eye=%u calls=%u totalMs=%.3f longestMs=%.3f call=%s vao=%u pname=0x%x",
                d.frame,d.eye,d.calls,d.totalMs,d.longestMs,d.caller,d.checks,d.pname);
        }
        pendingDelay={};
    }
}
#endif
template<class F> static void sync(F&& fn,const char* caller=__builtin_FUNCTION(),unsigned pname=0){
    ++synchronous;
#ifndef COPVR_GL_SUBMIT_TEST
    if(std::this_thread::get_id()==producer &&
       (measureSync || (eyeDelay.enabled && currentFrame==Device.dwFrame))){
        const auto start=clockMs();
        queue->sync(std::forward<F>(fn));
        const double elapsed=clockMs()-start;
        if(!measureSync){
            ++eyeDelay.calls;
            eyeDelay.totalMs+=elapsed;
            if(elapsed>eyeDelay.longestMs){
                eyeDelay.longestMs=elapsed;
                eyeDelay.caller=caller;
                eyeDelay.pname=pname;
            }
            return;
        }
        char msg[196];
        std::snprintf(msg,sizeof msg,"frame=%u eye=%u call=%s wait_ms=%.6f",currentFrame,currentEye,caller,elapsed);
        profileEvent("diagnostic","batch_wait",msg);
        return;
    }
#endif
    queue->sync(std::forward<F>(fn));
}
template<class P> static void emit(const P& p,void(*fn)(const void*),const void* data=nullptr,size_t bytes=0){// Only the producer emits owned packets. Foreign callers take sync().
    if(compact||ahead){++recorded;payloadBytes+=bytes;}
    else{++asynchronous;copiedBytes+=bytes;}
    queue->command(p,fn,data,bytes);}

// VBO/EBO offsets are values, not caller-owned pointer payloads. Validate each
// newly encountered VAO on the GL owner and synchronously execute client draws.
struct Vao {GLuint elements{};bool clientArrays{};unsigned enabled{};};
static vertexarrays::ValidatedArrays<Vao> vaos;
static GLuint vao{},arrayBuffer{};
static void install();
static void restore();
static void validateVao();
static void enableAttribute(GLuint index){
    if(vaos.count(vao)&&(index>=32||!(vaos[vao].enabled&(1u<<index))))
        vaos.erase(vao);
}
static void forgetBuffers(GLsizei n,const GLuint* buffers);
static void deleteArrayNames(GLsizei n,const GLuint* names);
static void forgetVertexArrays(GLsizei n,const GLuint* arrays){
    if(n<=0||!arrays)return;
    for(GLsizei i=0;i<n;++i){
        if(!arrays[i])continue;
        vaos.erase(arrays[i]);
        if(vao==arrays[i])vao=0;
    }
}
#include "gl_submit_generated.inc"
#include "gl_submit_resources.inl"
#include "stereo_batch_gl.inl"
#include "batch_probe.inl"

// ES 3.2 section 5.1.2: only containers bound at deletion have their
// attachments detached. Other VAOs retain their object references, even if
// a later glGenBuffers recycles the integer. Inspect the *actual* binding
// on the GL owner, within the already synchronous delete. No additional
// producer/worker round trip. Foreign callers still force a complete flush.
static void forgetBuffers(GLsizei n,const GLuint* buffers){
    if(n<=0||!buffers)return;
    GLint bound{},array{};
    native_glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&bound);
    native_glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&array);
    vao=GLuint(bound);
    arrayBuffer=GLuint(array);
    vaos.erase(vao);
    if(vao)vaos.erase(0);
    for(GLsizei i=0;i<n;++i)
        if(arrayBuffer==buffers[i])arrayBuffer=0;
}

static Vao inspectVao(){
    Vao v;
    GLint n{};native_glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING,&n);v.elements=n;
    native_glGetIntegerv(GL_MAX_VERTEX_ATTRIBS,&n);
    for(GLint i=0;i<n;++i){
        GLint on{},buffer{};
        native_glGetVertexAttribiv(i,GL_VERTEX_ATTRIB_ARRAY_ENABLED,&on);
        if(on){
            if(i<32)v.enabled|=1u<<i;
            native_glGetVertexAttribiv(i,GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING,&buffer);
            if(!buffer)v.clientArrays=true;
        }
    }
    return v;
}
static void validateVao(){
    if(vaos.count(vao))return;
    ++vaoChecks;
    Vao v;
    sync([&]{v=inspectVao();});
    vaos.emplace(vao,v);
}
static void readBindings(){
    GLint n{};
    native_glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&n);vao=GLuint(n);
    native_glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&n);arrayBuffer=GLuint(n);
}
static bool migrate(bool toWorker){
#ifdef COPVR_GL_SUBMIT_TEST
    return copvrTestContext(toWorker);
#else
    using namespace xray::render::render_gl;
    return SDL_GL_MakeCurrent(toWorker?HW.m_window:nullptr,toWorker?HW.m_context:nullptr)==0;
#endif
}
static bool frameStream{};
#ifdef COPVR_GL_SUBMIT_TEST
static bool requestResources{};
#endif
static bool start(){
    if(active.load())return true;
    if(!queue){queue=new Queue;install();}
    queue->setFrameMode(frameStream);
    queue->setCompact(compact);queue->setStreaming(ahead);recorded=payloadBytes=0;
    producer=std::this_thread::get_id();
    if(!migrate(false))return false;
#ifndef COPVR_GL_SUBMIT_TEST
    static const bool requestResources=std::strstr(Core.Params,"-copvr_queue_resources")!=nullptr;
#endif
    queueResources=requestResources && frameStream && ahead;
    vaoChecks=0;
    bool okay{},replaced{};const double t=clockMs();
    queue->sync([&]{consumer=true;pthread_setname_np(pthread_self(),"CoPVR GL submit");okay=migrate(true);
#ifndef COPVR_GL_SUBMIT_TEST
        if(okay)traceGL::begin();
#endif
        workerCpuBegin=threadCpuMs();
        if(okay && (queueResources || resourceContext)){
            replaced=checkResourceContext();
            if(!resourceContext)queueResources=false;
        }
        if(okay && queueResources){
            // The producer has already yielded the context. Fold its binding
            // snapshot, including a cold VAO, into this same handoff.
            readBindings();
            if(!vaos.count(vao)){++vaoChecks;vaos.emplace(vao,inspectVao());}
            arrayReserve.refill();
        }
    });
    if(!okay){migrate(true);return false;}
#if !defined(COPVR_GL_SUBMIT_TEST) || defined(COPVR_GL_TEST_ARRAYS)
    if(replaced)copvr_gl_forget_static_arrays();
#endif
    // Publish only after initialization. A first foreign call must see the
    // migrated owner and its fault marker must survive until retirement.
    asynchronous=0;synchronous=0;copiedBytes=0;foreignCaller=false;
    active.store(true,std::memory_order_release);
    // Engine VAOs persist across eyes/frames. Dispatch wrappers invalidate
    // cached descriptions whenever native control/loading code mutates them.
    // OpenXR uses blits (no VAO changes); ImGui creates/deletes its private VAO.
    if(!queueResources){
        sync([]{readBindings();});
        validateVao();
    }
    handoffMs=clockMs()-t;return true;
}
static void stop(){
    if(!active.load())return;
    const double t=clockMs();
    // Final synchronous packet drains every earlier command before context
    // release. OpenXR and ImGui regain the same context on the calling thread.
    queue->sync([]{workerCpuMs=threadCpuMs()-workerCpuBegin;
#ifndef COPVR_GL_SUBMIT_TEST
        traceGL::end();
#endif
        if(!migrate(false))std::terminate();});active.store(false);
    if(!migrate(true))std::terminate();
    if(compact||ahead){asynchronous=recorded;copiedBytes=payloadBytes;}
    if(foreignCaller.load())vaos.clear();
    handoffMs+=clockMs()-t;
}
}
extern "C" unsigned long long copvr_gl_submit_count()
{
    using namespace copvr::glsubmit;
    return (compact||ahead) ? recorded : asynchronous.load(std::memory_order_relaxed);
}
#ifndef COPVR_GL_SUBMIT_TEST
void copvr::treeupload::submit(const Batch& batch){
    using namespace copvr::glsubmit;
    if(!recording() || std::this_thread::get_id()!=producer){
        // The GL dispatch wrappers also serialize unexpected foreign calls.
        batch.apply(glUniformMatrix4x3fv,glUniform4fv,glUniform2fv);
        return;
    }
    // Same command stream as the draw. Do not flush the block after a tree.
    emit(batch,[](const void* data){
        static_cast<const Batch*>(data)->apply(native_glUniformMatrix4x3fv,native_glUniform4fv,native_glUniform2fv);
    });
}
#endif
extern "C" int copvr_gl_submit_virtual_context(){return copvr::glsubmit::recording()&&std::this_thread::get_id()==copvr::glsubmit::producer;}
extern "C" int copvr_gl_submit_static_arrays_enabled(){
    return copvr::glsubmit::canSubmitResources();
}
extern "C" unsigned copvr_gl_submit_static_array(const copvr::glsubmit::StaticArray* description){
    using namespace copvr::glsubmit;
    return description && canSubmitResources() ? submitStaticArray(*description) : 0;
}
extern "C" int copvr_gl_submit_watch_rgba(unsigned texture,unsigned width,unsigned height,const void* pixels){
    using namespace copvr::glsubmit;
    return canSubmitResources() && submitWatch(texture,width,height,pixels);
}
extern "C" unsigned copvr_gl_submit_watch_sync(unsigned texture,unsigned width,unsigned height,const void* pixels){
    using namespace copvr::glsubmit;
    if(!pixels || !width || !height || width>0x7fffffffu || height>0x7fffffffu)return 0;
    const WatchUpdate d{texture,GLsizei(width),GLsizei(height),pixels};
    if(!recording())return transferWatch(d);
    GLuint result{};
    sync([&]{result=transferWatch(d);});
    return result;
}
extern "C" int copvr_watch_begin_write(){
    using namespace copvr::glsubmit;
    if(!readingWatch.load(std::memory_order_acquire))return 1;
    // The normal XR retirement barrier is enough. An early rewrite must
    // publish a still partial queue block and wait for its read to finish.
    if(!recording() || std::this_thread::get_id()!=producer)return 0;
    sync([]{});
    return !readingWatch.load(std::memory_order_acquire);
}
extern "C" void copvr_gl_submit_invoke(void(*fn)(void*),void* data){
    using namespace copvr::glsubmit;
    const auto call=[&]{++invokeDepth;fn(data);--invokeDepth;};
    if(recording())sync(call);else call();
}
extern "C" void copvr_gl_submit_delete_private_vertex_arrays(int n,const unsigned* ids){
    using namespace copvr::glsubmit;
    if(n<=0||!ids)return;
    // A worker invocation blocks the producer, so its metadata cannot race.
    // Never use this API for engine VAOs or from an asynchronous worker packet.
    if(active.load()&&((consumer&&!invokeDepth)||(!consumer&&std::this_thread::get_id()!=producer)))std::terminate();
    forgetVertexArrays(n,ids);
    const auto remove=[&]{if(native_glDeleteVertexArrays)deleteArrayNames(n,ids);else glDeleteVertexArrays(n,ids);};
    if(recording())sync(remove);else remove();
}
extern "C" void copvr_gl_submit_command(void(*fn)(const void*),const void* data,unsigned bytes){
    using namespace copvr::glsubmit;
    if(!fn||(!data&&bytes))std::terminate();
    if(!recording()){fn(data);return;}
    if(std::this_thread::get_id()!=producer){foreignCaller=true;sync([&]{fn(data);});return;}
    if(bytes>Queue::maxPayload){sync([&]{fn(data);});return;}
    struct P{void(*fn)(const void*);};const P command{fn};
    emit(command,[](const void* p){const auto& command=*static_cast<const P*>(p);command.fn(Queue::payload<P>(p));},data,bytes);
    queue->flush();
}
extern "C" void copvr_gl_submit_delete_private_buffers(int n,const unsigned* ids){
    using namespace copvr::glsubmit;
    if(n<=0||!ids)return;
    if(active.load()&&((consumer&&!invokeDepth)||(!consumer&&std::this_thread::get_id()!=producer)))std::terminate();
    // All private VAOs referencing these names must already have been deleted.
    // No other VAO description is invalidated by retiring a private batch.
    for(int i=0;i<n;++i)if(arrayBuffer==ids[i])arrayBuffer=0;
    const auto remove=[&]{if(native_glDeleteBuffers)native_glDeleteBuffers(n,ids);else glDeleteBuffers(n,ids);};
    if(recording())sync(remove);else remove();
}
extern "C" void copvr_gl_submit_shutdown(){
#ifndef COPVR_GL_SUBMIT_TEST
    copvr_dual_retire();
#endif
    using namespace copvr::glsubmit;
    stop();
    if(queue){
        const bool sameContext=resourceContext && currentGLContext()==resourceContext;
#if !defined(COPVR_GL_SUBMIT_TEST) || defined(COPVR_GL_TEST_ARRAYS)
        if(resourceContext && !sameContext)copvr_gl_forget_static_arrays();
#endif
        arrayReserve.release(sameContext);
        resourceContext=nullptr;
        restore();delete queue;queue=nullptr;
    }
    vaos.clear();resourceCounts={};queueResources=false;
}
static void reportSubmittedEye(){
    using namespace copvr::glsubmit;
#ifndef COPVR_GL_SUBMIT_TEST
    finishSyncDelay();
    if(queueResources && !recording() && (resourceCounts.created || resourceCounts.uploads || resourceCounts.exhausted)){
        static unsigned lastResources{};
        if(!lastResources || currentFrame-lastResources>=180){
            __android_log_print(ANDROID_LOG_INFO,"OpenXRay",
                "* CoPVR queued resources: frame=%u vaos=%u oled=%u reserveMiss=%u",
                currentFrame,resourceCounts.created,resourceCounts.uploads,resourceCounts.exhausted);
            lastResources=currentFrame;
            resourceCounts={};
        }
    }
    if(sample){
        if(streamTrial&&currentEye==0&&copvr::profileDetailedFrame(currentFrame)){
            char msg[160];std::snprintf(msg,sizeof msg,"frame=%u enabled=%u faulted=%u draws=%llu",
                currentFrame,unsigned(compact),unsigned(foreignCaller.load()),compact?recorded:0ull);
            copvr::profileEvent("optimization","compact_stream_submission",msg);
        }
        static FILE* file=[]()->FILE*{const char* dir=std::getenv("COPVR_PROFILE_DIR");if(!dir)return nullptr;
            auto* f=std::fopen((std::string(dir)+"/gl_submit.csv").c_str(),"wb");if(f){std::setvbuf(f,nullptr,_IOFBF,128*1024);std::fprintf(f,"frame,eye,block,enabled,async_calls,sync_calls,copied_bytes,handoff_ms,eye_wall_ms,worker_cpu_ms,foreign_caller,vao_checks,pos_x,pos_y,pos_z,dir_x,dir_y,dir_z\n");}return f;}();
        if(file){std::fprintf(file,"%u,%u,%u,%d,%llu,%llu,%llu,%.6f,%.6f,%.6f,%d,%u,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g\n",currentFrame,currentEye,currentBlock,selected,
            asynchronous.load(),synchronous.load(),copiedBytes.load(),handoffMs,clockMs()-eyeBegin,workerCpuMs,int(foreignCaller.load()),vaoChecks,
            eyePosition[0],eyePosition[1],eyePosition[2],eyeDirection[0],eyeDirection[1],eyeDirection[2]);
            if(currentFrame%60==0)std::fflush(file);}
        sample=false;
    }
#endif
}
extern "C" void copvr_gl_submit_end(){
    copvr::glsubmit::stop();
    reportSubmittedEye();
}
#ifndef COPVR_GL_SUBMIT_TEST
#include "dual_frame_gl.inl"
extern "C" void copvr_batch_stage(const char* name,int open){copvr::glsubmit::traceGL::stage(name,open);}
extern "C" int copvr_batch_wants_left(){return (copvr::glsubmit::dual::state.armed||copvr::glsubmit::trialOn)&&copvr_gl_submit_virtual_context();}
extern "C" int copvr_batch_between(void* left,int eligible){
    using namespace copvr::glsubmit;
    if(dual::state.armed){
        if(!dual::left(left,eligible!=0))return 0;
    }else if(!betweenEyes(left,eligible!=0))return 0;
    if(ahead){asynchronous=recorded;copiedBytes=payloadBytes;recorded=payloadBytes=0;}
    reportSubmittedEye();
    return 1;
}
extern "C" void copvr_batch_validation(unsigned frame,int passed){
    using namespace copvr::glsubmit;
    if(frame==currentFrame&&dual::state.armed){
        dual::state.checking=true;
        dual::state.validated=passed!=0;
    }
    if(frame==currentFrame&&trialOn){
        checking=true;
        validated=passed!=0;
    }
}
extern "C" void copvr_batch_finish(void* right){copvr::glsubmit::finishTrial(right);}
#endif
extern "C" int copvr_gl_submit_begin(unsigned frame,int eye){
    using namespace copvr::glsubmit;
#ifndef COPVR_GL_SUBMIT_TEST
    static const bool enabled=std::strstr(Core.Params,"-copvr_thread_submit")!=nullptr;
    if(!enabled)return 0;
    static const bool ab=std::strstr(Core.Params,"-copvr_thread_submit_ab")!=nullptr;
    static const double first=clockMs();
    currentBlock=unsigned((clockMs()-first)/16000.);
    selected=!ab||currentBlock%4==1||currentBlock%4==2;
    currentFrame=frame;currentEye=eye;eyeBegin=clockMs();sample=true;
    eyePosition[0]=Device.vCameraPosition.x;eyePosition[1]=Device.vCameraPosition.y;eyePosition[2]=Device.vCameraPosition.z;
    eyeDirection[0]=Device.vCameraDirection.x;eyeDirection[1]=Device.vCameraDirection.y;eyeDirection[2]=Device.vCameraDirection.z;
    asynchronous=0;synchronous=0;copiedBytes=0;handoffMs=workerCpuMs=0;if(!active.load())foreignCaller=false;vaoChecks=0;
    if(!selected)return 0;
    if(eye==0){
        selectTrial(frame);
        frameStream=dual::state.armed;
        ahead=frameStream&&dual::state.ahead;
        static const bool trial=std::strstr(Core.Params,"-copvr_compact_stream")!=nullptr;
        static const bool alternate=std::strstr(Core.Params,"-copvr_compact_stream_ab")!=nullptr;
        streamTrial=trial;compact=trial;
        if(alternate){
            static copvr::PerfABBlocks blocks;
            if(blocks.update(copvr::profileClockMs()/2.)){
                char msg[160];std::snprintf(msg,sizeof msg,"frame=%u block=%llu control=%u block_ms=16000",frame,
                    static_cast<unsigned long long>(blocks.block()),unsigned(blocks.control()));
                copvr::profileEvent("optimization","compact_stream_ab_block",msg);
            }
            compact=!blocks.control();
        }
    }
#endif
#ifdef COPVR_GL_SUBMIT_TEST
    (void)frame;(void)eye;return start()?1:0;
#else
    const bool started=start();
    static const bool watch=std::strstr(Core.Params,"-copvr_pace_stats")!=nullptr;
    if(started && watch && !measureSync){
        eyeDelay={};
        eyeDelay.enabled=true;
        eyeDelay.frame=frame;
        eyeDelay.eye=unsigned(eye);
    }
    return started?1:0;
#endif
}
#endif
