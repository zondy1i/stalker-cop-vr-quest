#include "recenter.hpp"
#if defined(__ANDROID__)
#include "openxr_gles.hpp"
#include "arch_worker.hpp"
#include "wrist_transfer.hpp"
#include <time.h>
#define COPVR_EXPORT __attribute__((visibility("default")))
#else
#include "openxr_d3d11.hpp"
#define COPVR_EXPORT __declspec(dllexport)
#endif
#include "vr_bridge_api.h"
#include "vr_preferences.hpp"
#include "vr_navigation_mapping.hpp"
#include "ui_ray.hpp"
#include "beam_math.hpp"
#include "ui_aim_filter.hpp"
#include "vr_ui_layout.hpp"
#include <atomic>
#include <deque>
#include "vr_gpu_profile.hpp"
#include "gpu_query_validation.hpp"
#include "multiview_timing.hpp"
#include "input_snapshot_freshness.hpp"
#include "sealed_xr.hpp"
#if defined(__ANDROID__)
#include "temporal_api.hpp"
#include "temporal_gl.hpp"
#include "frame_pacing.hpp"
#include "r8_measure.hpp"
extern "C" void copvr_pacing_event(const char*);
#endif

using namespace copvr;

#if defined(__ANDROID__)
namespace gpu_timing { inline void collect(); }
#endif

namespace {
std::unique_ptr<Host> host;
#if defined(__ANDROID__)
SealedXr sealedXr;
temporal::Pipeline temporalPipe;
thread_local temporal::Frame producing;
FramePacing pacing;
r8::Measure r8Measure;
double sealedEndMs{}; // single writer, published by inputFrameEndMs
PacingTimeline liveTimes{},sealedTimes{};
void reportPacing(const PacingStats& s){
    const auto sample=host && host->running && host->focused && s.intervals==FramePacing::window
        ? host->runtimeMetrics.snapshot(host->session) : RuntimeMetrics::Snapshot{};
    const auto& d=s.slow;
    char line[768];
    std::snprintf(line,sizeof line,
        "XR_PACE frame=%u n=%u hz=%.2f target=%.2f submitFPS=%.2f p95=%.2f p99=%.2f max=%.2f "
        "over35=%u over50=%u predictedGaps=%u warpPairs=%u skipFlags=%u directPairs=%u fused=%u "
        "sampleCPU=%.2f sampleGPU=%.2f sampleLoad=%.1f dropCount=%.0f warpMode=%.0f "
        "peakFrame=%u peakValid=%u peakAsync=%u peakPre=%.3f peakBegin=%.3f peakDraw=%.3f "
        "peakQueue=%.3f peakResolve=%.3f peakEnd=%.3f",
        s.lastFrame,s.intervals,s.hz,s.target,s.fps,s.p95,s.p99,s.peak,s.over35,s.over50,
        s.predictedGaps,s.warpPairs,s.skipFlags,s.directPairs,unsigned(temporalPipe.fused),
        sample.cpuMs,sample.gpuMs,sample.gpuLoad,sample.dropped,sample.warpMode,
        s.peakFrame,unsigned(d.valid),unsigned(d.asynchronous),d.pre,d.begin,d.draw,d.queue,d.resolve,d.end);
    copvr_pacing_event(line);
    xrLog(line);
}
void recordPacing(const temporal::Frame& f,const FrameLayers& out,bool submitted,double endMs,PacingTimeline times){
    if(!submitted || !host->focused || !f.active || f.cameras!=3 || f.sources!=3){
        r8Measure.reset();
        pacing.pause(reportPacing);
        return;
    }
    const bool paired=out.projection[0].next==&out.warp[0] && out.projection[1].next==&out.warp[1];
    if(r8::comparing()){
        r8Measure.submit(f.id,endMs,host->displayHz,f.camera[0].inverse,
            temporalPipe.direct && temporalPipe.delivered==3 && temporalPipe.fused,f.warp || paired,
            []{return host->runtimeMetrics.snapshot(host->session);},
            [](const char* line){copvr_pacing_event(line);xrLog(line);});
    }
    pacing.submit(f.id,endMs,f.time,host->displayHz,f.warp,paired,f.skipWarp,
        temporalPipe.direct && temporalPipe.delivered==3,reportPacing,times);
}
// The only speculative work is pacing. No views, actions, GL calls or
// application state are touched by this worker. At most one wait in flight.
struct NextWait {
    std::unique_ptr<arch::Worker> thread;
    PFN_xrWaitFrame wait{};
    XrSession session{};
    XrFrameState frame{XR_TYPE_FRAME_STATE};
    XrResult status{};
    bool pending{};
    double start{},done{};
    static void execute(void* arg){
        auto& self=*static_cast<NextWait*>(arg);
        XrFrameWaitInfo info{XR_TYPE_FRAME_WAIT_INFO};
        self.start=profileClockMs();
        self.status=self.wait(self.session,&info,&self.frame);
        self.done=profileClockMs();
    }
    void schedule(Host& owner){
        if(pending)std::terminate();
        if(!thread)thread=std::make_unique<arch::Worker>();
        wait=owner.fn<PFN_xrWaitFrame>("xrWaitFrame");
        session=owner.session;
        frame={XR_TYPE_FRAME_STATE};
        pending=true;
        thread->start(execute,this);
    }
    void join(){
        if(pending)thread->finish();
    }
    // Called on the engine thread before xrEndSession or destruction.
    void cancel(){
        if(!pending)return;
        join();
        pending=false;
        if(XR_FAILED(status))return;
        XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
        xr(host->fn<PFN_xrBeginFrame>("xrBeginFrame")(session,&begin),"drain xrBeginFrame");
        XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
        end.displayTime=frame.predictedDisplayTime;
        end.environmentBlendMode=XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        xr(host->fn<PFN_xrEndFrame>("xrEndFrame")(session,&end),"drain xrEndFrame");
    }
};
NextWait nextWait;
#endif
ProfileTrace profile("bridge");
std::unique_ptr<GpuProfile> gpuProfile;
uint64_t profileFrame{};
uint64_t engineProfileFrame{};
std::string lastError;
XrTime predictedTime{}; bool begun{}, render{}, calibrated{};
// Only timestamps are shared with input readers during submission. A zero
// end means the current snapshot is still rendering. Failed/empty frames
// receive no post-submit grace. The application joins before the next begin.
constexpr uint64_t noInputEnd = ~uint64_t{0};
std::atomic<uint64_t> currentInputSampleMs{}, inputFrameEndMs{noInputEnd};
bool menu{}, overlay{}, passiveUI{}, uiCopied{}, panelPlaced{}; XrPosef panelPose{};
std::array<XrView, 2> views;
std::array<bool, 2> copied{};
RoomCalibration room;
const Vec3& origin=room.origin;
const Quaternion& inverseYaw=room.inverseYaw;
LookHistory lookHistory;
uint64_t frames{};
CopVrControls controls{COPVR_CONTROLS_ABI};
CopVrGrips grips{COPVR_GRIP_ABI};
CopVrPointer pointer{COPVR_POINTER_ABI};
int uiPointerOwner = -1;
float uiPointerX = .5f, uiPointerY = .5f;
UiAimFilter uiAimFilter;
CopVrHead head{COPVR_HEAD_ABI};
CopVrHeight height{COPVR_HEIGHT_ABI};
std::atomic<bool> calibrateHeight{false};
CopVrNavigation navigation{COPVR_NAV_ABI};
struct Beam { Pose pose; float length{}; };
std::array<Beam, 2> beams;
bool watchQuadActive{}, watchQuadHasImage{};
XrPosef watchQuadPose{};
float watchQuadW{}, watchQuadH{};
bool pdaPanelActive{}, pdaPoseFiltered{};
uint64_t pdaPanelUpdatedMs{};
XrPosef pdaPanelPose{};
float pdaPanelW{0.255f}, pdaPanelH{0.165f};
float pdaCropU0{0.f}, pdaCropVTop{0.f}, pdaCropU1{1.f}, pdaCropVBot{1.f};
bool pdaPassiveActive{}, pdaPassiveHasImage{};
XrPosef pdaPassivePose{};
float pdaPassiveW{}, pdaPassiveH{};
float pdaPassiveU0{0.f}, pdaPassiveVTop{0.f}, pdaPassiveU1{1.f}, pdaPassiveVBot{1.f};

XrQuaternionf quatFromBasis(Vec3 r, Vec3 u, Vec3 z) {
    auto norm = [](Vec3 v) -> Vec3 {
        float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        return l > 1e-6f ? Vec3{v.x / l, v.y / l, v.z / l} : Vec3{0, 0, 1};
    };
    auto cross = [](Vec3 a, Vec3 b) -> Vec3 {
        return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
    };
    z = norm(z);
    r = norm(cross(u, z));
    u = norm(cross(z, r));
    // 3x3 matrix columns = [r, u, z]
    const float m00 = r.x, m01 = u.x, m02 = z.x;
    const float m10 = r.y, m11 = u.y, m12 = z.y;
    const float m20 = r.z, m21 = u.z, m22 = z.z;
    const float tr = m00 + m11 + m22;
    float qx, qy, qz, qw;
    if (tr > 0.f) {
        float s = std::sqrt(tr + 1.f) * 2.f;
        qw = 0.25f * s;
        qx = (m21 - m12) / s;
        qy = (m02 - m20) / s;
        qz = (m10 - m01) / s;
    } else if (m00 > m11 && m00 > m22) {
        float s = std::sqrt(1.f + m00 - m11 - m22) * 2.f;
        qw = (m21 - m12) / s;
        qx = 0.25f * s;
        qy = (m01 + m10) / s;
        qz = (m02 + m20) / s;
    } else if (m11 > m22) {
        float s = std::sqrt(1.f + m11 - m00 - m22) * 2.f;
        qw = (m02 - m20) / s;
        qx = (m01 + m10) / s;
        qy = 0.25f * s;
        qz = (m12 + m21) / s;
    } else {
        float s = std::sqrt(1.f + m22 - m00 - m11) * 2.f;
        qw = (m10 - m01) / s;
        qx = (m02 + m20) / s;
        qy = (m12 + m21) / s;
        qz = 0.25f * s;
    }
    float ql = std::sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
    if (ql < 1e-6f) return {0.f, 0.f, 0.f, 1.f};
    return {qx / ql, qy / ql, qz / ql, qw / ql};
}

#if defined(__ANDROID__)
// Both transforms below map the same XR reference basis into the X-Ray
// world. Their relative transform is right handed even though each flips Z.
static temporal::Basis appBasis(const temporal::Camera& cam,const XrPosef& raw) {
    auto m=temporal::Basis::read(cam.inverse);
    auto q=raw.orientation;
    auto axis=[&](Vec3 v){
        auto a=to_xray(rotate({-q.x,-q.y,-q.z,q.w},v));
        return m.dir({a.x,a.y,a.z});
    };
    temporal::Basis a{axis({1,0,0}),axis({0,1,0}),axis({0,0,1}),{}};
    a.o=m.o-a.dir({raw.position.x,raw.position.y,raw.position.z});
    return a;
}
static XrPosef xrDelta(const temporal::Frame& f){
    auto vec=[](temporal::V a){return Vec3{a.x,a.y,a.z};};
    const auto& d=f.delta;
    return {quatFromBasis(vec(d.x),vec(d.y),vec(d.z)),{d.o.x,d.o.y,d.o.z}};
}

extern "C" void copvr_temporal_camera(unsigned i,unsigned frame,int eligible,const float* iv,
    const float* view,const float* projection,float n,float farZ,float* jitter){
    if(!host || i>1 || !eligible || !begun || !render || menu || overlay || temporalPipe.disabled ||
       (!host->temporalMode && !host->warpReady) || !(farZ>n && n>0)) return;
    auto& f=producing;
    f.camera[i].set(iv,view,projection);
    if(!i){
        f.active=true;f.id=frame;f.serial=height.serial;f.time=predictedTime;
        f.n=n;f.f=farZ;f.taa=host->temporalMode!=0;f.stable=host->temporalMode>=3;f.warp=host->warpReady;
        f.app=appBasis(f.camera[0],views[0].pose);
        f.sequence(temporalPipe.last,temporalPipe.valid,temporalPipe.phase,host->inputWidth,host->inputHeight,
            host->displayHz,host->warpVersion);
    }else if(f.active){
        // The left projection already includes this frame's jitter. Keep the
        // same jitter for the right eye even if we reject history for both.
        f.checkProjection(temporalPipe.last,i);
    }
    f.cameras|=1u<<i;
    jitter[0]=f.jitter[0];jitter[1]=f.jitter[1];
}

extern "C" int copvr_temporal_source(int i,unsigned frame,unsigned position,unsigned depth){
    auto& f=producing;
    if(!f.active || frame!=f.id || i<0 || i>1) return 0;
    // G-buffer Z includes the lighting shader's normal/parallax offset.
    // Prefer the actual stereo depth buffer for both reprojection paths.
    if(!f.setSource(unsigned(i),position,depth))return 0;
    // Keep FXAA while warming up, on discontinuities and after shader fallback.
    // In a continuous pair the resolve can reuse its own colour neighbourhood.
    return f.taa && (!f.stable || (temporalPipe.fused && f.continuous));
}

extern "C" int copvr_temporal_collecting(unsigned frame){
    return producing.active && producing.id==frame && !producing.sources;
}
extern "C" int copvr_temporal_collecting_wind(unsigned frame){
    return producing.warp && copvr_temporal_collecting(frame);
}
extern "C" void copvr_temporal_grass(unsigned frame,unsigned variant,const float* wave,const float* wind,
    const float* constants,unsigned vb,unsigned ib,unsigned base,unsigned first,unsigned count,
    const float* rows,unsigned instances){
    if(producing.id==frame)
        producing.addGrass(variant,wave,wind,constants,vb,ib,base,first,count,rows,instances);
}
extern "C" void copvr_temporal_local(unsigned frame,const void* visual){
    auto& f=producing;
    if(visual && f.active && f.warp && f.id==frame && !f.sources && f.localModels.size()<64)
        f.localModels.insert(reinterpret_cast<uintptr_t>(visual));
}
extern "C" int copvr_temporal_is_local(unsigned frame,const void* visual){
    const auto& f=producing;
    return f.active && f.warp && f.id==frame && !f.sources &&
        f.localModels.count(reinterpret_cast<uintptr_t>(visual));
}
extern "C" int copvr_temporal_model(const void* owner,unsigned frame){
    auto& f=producing;
    return f.active && f.id==frame && f.sources==0 &&
        f.owners.insert(reinterpret_cast<uintptr_t>(owner)).second;
}
extern "C" void copvr_temporal_bone(const void* owner,unsigned bone,const float* box,const float* radius){
    auto& f=producing;
    auto b=temporal::Basis::read(box);
    auto v=b.o-temporal::Basis::read(f.camera[0].inverse).o;
    if(!(v.dot(v)<50.f*50.f) || f.volumes.size()>=4096) return;
    temporal::V half{radius[0],radius[1],radius[2]};
    if(!(half.dot(half)<4.f))return;
    // Torso slimming can skew the axes. Keep all invertible bases and
    // use their reciprocal axes when evaluating membership in the shader.
    auto normalizeExtent=[](temporal::V& axis,float& extent){
        float len=std::sqrt(axis.dot(axis));
        if(!(len>.05f && len<4.f))return false;
        axis=axis*(1.f/len);extent*=len;return true;
    };
    if(!normalizeExtent(b.x,half.x)||!normalizeExtent(b.y,half.y)||!normalizeExtent(b.z,half.z)||
        !(half.dot(half)<4.f) || !(std::abs(b.x.dot(b.y.cross(b.z)))>.01f))return;
    f.volumes.emplace(temporal::BoneKey{reinterpret_cast<uintptr_t>(owner),bone},temporal::Volume{b,half});
}
extern "C" void copvr_temporal_equipment(unsigned frame,const void* visual,const float* pose,const float* half){
    if(visual && producing.active && producing.id==frame && !producing.sources)
        copvr_temporal_bone(visual,temporal::equipmentKey,pose,half);
}
extern "C" void copvr_temporal_strap(unsigned frame,unsigned slot,const float* xyz,unsigned vertices){
    if(!xyz)return;
    if(auto* out=producing.latePoints(frame,slot,vertices))
        std::memcpy(out,xyz,size_t(vertices)*3*sizeof(float));
}
extern "C" int copvr_temporal_mesh(unsigned frame,const void* visual,const void* part,const float* pose,
    unsigned vb,unsigned ib,unsigned stride,unsigned first,unsigned count,int compact){
    auto& f=producing;
    if(!f.active || f.id!=frame || !f.warp || f.sources || !vb || !ib || !count ||
        stride!=(compact?24u:36u) || f.meshes.size()>=256)return 0;
    const auto owner=reinterpret_cast<uintptr_t>(visual);
    const bool gear=f.volumes.count({owner,temporal::equipmentKey})!=0;
    if(!gear && !f.localModels.count(owner))return 0;
    temporal::RigidMesh m{owner,vb,ib,stride,first,count,compact!=0,{}};
    std::memcpy(m.pose.data(),pose,sizeof(m.pose));
    f.meshes.emplace(reinterpret_cast<uintptr_t>(part),m);
    // An articulated weapon can have both rigid and skinned submeshes.
    // Keep its bone coverage when a different part has no matching history.
    if(gear && !f.localModels.count(owner))f.meshOwners.insert(owner);
    return 1;
}
extern "C" float* copvr_temporal_skin(unsigned frame,const void* owner,const void* part,
    unsigned ib,unsigned first,unsigned count,unsigned vertices,int local){
    auto& f=producing;
    if(!f.active || f.id!=frame || !f.warp || f.sources)return nullptr;
    return f.addSkin(reinterpret_cast<uintptr_t>(owner),reinterpret_cast<uintptr_t>(part),
        ib,first,count,vertices,local!=0);
}
extern "C" float* copvr_temporal_late(unsigned frame,unsigned slot,unsigned vertices){
    return producing.latePoints(frame,slot,vertices);
}
#endif

uint64_t monotonicMs() {
#if defined(__ANDROID__)
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000ULL + static_cast<uint64_t>(ts.tv_nsec) / 1000000ULL;
#else
    return GetTickCount64();
#endif
}

bool inputFresh(uint64_t sample) {
    if (!host || !host->running || !host->focused) return false;
    const auto frameSample = currentInputSampleMs.load(std::memory_order_acquire);
    const auto ended = inputFrameEndMs.load(std::memory_order_acquire);
    const uint64_t now = monotonicMs();
    const bool fresh = copvr::inputSnapshotFresh(now, sample,
        !ended && frameSample == sample, ended == noInputEnd ? 0 : frameSample, ended);
    static std::atomic<uint64_t> loggedSample{0};
    if (fresh && now - sample > 100u && profileDetailedFrame(profileFrame) && profile.enabled() &&
        loggedSample.exchange(sample, std::memory_order_relaxed) != sample) {
        char detail[160];
        std::snprintf(detail, sizeof(detail), "frame=%llu age_ms=%llu phase=%s",
            (unsigned long long)profileFrame, (unsigned long long)(now - sample), !ended ? "render" : "simulation_after_render");
        profileEvent("stability", "input_snapshot_retained", detail);
    }
    return fresh;
}

void logMsg(const std::string& message) {
#if defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_INFO, "CoPVR", "%s", message.c_str());
#else
    OutputDebugStringA(("[CoPVR] " + message + "\n").c_str());
#endif
}

template<class F> int guarded(F f) {
    try { f(); return 1; }
    catch (const std::exception& e) { lastError = e.what(); logMsg(lastError); return -1; }
}

void compose(FrameLayers& out, bool submit) {
    auto& projection = out.projection;
    for (int i = 0; i < 2; ++i) {
        projection[i].pose = views[i].pose;
        projection[i].fov = views[i].fov;
        projection[i].subImage.swapchain = host->eyes[i].swapchain;
#if defined(__ANDROID__)
        projection[i].subImage.imageRect.extent = {int(std::min(host->eyes[i].width,host->inputWidth)),int(std::min(host->eyes[i].height,host->inputHeight))};
#else
        projection[i].subImage.imageRect.extent = {static_cast<int32_t>(host->eyes[i].width), static_cast<int32_t>(host->eyes[i].height)};
#endif
    }
    auto& layer = out.layer;
    layer.space = host->space;
    layer.viewCount = 2;
    layer.views = projection.data();
#if defined(__ANDROID__)
    auto& layerSettings = out.layerSettings;
    if (host->hasLayerSettingsExt) {
        layerSettings.layerFlags = XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SUPER_SAMPLING_BIT_FB;
        layer.next = &layerSettings;
    }
#endif

    const bool usePdaPanel = overlay && !passiveUI && !menu && pdaPanelActive && (monotonicMs() - pdaPanelUpdatedMs <= 250);
    auto& panel = out.panel;
    panel.space = host->space;
    panel.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
    panel.pose = usePdaPanel ? pdaPanelPose : panelPose;
    panel.subImage = projection[0].subImage;
    if (overlay) {
        panel.subImage.swapchain = host->uiOverlay.swapchain;
        panel.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
    }
    if (usePdaPanel) {
        panel.size = {pdaPanelW, pdaPanelH};
#if defined(__ANDROID__)
        const int32_t texW = static_cast<int32_t>(host->uiOverlay.width);
        const int32_t texH = static_cast<int32_t>(host->uiOverlay.height);
        const int32_t ox = std::clamp(static_cast<int32_t>(std::lround(pdaCropU0 * texW)), 0, texW - 4);
        const int32_t ex = std::clamp(static_cast<int32_t>(std::lround((pdaCropU1 - pdaCropU0) * texW)), 4, texW - ox);
        const int32_t oy = std::clamp(static_cast<int32_t>(std::lround((1.f - pdaCropVBot) * texH)), 0, texH - 4);
        const int32_t ey = std::clamp(static_cast<int32_t>(std::lround((pdaCropVBot - pdaCropVTop) * texH)), 4, texH - oy);
        panel.subImage.imageRect.offset = {ox, oy};
        panel.subImage.imageRect.extent = {ex, ey};
#endif
    } else {
        panel.size = {uiPanelWidth, uiPanelHeight};
    }

    const auto* base = menu ? reinterpret_cast<const XrCompositionLayerBaseHeader*>(&panel) :
        reinterpret_cast<const XrCompositionLayerBaseHeader*>(&layer);
    auto& layers = out.layers;
    layers[0] = base;
    auto& beamLayers = out.beamLayers;
    uint32_t layerCount = 1;
#if defined(__ANDROID__)
    auto& watchLayer = out.watchLayer;
    auto& pdaPassiveLayer = out.pdaPassiveLayer;
    if (!menu && !overlay && watchQuadActive && watchQuadHasImage && host->watchQuad.swapchain) {
        watchLayer.space = host->space;
        watchLayer.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        watchLayer.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT | XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT;
        watchLayer.pose = watchQuadPose;
        watchLayer.size = {watchQuadW, watchQuadH};
        watchLayer.subImage.swapchain = host->watchQuad.swapchain;
        watchLayer.subImage.imageRect.offset = {0, 0};
        watchLayer.subImage.imageRect.extent = {static_cast<int32_t>(host->watchQuad.width), static_cast<int32_t>(host->watchQuad.height)};
        layers[layerCount++] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&watchLayer);
    }
    if (!menu && !overlay && pdaPassiveActive && pdaPassiveHasImage && host->uiOverlay.swapchain) {
        const int32_t texW = static_cast<int32_t>(host->uiOverlay.width);
        const int32_t texH = static_cast<int32_t>(host->uiOverlay.height);
        const int32_t ox = std::clamp(static_cast<int32_t>(std::lround(pdaPassiveU0 * texW)), 0, texW - 4);
        const int32_t ex = std::clamp(static_cast<int32_t>(std::lround((pdaPassiveU1 - pdaPassiveU0) * texW)), 4, texW - ox);
        const int32_t oy = std::clamp(static_cast<int32_t>(std::lround((1.f - pdaPassiveVBot) * texH)), 0, texH - 4);
        const int32_t ey = std::clamp(static_cast<int32_t>(std::lround((pdaPassiveVBot - pdaPassiveVTop) * texH)), 4, texH - oy);
        pdaPassiveLayer.space = host->space;
        pdaPassiveLayer.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        pdaPassiveLayer.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT | XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT;
        pdaPassiveLayer.pose = pdaPassivePose;
        pdaPassiveLayer.size = {pdaPassiveW, pdaPassiveH};
        pdaPassiveLayer.subImage.swapchain = host->uiOverlay.swapchain;
        pdaPassiveLayer.subImage.imageRect.offset = {ox, oy};
        pdaPassiveLayer.subImage.imageRect.extent = {ex, ey};
        layers[layerCount++] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&pdaPassiveLayer);
    }
#endif
    if (overlay && uiCopied) layers[layerCount++] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&panel);
    if ((menu || overlay) && !passiveUI && host->uiBeam.swapchain) {
        const float beamW = usePdaPanel ? .0022f : .004f;
        for (int i = 0; i < 2; ++i) {
            const auto& b = beams[i];
            if (!b.pose.valid) continue;
            auto& quad = beamLayers[i];
            quad.space = host->space;
            quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
            auto p = b.pose.position;
            auto q = b.pose.orientation;
            quad.pose = {{q.x, q.y, q.z, q.w}, {p.x, p.y, p.z}};
            quad.size = {beamW, b.length};
            quad.subImage.swapchain = host->uiBeam.swapchain;
            quad.subImage.imageRect.extent = {8, 8};
            layers[layerCount++] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&quad);
        }
    }
    auto& end = out.end;
    end.displayTime = predictedTime;
    end.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    end.layerCount = submit ? layerCount : 0;
    end.layers = submit ? layers.data() : nullptr;
}

void finish(bool submit) {
    if (!begun) return;
    FrameLayers out;
    compose(out, submit);
#if defined(__ANDROID__)
    if(submit && producing.active) temporalPipe.attach(*host,producing,out,xrDelta(producing));
    temporalPipe.valid=false;
    liveTimes.present=profileClockMs();
#endif
    begun = false;
    inputFrameEndMs.store(noInputEnd, std::memory_order_release);
    {
        ProfileSpan timing(profile, "xr_end", profileFrame);
        xr(host->fn<PFN_xrEndFrame>("xrEndFrame")(host->session, &out.end), "bridge xrEndFrame");
    }
#if defined(__ANDROID__)
    recordPacing(producing,out,submit,profileClockMs(),liveTimes);
    temporalPipe.commit(producing,submit);
    producing.reset();
#endif
    if (submit) {
        inputFrameEndMs.store(monotonicMs(), std::memory_order_release);
        ++frames;
    }
}
} // namespace

#if defined(__ANDROID__)
extern "C" COPVR_EXPORT int copvr_seal_xr(void* left, void* right, int ahead) {
    if (sealedXr.packet || !host || !host->running || !host->focused || !begun ||
        !render || menu || overlay || copied[0] || copied[1] || !left || !right ||
        left == right || !currentInputSampleMs) return 0;
    GLuint storage{};
    for (unsigned eye = 0; eye < 2; ++eye) {
        const auto view = static_cast<GLuint>(reinterpret_cast<uintptr_t>(eye ? right : left));
        GLuint name{}, target{}, layer{};
        copvr_texture_copy_source(view, &name, &target, &layer);
        if (!name || target != GL_TEXTURE_2D_ARRAY || layer != eye ||
            (eye && name != storage)) return 0;
        storage = name;
    }
    if(ahead){
        try { nextWait.schedule(*host); }
        catch (...) { return 0; }
    }
    auto& job = sealedXr.packet.emplace();
    job.owner = host.get();
    job.storage = storage;
    job.frame = profileFrame;
    compose(job.composition, true);
    std::swap(job.motion,producing);
    sealedXr.error[0] = 0;
    // Publish with the existing packet. Only the GL consumer writes the
    // remaining boundaries, then inputFrameEndMs releases them to retire.
    sealedTimes=liveTimes;
    sealedTimes.asynchronous=true;
    sealedTimes.sealed=profileClockMs();
    // All following changes to wrist/UI state now belong to the next frame.
    begun = false;
    return 1;
}

// GL queue consumer only. Never read Device, mutable UI, eye registries or
// bridge input state here. A failed transfer still closes the frame once.
extern "C" COPVR_EXPORT void copvr_run_sealed_xr() {
    if (!sealedXr.packet || inputFrameEndMs.load(std::memory_order_relaxed)) return;
    sealedTimes.consumer=profileClockMs();
    auto& job = *sealedXr.packet;
    auto& runtime = *job.owner;
    const auto fail = [](const char* reason) {
        std::snprintf(sealedXr.error, sizeof sealedXr.error, "%s", reason);
    };
    try {
        if (runtime.eglContext == EGL_NO_CONTEXT || eglGetCurrentContext() != runtime.eglContext)
            throw std::runtime_error("Wrong EGL context for sealed submission");
        {
            // No engine GL command or mutable texture lookup between these
            // eyes. Save and restore the engine context only once per pair.
            std::optional<temporal::State> stereoGuard;
            if(job.motion.active && job.motion.sources==3 && job.motion.cameras==3 && !temporalPipe.disabled)
                stereoGuard.emplace();
            for (unsigned eye = 0; eye < 2; ++eye) {
                ProfileSpan timing(profile, eye ? "eye1_copy_out_cpu" : "eye0_copy_out_cpu", job.frame);
                temporalPipe.copy(runtime,job.motion,eye,job.storage,GL_TEXTURE_2D_ARRAY,eye,
                    stereoGuard ? &*stereoGuard : nullptr);
            }
        }
        if(job.motion.active) temporalPipe.attach(runtime,job.motion,job.composition,xrDelta(job.motion));
        // Check the whole sealed GL stream once, after releasing both images.
        if (const auto error = glGetError(); error != GL_NO_ERROR)
            throw std::runtime_error("Sealed GL stream error " + std::to_string(error));
    } catch (const std::exception& ex) { fail(ex.what()); }
    catch (...) { fail("Unknown sealed eye transfer failure"); }

    XrFrameEndInfo end = job.composition.end;
    if (sealedXr.error[0]) { end.layerCount = 0; end.layers = nullptr; }
    sealedTimes.present=profileClockMs();
    try {
        ProfileSpan timing(profile, "xr_end", job.frame);
        xr(runtime.fn<PFN_xrEndFrame>("xrEndFrame")(runtime.session, &end), "sealed xrEndFrame");
    } catch (const std::exception& ex) { fail(ex.what()); }
    catch (...) { fail("Unknown sealed xrEndFrame failure"); }
    sealedEndMs=profileClockMs();
    inputFrameEndMs.store(sealedXr.error[0] ? noInputEnd : monotonicMs(),
        std::memory_order_release);
}

// Producer only, after joining the worker. Never use join time as input time.
extern "C" COPVR_EXPORT int copvr_retire_xr() {
    if (!sealedXr.packet) return 0;
    const auto ended = inputFrameEndMs.load(std::memory_order_acquire);
    if (!ended) {
        lastError = "Missing GL completion for sealed frame";
        logMsg(lastError);
        return -1;
    }
    recordPacing(sealedXr.packet->motion,sealedXr.packet->composition,ended!=noInputEnd,sealedEndMs,sealedTimes);
    temporalPipe.commit(sealedXr.packet->motion,ended!=noInputEnd);
    std::swap(sealedXr.packet->motion,producing);
    producing.reset();
    sealedXr.packet.reset();
    if (ended == noInputEnd) {
        lastError = sealedXr.error;
        logMsg(lastError);
        return -1;
    }
    ++frames;
    return 1;
}
#endif

extern "C" COPVR_EXPORT int copvr_initialize(void* device, uint32_t width, uint32_t height) {
    return guarded([&] {
        if (!width || !height) throw std::runtime_error("Engine render dimensions are required");
#if !defined(__ANDROID__)
        if (!device) throw std::runtime_error("Engine device is required");
#endif
        if (host) throw std::runtime_error("VR bridge already initialized");
        auto pending = std::make_unique<Host>();
        if (!pending->initialize(false)) throw std::runtime_error("OpenXR headset unavailable");
#if defined(__ANDROID__)
        pending->initializeGraphics(device, width, height);
#else
        pending->initializeGraphics(static_cast<ID3D11Device*>(device), width, height);
#endif
        pending->initializeBeam();
        pending->initializeOverlay();
#if defined(__ANDROID__)
        pending->initializeWatchQuad(512, 512);
#endif
        if (profile.enabled()) gpuProfile = std::make_unique<GpuProfile>();
        host = std::move(pending);
        if(profile.enabled()) {
#if defined(__ANDROID__)
            const auto renderer=reinterpret_cast<const char*>(glGetString(GL_RENDERER));
            const auto version=reinterpret_cast<const char*>(glGetString(GL_VERSION));
            profileEvent("runtime","graphics",(std::string("renderer=")+(renderer?renderer:"unknown")+" version="+(version?version:"unknown")+
                " eye_width="+std::to_string(width)+" eye_height="+std::to_string(height)).c_str());
            if(host->hasRefreshExt)
                profileEvent("runtime","actual_refresh_hz",std::to_string(host->displayHz).c_str());
#endif
        }
        calibrated = false;
        lookHistory={};
        menu = panelPlaced = false;
        watchQuadActive = watchQuadHasImage = false;
        frames = 0;
        lastError.clear();
        uiAimFilter.reset();
        uiPointerOwner = -1;
    });
}

extern "C" COPVR_EXPORT int copvr_begin(CopVrFrame* output) {
    int state = 0;
    auto result = guarded([&] {
        if (!host || !output || output->abi != COPVR_ABI) throw std::runtime_error("Invalid bridge/frame ABI");
#if defined(__ANDROID__)
        if (sealedXr.packet) throw std::runtime_error("Previous sealed VR frame has not retired");
        liveTimes={};
        liveTimes.entered=profileClockMs();
        temporalPipe.start();
        producing.reset();
#endif
        if (begun) throw std::runtime_error("Previous VR frame has not ended");
        output->render = output->focused = 0;
        controls.active = 0; grips.active = 0; pointer.active = 0; head.active = 0; navigation.active = 0; beams = {};
        currentInputSampleMs = 0;
        if (enteringMenu(menu, output->menu)) panelPlaced = false;
        menu = output->menu == 1;
        passiveUI = output->menu == 3;
        overlay = output->menu == 2 || passiveUI;
        uiCopied = false;
        watchQuadActive = false;
        pdaPassiveActive = false;
        if (menu || overlay) pdaPassiveHasImage = false;
        if (!menu && !overlay) panelPlaced = false;
#if defined(__ANDROID__)
        double waitJoin=0;
        if(nextWait.pending){
            const auto before=profileClockMs();
            nextWait.join();
            waitJoin=profileClockMs()-before;
        }
        host->events(+[]{nextWait.cancel();});
#else
        host->events();
#endif
        if (host->exit) { uiAimFilter.reset(); state = -2; return; }
        if (!host->running) { uiAimFilter.reset(); return; }
        profileFrame=engineProfileFrame?engineProfileFrame:profileFrame+1;
#if defined(__ANDROID__)
        gpu_timing::collect();
#endif
        XrFrameState frame{XR_TYPE_FRAME_STATE};
#if defined(__ANDROID__)
        if(nextWait.pending){
            nextWait.pending=false;
            xr(nextWait.status,"pipelined xrWaitFrame");
            frame=nextWait.frame;
            if(profile.enabled()){
                profile.record("xr_wait_async",profileFrame,nextWait.start,nextWait.done-nextWait.start);
                profile.record("xr_wait",profileFrame,profileClockMs()-waitJoin,waitJoin);
            }
        }else
#endif
        {
            XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
            ProfileSpan timing(profile, "xr_wait", profileFrame);
            xr(host->fn<PFN_xrWaitFrame>("xrWaitFrame")(host->session, &wait, &frame), "bridge xrWaitFrame");
        }
        XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
        {
            ProfileSpan timing(profile, "xr_begin", profileFrame);
            xr(host->fn<PFN_xrBeginFrame>("xrBeginFrame")(host->session, &begin), "bridge xrBeginFrame");
        }
        begun = true;
#if defined(__ANDROID__)
        liveTimes.begun=profileClockMs();
#endif
        predictedTime = frame.predictedDisplayTime;
        copied = {false, false};
        auto input = host->input->sample(predictedTime, host->focused);
        std::optional<std::int64_t> change;
        std::optional<float> stageYaw;
        if(const auto& stage=host->input->stageHead()) stageYaw=roomYaw(*stage);
#if defined(__ANDROID__)
        if (host->recenters.due(predictedTime) && !input.head.valid) {
            // Never render new-space views against the old room transform.
            render=false;
            height.active=0;
            finish(false);
            return;
        }
        change=host->recenters.consume(predictedTime,input.head.valid);
#endif
        const bool systemRecenter=change.has_value();
        const bool requested=input.head.valid && calibrateHeight.exchange(false);
        if (input.head.valid && (!calibrated || systemRecenter || requested)) {
            const float gaze=change ? lookHistory.before(*change,predictedTime,stageYaw) : 0.f;
            room=centerRoom(input,systemRecenter,gaze);
            lookHistory={};
            calibrated=true;
            height.standingEyeHeight=room.standingEyeHeight;
            height.floorValid=room.floorValid ? 1u : 0u;
            height.systemRecenter=systemRecenter ? 1u : 0u;
            ++height.serial;
            // All cached XR-space panels and pointer filters must agree with
            // the new origin before placing the menu or computing cursor hits.
            panelPlaced=pdaPanelActive=pdaPoseFiltered=false;
            uiPointerOwner=-1;
            uiAimFilter.reset();
            logMsg(std::string("VR recenter source=")+(systemRecenter?"LOCAL":requested?"api":"initial")+
                " serial="+std::to_string(height.serial)+" height="+std::to_string(height.standingEyeHeight)+
                " yawMode="+(systemRecenter?"gazeStanding":"initial")+
                " target="+std::to_string(gaze)+" mapped="+
                std::to_string(roomYaw(inverseYaw)+roomYaw(input.head.orientation)));
        }
        if ((menu || overlay) && (!panelPlaced || passiveUI) && input.head.valid) {
            const auto forward = rotate(input.head.orientation, {0, 0, -1});
            float yaw = std::atan2(-forward.x, -forward.z);
            Quaternion q{0, std::sin(yaw * .5f), 0, std::cos(yaw * .5f)};
            Vec3 p = input.head.position + rotate(q, {0, 0, -uiPanelDistance});
            panelPose = {{q.x, q.y, q.z, q.w}, {p.x, p.y, p.z}};
            panelPlaced = true;
        }
        output->focused = host->focused;
        XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
        locate.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        locate.displayTime = predictedTime;
        locate.space = host->space;
        XrViewState viewState{XR_TYPE_VIEW_STATE};
        uint32_t count{};
        views = {XrView{XR_TYPE_VIEW}, XrView{XR_TYPE_VIEW}};
        xr(host->fn<PFN_xrLocateViews>("xrLocateViews")(host->session, &locate, &viewState, 2, &count, views.data()), "bridge xrLocateViews");
        constexpr auto valid = XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT;
        render = frame.shouldRender && count == 2 && (viewState.viewStateFlags & valid) == valid && (!(menu || overlay) || panelPlaced);
        const uint64_t nowMs = monotonicMs();
        inputFrameEndMs.store(0, std::memory_order_relaxed);
        currentInputSampleMs.store(nowMs, std::memory_order_release);
        height.active = render && input.head.valid && host->focused;
        if(height.active || (systemRecenter && input.head.valid))
            lookHistory.record(predictedTime,roomYaw(inverseYaw)+roomYaw(input.head.orientation),stageYaw);
        height.timestampMs = nowMs;
        if (!calibrated) render = false;
        navigation = {}; navigation.abi = COPVR_NAV_ABI; navigation.timestampMs = nowMs;
        navigation.active = render && input.head.valid && host->focused;
        const int dominant = dominantHand();
        if (navigation.active)
            mapNavigation(navigation, input.hands, dominant, !menu && (!overlay || passiveUI));
        head = {}; head.abi = COPVR_HEAD_ABI; head.timestampMs = nowMs;
        if (render && input.head.valid && host->focused) {
            auto p = to_xray(rotate(inverseYaw, input.head.position - origin));
            auto d = to_xray(rotate(inverseYaw, rotate(input.head.orientation, {0, 0, -1})));
            auto u = to_xray(rotate(inverseYaw, rotate(input.head.orientation, {0, 1, 0})));
            head = {COPVR_HEAD_ABI, 1, nowMs, {p.x, p.y, p.z}, {d.x, d.y, d.z}, {u.x, u.y, u.z}};
        }
        pointer = {}; pointer.abi = COPVR_POINTER_ABI; pointer.timestampMs = nowMs;
        const bool usePdaPanel = overlay && !passiveUI && !menu && pdaPanelActive && (nowMs - pdaPanelUpdatedMs <= 250);
        if (!overlay || passiveUI || menu) pdaPoseFiltered = false;
        uiAimFilter.context((menu || overlay) && !passiveUI && render && host->focused ? (menu ? 1u : 2u) : 0u);
        if ((menu || overlay) && !passiveUI && render && host->focused) {
            if (usePdaPanel) {
                const int touchHand = 1 - dominant;
                if (uiPointerOwner != touchHand) uiPointerOwner = -1;
                const auto& h = input.hands[touchHand];
                const auto aim = uiAimFilter.update(touchHand, h.aim, pointer.timestampMs);
                if (aim.valid) {
                    const Vec3 pCenter{pdaPanelPose.position.x, pdaPanelPose.position.y, pdaPanelPose.position.z};
                    const Quaternion pRot{pdaPanelPose.orientation.x, pdaPanelPose.orientation.y, pdaPanelPose.orientation.z, pdaPanelPose.orientation.w};
                    const Vec3 direction = rotate(aim.orientation, {0, 0, -1});

                    // 1. Direct close-range fingertip touch/poke on the forearm PDA glass
                    const Vec3 tip = aim.position + direction * .045f;
                    const Quaternion invRot{-pRot.x, -pRot.y, -pRot.z, pRot.w};
                    const Vec3 lp = rotate(invRot, tip - pCenter);
                    bool directTouch = false;
                    if (lp.z > -.025f && lp.z < .055f && pdaPanelW > 0.f && pdaPanelH > 0.f) {
                        const float hx = lp.x / pdaPanelW + .5f;
                        const float hy = .5f - lp.y / pdaPanelH;
                        if (hx >= 0.f && hx <= 1.f && hy >= 0.f && hy <= 1.f) {
                            directTouch = true;
                            const float ux = pdaCropU0 + hx * (pdaCropU1 - pdaCropU0);
                            const float uy = pdaCropVTop + hy * (pdaCropVBot - pdaCropVTop);
                            pointer.active = 1; pointer.x = ux; pointer.y = uy; pointer.trigger = h.trigger; pointer.hand = touchHand;
                            uiPointerX = ux; uiPointerY = uy;
                            if (h.trigger > .7f) uiPointerOwner = touchHand;
                        }
                    }

                    // 2. Short precision laser from the free hand when aiming from 5..95 cm away
                    if (!directTouch) {
                        auto hit = panelHit(aim.position, direction, pCenter, pRot, pdaPanelW, pdaPanelH);
                        const bool inRange = hit.valid && hit.distance <= 1.15f;
                        float length = inRange ? std::max(0.f, hit.distance - .008f) : .55f;
                        if (input.head.valid && length > .03f) {
                            auto start = aim.position + direction * .025f, end = aim.position + direction * length;
                            beams[touchHand] = {beamPose(start, end, input.head.position), (end - start).length()};
                        }
                        if (inRange) {
                            const float ux = pdaCropU0 + hit.x * (pdaCropU1 - pdaCropU0);
                            const float uy = pdaCropVTop + hit.y * (pdaCropVBot - pdaCropVTop);
                            pointer.active = 1; pointer.x = ux; pointer.y = uy; pointer.trigger = h.trigger; pointer.hand = touchHand;
                            uiPointerX = ux; uiPointerY = uy;
                            if (h.trigger > .7f) uiPointerOwner = touchHand;
                        }
                    }
                }
                if (!pointer.active && uiPointerOwner == touchHand) {
                    pointer.active = 1; pointer.x = uiPointerX; pointer.y = uiPointerY;
                    pointer.trigger = input.hands[touchHand].trigger; pointer.hand = touchHand;
                }
                if (uiPointerOwner == touchHand && input.hands[touchHand].trigger < .25f) uiPointerOwner = -1;
            } else {
                if (uiPointerOwner >= 0 && !input.hands[uiPointerOwner].aim.valid) uiPointerOwner = -1;
                const int preferred = preferredPointer(input.hands, dominant, uiPointerOwner);
                for (int i : {preferred, 1 - preferred}) {
                    const auto& h = input.hands[i];
                    const auto aim = uiAimFilter.update(i, h.aim, pointer.timestampMs);
                    if (!aim.valid) continue;
                    auto direction = rotate(aim.orientation, {0, 0, -1});
                    auto hit = panelHit(aim.position, direction,
                        {panelPose.position.x, panelPose.position.y, panelPose.position.z},
                        {panelPose.orientation.x, panelPose.orientation.y, panelPose.orientation.z, panelPose.orientation.w},
                        uiPanelWidth, uiPanelHeight);
                    float length = hit.valid ? std::max(0.f, hit.distance - .01f) : 2.5f;
                    if (input.head.valid && length > .05f) {
                        auto start = aim.position + direction * .03f, end = aim.position + direction * length;
                        beams[i] = {beamPose(start, end, input.head.position), (end - start).length()};
                    }
                    if (hit.valid && !pointer.active && (uiPointerOwner < 0 || uiPointerOwner == i)) {
                        pointer.active = 1; pointer.x = hit.x; pointer.y = hit.y; pointer.trigger = h.trigger; pointer.hand = i;
                        uiPointerX = hit.x; uiPointerY = hit.y;
                        if (h.trigger > .7f) uiPointerOwner = i;
                    }
                }
                if (!pointer.active && uiPointerOwner >= 0) {
                    pointer.active = 1; pointer.x = uiPointerX; pointer.y = uiPointerY;
                    pointer.trigger = input.hands[uiPointerOwner].trigger; pointer.hand = uiPointerOwner;
                }
                if (uiPointerOwner >= 0 && input.hands[uiPointerOwner].trigger < .25f) uiPointerOwner = -1;
            }
        } else uiPointerOwner = -1;

        controls = {}; controls.abi = COPVR_CONTROLS_ABI; controls.timestampMs = nowMs;
        controls.active = render && input.head.valid && host->focused && !menu && (!overlay || passiveUI);
        grips = {}; grips.abi = COPVR_GRIP_ABI; grips.active = controls.active; grips.timestampMs = nowMs;
        if (render && input.head.valid && host->focused) {
            for (int i = 0; i < 2; ++i) {
                const auto& h = input.hands[i];
                auto& out = controls.hands[i];
                out.valid = h.grip.valid && h.aim.valid;
                if (!out.valid) continue;
                auto p = to_xray(rotate(inverseYaw, h.aim.position - origin));
                auto g = to_xray(rotate(inverseYaw, h.grip.position - origin));
                auto d = to_xray(rotate(inverseYaw, rotate(h.aim.orientation, {0, 0, -1})));
                auto u = to_xray(rotate(inverseYaw, rotate(h.aim.orientation, {0, 1, 0})));
                out = {1, h.trigger, h.squeeze, {p.x, p.y, p.z}, {d.x, d.y, d.z}, {u.x, u.y, u.z}, {g.x, g.y, g.z}};
                auto gd = to_xray(rotate(inverseYaw, rotate(h.grip.orientation, {0, 0, -1})));
                auto gu = to_xray(rotate(inverseYaw, rotate(h.grip.orientation, {0, 1, 0})));
                grips.hands[i] = {1, {gd.x, gd.y, gd.z}, {gu.x, gu.y, gu.z}};
            }
        }
        if (!render) { finish(false); return; }
        for (int i = 0; i < 2; ++i) {
            const auto& v = views[i];
            auto& e = output->eyes[i];
            Vec3 p = to_xray(rotate(inverseYaw, Vec3{v.pose.position.x, v.pose.position.y, v.pose.position.z} - origin));
            Quaternion q{v.pose.orientation.x, v.pose.orientation.y, v.pose.orientation.z, v.pose.orientation.w};
            Vec3 d = to_xray(rotate(inverseYaw, rotate(q, {0, 0, -1}))), u = to_xray(rotate(inverseYaw, rotate(q, {0, 1, 0})));
            e = {{p.x, p.y, p.z}, {d.x, d.y, d.z}, {u.x, u.y, u.z}, v.fov.angleLeft, v.fov.angleRight, v.fov.angleUp, v.fov.angleDown};
        }
        output->render = 1;
        state = 1;
    });
    return result < 0 ? result : state;
}

extern "C" COPVR_EXPORT int copvr_copy_eye(uint32_t eye, void* texture) {
    return guarded([&] {
        if (!host || !begun || !render || eye > 1 || !texture || copied[eye]) throw std::runtime_error("Invalid eye copy state");
#if defined(__ANDROID__)
        const GLuint srcTex = static_cast<GLuint>(reinterpret_cast<uintptr_t>(texture));
        if (!srcTex) throw std::runtime_error("Null GLES eye texture");
        GLuint name=srcTex,type=GL_TEXTURE_2D,layer=0;
        copvr_texture_copy_source(srcTex,&name,&type,&layer);
        temporalPipe.copy(*host,producing,eye,name,type,layer);
#else
        auto& target = host->eyes[eye];
        auto* source = static_cast<ID3D11Texture2D*>(texture);
        uint32_t index{}; XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        xr(host->fn<PFN_xrAcquireSwapchainImage>("xrAcquireSwapchainImage")(target.swapchain, &acquire, &index), "bridge acquire");
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO}; wait.timeout = XR_INFINITE_DURATION;
        xr(host->fn<PFN_xrWaitSwapchainImage>("xrWaitSwapchainImage")(target.swapchain, &wait), "bridge wait image");
        host->context->CopyResource(target.images.at(index).texture, source);
        XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        xr(host->fn<PFN_xrReleaseSwapchainImage>("xrReleaseSwapchainImage")(target.swapchain, &release), "bridge release image");
#endif
        copied[eye] = true;
    });
}

extern "C" COPVR_EXPORT int copvr_end() {
    return guarded([&] {
        finish(render && copied[0] && (menu || copied[1]));
    });
}

#if defined(__ANDROID__)
namespace gpu_timing {
// GPU pass timing via EXT_disjoint_timer_query timestamps. Results are read back a few frames
// later without blocking and written to <COPVR_PROFILE_DIR>/gpu.csv (frame,stage,gpu_ms).
constexpr GLenum kTimestamp = 0x8E28;      // GL_TIMESTAMP_EXT
constexpr GLenum kDisjoint = 0x8FBB;       // GL_GPU_DISJOINT_EXT
constexpr GLenum kElapsed = 0x88BF;       // GL_TIME_ELAPSED_EXT
constexpr GLenum kCounterBits = 0x8864;   // GL_QUERY_COUNTER_BITS_EXT
using QueryCounter = void (GL_APIENTRY*)(GLuint, GLenum);
using GetQueryU64 = void (GL_APIENTRY*)(GLuint, GLenum, GLuint64*);
using GetQueryInt = void (GL_APIENTRY*)(GLenum, GLenum, GLint*);
using BeginQuery = void (GL_APIENTRY*)(GLenum, GLuint);
using EndQuery = void (GL_APIENTRY*)(GLenum);
struct Pass { GLuint begin{}, end{}; std::string name; uint64_t frame{}; bool closed{}, invalid{}; };
QueryCounter queryCounter{};
GetQueryU64 getU64{};
BeginQuery beginElapsed{};EndQuery endElapsed{};
bool timestampMode{};
bool initialized{}, available{};
std::deque<Pass> pending;
std::vector<GLuint> pool;
std::vector<Pass*> openStack;
FILE* file{};
uint64_t boundsFrame{},boundsBegin{},boundsEnd{};
bool boundsValid{};

inline bool init() {
    if (initialized) return available;
    initialized = true;
    if (multiviewGpuTimersDisabled)
    {
        profileEvent("profiler", "gpu_unavailable", "OVR_multiview timer-query results are undefined; CPU/frame timings remain available");
        return false;
    }
    const char* ext = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
    if (!ext || !std::strstr(ext, "GL_EXT_disjoint_timer_query")) {
        profileEvent("profiler","gpu_unavailable","GL_EXT_disjoint_timer_query not advertised");return false;
    }
    queryCounter = reinterpret_cast<QueryCounter>(eglGetProcAddress("glQueryCounterEXT"));
    getU64 = reinterpret_cast<GetQueryU64>(eglGetProcAddress("glGetQueryObjectui64vEXT"));
    const char* dir = std::getenv("COPVR_PROFILE_DIR");
    if (!getU64 || !dir) { profileEvent("profiler","gpu_unavailable","GPU query entry point or capture directory missing");return false; }
    auto queryBits=reinterpret_cast<GetQueryInt>(eglGetProcAddress("glGetQueryivEXT"));
    GLint timestampBits=0,elapsedBits=0;
    if(queryBits) { queryBits(kTimestamp,kCounterBits,&timestampBits);queryBits(kElapsed,kCounterBits,&elapsedBits); }
    timestampMode=queryCounter&&timestampBits>0;
    beginElapsed=reinterpret_cast<BeginQuery>(eglGetProcAddress("glBeginQueryEXT"));
    endElapsed=reinterpret_cast<EndQuery>(eglGetProcAddress("glEndQueryEXT"));
    if(!timestampMode&&(!beginElapsed||!endElapsed||elapsedBits<=0)) {
        profileEvent("profiler","gpu_unavailable","Neither timestamp nor elapsed queries have usable counter bits");return false;
    }
    file = std::fopen((std::string(dir) + "/gpu.csv").c_str(), "wb");
    if (!file) { profileEvent("profiler","gpu_unavailable","Could not open gpu.csv");return false; }
    std::setvbuf(file,nullptr,_IOFBF,128*1024);
    std::fprintf(file, "frame,stage,gpu_ms,valid,disjoint,t0_ns,t1_ns,begin_query,end_query,invalid_reason,query_age_frames\n");
    std::fflush(file);
    available = true;
    profileEvent("profiler","gpu_ready",timestampMode?
        "timestamp queries; frame boundaries every frame; nested passes sampled; GPU intervals include scheduling/preemption":
        "elapsed queries fallback; whole GPU frame only; nested GPU breakdown unavailable; CPU details still sampled");
    return true;
}
inline GLuint take() {
    if (pool.empty()) {
        GLuint q[64];
        glGenQueries(64, q);
        pool.insert(pool.end(), q, q + 64);
    }
    const GLuint q = pool.back();
    pool.pop_back();
    return q;
}
inline void collect() {
    if (!available) return;
    GLint disjoint = 0;
    glGetIntegerv(kDisjoint, &disjoint);
    // Reading the flag resets it. Preserve invalidity even if this pass's
    // result is not ready until a later collect() after a DVFS/suspend event.
    if(disjoint)for(auto& pass:pending)pass.invalid=true;
    while (!pending.empty() && pending.front().closed) {
        Pass& p = pending.front();
        GLuint ready = 0;
        glGetQueryObjectuiv(p.end, GL_QUERY_RESULT_AVAILABLE, &ready);
        if (!ready) break;
        if(timestampMode) {
            glGetQueryObjectuiv(p.begin,GL_QUERY_RESULT_AVAILABLE,&ready);
            if(!ready)break;
        }
        GLuint64 t0 = 0, t1 = 0;
        if(timestampMode)getU64(p.begin, GL_QUERY_RESULT, &t0);
        getU64(p.end, GL_QUERY_RESULT, &t1);
        const bool total=p.name=="frame_gpu_total";
        const char* error=timestampMode?gpuTimestampError(t0,t1,p.invalid,total,boundsBegin,boundsEnd,
            boundsValid&&boundsFrame==p.frame):(p.invalid?"disjoint":(t1?"":"zero_elapsed"));
        const bool valid=!*error;
        if(total) { boundsFrame=p.frame;boundsBegin=t0;boundsEnd=t1;boundsValid=valid; }
        std::fprintf(file, "%llu,%s,%.4f,%u,%u,%llu,%llu,%u,%u,%s,%llu\n", static_cast<unsigned long long>(p.frame), p.name.c_str(),
            valid?double(t1-t0)/1e6:0.,unsigned(valid),unsigned(p.invalid),static_cast<unsigned long long>(t0),
            static_cast<unsigned long long>(t1),p.begin,p.end,error,static_cast<unsigned long long>(profileFrame>=p.frame?profileFrame-p.frame:0));
        if(p.begin)pool.push_back(p.begin);
        pool.push_back(p.end);
        pending.pop_front();
    }
    static unsigned rows = 0;
    if (++rows % 60 == 0) std::fflush(file);
}
} // namespace gpu_timing

extern "C" COPVR_EXPORT void copvr_profile_stage(const char* name, int opening) {
    using namespace gpu_timing;
    if(!name||!profile.enabled())return;
    if(std::strcmp(name,"frame_gpu_total")!=0&&!profileDetailedFrame(profileFrame))return;
    if(!init())return;
    if(!timestampMode&&std::strcmp(name,"frame_gpu_total")!=0)return;
    if(opening&&pending.size()>=2048)return; // Bounded capture if the driver stops producing query results.
    if (opening) {
        pending.push_back({});
        Pass& p = pending.back();
        p.begin = timestampMode?take():0;
        p.end = take();
        p.name = name;
        p.frame = profileFrame;
        if(timestampMode)queryCounter(p.begin,kTimestamp);
        else beginElapsed(kElapsed,p.end);
        openStack.push_back(&p);
        return;
    }
    for (auto it = openStack.rbegin(); it != openStack.rend(); ++it) {
        if ((*it)->name == name) {
            if(timestampMode)queryCounter((*it)->end,kTimestamp);
            else endElapsed(kElapsed);
            (*it)->closed = true;
            openStack.erase(std::next(it).base());
            break;
        }
    }
    // Never let an unbalanced pass block readback forever.
    if (pending.size() > 4096) {
        for (Pass* p : openStack) { if(timestampMode)queryCounter(p->end,kTimestamp);else endElapsed(kElapsed);p->closed=true; }
        openStack.clear();
    }
}
#else
extern "C" COPVR_EXPORT void copvr_profile_stage(const char* /*name*/, int /*opening*/) {}
#endif

extern "C" COPVR_EXPORT void copvr_profile_set_frame(uint64_t frame) { engineProfileFrame=frame; }

extern "C" COPVR_EXPORT int copvr_copy_ui(void* texture) {
    return guarded([&] {
        if (!host || !begun || !render || !overlay || !texture || uiCopied) throw std::runtime_error("Invalid UI copy state");
        auto& target = host->uiOverlay;
#if defined(__ANDROID__)
        const GLuint srcTex = static_cast<GLuint>(reinterpret_cast<uintptr_t>(texture));
        if (!srcTex) throw std::runtime_error("Null GLES UI texture");
        host->copyTexture(target, srcTex);
#else
        auto* source = static_cast<ID3D11Texture2D*>(texture);
        uint32_t index{}; XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        xr(host->fn<PFN_xrAcquireSwapchainImage>("xrAcquireSwapchainImage")(target.swapchain, &acquire, &index), "UI acquire");
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO}; wait.timeout = XR_INFINITE_DURATION;
        xr(host->fn<PFN_xrWaitSwapchainImage>("xrWaitSwapchainImage")(target.swapchain, &wait), "UI wait");
        host->context->CopyResource(target.images.at(index).texture, source);
        XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        xr(host->fn<PFN_xrReleaseSwapchainImage>("xrReleaseSwapchainImage")(target.swapchain, &release), "UI release");
#endif
        uiCopied = true;
    });
}

extern "C" COPVR_EXPORT const char* copvr_error() { return lastError.c_str(); }

// Called only after polling controls failed. Do not extend inputFresh:
// paused interaction may reserve an item, never reuse stale poses or fire.
extern "C" COPVR_EXPORT int copvr_input_gap() {
    return host && host->running && host->focused && !menu && (!overlay || passiveUI);
}

extern "C" COPVR_EXPORT int copvr_get_controls(CopVrControls* output) {
    if (!output || output->abi != COPVR_CONTROLS_ABI) return -1;
    *output = controls;
    if (!inputFresh(controls.timestampMs)) output->active = 0;
    return output->active ? 1 : 0;
}

extern "C" COPVR_EXPORT int copvr_get_grips(CopVrGrips* output) {
    if (!output || output->abi != COPVR_GRIP_ABI) return -1;
    *output = grips;
    if (!inputFresh(grips.timestampMs)) output->active = 0;
    return output->active ? 1 : 0;
}

extern "C" COPVR_EXPORT int copvr_get_ui_controls(CopVrControls* output) {
    if (!output || output->abi != COPVR_CONTROLS_ABI) return -1;
    *output = controls;
    output->active = overlay && !passiveUI && render && inputFresh(controls.timestampMs);
    return output->active ? 1 : 0;
}

extern "C" COPVR_EXPORT int copvr_pulse(uint32_t hand, float amplitude, uint32_t milliseconds) {
    if (!host || !host->focused) return 0;
    return guarded([&] { host->input->pulse(static_cast<int>(hand), amplitude, milliseconds); });
}

extern "C" COPVR_EXPORT int copvr_get_pointer(CopVrPointer* output) {
    if (!output || output->abi != COPVR_POINTER_ABI) return -1;
    *output = pointer;
    if (!inputFresh(pointer.timestampMs)) output->active = 0;
    return output->active ? 1 : 0;
}

extern "C" COPVR_EXPORT int copvr_get_head(CopVrHead* output) {
    if (!output || output->abi != COPVR_HEAD_ABI) return -1;
    *output = head;
    if (!inputFresh(head.timestampMs)) output->active = 0;
    return output->active ? 1 : 0;
}

extern "C" COPVR_EXPORT int copvr_get_height(CopVrHeight* output) {
    if (!output || output->abi != COPVR_HEIGHT_ABI) return -1;
    *output = height;
    if (!inputFresh(height.timestampMs)) output->active = 0;
    return output->active ? 1 : 0;
}

extern "C" COPVR_EXPORT int copvr_calibrate_height() {
    if (!head.active || !copvr::canCalibrateStanding(head.position[1]) || !inputFresh(head.timestampMs)) return 0;
    calibrateHeight.store(true);
    return 1;
}

extern "C" COPVR_EXPORT int copvr_get_navigation(CopVrNavigation* output) {
    if (!output || output->abi != COPVR_NAV_ABI) return -1;
    *output = navigation;
    if (!inputFresh(navigation.timestampMs)) output->active = 0;
    return output->active ? 1 : 0;
}

extern "C" COPVR_EXPORT int copvr_set_watch_quad(int active, const float pos[3], const float right[3], const float up[3], const float normal[3],
    float width, float height, const uint8_t* rgbaPixels, uint32_t texW, uint32_t texH) {
#if defined(__ANDROID__)
    watchQuadActive = false;
    // Keep digits and case on one surface during AppSW extrapolation.
    if (producing.active && producing.warp) return 0;
    const int result = guarded([&] {
        if (!host || !begun || !render || !calibrated || menu || overlay || !host->watchQuad.swapchain) {
            watchQuadActive = false;
            return;
        }
        if (!active || !pos || !right || !up || !normal || width <= 0.f || height <= 0.f) {
            watchQuadActive = false;
            return;
        }
        // Inverse of: to_xray(rotate(inverseYaw, p_xr - origin))
        const Quaternion forwardYaw{-inverseYaw.x, -inverseYaw.y, -inverseYaw.z, inverseYaw.w};
        const Vec3 pXr = origin + rotate(forwardYaw, to_xray(Vec3{pos[0], pos[1], pos[2]}));
        const Vec3 rXr = rotate(forwardYaw, to_xray(Vec3{right[0], right[1], right[2]}));
        const Vec3 uXr = rotate(forwardYaw, to_xray(Vec3{up[0], up[1], up[2]}));
        const Vec3 zXr = rotate(forwardYaw, to_xray(Vec3{normal[0], normal[1], normal[2]}));
        watchQuadPose.position = {pXr.x, pXr.y, pXr.z};
        watchQuadPose.orientation = quatFromBasis(rXr, uXr, zXr);
        watchQuadW = width;
        watchQuadH = height;
        if (rgbaPixels) {
            watchQuadHasImage = false;
            if (texW != host->watchQuad.width || texH != host->watchQuad.height) return;
            const bool migrated = eglGetCurrentContext() != host->eglContext;
            submitWristTransfer(host->eglContext, [&] {
                host->uploadWatchQuad(rgbaPixels, texW, texH);
            });
            watchQuadHasImage = true;
            if (profile.enabled()) profileEvent("wrist", "watch_upload", migrated ? "migrated=1" : "migrated=0");
        }
        watchQuadActive = watchQuadHasImage;
    });
    if (result < 0 && profile.enabled()) profileEvent("wrist", "watch_failed", lastError.c_str());
    return result < 0 ? result : int(watchQuadActive);
#else
    (void)active; (void)pos; (void)right; (void)up; (void)normal; (void)width; (void)height; (void)rgbaPixels; (void)texW; (void)texH;
    return 0;
#endif
}

extern "C" COPVR_EXPORT int copvr_set_pda_panel(int active, const float pos[3], const float right[3], const float up[3], const float normal[3],
    float width, float height, float u0, float vTop, float u1, float vBot) {
#if defined(__ANDROID__)
    return guarded([&] {
        if (!host || !calibrated || !active || !pos || !right || !up || !normal || width <= 0.f || height <= 0.f) {
            pdaPanelActive = false;
            pdaPoseFiltered = false;
            return;
        }
        const Quaternion forwardYaw{-inverseYaw.x, -inverseYaw.y, -inverseYaw.z, inverseYaw.w};
        const Vec3 pXr = origin + rotate(forwardYaw, to_xray(Vec3{pos[0], pos[1], pos[2]}));
        const Vec3 rXr = rotate(forwardYaw, to_xray(Vec3{right[0], right[1], right[2]}));
        const Vec3 uXr = rotate(forwardYaw, to_xray(Vec3{up[0], up[1], up[2]}));
        const Vec3 zXr = rotate(forwardYaw, to_xray(Vec3{normal[0], normal[1], normal[2]}));
        const XrQuaternionf qNew = quatFromBasis(rXr, uXr, zXr);

        if (!pdaPoseFiltered) {
            pdaPanelPose.position = {pXr.x, pXr.y, pXr.z};
            pdaPanelPose.orientation = qNew;
            pdaPoseFiltered = true;
        } else {
            const float dx = pXr.x - pdaPanelPose.position.x;
            const float dy = pXr.y - pdaPanelPose.position.y;
            const float dz = pXr.z - pdaPanelPose.position.z;
            const float moveDist = std::sqrt(dx * dx + dy * dy + dz * dz);
            // Snappy forearm lock (0.58 steady -> 0.96 moving) so the interactive screen NEVER lags off the 3D PDA case!
            const float alpha = std::clamp(0.58f + moveDist * 18.f, 0.58f, 0.96f);
            pdaPanelPose.position.x += dx * alpha;
            pdaPanelPose.position.y += dy * alpha;
            pdaPanelPose.position.z += dz * alpha;
            const float dot = pdaPanelPose.orientation.x * qNew.x + pdaPanelPose.orientation.y * qNew.y +
                              pdaPanelPose.orientation.z * qNew.z + pdaPanelPose.orientation.w * qNew.w;
            const float sgn = dot < 0.f ? -1.f : 1.f;
            const float qx = pdaPanelPose.orientation.x + (sgn * qNew.x - pdaPanelPose.orientation.x) * alpha;
            const float qy = pdaPanelPose.orientation.y + (sgn * qNew.y - pdaPanelPose.orientation.y) * alpha;
            const float qz = pdaPanelPose.orientation.z + (sgn * qNew.z - pdaPanelPose.orientation.z) * alpha;
            const float qw = pdaPanelPose.orientation.w + (sgn * qNew.w - pdaPanelPose.orientation.w) * alpha;
            const float ql = std::sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
            if (ql > 1e-6f) pdaPanelPose.orientation = {qx / ql, qy / ql, qz / ql, qw / ql};
        }

        pdaPanelW = width;
        pdaPanelH = height;
        pdaCropU0 = std::clamp(u0, 0.f, 0.95f);
        pdaCropU1 = std::clamp(u1, pdaCropU0 + 0.05f, 1.f);
        pdaCropVTop = std::clamp(vTop, 0.f, 0.95f);
        pdaCropVBot = std::clamp(vBot, pdaCropVTop + 0.05f, 1.f);
        pdaPanelUpdatedMs = monotonicMs();
        pdaPanelActive = true;
    });
#else
    (void)active; (void)pos; (void)right; (void)up; (void)normal; (void)width; (void)height;
    (void)u0; (void)vTop; (void)u1; (void)vBot;
    return 0;
#endif
}

extern "C" COPVR_EXPORT int copvr_set_pda_passive_quad(int active, const float pos[3], const float right[3], const float up[3], const float normal[3],
    float width, float height, float u0, float vTop, float u1, float vBot, void* glTexture) {
#if defined(__ANDROID__)
    bool activated = false;
    pdaPassiveActive = false;
    // Keep digits and case on one surface during AppSW extrapolation.
    if (producing.active && producing.warp) return 0;
    const int result = guarded([&] {
        if (!host || !begun || !render || !calibrated || menu || overlay || !host->uiOverlay.swapchain) {
            pdaPassiveActive = false;
            return;
        }
        if (!active || !pos || !right || !up || !normal || width <= 0.f || height <= 0.f) {
            pdaPassiveActive = false;
            return;
        }
        const Quaternion forwardYaw{-inverseYaw.x, -inverseYaw.y, -inverseYaw.z, inverseYaw.w};
        const Vec3 pXr = origin + rotate(forwardYaw, to_xray(Vec3{pos[0], pos[1], pos[2]}));
        const Vec3 rXr = rotate(forwardYaw, to_xray(Vec3{right[0], right[1], right[2]}));
        const Vec3 uXr = rotate(forwardYaw, to_xray(Vec3{up[0], up[1], up[2]}));
        const Vec3 zXr = rotate(forwardYaw, to_xray(Vec3{normal[0], normal[1], normal[2]}));
        pdaPassivePose.position = {pXr.x, pXr.y, pXr.z};
        pdaPassivePose.orientation = quatFromBasis(rXr, uXr, zXr);
        pdaPassiveW = width;
        pdaPassiveH = height;
        pdaPassiveU0 = std::clamp(u0, 0.f, 0.95f);
        pdaPassiveU1 = std::clamp(u1, pdaPassiveU0 + 0.05f, 1.f);
        pdaPassiveVTop = std::clamp(vTop, 0.f, 0.95f);
        pdaPassiveVBot = std::clamp(vBot, pdaPassiveVTop + 0.05f, 1.f);
        if (glTexture) {
            const GLuint srcTex = static_cast<GLuint>(reinterpret_cast<uintptr_t>(glTexture));
            if (srcTex) {
                pdaPassiveHasImage = false;
                const bool migrated = eglGetCurrentContext() != host->eglContext;
                submitWristTransfer(host->eglContext, [&] {
                    host->copyTexture(host->uiOverlay, srcTex);
                });
                pdaPassiveHasImage = true;
                if (profile.enabled()) profileEvent("wrist", "pda_upload", migrated ? "migrated=1" : "migrated=0");
            }
        }
        pdaPassiveActive = pdaPassiveHasImage;
        activated = pdaPassiveActive;
    });
    if (result < 0 && profile.enabled()) profileEvent("wrist", "pda_failed", lastError.c_str());
    return activated ? 1 : 0;
#else
    (void)active; (void)pos; (void)right; (void)up; (void)normal; (void)width; (void)height;
    (void)u0; (void)vTop; (void)u1; (void)vBot; (void)glTexture;
    return 0;
#endif
}

extern "C" COPVR_EXPORT void copvr_shutdown() {
    if (host) {
        guarded([] { finish(false); });
#if defined(__ANDROID__)
        guarded([] { nextWait.cancel(); });
        nextWait.thread.reset();
        r8Measure.reset();
        pacing.pause(reportPacing);
        if(host->eglContext!=EGL_NO_CONTEXT && eglGetCurrentContext()==host->eglContext) temporalPipe.shutdown();
        else temporalPipe=temporal::Pipeline{};
        producing.reset();
#endif
        logMsg("Submitted engine stereo frames: " + std::to_string(frames));
        gpuProfile.reset();
        host.reset();
    }
    calibrated = begun = render = false;
    currentInputSampleMs = 0;
    inputFrameEndMs = noInputEnd;
    watchQuadActive = watchQuadHasImage = false;
    pdaPanelActive = pdaPoseFiltered = false;
    pdaPassiveActive = pdaPassiveHasImage = false;
    uiAimFilter.reset();
    uiPointerOwner = -1;
    calibrateHeight.store(false);
    const auto serial=height.serial;
    height = {}; height.abi = COPVR_HEIGHT_ABI; height.serial=serial;
    room={}; lookHistory={};
    controls = {}; controls.abi = COPVR_CONTROLS_ABI;
    grips = {}; grips.abi = COPVR_GRIP_ABI;
}
