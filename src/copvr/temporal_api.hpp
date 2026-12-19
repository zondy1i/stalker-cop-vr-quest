#pragma once
// Engine-side producer. Only plain matrices cross the renderer/bridge boundary.
// X-Ray row matrices have the same storage as transposed GLSL column matrices.
extern "C" {
void copvr_temporal_camera(unsigned eye, unsigned frame, int eligible, const float* invView,
    const float* view, const float* projection, float nearZ, float farZ, float* jitter);
int copvr_temporal_source(int eye,unsigned frame,unsigned position,unsigned depth);
int copvr_temporal_collecting(unsigned frame);
int copvr_temporal_collecting_wind(unsigned frame);
void copvr_temporal_grass(unsigned frame,unsigned variant,const float* wave,const float* wind,const float* constants,
    unsigned vb,unsigned ib,unsigned base,unsigned first,unsigned count,const float* rows,unsigned instances);
int copvr_temporal_model(const void* owner,unsigned frame);
// Register only first-person visuals. World NPCs keep the cheap bone path.
void copvr_temporal_local(unsigned frame,const void* visual);
int copvr_temporal_is_local(unsigned frame,const void* visual);
void copvr_temporal_equipment(unsigned frame,const void* visual,const float* pose,const float* half);
void copvr_temporal_strap(unsigned frame,unsigned slot,const float* xyz,unsigned vertices);
int copvr_temporal_mesh(unsigned frame,const void* visual,const void* part,const float* pose,
    unsigned vb,unsigned ib,unsigned stride,unsigned first,unsigned count,int compact);
float* copvr_temporal_skin(unsigned frame,const void* owner,const void* part,
    unsigned ib,unsigned first,unsigned count,unsigned vertices,int local);
float* copvr_temporal_late(unsigned frame,unsigned slot,unsigned vertices);
void copvr_temporal_bone(const void* owner,unsigned bone,const float* box,const float* radius);
}
