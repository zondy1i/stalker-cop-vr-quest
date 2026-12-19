#include "stdafx.h"
#include "ISpatial.h"
#include "xrCore/_fbox.h"
#include "xrCore/Threading/Lock.hpp"
#include "xrCore/Threading/ScopeLock.hpp"

#include "SpatialBits.hpp"

template <bool b_first>
class box_walker
{
public:
    u32 mask;
    Fvector center;
    Fvector size;
    Fbox box;
    ISpatial_DB* space;

public:
    box_walker(ISpatial_DB* _space, u32 _mask, const Fvector& _center, const Fvector& _size)
    {
        mask = _mask;
        center = _center;
        size = _size;
        box.setb(center, size);
        space = _space;
    }

    void walk(ISpatial_NODE* N)
    {
        if (!N->bounds.intersect(box))
            return;

        // test items
        for (auto& it : N->items)
        {
            if (0 == (it.data->type & mask))
                continue;

            Fvector& sC = it.data->sphere.P;
            float sR = it.data->sphere.R;
            Fbox sB;
            sB.set(sC.x - sR, sC.y - sR, sC.z - sR, sC.x + sR, sC.y + sR, sC.z + sR);
            if (!sB.intersect(box))
                continue;

            space->q_result->push_back(it.object);
            if constexpr (b_first)
                return;
        }

        // recurse
        for (u32 live = N->childMask; live; live &= live - 1)
        {
            walk(N->children[Spatial::firstBit(live)]);
            if constexpr (b_first)
            {
                if (!space->q_result->empty())
                    return;
            }
        }
    }
};

void ISpatial_DB::q_box(xr_vector<ISpatial*>& R, u32 _o, u32 _mask, const Fvector& _center, const Fvector& _size)
{
    ZoneScoped;
    ScopeLock scope(&cs);
    Stats.Query.Begin();
    q_result = &R;
    q_result->clear();
    if (_o & O_ONLYFIRST)
    {
        box_walker<true> W(this, _mask, _center, _size);
        W.walk(m_root);
    }
    else
    {
        box_walker<false> W(this, _mask, _center, _size);
        W.walk(m_root);
    }
    Stats.Query.End();
}

void ISpatial_DB::q_sphere(xr_vector<ISpatial*>& R, u32 _o, u32 _mask, const Fvector& _center, const float _radius)
{
    ZoneScoped;
    Fvector _size = {_radius, _radius, _radius};
    q_box(R, _o, _mask, _center, _size);
}
