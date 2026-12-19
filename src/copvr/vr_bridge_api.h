#pragma once
#include <stdint.h>
#define COPVR_ABI 2u
struct CopVrEye {
    float position[3],direction[3],up[3];
    float left,right,upAngle,downAngle;
};
struct CopVrFrame { uint32_t abi,render,focused,menu; struct CopVrEye eyes[2]; };
typedef int (*CopVrInitialize)(void* device,uint32_t width,uint32_t height);
typedef int (*CopVrBegin)(struct CopVrFrame* frame);
typedef int (*CopVrCopyEye)(uint32_t eye,void* texture);
typedef int (*CopVrEnd)(void);
typedef void (*CopVrShutdown)(void);
typedef const char* (*CopVrError)(void);

#define COPVR_CONTROLS_ABI 1u
struct CopVrHand {
    uint32_t valid;
    float trigger,squeeze;
    float aimPosition[3],aimDirection[3],aimUp[3],gripPosition[3];
};
struct CopVrControls { uint32_t abi,active; uint64_t timestampMs; struct CopVrHand hands[2]; };
typedef int (*CopVrGetControls)(struct CopVrControls* controls);
// Optional extension: keep the original controls ABI intact for older clients.
#define COPVR_GRIP_ABI 1u
struct CopVrGripPose { uint32_t valid; float direction[3],up[3]; };
struct CopVrGrips { uint32_t abi,active; uint64_t timestampMs; struct CopVrGripPose hands[2]; };
typedef int (*CopVrGetGrips)(struct CopVrGrips* grips);
// Optional copvr_get_ui_controls export uses the same layout. It is active
// only for an in-game overlay, never for gameplay input or the main menu.
typedef int (*CopVrPulse)(uint32_t hand,float amplitude,uint32_t milliseconds);

#define COPVR_POINTER_ABI 1u
struct CopVrPointer { uint32_t abi,active; uint64_t timestampMs; float x,y,trigger; uint32_t hand; };
typedef int (*CopVrGetPointer)(struct CopVrPointer* pointer);

#define COPVR_HEAD_ABI 1u
struct CopVrHead { uint32_t abi,active; uint64_t timestampMs; float position[3],direction[3],up[3]; };
typedef int (*CopVrGetHead)(struct CopVrHead* head);

#define COPVR_NAV_ABI 1u
enum CopVrButton { COPVR_A=1, COPVR_B=2, COPVR_X=4, COPVR_Y=8, COPVR_LSTICK=16, COPVR_RSTICK=32, COPVR_MENU=64, COPVR_USE=128, COPVR_HOLSTER=256, COPVR_RELOAD=512 };
struct CopVrNavigation { uint32_t abi,active; uint64_t timestampMs; float moveX,moveY,turnX,scrollY; uint32_t buttons,tracked; };
typedef int (*CopVrGetNavigation)(struct CopVrNavigation* navigation);
typedef int (*CopVrCopyUI)(void* texture);

// systemRecenter describes the current serial. Reset the player's stance
// once per system change, never on a normal tracking sample.
#define COPVR_HEIGHT_ABI 2u
struct CopVrHeight { uint32_t abi,active; uint64_t timestampMs; float standingEyeHeight; uint32_t floorValid,serial,systemRecenter; };
typedef int (*CopVrGetHeight)(struct CopVrHeight* height);
typedef int (*CopVrCalibrateHeight)(void);

#if defined(__ANDROID__) || defined(XR_PLATFORM_ANDROID)
#ifdef __cplusplus
extern "C" {
#endif
int copvr_initialize(void* device, uint32_t width, uint32_t height);
int copvr_begin(struct CopVrFrame* frame);
int copvr_copy_eye(uint32_t eye, void* texture);
int copvr_copy_ui(void* texture);
int copvr_end(void);
void copvr_shutdown(void);
const char* copvr_error(void);
int copvr_get_controls(struct CopVrControls* controls);
int copvr_input_gap(void);
int copvr_get_ui_controls(struct CopVrControls* controls);
int copvr_get_grips(struct CopVrGrips* grips);
int copvr_pulse(uint32_t hand, float amplitude, uint32_t milliseconds);
int copvr_get_pointer(struct CopVrPointer* pointer);
int copvr_get_head(struct CopVrHead* head);
int copvr_get_navigation(struct CopVrNavigation* navigation);
int copvr_get_height(struct CopVrHeight* height);
int copvr_calibrate_height(void);
void copvr_profile_stage(const char* name, int begin);
void copvr_profile_set_frame(uint64_t frame);
int copvr_current_eye(void);
void copvr_set_ui(int enabled, int eye);
void copvr_release_ui(void);
void* copvr_get_ui_texture(void);
int copvr_ui_begin(void);
void copvr_ui_end(void);
int copvr_wrist_begin(int side);
void copvr_wrist_end(void);
void* copvr_get_wrist_texture(int side);
int copvr_binocular_pass(void);
int copvr_optics_pass(void);
int copvr_optics_ready(int eye);
void copvr_set_optics_pass(int active);
int copvr_copy_optics(void* texture);
int copvr_set_watch_quad(int active, const float pos[3], const float right[3], const float up[3], const float normal[3],
    float width, float height, const uint8_t* rgbaPixels, uint32_t texW, uint32_t texH);
int copvr_watch_upload_rgba(const uint8_t* rgba, uint32_t w, uint32_t h, int dirty);
#if defined(XR_PLATFORM_ANDROID)
// Only the renderer's persistent watch canvas can be lent to the GL thread.
// Check before every write, including a full replacement after validation.
int copvr_watch_begin_write(void);
int copvr_watch_upload_static_rgba(const uint8_t* rgba, uint32_t w, uint32_t h, int dirty);
#endif
int copvr_set_pda_panel(int active, const float pos[3], const float right[3], const float up[3], const float normal[3],
    float width, float height, float u0, float vTop, float u1, float vBot);
int copvr_set_pda_passive_quad(int active, const float pos[3], const float right[3], const float up[3], const float normal[3],
    float width, float height, float u0, float vTop, float u1, float vBot, void* glTexture);
#ifdef __cplusplus
}
#endif
#endif
