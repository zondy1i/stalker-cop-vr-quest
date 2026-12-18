#pragma once

#include "FBasicVisual.h"
#ifdef XR_RENDER_GLES
#include "xrCore/FMesh.hpp"
#endif

struct FSlideWindowItem;

namespace xray::render::RENDER_NAMESPACE
{
class FTreeVisual : public dxRender_Visual, public IRender_Mesh
{
private:
    struct _5color
    {
        Fvector rgb; // - all static lighting
        float hemi; // - hemisphere
        float sun; // - sun
    };

protected:
    _5color c_scale;
    _5color c_bias;
    Fmatrix xform;

public:
    virtual void Render(CBackend& cmd_list, float LOD, bool use_fast_geo) override; // LOD - Level Of Detail  [0.0f - min, 1.0f - max], Ignored
    virtual void Load(LPCSTR N, IReader* data, u32 dwFlags);
    virtual void Copy(dxRender_Visual* pFrom);
    virtual void Release();

    FTreeVisual(void);
    virtual ~FTreeVisual(void);
#ifdef XR_RENDER_GLES
    void stereo_view_transform(Fmatrix& result, const Fmatrix& view) const { result.mul_43(view, xform); }
    void stereo_stream_record(float* data,const Fmatrix& left,const Fmatrix& right,unsigned mask) const;
    void stereo_native_record(float* world,float* scale,float* bias,float* sun) const;
#endif
};

class FTreeVisual_ST : public FTreeVisual
{
    typedef FTreeVisual inherited;

public:
    FTreeVisual_ST(void);
    virtual ~FTreeVisual_ST(void);

    virtual void Render(CBackend& cmd_list, float LOD, bool use_fast_geo) override; // LOD - Level Of Detail  [0.0f - min, 1.0f - max], Ignored
    virtual void Load(LPCSTR N, IReader* data, u32 dwFlags);
    virtual void Copy(dxRender_Visual* pFrom);
    virtual void Release();

private:
    FTreeVisual_ST(const FTreeVisual_ST& other);
    void operator=(const FTreeVisual_ST& other);
};

class FTreeVisual_PM : public FTreeVisual
{
    typedef FTreeVisual inherited;

private:
    FSlideWindowItem* pSWI;
    u32 last_lod;

public:
    FTreeVisual_PM(void);
    virtual ~FTreeVisual_PM(void);
#ifdef XR_RENDER_GLES
    u32 stereo_lod_state() const { return last_lod; }
    u32 stereo_selected_lod(float lod) const
    {
        return lod >= 0.f ? u32(iFloor((1.f - lod) * float(pSWI->count - 1) + 0.5f)) : last_lod;
    }
    void restore_stereo_lod_state(u32 value) { last_lod=value; }
    bool stereo_stream_range(float lod,u32& first,u32& vertices,u32& primitives,u32& selected) const;
#endif

    virtual void Render(CBackend& cmd_list, float LOD, bool use_fast_geo) override; // LOD - Level Of Detail  [0.0f - min, 1.0f - max], Ignored
    virtual void Load(LPCSTR N, IReader* data, u32 dwFlags);
    virtual void Copy(dxRender_Visual* pFrom);
    virtual void Release();

private:
    FTreeVisual_PM(const FTreeVisual_PM& other);
    void operator=(const FTreeVisual_PM& other);
};

const int FTreeVisual_tile = 16;
const int FTreeVisual_quant = 32768 / FTreeVisual_tile;
} // namespace xray::render::RENDER_NAMESPACE
