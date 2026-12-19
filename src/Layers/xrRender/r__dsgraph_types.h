#pragma once

#include "xrCore/Containers/FixedMap.h"
#if defined(XR_PLATFORM_ANDROID)
#include "copvr/pass_buckets.hpp"
#endif

namespace xray::render::RENDER_NAMESPACE
{
class dxRender_Visual;

namespace R_dsgraph
{
// Elementary types
struct _NormalItem
{
    float ssa;
#ifdef XR_RENDER_GLES
    // Filled by the visibility producer while the visual is already hot.
    // This uses the padding before the pointer on ARM64.
    u32 visualType;
#endif
    dxRender_Visual* pVisual;
};

struct _MatrixItem
{
    float ssa;
    IRenderable* pObject;
    dxRender_Visual* pVisual;
    Fmatrix Matrix; // matrix (copy)
};

struct _MatrixItemS
{
    // Хак для использования списков инициализации
    // Не используем наследование
    // _MatrixItem begin
    float ssa;
    IRenderable* pObject;
    dxRender_Visual* pVisual;
    Fmatrix Matrix; // matrix (copy)
    // _MatrixItem end
    ShaderElement* se;
};

struct _LodItem
{
    float ssa;
    dxRender_Visual* pVisual;
};

// NORMAL
using mapNormalDirect = xr_vector<_NormalItem>;

struct mapNormalItems : public mapNormalDirect
{
    float ssa;
};

#if defined(XR_PLATFORM_ANDROID)
using mapNormal_T = copvr::PassBuckets<SPass, mapNormalItems>;
#else
using mapNormal_T = xr_fixed_map<SPass*, mapNormalItems>;
#endif
using mapNormalPasses_T = mapNormal_T[SHADER_PASSES_MAX];

// MATRIX
using mapMatrixDirect = xr_vector<_MatrixItem>;

struct mapMatrixItems : public mapMatrixDirect
{
    float ssa;
};

#if defined(XR_PLATFORM_ANDROID)
using mapMatrix_T = copvr::PassBuckets<SPass, mapMatrixItems>;
#else
using mapMatrix_T = xr_fixed_map<SPass*, mapMatrixItems>;
#endif
using mapMatrixPasses_T = mapMatrix_T[SHADER_PASSES_MAX];

// Top level
using mapSorted_T = xr_fixed_map<float, _MatrixItemS>;
using mapHUD_T    = xr_fixed_map<float, _MatrixItemS>;
using mapLOD_T    = xr_fixed_map<float, _LodItem>;
}
} // namespace xray::render::RENDER_NAMESPACE
