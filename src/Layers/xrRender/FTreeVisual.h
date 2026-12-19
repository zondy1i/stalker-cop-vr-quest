#pragma once

#include "FBasicVisual.h"
#ifdef XR_RENDER_GLES
#include "xrCore/FMesh.hpp"
#if defined(XR_PLATFORM_ANDROID)
#include <memory>
namespace copvr::terrainocclusion { struct Run; }
namespace copvr::leafpackets { struct Run; }
#endif
#endif

struct FSlideWindowItem;

namespace xray::render::RENDER_NAMESPACE
{
struct LeafConePlacement;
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
#if defined(XR_RENDER_GLES) && defined(XR_PLATFORM_ANDROID)
    // Only the original level visuals own these buffers. Copies, dynamic
    // models, shadow passes and ordinary mono draws keep the source mesh.
    std::shared_ptr<VertexStagingBuffer> leafBuffer;
    std::shared_ptr<LeafConePlacement> leafCones;
    ref_geom leafGeometry;
    u32 leafBase{};
    float leafScale{};
#endif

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
#if defined(XR_PLATFORM_ANDROID)
    static bool cacheWorldLeaves();
    static bool retainLeafIndices();
    static bool retainTreeVertices(const VertexElement* format);
    static void prepareWorldLeaves(const xr_vector<dxRender_Visual*>& visuals);
    bool worldLeafReady() const;
    void renderWorldLeaf(CBackend& cmd_list, float lod, unsigned eyeMask = 0,
        copvr::terrainocclusion::Run* terrain = nullptr, copvr::leafpackets::Run* packets = nullptr);
#endif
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
    const FSlideWindowItem* leafSlides() const { return pSWI; }
    bool worldLeafWindowsValid() const { return pSWI && pSWI->sw && last_lod<pSWI->count; }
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
