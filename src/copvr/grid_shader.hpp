#pragma once
#include <cstring>

namespace copvr::grid {
// Static cutout materials in Zaton. Exclude opaque uses of these textures
// at the blender as well as textures for normals, details and HUD elements.
inline bool material(const char* path)
{
    const char* name=path;
    for (auto p=path; *p; ++p)
        if (*p=='/' || *p=='\\') name=p+1;
    const auto length=std::strcspn(name,".");
    if (name[length] && std::strcmp(name+length,".dds")) return false;
    const auto is=[&](const char* mask){
        return length==std::strlen(mask) && !std::strncmp(name,mask,length);
    };
    return is("mtl_fence_01") || is("mtl_fence_03") ||
           is("mtl_floor_fence_01") || is("mtl_reshetka_pot_01");
}

// Keep the stock vertex shaders and lighting inputs. Alpha is the fraction
// of the pixel covered by metal, so it must not mix in a glass reflection.
// Fully open holes must not replace the background depth sent to AppSW.
inline constexpr char lightmapped[]=R"GLSL(
#include "common.h"
#include "iostructs\p_lmape.h"
float4 _main(v2p I)
{
    float4 base=tex2D(s_base,I.tc0);
    float4 baked=tex2D(s_lmap,I.tc1);
    float3 hemi=I.c0*p_hemi(I.tc2);
    if (base.a<0.06) discard;
    float3 light=L_ambient.rgb+baked.rgb+I.c1*baked.a+hemi;
    return float4(lerp(fog_color.rgb,light*base.rgb*2.0,I.fog),base.a);
}
)GLSL";

inline constexpr char vertexLit[]=R"GLSL(
#include "common.h"
#include "iostructs\p_vert.h"
float4 _main(v2p I)
{
    float4 base=tex2D(s_base,I.Tex0);
    if (base.a<0.06) discard;
    return float4(lerp(fog_color.rgb,I.c0*base.rgb*2.0,I.fog),base.a);
}
)GLSL";
}
