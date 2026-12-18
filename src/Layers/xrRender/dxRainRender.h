#pragma once

#include "Include/xrRender/RainRender.h"
#include "copvr/rain_step.hpp"

namespace xray::render::RENDER_NAMESPACE
{
class dxRainRender : public IRainRender
{
public:
    dxRainRender();
    virtual ~dxRainRender();
    virtual void Copy(IRainRender& _in);

    virtual void Render(CEffect_Rain& owner);

    virtual const Fsphere& GetDropBounds() const;

private:
    copvr::RainStep vrStep;
    // Visualization	(rain)
    ref_shader SH_Rain;
    ref_geom hGeom_Rain;

    // Visualization	(drops)
    IRender_DetailModel* DM_Drop;
    ref_geom hGeom_Drops;
};
} // namespace xray::render::RENDER_NAMESPACE
