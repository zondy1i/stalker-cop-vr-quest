#pragma once

#include "../xrRender/SH_Texture.h"

namespace xray::render::RENDER_NAMESPACE
{
typedef struct
{
    BOOL DepthEnable;
    BOOL DepthWriteMask;
    D3DCMPFUNC DepthFunc;
    BOOL StencilEnable;
    u32 StencilMask;
    u32 StencilWriteMask;
    D3DSTENCILOP StencilFailOp;
    D3DSTENCILOP StencilDepthFailOp;
    D3DSTENCILOP StencilPassOp;
    D3DCMPFUNC StencilFunc;
    u32 StencilRef;
} D3D_DEPTH_STENCIL_STATE;

typedef struct
{
    BOOL BlendEnable;
    D3DBLEND SrcBlend;
    D3DBLEND DestBlend;
    D3DBLENDOP BlendOp;
    D3DBLEND SrcBlendAlpha;
    D3DBLEND DestBlendAlpha;
    D3DBLENDOP BlendOpAlpha;
    u32 ColorMask;
} D3D_BLEND_STATE;

class glState
{
private:
    D3DCULL rasterizerCullMode;
    D3D_DEPTH_STENCIL_STATE m_pDepthStencilState;
    D3D_BLEND_STATE m_pBlendState;
    float m_uiMipLODBias;

    GLuint m_samplerArray[CTexture::mtMaxCombinedShaderTextures];
    u64 m_activeSamplerMask = 0;

public:
    glState();
#ifdef XR_RENDER_GLES
    // Actual backend state, not assumptions derived from the shader name.
    bool orderedDepthWriter() const
    {
        const auto& d=m_pDepthStencilState;
        return solidDepthWriter() && (!d.StencilEnable || d.StencilPassOp==D3DSTENCILOP_KEEP ||
            d.StencilPassOp==D3DSTENCILOP_REPLACE || d.StencilPassOp==D3DSTENCILOP_ZERO);
    }
    bool solidDepthWriter() const
    {
        const auto& d=m_pDepthStencilState;
        const auto& b=m_pBlendState;
        return rasterizerCullMode==D3DCULL_CCW && d.DepthEnable && d.DepthWriteMask &&
            d.DepthFunc==D3DCMP_LESSEQUAL && (!d.StencilEnable ||
            (d.StencilFunc==D3DCMP_ALWAYS && d.StencilFailOp==D3DSTENCILOP_KEEP &&
             d.StencilDepthFailOp==D3DSTENCILOP_KEEP)) &&
            !b.BlendEnable && (b.ColorMask&15)==15;
    }
#endif

    static glState* Create();

    void Apply();
    void Release();

    void UpdateRenderState(u32 name, u32 value);
    void UpdateSamplerState(u32 stage, u32 name, u32 value);
};
} // namespace xray::render::RENDER_NAMESPACE
