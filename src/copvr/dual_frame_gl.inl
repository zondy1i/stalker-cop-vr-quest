// Included by gl_submit_thread.cpp. All transitions except execute() are
// producer-only. There is exactly one outstanding OpenXR composition.
extern "C" int copvr_seal_xr(void*,void*,int);
extern "C" void copvr_run_sealed_xr();
extern "C" int copvr_retire_xr();
namespace copvr::glsubmit::dual {
struct Completion {
    double start{},done{},cpu{};
};
struct Submission {
    unsigned frame{},block{};
    bool light{},ahead{},armed{},trial{},pending{},validated{},checking{},failed{};
    unsigned checks{},storage{};
    double queued{};
    Completion completion;
};
static Submission state;
static PerfABBlocks blocks;
static void disable(const char* reason){
    if(!state.failed)profileEvent("validation","dual_disabled",reason);
    state.failed=true;
}
static void sampleCost(bool submitted){
    if(!state.trial || !profileDetailedFrame(state.frame))return;
    char msg[196];
    std::snprintf(msg,sizeof msg,"frame=%u block=%u enabled=%u fault=%u validation=%u sealed=%u ahead=%u light=%u",
        state.frame,state.block,unsigned(state.armed),unsigned(state.failed),
        unsigned(state.checking),unsigned(submitted),unsigned(state.ahead),unsigned(state.light));
    profileEvent("optimization","dual_cost",msg);
}
static bool left(void* texture,bool eligible){
    if(!state.armed || !eligible || !recording() || foreignCaller.load() ||
        !resolve(texture,0,state.storage))return false;
    if(state.checking){
        originalLeft.clear();
        copvr_gl_submit_invoke(+[](void*){
            if(!readLayer(state.storage,0,originalLeft))originalLeft.clear();
        },nullptr);
        if(originalLeft.empty()){disable("left readback failed");return false;}
    }
    queue->flush();
    // CPU time is attributed to the pair on the second row, once retired.
    workerCpuMs=0;
    return true;
}
static bool validate(void* texture){
    unsigned storage{};
    if(!resolve(texture,1,storage)||storage!=state.storage)return false;
    if(!state.checking)return true;
    struct Comparison {
        size_t changed{},stereo{};
        bool ok{};
    } cmp;
    copvr_gl_submit_invoke(+[](void* ptr){
        auto& c=*static_cast<Comparison*>(ptr);
        std::vector<unsigned char> after,right;
        if(!readLayer(state.storage,0,after)||!readLayer(state.storage,1,right)||
            after.empty()||after.size()!=originalLeft.size()||after.size()!=right.size())return;
        for(size_t i=0;i<after.size();++i){
            c.changed+=after[i]!=originalLeft[i];
            c.stereo+=after[i]!=right[i];
        }
        c.ok=c.changed==0 && c.stereo>0;
    },&cmp);
    const bool pass=state.validated && cmp.ok;
    char msg[196];
    std::snprintf(msg,sizeof msg,"frame=%u groups=1 draws=1 passed=%u changed=%zu stereo=%zu bytes=%zu",
        state.frame,unsigned(pass),cmp.changed,cmp.stereo,originalLeft.size());
    profileEvent("validation","dual_check",msg);
    originalLeft.clear();
    if(pass)++state.checks;
    return pass;
}
static void execute(const void*){
    // No Device, camera, scene, UI, GL shadow state or borrowed CPU data here.
    Completion result;
    result.start=clockMs();
    copvr_run_sealed_xr();
    result.done=clockMs();
    result.cpu=threadCpuMs()-workerCpuBegin;
    state.completion=result; // published by the following stop()/sync
}
}
// Render-graph toggle for a paired stereo submission. Both test arms use
// exactly the same ahead queue, xrWaitFrame worker and simulation schedule.
extern "C" int copvr_light_resolve_mode(unsigned frame){
    const auto& d=copvr::glsubmit::dual::state;
    if(!d.armed || !d.light || d.failed || d.frame!=frame)return 0;
    if(!d.trial)return 3;
    return d.block<4 ? 2 : 1;
}
extern "C" void copvr_dual_plan(unsigned frame,int eligible){
    using namespace copvr::glsubmit;
    auto& d=dual::state;
    if(d.pending)std::terminate();
    static const bool compare=std::strstr(Core.Params,"-copvr_dual_frame_ab") &&
        std::getenv("COPVR_PROFILE_DIR") && std::strstr(Core.Params,"-copvr_joint_static_validate");
    static const bool play=std::strstr(Core.Params,"-copvr_dual_frame") &&
        !std::strstr(Core.Params,"-copvr_dual_frame_ab") &&
        !std::strstr(Core.Params,"-copvr_joint_static_validate") &&
        std::strstr(Core.Params,"-copvr_joint_static_tree");
    static const bool requested=(play || compare) &&
        std::strstr(Core.Params,"-copvr_thread_submit") &&
        std::strstr(Core.Params,"-copvr_stereo_views") &&
        !std::strstr(Core.Params,"-copvr_frame_pipeline") &&
        !std::strstr(Core.Params,"-copvr_thread_submit_ab") &&
        !std::strstr(Core.Params,"-copvr_compact_stream") &&
        !std::strstr(Core.Params,"-copvr_batch_");
    static const bool pipeline=std::strstr(Core.Params,"-copvr_ahead") &&
        (!std::strstr(Core.Params,"-copvr_ahead_ab")||compare);
    static const bool light=compare && pipeline &&
        std::strstr(Core.Params,"-copvr_light_resolve_ab") &&
        !std::strstr(Core.Params,"-copvr_ahead_ab") &&
        !std::strstr(Core.Params,"-copvr_render_suite");
    d.ahead=d.light=false;
    d.trial=requested && eligible && compare;
    d.checking=d.validated=d.armed=false;
    if(!d.trial){
        d.armed=play && requested && eligible && !d.failed;
        d.ahead=d.armed && pipeline;
        static const bool playLighting=std::strstr(Core.Params,"-copvr_light_resolve") &&
            !std::strstr(Core.Params,"-copvr_light_resolve_ab") &&
            !std::strstr(Core.Params,"-copvr_render_suite");
        d.light=d.ahead && playLighting;
        d.frame=frame;
        return;
    }
    d.frame=frame;
    const bool switched=dual::blocks.update(clockMs()/2.);
    d.block=unsigned(dual::blocks.block());
    if(switched){
        char msg[128];
        std::snprintf(msg,sizeof msg,"frame=%u block=%u control=%u block_ms=16000",
            frame,d.block,unsigned(dual::blocks.control()));
        copvr::profileEvent("optimization","dual_block",msg);
    }
    if(d.block>=4 && d.checks!=3)dual::disable("missing stereo reference frames");
    const bool candidate=d.block<4 || !dual::blocks.control();
    d.armed=!d.failed && (pipeline || candidate);
    d.ahead=d.armed && pipeline && (light || candidate);
    d.light=d.ahead && light && candidate;
    if(!d.armed)dual::sampleCost(false);
}
extern "C" int copvr_dual_submit(void* left,void* right){
    using namespace copvr::glsubmit;
    auto& d=dual::state;
    if(!d.armed || d.failed || !recording() || currentEye!=1 ||
        d.frame!=currentFrame || d.pending)return 0;
    if(foreignCaller.load() || !dual::validate(right) || !copvr_seal_xr(left,right,int(d.ahead))){
        dual::disable("rejected stereo handoff");
        dual::sampleCost(false);
        return 0;
    }
    // Recording for game resources can continue after this marker. All
    // destruction commands must remain behind the copies in the same FIFO.
    d.pending=true;
    d.queued=clockMs();
    queue->command(d.frame,dual::execute);
    queue->flush();
    dual::sampleCost(true);
    return 1;
}
extern "C" int copvr_dual_retire(){
    using namespace copvr::glsubmit;
    auto& d=dual::state;
    if(!d.pending)return 0;
    const double join=clockMs();
    stop();
    const double returned=clockMs();
    const int ok=copvr_retire_xr();
    d.pending=false;
    workerCpuMs=d.completion.cpu;
    reportSubmittedEye();
    if(!d.trial){
        if(ok!=1){dual::disable("OpenXR submission failed");return -1;}
        return 1;
    }
    char msg[320];std::snprintf(msg,sizeof msg,
        "frame=%u block=%u queued_ms=%.6f start_ms=%.6f done_ms=%.6f join_ms=%.6f return_ms=%.6f cpu_ms=%.6f ok=%u",
        d.frame,d.block,d.queued,d.completion.start,d.completion.done,join,returned,
        d.completion.cpu,unsigned(ok==1));
    copvr::profileEvent("optimization","dual_retire",msg);
    if(ok!=1){dual::disable("OpenXR submission failed");return -1;}
    return 1;
}
