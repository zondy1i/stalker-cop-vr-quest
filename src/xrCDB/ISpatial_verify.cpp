#include "stdafx.h"
#include "ISpatial.h"

extern Fvector c_spatial_offset[8];

class verify_walker
{
public:
    u32 o_count{};
    u32 n_count{};

public:
    void walk(ISpatial_NODE* N, Fvector& n_C, float n_R)
    {
        // test items
        n_count += 1;
        o_count += N->items.size();
#ifdef DEBUG
        const float r = 2 * n_R;
        VERIFY(N->bounds.x1 == n_C.x - r && N->bounds.x2 == n_C.x + r);
        VERIFY(N->bounds.y1 == n_C.y - r && N->bounds.y2 == n_C.y + r);
        VERIFY(N->bounds.z1 == n_C.z - r && N->bounds.z2 == n_C.z + r);
        for (const auto& item : N->items)
        {
            VERIFY(&item.object->GetSpatialData() == item.data);
            VERIFY(item.data->node_ptr == N);
        }
#endif

        // recurse
        float c_R = n_R / 2;
        for (u32 octant = 0; octant < 8; octant++)
        {
            VERIFY(!!(N->childMask & (1u << octant)) == !!N->children[octant]);
            if (0 == N->children[octant])
                continue;
            VERIFY(N->children[octant]->parent == N && N->children[octant]->parentOctant == octant);
            Fvector c_C;
            c_C.mad(n_C, c_spatial_offset[octant], c_R);
            walk(N->children[octant], c_C, c_R);
        }
    }
};

bool ISpatial_DB::verify()
{
    verify_walker W;
    W.walk(m_root, m_center, m_bounds);
    bool bResult = (W.o_count == Stats.ObjectCount) && (W.n_count == Stats.NodeCount);
    VERIFY(bResult);
    return bResult;
}
