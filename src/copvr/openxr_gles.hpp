#pragma once
// OpenXR/OpenGL ES 3.2 host for Android / Meta Quest 2 / 3 / 3S.
#include <EGL/egl.h>
#include <GLES3/gl32.h>
#include <android/log.h>
#include <dlfcn.h>
#include <jni.h>
#include <unistd.h>
#include <SDL.h>

#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#define XR_NO_PROTOTYPES
#include "openxr_input.hpp"
#include "recenter.hpp"
#include <openxr/openxr_platform.h>
#include "stereo_math.hpp"
#include "xr_runtime_metrics.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <string>
#include <vector>

extern "C" void copvr_texture_copy_source(unsigned view,unsigned* name,unsigned* target,unsigned* layer);

namespace copvr {

inline void xrLog(const std::string& msg) {
    __android_log_print(ANDROID_LOG_INFO, "CoPVR", "%s", msg.c_str());
}

inline void xr(XrResult result, const char* name) {
    if (XR_FAILED(result)) {
        std::string err = std::string(name) + " XrResult=" + std::to_string(result);
        __android_log_print(ANDROID_LOG_ERROR, "CoPVR", "%s", err.c_str());
        throw std::runtime_error(err);
    }
}

struct Loader {
    void* module{};
    PFN_xrGetInstanceProcAddr get{};
    Loader() {
        module = dlopen("libopenxr_loader.so", RTLD_NOW | RTLD_LOCAL);
        if (!module) {
            const char* err = dlerror();
            throw std::runtime_error(std::string("Cannot load libopenxr_loader.so: ") + (err ? err : "unknown"));
        }
        get = reinterpret_cast<PFN_xrGetInstanceProcAddr>(dlsym(module, "xrGetInstanceProcAddr"));
        if (!get) {
            dlclose(module);
            module = nullptr;
            throw std::runtime_error("Missing xrGetInstanceProcAddr in libopenxr_loader.so");
        }
    }
    ~Loader() {
        if (module) dlclose(module);
    }
    template<class T> T fn(XrInstance instance, const char* name) {
        PFN_xrVoidFunction result{};
        xr(get(instance, name, &result), name);
        if(!result)throw std::runtime_error(name);
        return reinterpret_cast<T>(result);
    }
};

struct Eye {
    XrSwapchain swapchain{};
    uint32_t width{}, height{};
    int64_t format{};
    std::vector<XrSwapchainImageOpenGLESKHR> images;
};

struct Host {
    Loader loader;
    XrInstance instance{};
    XrSystemId system{};
    XrSession session{};
    XrSpace space{};
    LocalRecenters recenters;
    EGLDisplay eglDisplay{EGL_NO_DISPLAY};
    EGLConfig eglConfig{};
    EGLContext eglContext{EGL_NO_CONTEXT};
    GLuint readFbo{}, drawFbo{};
    std::array<Eye, 2> eyes;
    std::array<Eye,2> motion, warpDepth;
    XrSystemSpaceWarpPropertiesFB warpProperties{XR_TYPE_SYSTEM_SPACE_WARP_PROPERTIES_FB};
    uint32_t warpVersion{}, inputWidth{}, inputHeight{};
    int temporalMode{};
    bool warpReady{};
    float displayHz{72.f};
    Eye uiBeam;
    Eye uiOverlay;
    Eye watchQuad;
    std::unique_ptr<OpenXRInput> input;
    bool running{}, focused{}, exit{};
    bool hasPerfExt{}, hasRefreshExt{}, hasLayerSettingsExt{};
    bool hasAndroidThreadExt{}, androidThreadHints{};
    PFN_xrSetAndroidApplicationThreadKHR setAndroidThread{};
    RuntimeMetrics runtimeMetrics;
    XrSessionState state{XR_SESSION_STATE_UNKNOWN};

    // Resolved once per instance, before any render / pacing thread starts.
    // Immutable afterwards. No process-global pointers survive an XR restart.
    struct FrameCalls {
        PFN_xrAcquireSwapchainImage acquireSwapchainImage_{};
        PFN_xrWaitSwapchainImage waitSwapchainImage_{};
        PFN_xrReleaseSwapchainImage releaseSwapchainImage_{};
        PFN_xrBeginFrame beginFrame_{};
        PFN_xrEndFrame endFrame_{};
        PFN_xrWaitFrame waitFrame_{};
        PFN_xrLocateViews locateViews_{};
        PFN_xrPollEvent pollEvent_{};
    } calls;
    template<class T> T fn(const char* name) {
        if constexpr(std::is_same_v<T,PFN_xrAcquireSwapchainImage>)
            if(!std::strcmp(name,"xrAcquireSwapchainImage"))return calls.acquireSwapchainImage_;
        if constexpr(std::is_same_v<T,PFN_xrWaitSwapchainImage>)
            if(!std::strcmp(name,"xrWaitSwapchainImage"))return calls.waitSwapchainImage_;
        if constexpr(std::is_same_v<T,PFN_xrReleaseSwapchainImage>)
            if(!std::strcmp(name,"xrReleaseSwapchainImage"))return calls.releaseSwapchainImage_;
        if constexpr(std::is_same_v<T,PFN_xrBeginFrame>)
            if(!std::strcmp(name,"xrBeginFrame"))return calls.beginFrame_;
        if constexpr(std::is_same_v<T,PFN_xrEndFrame>)
            if(!std::strcmp(name,"xrEndFrame"))return calls.endFrame_;
        if constexpr(std::is_same_v<T,PFN_xrWaitFrame>)
            if(!std::strcmp(name,"xrWaitFrame"))return calls.waitFrame_;
        if constexpr(std::is_same_v<T,PFN_xrLocateViews>)
            if(!std::strcmp(name,"xrLocateViews"))return calls.locateViews_;
        if constexpr(std::is_same_v<T,PFN_xrPollEvent>)
            if(!std::strcmp(name,"xrPollEvent"))return calls.pollEvent_;
        return loader.fn<T>(instance,name);
    }

    void registerCriticalThread(const char* reason) {
        if(!androidThreadHints||!setAndroidThread||!session)return;
        const uint32_t tid=static_cast<uint32_t>(gettid());
        // This engine runs game logic and graphics submission on one native
        // thread. Register the actual caller, never Android's Java UI TID.
        const auto app=setAndroidThread(session,XR_ANDROID_THREAD_TYPE_APPLICATION_MAIN_KHR,tid);
        const auto renderer=setAndroidThread(session,XR_ANDROID_THREAD_TYPE_RENDERER_MAIN_KHR,tid);
        xrLog(std::string("Android critical thread: reason=")+reason+" tid="+std::to_string(tid)+
            " application_result="+std::to_string(app)+" renderer_result="+std::to_string(renderer));
    }

    Host() = default;
    ~Host() {
        runtimeMetrics.end(session);
        input.reset();
        if (readFbo) glDeleteFramebuffers(1, &readFbo);
        if (drawFbo) glDeleteFramebuffers(1, &drawFbo);
        auto cleanup = [&](const char* name, auto handle) {
            if (!handle || !instance) return;
            PFN_xrVoidFunction p{};
            loader.get(instance, name, &p);
            if (p) {
                using Handle = decltype(handle);
                reinterpret_cast<XrResult(XRAPI_PTR*)(Handle)>(p)(handle);
            }
        };
        for (auto& e : eyes) cleanup("xrDestroySwapchain", e.swapchain);
        for(auto& e:motion) cleanup("xrDestroySwapchain",e.swapchain);
        for(auto& e:warpDepth) cleanup("xrDestroySwapchain",e.swapchain);
        cleanup("xrDestroySwapchain", uiBeam.swapchain);
        cleanup("xrDestroySwapchain", uiOverlay.swapchain);
        cleanup("xrDestroySwapchain", watchQuad.swapchain);
        cleanup("xrDestroySpace", space);
        cleanup("xrDestroySession", session);
        cleanup("xrDestroyInstance", instance);
    }

    bool initialize(bool graphics) {
        if (instance) throw std::runtime_error("OpenXR instance already initialized");

        // Initialize Android OpenXR loader via SDL2 JNI hooks
        JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
        jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
        if (!env || !activity) throw std::runtime_error("SDL_AndroidGetJNIEnv/Activity returned null");
        JavaVM* vm = nullptr;
        if (env->GetJavaVM(&vm) != JNI_OK || !vm) throw std::runtime_error("JNIEnv::GetJavaVM failed");

        PFN_xrInitializeLoaderKHR initLoader = nullptr;
        if (XR_SUCCEEDED(loader.get(XR_NULL_HANDLE, "xrInitializeLoaderKHR", reinterpret_cast<PFN_xrVoidFunction*>(&initLoader))) && initLoader) {
            XrLoaderInitInfoAndroidKHR loaderInit{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
            loaderInit.applicationVM = vm;
            loaderInit.applicationContext = activity;
            xr(initLoader(reinterpret_cast<const XrLoaderInitInfoBaseHeaderKHR*>(&loaderInit)), "xrInitializeLoaderKHR");
            xrLog("xrInitializeLoaderKHR succeeded");
        }

        uint32_t count{};
        auto enumerate = loader.fn<PFN_xrEnumerateInstanceExtensionProperties>(XR_NULL_HANDLE, "xrEnumerateInstanceExtensionProperties");
        xr(enumerate(nullptr, 0, &count, nullptr), "extension count");
        std::vector<XrExtensionProperties> extensions(count, {XR_TYPE_EXTENSION_PROPERTIES});
        xr(enumerate(nullptr, count, &count, extensions.data()), "extensions");

        bool hasGles = false, hasAndroidCreate = false;
        const auto warpRequest=std::getenv("COPVR_APPSW");
        const auto aaRequest=std::getenv("COPVR_TEMPORAL");
        if(aaRequest) temporalMode=std::clamp(std::atoi(aaRequest),0,4);
        runtimeMetrics.request(xrLog);
        for (const auto& e : extensions) {
            if(warpRequest && warpRequest[0]=='1' && !std::strcmp(e.extensionName,XR_FB_SPACE_WARP_EXTENSION_NAME))
                warpVersion=e.extensionVersion;
            if (std::strcmp(e.extensionName, XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME) == 0) hasGles = true;
            if (std::strcmp(e.extensionName, XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME) == 0) hasAndroidCreate = true;
            if (std::strcmp(e.extensionName, XR_EXT_PERFORMANCE_SETTINGS_EXTENSION_NAME) == 0) hasPerfExt = true;
            if (std::strcmp(e.extensionName, XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME) == 0) hasRefreshExt = true;
            if (std::strcmp(e.extensionName, XR_FB_COMPOSITION_LAYER_SETTINGS_EXTENSION_NAME) == 0) hasLayerSettingsExt = true;
            if (std::strcmp(e.extensionName, XR_KHR_ANDROID_THREAD_SETTINGS_EXTENSION_NAME) == 0) hasAndroidThreadExt = true;
            if (std::strcmp(e.extensionName, XR_META_PERFORMANCE_METRICS_EXTENSION_NAME) == 0) runtimeMetrics.supported = true;
        }
        if (!hasGles) throw std::runtime_error("Runtime lacks XR_KHR_opengl_es_enable");

        std::vector<const char*> enabled;
        enabled.push_back(XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME);
        if (hasAndroidCreate) enabled.push_back(XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME);
        if (hasPerfExt) enabled.push_back(XR_EXT_PERFORMANCE_SETTINGS_EXTENSION_NAME);
        if (hasRefreshExt) enabled.push_back(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
        if (runtimeMetrics.requested && runtimeMetrics.supported) enabled.push_back(XR_META_PERFORMANCE_METRICS_EXTENSION_NAME);
        runtimeMetrics.reportSupport();
        const char* threadHint=std::getenv("COPVR_ANDROID_THREAD_HINTS");
        androidThreadHints=hasAndroidThreadExt&&threadHint&&threadHint[0]=='1';
        if(androidThreadHints)enabled.push_back(XR_KHR_ANDROID_THREAD_SETTINGS_EXTENSION_NAME);
        xrLog(std::string("Android thread settings: supported=")+std::to_string(hasAndroidThreadExt)+
            " requested="+std::to_string(threadHint&&threadHint[0]=='1')+" enabled="+std::to_string(androidThreadHints));
        if (hasLayerSettingsExt) {
            const char* noSharp = std::getenv("COPVR_NO_META_SHARP");
            if (noSharp && noSharp[0] == '1') hasLayerSettingsExt = false;
        }
        if (hasLayerSettingsExt) enabled.push_back(XR_FB_COMPOSITION_LAYER_SETTINGS_EXTENSION_NAME);
        xrLog(std::string("Meta Compositor SuperSampling: ") + (hasLayerSettingsExt ? "ENABLED" : "disabled"));

        if(warpVersion) enabled.push_back(XR_FB_SPACE_WARP_EXTENSION_NAME);
        else if(warpRequest && warpRequest[0]=='1') xrLog("AppSW unavailable: XR_FB_space_warp missing");
        XrInstanceCreateInfoAndroidKHR androidInfo{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
        androidInfo.applicationVM = vm;
        androidInfo.applicationActivity = activity;

        XrInstanceCreateInfo info{XR_TYPE_INSTANCE_CREATE_INFO};
        info.next = hasAndroidCreate ? &androidInfo : nullptr;
        std::strncpy(info.applicationInfo.applicationName, "STALKER CoP VR", XR_MAX_APPLICATION_NAME_SIZE - 1);
        info.applicationInfo.applicationVersion = 1;
        std::strncpy(info.applicationInfo.engineName, "OpenXRay", XR_MAX_ENGINE_NAME_SIZE - 1);
        info.applicationInfo.engineVersion = 1;
        info.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
        info.enabledExtensionCount = static_cast<uint32_t>(enabled.size());
        info.enabledExtensionNames = enabled.data();

        auto create=loader.fn<PFN_xrCreateInstance>(XR_NULL_HANDLE, "xrCreateInstance");
        XrResult created=create(&info,&instance);
        if(XR_FAILED(created) && warpVersion) {
            xrLog("AppSW instance failed, retrying without extension");
            --info.enabledExtensionCount;
            warpVersion=0;
            created=create(&info,&instance);
        }
        xr(created,"xrCreateInstance");
        calls.acquireSwapchainImage_=loader.fn<PFN_xrAcquireSwapchainImage>(instance,"xrAcquireSwapchainImage");
        calls.waitSwapchainImage_=loader.fn<PFN_xrWaitSwapchainImage>(instance,"xrWaitSwapchainImage");
        calls.releaseSwapchainImage_=loader.fn<PFN_xrReleaseSwapchainImage>(instance,"xrReleaseSwapchainImage");
        calls.beginFrame_=loader.fn<PFN_xrBeginFrame>(instance,"xrBeginFrame");
        calls.endFrame_=loader.fn<PFN_xrEndFrame>(instance,"xrEndFrame");
        calls.waitFrame_=loader.fn<PFN_xrWaitFrame>(instance,"xrWaitFrame");
        calls.locateViews_=loader.fn<PFN_xrLocateViews>(instance,"xrLocateViews");
        calls.pollEvent_=loader.fn<PFN_xrPollEvent>(instance,"xrPollEvent");
        runtimeMetrics.initialize(loader.get, instance);
        if(androidThreadHints){
            const auto result=loader.get(instance,"xrSetAndroidApplicationThreadKHR",reinterpret_cast<PFN_xrVoidFunction*>(&setAndroidThread));
            if(XR_FAILED(result)||!setAndroidThread){setAndroidThread=nullptr;xrLog("Android thread settings function unavailable: result="+std::to_string(result));}
        }

        env->DeleteLocalRef(activity);

        XrInstanceProperties properties{XR_TYPE_INSTANCE_PROPERTIES};
        xr(fn<PFN_xrGetInstanceProperties>("xrGetInstanceProperties")(instance, &properties), "runtime properties");
        xrLog(std::string("OpenXR Runtime: ") + properties.runtimeName);

        XrSystemGetInfo query{XR_TYPE_SYSTEM_GET_INFO};
        query.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        auto result = fn<PFN_xrGetSystem>("xrGetSystem")(instance, &query, &system);
        if (result == XR_ERROR_FORM_FACTOR_UNAVAILABLE) {
            xrLog("HEADSET_UNAVAILABLE");
            return false;
        }
        xr(result, "xrGetSystem");

        XrSystemProperties systemProperties{XR_TYPE_SYSTEM_PROPERTIES};
        if(warpVersion) systemProperties.next=&warpProperties;
        xr(fn<PFN_xrGetSystemProperties>("xrGetSystemProperties")(instance, system, &systemProperties), "system properties");
        xrLog(std::string("OpenXR System: ") + systemProperties.systemName);

        if (!graphics) return true;
        return initializeGraphics();
    }

    bool initializeGraphics(void* /*engineDevice*/ = nullptr, uint32_t renderWidth = 0, uint32_t renderHeight = 0) {
        if (session) throw std::runtime_error("OpenXR session already initialized");

        XrGraphicsRequirementsOpenGLESKHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
        xr(fn<PFN_xrGetOpenGLESGraphicsRequirementsKHR>("xrGetOpenGLESGraphicsRequirementsKHR")(instance, system, &req), "GLES requirements");

        eglDisplay = eglGetCurrentDisplay();
        eglContext = eglGetCurrentContext();
        if (eglDisplay == EGL_NO_DISPLAY || eglContext == EGL_NO_CONTEXT)
            throw std::runtime_error("No current EGL display/context for OpenXR");

        EGLint configId = 0;
        eglQueryContext(eglDisplay, eglContext, EGL_CONFIG_ID, &configId);
        EGLint attribs[] = { EGL_CONFIG_ID, configId, EGL_NONE };
        EGLint numConfigs = 0;
        eglChooseConfig(eglDisplay, attribs, &eglConfig, 1, &numConfigs);

        XrGraphicsBindingOpenGLESAndroidKHR binding{XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR};
        binding.display = eglDisplay;
        binding.config = eglConfig;
        binding.context = eglContext;

        XrSessionCreateInfo sessionInfo{XR_TYPE_SESSION_CREATE_INFO};
        sessionInfo.next = &binding;
        sessionInfo.systemId = system;
        xr(fn<PFN_xrCreateSession>("xrCreateSession")(instance, &sessionInfo, &session), "xrCreateSession");

        if (hasPerfExt) {
            PFN_xrPerfSettingsSetPerformanceLevelEXT setPerf = nullptr;
            if (XR_SUCCEEDED(loader.get(instance, "xrPerfSettingsSetPerformanceLevelEXT", reinterpret_cast<PFN_xrVoidFunction*>(&setPerf))) && setPerf) {
                const auto cpuResult=setPerf(session, XR_PERF_SETTINGS_DOMAIN_CPU_EXT, XR_PERF_SETTINGS_LEVEL_BOOST_EXT);
                const auto gpuResult=setPerf(session, XR_PERF_SETTINGS_DOMAIN_GPU_EXT, XR_PERF_SETTINGS_LEVEL_BOOST_EXT);
                xrLog("Requested Quest CPU/GPU BOOST hints: cpu_result="+std::to_string(cpuResult)+" gpu_result="+std::to_string(gpuResult));
            }
        }
        if (hasRefreshExt) {
            PFN_xrRequestDisplayRefreshRateFB setRefresh = nullptr;
            if (XR_SUCCEEDED(loader.get(instance, "xrRequestDisplayRefreshRateFB", reinterpret_cast<PFN_xrVoidFunction*>(&setRefresh))) && setRefresh) {
                float targetHz = 72.0f;
                if (const char* envHz = std::getenv("COPVR_REFRESH_HZ")) {
                    const float parsed = std::strtof(envHz, nullptr);
                    if (parsed >= 60.0f && parsed <= 120.0f) targetHz = parsed;
                }
                if (XR_SUCCEEDED(setRefresh(session, targetHz))) displayHz=targetHz;
                xrLog("Requested " + std::to_string(static_cast<int>(targetHz)) + "Hz display refresh rate");
            }
        }

        // A refresh request can take effect asynchronously. Use the actual
        // panel rate, then follow rate changes reported by the runtime.
        if (hasRefreshExt) {
            PFN_xrGetDisplayRefreshRateFB getRefresh = nullptr;
            float hz = 0.f;
            if (XR_SUCCEEDED(loader.get(instance, "xrGetDisplayRefreshRateFB", reinterpret_cast<PFN_xrVoidFunction*>(&getRefresh))) &&
                getRefresh && XR_SUCCEEDED(getRefresh(session, &hz)) && hz >= 60.f && hz <= 120.f)
                displayHz = hz;
        }

        XrReferenceSpaceCreateInfo reference{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        reference.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
        reference.poseInReferenceSpace.orientation.w = 1.0f;
        xr(fn<PFN_xrCreateReferenceSpace>("xrCreateReferenceSpace")(session, &reference, &space), "local space");

        input = std::make_unique<OpenXRInput>(loader.get, instance, session, space);

        uint32_t formatCount{};
        auto formatsFn = fn<PFN_xrEnumerateSwapchainFormats>("xrEnumerateSwapchainFormats");
        xr(formatsFn(session, 0, &formatCount, nullptr), "format count");
        std::vector<int64_t> formats(formatCount);
        xr(formatsFn(session, formatCount, &formatCount, formats.data()), "formats");

        int64_t chosenFormat = 0;
        for (int64_t preferred : { (int64_t)GL_SRGB8_ALPHA8, (int64_t)GL_RGBA8 }) {
            if (std::find(formats.begin(), formats.end(), preferred) != formats.end()) {
                chosenFormat = preferred;
                break;
            }
        }
        if (!chosenFormat && !formats.empty()) chosenFormat = formats[0];
        if (!chosenFormat) throw std::runtime_error("No supported GLES swapchain format");
        xrLog(std::string("Selected GLES swapchain format: ") + (chosenFormat == GL_SRGB8_ALPHA8 ? "GL_SRGB8_ALPHA8" : "GL_RGBA8"));

        uint32_t viewCount{};
        auto viewsFn = fn<PFN_xrEnumerateViewConfigurationViews>("xrEnumerateViewConfigurationViews");
        xr(viewsFn(instance, system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &viewCount, nullptr), "view count");
        if (viewCount != 2) throw std::runtime_error("Expected exactly two stereo views");
        std::array<XrViewConfigurationView, 2> views{{{XR_TYPE_VIEW_CONFIGURATION_VIEW}, {XR_TYPE_VIEW_CONFIGURATION_VIEW}}};
        xr(viewsFn(instance, system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &viewCount, views.data()), "view dimensions");

        inputWidth=renderWidth; inputHeight=renderHeight;
        for (int i = 0; i < 2; ++i) {
            auto& eye = eyes[i];
            eye.width = views[i].recommendedImageRectWidth;
            eye.height = views[i].recommendedImageRectHeight;
            if (renderWidth && renderHeight) {
                const auto scaled=[&](uint32_t x){return temporalMode==2 ? ((x*25+45)/46)*2 : x;};
                eye.width = std::min(scaled(renderWidth), views[i].maxImageRectWidth);
                eye.height = std::min(scaled(renderHeight), views[i].maxImageRectHeight);
            }
            eye.format = chosenFormat;
            XrSwapchainCreateInfo swap{XR_TYPE_SWAPCHAIN_CREATE_INFO};
            swap.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
            swap.format = chosenFormat;
            swap.sampleCount = 1;
            swap.width = eye.width;
            swap.height = eye.height;
            swap.faceCount = swap.arraySize = swap.mipCount = 1;
            xr(fn<PFN_xrCreateSwapchain>("xrCreateSwapchain")(session, &swap, &eye.swapchain), "create eye swapchain");

            uint32_t imgCount{};
            auto imageFn = fn<PFN_xrEnumerateSwapchainImages>("xrEnumerateSwapchainImages");
            xr(imageFn(eye.swapchain, 0, &imgCount, nullptr), "image count");
            eye.images.resize(imgCount, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
            xr(imageFn(eye.swapchain, imgCount, &imgCount, reinterpret_cast<XrSwapchainImageBaseHeader*>(eye.images.data())), "swapchain images");
            xrLog("Eye " + std::to_string(i) + ": " + std::to_string(eye.width) + "x" + std::to_string(eye.height) + ", " + std::to_string(imgCount) + " images");
        }

        if(warpVersion) {
            try {
                auto has=[&](GLenum format){return std::find(formats.begin(),formats.end(),format)!=formats.end();};
                auto w=warpProperties.recommendedMotionVectorImageRectWidth;
                auto h=warpProperties.recommendedMotionVectorImageRectHeight;
                const GLenum depth=has(GL_DEPTH24_STENCIL8) ? GL_DEPTH24_STENCIL8 :
                    has(GL_DEPTH_COMPONENT24) ? GL_DEPTH_COMPONENT24 :
                    has(GL_DEPTH_COMPONENT32F) ? GL_DEPTH_COMPONENT32F : 0;
                if(!w || !h || !depth || !has(GL_RGBA16F)) throw std::runtime_error("MV/depth format or size unavailable");
                auto make=[&](Eye& e, GLenum format, XrSwapchainUsageFlags attachment) {
                    e.width=w; e.height=h; e.format=format;
                    XrSwapchainCreateInfo sc{XR_TYPE_SWAPCHAIN_CREATE_INFO};
                    sc.usageFlags=XR_SWAPCHAIN_USAGE_SAMPLED_BIT|attachment;
                    sc.format=format; sc.width=w; sc.height=h;
                    sc.sampleCount=sc.faceCount=sc.arraySize=sc.mipCount=1;
                    xr(fn<PFN_xrCreateSwapchain>("xrCreateSwapchain")(session,&sc,&e.swapchain),"AppSW swapchain");
                    auto list=fn<PFN_xrEnumerateSwapchainImages>("xrEnumerateSwapchainImages");
                    uint32_t n=0;
                    xr(list(e.swapchain,0,&n,nullptr),"AppSW count");
                    if(!n) throw std::runtime_error("empty AppSW chain");
                    e.images.resize(n,{XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
                    xr(list(e.swapchain,n,&n,reinterpret_cast<XrSwapchainImageBaseHeader*>(e.images.data())),"AppSW images");
                };
                for(int i=0;i<2;++i){
                    make(motion[i],GL_RGBA16F,XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT);
                    make(warpDepth[i],depth,XR_SWAPCHAIN_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
                }
                warpReady=true;
                xrLog("AppSW revision "+std::to_string(warpVersion)+" ready "+std::to_string(w)+"x"+std::to_string(h)+" Z="+std::to_string(depth));
            } catch(const std::exception& ex) {
                xrLog(std::string("AppSW disabled: ")+ex.what());
                auto destroy=fn<PFN_xrDestroySwapchain>("xrDestroySwapchain");
                for(auto* pair:{&motion,&warpDepth}) for(auto& e:*pair) if(e.swapchain){destroy(e.swapchain);e={};}
            }
        }
        glGenFramebuffers(1, &readFbo);
        glGenFramebuffers(1, &drawFbo);
        return true;
    }

    void initializeBeam() {
        auto& e = uiBeam;
        e.width = e.height = 8;
        e.format = eyes[0].format;
        XrSwapchainCreateInfo info{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        info.createFlags = XR_SWAPCHAIN_CREATE_STATIC_IMAGE_BIT;
        info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
        info.format = e.format;
        info.width = e.width;
        info.height = e.height;
        info.sampleCount = info.faceCount = info.arraySize = info.mipCount = 1;
        xr(fn<PFN_xrCreateSwapchain>("xrCreateSwapchain")(session, &info, &e.swapchain), "beam swapchain");

        uint32_t count{};
        auto images = fn<PFN_xrEnumerateSwapchainImages>("xrEnumerateSwapchainImages");
        xr(images(e.swapchain, 0, &count, nullptr), "beam image count");
        e.images.resize(count, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
        xr(images(e.swapchain, count, &count, reinterpret_cast<XrSwapchainImageBaseHeader*>(e.images.data())), "beam images");

        uint32_t index{};
        XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        xr(fn<PFN_xrAcquireSwapchainImage>("xrAcquireSwapchainImage")(e.swapchain, &acquire, &index), "beam acquire");
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wait.timeout = XR_INFINITE_DURATION;
        xr(fn<PFN_xrWaitSwapchainImage>("xrWaitSwapchainImage")(e.swapchain, &wait), "beam wait");

        GLint prevDraw = 0;
        GLboolean prevScissor = glIsEnabled(GL_SCISSOR_TEST);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &prevDraw);
        if (prevScissor) glDisable(GL_SCISSOR_TEST);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, drawFbo);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, e.images.at(index).image, 0);
        glClearColor(0.05f, 0.85f, 1.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(prevDraw));
        if (prevScissor) glEnable(GL_SCISSOR_TEST);

        XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        xr(fn<PFN_xrReleaseSwapchainImage>("xrReleaseSwapchainImage")(e.swapchain, &release), "beam release");
    }

    void initializeOverlay() {
        auto& e = uiOverlay;
        // UI is copied directly from the engine and never upscaled.
        e.width = inputWidth ? std::min(inputWidth,eyes[0].width) : eyes[0].width;
        e.height = inputHeight ? std::min(inputHeight,eyes[0].height) : eyes[0].height;
        e.format = eyes[0].format;
        XrSwapchainCreateInfo info{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
        info.format = e.format;
        info.width = e.width;
        info.height = e.height;
        info.sampleCount = info.faceCount = info.arraySize = info.mipCount = 1;
        xr(fn<PFN_xrCreateSwapchain>("xrCreateSwapchain")(session, &info, &e.swapchain), "UI overlay swapchain");

        uint32_t count{};
        auto enumerate = fn<PFN_xrEnumerateSwapchainImages>("xrEnumerateSwapchainImages");
        xr(enumerate(e.swapchain, 0, &count, nullptr), "UI image count");
        e.images.resize(count, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
        xr(enumerate(e.swapchain, count, &count, reinterpret_cast<XrSwapchainImageBaseHeader*>(e.images.data())), "UI images");
    }

    void initializeWatchQuad(uint32_t w = 512, uint32_t h = 512) {
        auto& e = watchQuad;
        e.width = w;
        e.height = h;
        e.format = eyes[0].format;
        XrSwapchainCreateInfo info{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        info.usageFlags = XR_SWAPCHAIN_USAGE_SAMPLED_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
        info.format = e.format;
        info.width = e.width;
        info.height = e.height;
        info.sampleCount = info.faceCount = info.arraySize = info.mipCount = 1;
        xr(fn<PFN_xrCreateSwapchain>("xrCreateSwapchain")(session, &info, &e.swapchain), "watch quad swapchain");

        uint32_t count{};
        auto enumerate = fn<PFN_xrEnumerateSwapchainImages>("xrEnumerateSwapchainImages");
        xr(enumerate(e.swapchain, 0, &count, nullptr), "watch image count");
        e.images.resize(count, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
        xr(enumerate(e.swapchain, count, &count, reinterpret_cast<XrSwapchainImageBaseHeader*>(e.images.data())), "watch images");
    }

    void uploadWatchQuad(const uint8_t* rgbaPixels, uint32_t w, uint32_t h) {
        auto& target = watchQuad;
        if (!target.swapchain || !rgbaPixels || w != target.width || h != target.height) return;
        uint32_t index{};
        XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        xr(fn<PFN_xrAcquireSwapchainImage>("xrAcquireSwapchainImage")(target.swapchain, &acquire, &index), "watch acquire");
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wait.timeout = XR_INFINITE_DURATION;
        xr(fn<PFN_xrWaitSwapchainImage>("xrWaitSwapchainImage")(target.swapchain, &wait), "watch wait");

        GLint prevTex = 0;
        GLint prevUnpack = 4;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevUnpack);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glBindTexture(GL_TEXTURE_2D, target.images.at(index).image);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, static_cast<GLsizei>(w), static_cast<GLsizei>(h), GL_RGBA, GL_UNSIGNED_BYTE, rgbaPixels);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex));
        glPixelStorei(GL_UNPACK_ALIGNMENT, prevUnpack);

        XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        xr(fn<PFN_xrReleaseSwapchainImage>("xrReleaseSwapchainImage")(target.swapchain, &release), "watch release");
    }

    void copyTexture(Eye& target, GLuint srcTex) {
        // Adreno copies layer 0 when a layer 1 2D view is used as the source.
        GLuint name=srcTex, type=GL_TEXTURE_2D, layer=0;
        copvr_texture_copy_source(srcTex,&name,&type,&layer);
        copyResolved(target,name,type,layer,true);
    }

    // Fallback when a driver rejects a second render target after an XR
    // image has already been acquired. Use that lease exactly once.
    static void copyHistory(GLuint src,GLuint dest,unsigned w,unsigned h) {
        glCopyImageSubData(src,GL_TEXTURE_2D,0,0,0,0,dest,GL_TEXTURE_2D,0,0,0,0,
            static_cast<GLsizei>(w),static_cast<GLsizei>(h),1);
    }

    // The producer resolves X-Ray's mutable texture registry before handoff.
    void copyResolved(const Eye& target, GLuint copyName, GLenum copyTarget, GLuint copyLayer, bool scaled=false) {
        // Resolve every entry point before acquiring an image. After a successful
        // wait, release exactly once even if the runtime supplied a bad index.
        const auto waitImage = fn<PFN_xrWaitSwapchainImage>("xrWaitSwapchainImage");
        const auto releaseImage = fn<PFN_xrReleaseSwapchainImage>("xrReleaseSwapchainImage");
        uint32_t index{};
        XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        xr(fn<PFN_xrAcquireSwapchainImage>("xrAcquireSwapchainImage")(target.swapchain, &acquire, &index), "swapchain acquire");
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wait.timeout = XR_INFINITE_DURATION;
        XrResult status;
        do { status = waitImage(target.swapchain, &wait); } while (status == XR_TIMEOUT_EXPIRED);
        xr(status, "swapchain wait");

        // Bit-exact copy from X-Ray's already-sRGB GL_RGBA8 RT into Quest's GL_SRGB8_ALPHA8 swapchain.
        // Avoids glBlitFramebuffer linear->sRGB double-gamma encoding (white haze) and FBO rebinds.
        const GLuint destination = index < target.images.size() ? target.images[index].image : 0;
        if (destination) {
            glCopyImageSubData(
                copyName, copyTarget, 0, 0, 0, copyLayer,
                destination, GL_TEXTURE_2D, 0, 0, 0, 0,
                static_cast<GLsizei>(!scaled && inputWidth ? std::min(inputWidth,target.width) : target.width),
                static_cast<GLsizei>(!scaled && inputHeight ? std::min(inputHeight,target.height) : target.height), 1);
        }

        XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        xr(releaseImage(target.swapchain, &release), "swapchain release");
        if (!destination) throw std::runtime_error("Invalid OpenXR swapchain image");
    }

    void events(void (*beforeStop)()=nullptr) {
        for (;;) {
            XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
            auto status = fn<PFN_xrPollEvent>("xrPollEvent")(instance, &event);
            if (status == XR_EVENT_UNAVAILABLE) {
                runtimeMetrics.sample(session, running, focused);
                return;
            }
            xr(status, "xrPollEvent");
            if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) { exit = true; return; }
            if (event.type == XR_TYPE_EVENT_DATA_DISPLAY_REFRESH_RATE_CHANGED_FB) {
                const auto& change = *reinterpret_cast<const XrEventDataDisplayRefreshRateChangedFB*>(&event);
                if (change.toDisplayRefreshRate >= 60.f && change.toDisplayRefreshRate <= 120.f)
                    displayHz = change.toDisplayRefreshRate;
                continue;
            }
            if (event.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) {
                const auto& change = *reinterpret_cast<const XrEventDataReferenceSpaceChangePending*>(&event);
                // Views and hands use LOCAL. The event sets the boundary,
                // not the direction the player wants to face.
                if (change.session == session && change.referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL) {
                    recenters.schedule(change.changeTime);
                    xrLog("LOCAL recenter queued changeTime=" + std::to_string(change.changeTime));
                }
                continue;
            }
            if (event.type != XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) continue;
            auto& change = *reinterpret_cast<XrEventDataSessionStateChanged*>(&event);
            if (change.session != session) continue;
            state = change.state;
            focused = (state == XR_SESSION_STATE_FOCUSED);
            xrLog("OpenXR session state: " + std::to_string(state));
            if (state == XR_SESSION_STATE_READY && !running) {
                XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
                begin.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                xr(fn<PFN_xrBeginSession>("xrBeginSession")(session, &begin), "xrBeginSession");
                running = true;
                runtimeMetrics.begin(session);
                registerCriticalThread("session_ready");
            } else if (state == XR_SESSION_STATE_STOPPING && running) {
                if(beforeStop)beforeStop();
                runtimeMetrics.end(session);
                xr(fn<PFN_xrEndSession>("xrEndSession")(session), "xrEndSession");
                running = false;
            } else if (state == XR_SESSION_STATE_EXITING || state == XR_SESSION_STATE_LOSS_PENDING) {
                exit = true;
            }
            if(state==XR_SESSION_STATE_FOCUSED)registerCriticalThread("session_focused");
        }
    }
};

} // namespace copvr
