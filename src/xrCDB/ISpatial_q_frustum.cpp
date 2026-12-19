#include "stdafx.h"
#include "ISpatial.h"
#include "Frustum.h"
#include "xrCore/_fbox.h"
#include "xrCore/Threading/Lock.hpp"
#include "xrCore/Threading/ScopeLock.hpp"

#include "SpatialBits.hpp"

class walker
{
public:
    u32 mask;
    const CFrustum* F;
    ISpatial_DB* space;

public:
    walker(ISpatial_DB* _space, u32 _mask, const CFrustum* _F)
    {
        mask = _mask;
        F = _F;
        space = _space;
    }
    void walk(ISpatial_NODE* N, u32 fmask)
    {
        if (fmask && fcvNone == F->testAABB(N->bounds.data(), fmask))
            return;

        // test items
        for (auto& it : N->items)
        {
            if (0 == (it.data->type & mask))
                continue;
            Fsphere& sphere = it.data->sphere;
            u32 tmask = fmask;
            if (tmask && fcvNone == F->testSphere(sphere.P, sphere.R, tmask))
                continue;

            space->q_result->push_back(it.object);
        }

        // recurse
        for (u32 live = N->childMask; live; live &= live - 1)
            walk(N->children[Spatial::firstBit(live)], fmask);
    }
};

void ISpatial_DB::q_frustum(xr_vector<ISpatial*>& R, u32 _o, u32 _mask, const CFrustum& _frustum)
{
    ZoneScoped;
    ScopeLock scope(&cs);
    Stats.Query.Begin();
    q_result = &R;
    q_result->clear();
    walker W(this, _mask, &_frustum);
    W.walk(m_root, _frustum.getMask());
    Stats.Query.End();
}
