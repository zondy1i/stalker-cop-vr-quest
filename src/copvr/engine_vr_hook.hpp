#pragma once
#include "vr_bridge_api.h"
#include "vr_frame_mode.hpp"
#include "vr_optics_api.hpp"
#include "vr_optics_limits.hpp"

#if defined(XR_PLATFORM_ANDROID)
extern "C" {
    int copvr_initialize(void* device, uint32_t width, uint32_t height);
    int copvr_begin(struct CopVrFrame* frame);
    int copvr_copy_eye(uint32_t eye, void* texture);
    int copvr_copy_ui(void* texture);
    int copvr_end(void);
    void copvr_shutdown(void);
    const char* copvr_error(void);
    void* copvr_get_device(void);
    void* copvr_get_backbuffer(void);
    void copvr_release_backbuffer(void* texture);
    void copvr_sync_camera(int active);
    void copvr_set_ui(int enabled, int eye);
    void* copvr_get_ui_texture(void);
    void copvr_release_ui(void);
    void copvr_set_optics_pass(int active);
    int copvr_copy_optics(void* texture);
    int copvr_get_binocular_view(struct CopVrOpticsView* out);
    int copvr_is_intro(void);
    int copvr_is_ui(void);
    void copvr_update_pointer(void);
    void copvr_update_ui_navigation(void);
}
namespace copvr_engine {
struct Hook {
    bool attempted{}, enabled{}, hadFocus{}, renderingStereo{}, loadingDraw{};
    unsigned long long frames{};
    CopVrInitialize initialize{}; CopVrBegin begin{}; CopVrCopyEye copy{};
    CopVrEnd end{}; CopVrShutdown shutdown{}; CopVrError error{};
    CopVrCopyUI copyUI{}, copyOptics{};
    CopVrGetOptics getOptics{}; using SetOptics = void(*)(int); SetOptics setOptics{};
    using SetUI = void(*)(int, int); SetUI setUI{};
    using GetDevice = void*(*)(); using GetBuffer = void*(*)(); using SyncCamera = void(*)(int); using ReleaseBuffer = void(*)(void*);
    GetDevice getUITexture{}; using ReleaseUI = void(*)(); ReleaseUI releaseUI{};
    GetDevice getDevice{}; GetBuffer getBuffer{}; SyncCamera syncCamera{}; ReleaseBuffer releaseBuffer{};
    using IsIntro = int(*)(); IsIntro isIntro{};
    IsIntro isUI{}; using UpdatePointer = void(*)(); UpdatePointer updatePointer{}, updateUINavigation{};
    ~Hook() { close(); }
    bool requested() const { return strstr(Core.Params, "-copvr") != nullptr; }
    void close() {
        if (releaseUI) releaseUI();
        releaseUI = nullptr; setUI = nullptr; getUITexture = nullptr;
        if (shutdown && enabled) shutdown();
        enabled = false;
    }
    bool load() {
        if (attempted) return enabled;
        attempted = true;
        if (!requested()) return false;
        // The bridge is independent of engine Core.Params. Pass this optional
        // startup experiment explicitly; the regular runtime path stays off.
        ::setenv("COPVR_ANDROID_THREAD_HINTS",std::strstr(Core.Params,"-copvr_android_thread_hints")?"1":"0",1);
        getDevice = &copvr_get_device;
        getBuffer = &copvr_get_backbuffer;
        releaseBuffer = &copvr_release_backbuffer;
        syncCamera = &copvr_sync_camera;
        setUI = &copvr_set_ui;
        getUITexture = &copvr_get_ui_texture;
        releaseUI = &copvr_release_ui;
        setOptics = &copvr_set_optics_pass;
        copyOptics = &copvr_copy_optics;
        getOptics = &copvr_get_binocular_view;
        isIntro = &copvr_is_intro;
        isUI = &copvr_is_ui;
        updatePointer = &copvr_update_pointer;
        updateUINavigation = &copvr_update_ui_navigation;
        initialize = &copvr_initialize;
        begin = &copvr_begin;
        copy = &copvr_copy_eye;
        copyUI = &copvr_copy_ui;
        end = &copvr_end;
        shutdown = &copvr_shutdown;
        error = &copvr_error;
        enabled = initialize(getDevice(), Device.dwWidth, Device.dwHeight) > 0;
        if (!enabled) { Msg("! CoPVR Android: initialization failed: %s", error()); close(); }
        else { Msg("* CoPVR Android: initialized OpenXR GLES, %ux%u per eye", Device.dwWidth, Device.dwHeight); FlushLog(); }
        return enabled;
    }
    void failed(const char* stage) { Msg("! CoPVR %s: %s", stage, error ? error() : "unknown error"); close(); }
};
inline Hook& hook() { static Hook value; return value; }
}
#elif defined(XR_PLATFORM_WINDOWS)
namespace copvr_engine {
struct Hook {
    HMODULE library{}; bool attempted{}, enabled{}, hadFocus{}, renderingStereo{}, loadingDraw{};
    unsigned long long frames{};
    CopVrInitialize initialize{}; CopVrBegin begin{}; CopVrCopyEye copy{};
    CopVrEnd end{}; CopVrShutdown shutdown{}; CopVrError error{};
    CopVrCopyUI copyUI{}, copyOptics{};
    CopVrGetOptics getOptics{}; using SetOptics = void(*)(int); SetOptics setOptics{};
    using SetUI = void(*)(int, int); SetUI setUI{};
    using GetDevice = void*(*)(); using GetBuffer = void*(*)(); using SyncCamera = void(*)(int); using ReleaseBuffer = void(*)(void*);
    GetDevice getUITexture{}; using ReleaseUI = void(*)(); ReleaseUI releaseUI{};
    GetDevice getDevice{}; GetBuffer getBuffer{}; SyncCamera syncCamera{}; ReleaseBuffer releaseBuffer{};
    using IsIntro = int(*)(); IsIntro isIntro{};
    IsIntro isUI{}; using UpdatePointer = void(*)(); UpdatePointer updatePointer{}, updateUINavigation{};
    ~Hook() { close(); }
    bool requested() const { return strstr(Core.Params, "-copvr") != nullptr; }
    template<class T> T proc(HMODULE module, const char* name) { return reinterpret_cast<T>(GetProcAddress(module, name)); }
    void close() {
        if (releaseUI) releaseUI();
        releaseUI = nullptr; setUI = nullptr; getUITexture = nullptr;
        if (shutdown && library) shutdown();
        if (library) FreeLibrary(library);
        library = nullptr; enabled = false;
    }
    bool load() {
        if (attempted) return enabled;
        attempted = true;
        if (!requested()) return false;
        auto renderer = GetModuleHandleA("xrRender_R4.dll");
        if (!renderer) { Msg("! CoPVR: D3D11 renderer_r4 is required"); return false; }
        getDevice = proc<GetDevice>(renderer, "copvr_get_device"); getBuffer = proc<GetBuffer>(renderer, "copvr_get_backbuffer");
        syncCamera = proc<SyncCamera>(renderer, "copvr_sync_camera");
        setUI = proc<SetUI>(renderer, "copvr_set_ui"); getUITexture = proc<GetDevice>(renderer, "copvr_get_ui_texture");
        releaseUI = proc<ReleaseUI>(renderer, "copvr_release_ui");
        setOptics = proc<SetOptics>(renderer, "copvr_set_optics_pass");
        copyOptics = proc<CopVrCopyUI>(renderer, "copvr_copy_optics");
        releaseBuffer = proc<ReleaseBuffer>(renderer, "copvr_release_backbuffer");
        if (auto game = GetModuleHandleA("xrGame.dll")) {
            getOptics = proc<CopVrGetOptics>(game, "copvr_get_binocular_view");
            isIntro = proc<IsIntro>(game, "copvr_is_intro");
            isUI = proc<IsIntro>(game, "copvr_is_ui");
            updatePointer = proc<UpdatePointer>(game, "copvr_update_pointer");
            updateUINavigation = proc<UpdatePointer>(game, "copvr_update_ui_navigation");
        }
        if (!getDevice || !getBuffer || !syncCamera || !releaseBuffer) { Msg("! CoPVR: renderer exports are missing"); return false; }
        string_path path; GetModuleFileNameA(nullptr, path, sizeof(path));
        auto slash = strrchr(path, '\\'); if (!slash) return false;
        *(slash + 1) = 0; xr_strcat(path, "copvr_bridge.dll");
        library = LoadLibraryExA(path, nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!library) { Msg("! CoPVR: bridge load failed: %lu", GetLastError()); return false; }
        initialize = proc<CopVrInitialize>(library, "copvr_initialize"); begin = proc<CopVrBegin>(library, "copvr_begin");
        copy = proc<CopVrCopyEye>(library, "copvr_copy_eye"); end = proc<CopVrEnd>(library, "copvr_end");
        copyUI = proc<CopVrCopyUI>(library, "copvr_copy_ui");
        shutdown = proc<CopVrShutdown>(library, "copvr_shutdown"); error = proc<CopVrError>(library, "copvr_error");
        if (!initialize || !begin || !copy || !copyUI || !setUI || !getUITexture || !releaseUI || !end || !shutdown || !error) { Msg("! CoPVR: incompatible bridge exports"); close(); return false; }
        enabled = initialize(getDevice(), Device.dwWidth, Device.dwHeight) > 0;
        if (!enabled) { Msg("! CoPVR: initialization failed: %s", error()); close(); }
        else { Msg("* CoPVR: initialized on engine D3D11 device, %ux%u per eye", Device.dwWidth, Device.dwHeight); FlushLog(); }
        return enabled;
    }
    void failed(const char* stage) { Msg("! CoPVR %s: %s", stage, error ? error() : "unknown error"); close(); }
};
inline Hook& hook() { static Hook value; return value; }
}
#endif
