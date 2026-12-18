#pragma once

#include "light.h"
#include "Light_Package.h"

namespace xray::render::RENDER_NAMESPACE
{
class CLight_DB
{
private:
    xr_vector<ref_light> v_static;
    xr_vector<ref_light> v_hemi;

public:
    ref_light sun;
    light_Package package;

public:
    void add_light(light* L);

    void Load(IReader* fs);
#if RENDER != R_R1
    void LoadHemi();
#endif
    void Unload();

    light* Create();
    void Update();
#ifdef XR_RENDER_GLES
    void capture_view_selection(xr_vector<light*>& output) const;
    void restore_view_selection(const xr_vector<light*>& selection);
#endif

    CLight_DB();
    ~CLight_DB();
};
} // namespace xray::render::RENDER_NAMESPACE
