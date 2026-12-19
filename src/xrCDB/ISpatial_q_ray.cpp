#include "stdafx.h"
#include "ISpatial.h"
#include "xrCore/_fbox.h"
#include "xrCore/Threading/Lock.hpp"
#include "xrCore/Threading/ScopeLock.hpp"
#include <cstring>

#if defined(XR_ARCHITECTURE_X86) || defined(XR_ARCHITECTURE_X64) || defined(XR_ARCHITECTURE_E2K) || defined(XR_ARCHITECTURE_PPC64)
#include <xmmintrin.h>
#elif defined(XR_ARCHITECTURE_ARM) || defined(XR_ARCHITECTURE_ARM64)
#include "sse2neon/sse2neon.h"
#elif defined(XR_ARCHITECTURE_RISCV)
#include "sse2rvv/sse2rvv.h"
#else
#error Add your platform here
#endif

#include "SpatialBits.hpp"

namespace Spatial
{
struct alignas(16) vec_t : public Fvector3
{
    float pad;
};
// static vec_t	vec_c	( float _x, float _y, float _z)	{ vec_t v; v.x=_x;v.y=_y;v.z=_z;v.pad=0; return v; }

struct alignas(16) ray_t
{
    vec_t pos;
    vec_t inv_dir;
    vec_t fwd_dir;
};

ICF u32 uf(const float& x) { u32 bits; std::memcpy(&bits, &x, sizeof bits); return bits; }
ICF bool isect_fpu(const Fvector& min, const Fvector& max, const ray_t& ray, Fvector& coord)
{
    Fvector MaxT;
    MaxT.x = MaxT.y = MaxT.z = -1.0f;
    bool Inside = true;

    // Find candidate planes.
    if (ray.pos[0] < min[0])
    {
        coord[0] = min[0];
        Inside = FALSE;
        if (uf(ray.inv_dir[0]))
            MaxT[0] = (min[0] - ray.pos[0]) * ray.inv_dir[0]; // Calculate T distances to candidate planes
    }
    else if (ray.pos[0] > max[0])
    {
        coord[0] = max[0];
        Inside = FALSE;
        if (uf(ray.inv_dir[0]))
            MaxT[0] = (max[0] - ray.pos[0]) * ray.inv_dir[0]; // Calculate T distances to candidate planes
    }
    if (ray.pos[1] < min[1])
    {
        coord[1] = min[1];
        Inside = FALSE;
        if (uf(ray.inv_dir[1]))
            MaxT[1] = (min[1] - ray.pos[1]) * ray.inv_dir[1]; // Calculate T distances to candidate planes
    }
    else if (ray.pos[1] > max[1])
    {
        coord[1] = max[1];
        Inside = FALSE;
        if (uf(ray.inv_dir[1]))
            MaxT[1] = (max[1] - ray.pos[1]) * ray.inv_dir[1]; // Calculate T distances to candidate planes
    }
    if (ray.pos[2] < min[2])
    {
        coord[2] = min[2];
        Inside = FALSE;
        if (uf(ray.inv_dir[2]))
            MaxT[2] = (min[2] - ray.pos[2]) * ray.inv_dir[2]; // Calculate T distances to candidate planes
    }
    else if (ray.pos[2] > max[2])
    {
        coord[2] = max[2];
        Inside = FALSE;
        if (uf(ray.inv_dir[2]))
            MaxT[2] = (max[2] - ray.pos[2]) * ray.inv_dir[2]; // Calculate T distances to candidate planes
    }

    // Ray ray.pos inside bounding box
    if (Inside)
    {
        coord = ray.pos;
        return true;
    }

    // Get largest of the maxT's for final choice of intersection
    u32 WhichPlane = 0;
    if (MaxT[1] > MaxT[0])
        WhichPlane = 1;
    if (MaxT[2] > MaxT[WhichPlane])
        WhichPlane = 2;

    // Check final candidate actually inside box (if max < 0)
    if (uf(MaxT[WhichPlane]) & 0x80000000)
        return false;

    if (0 == WhichPlane)
    { // 1 & 2
        coord[1] = ray.pos[1] + MaxT[0] * ray.fwd_dir[1];
        if ((coord[1] < min[1]) || (coord[1] > max[1]))
            return false;
        coord[2] = ray.pos[2] + MaxT[0] * ray.fwd_dir[2];
        if ((coord[2] < min[2]) || (coord[2] > max[2]))
            return false;
        return true;
    }
    if (1 == WhichPlane)
    { // 0 & 2
        coord[0] = ray.pos[0] + MaxT[1] * ray.fwd_dir[0];
        if ((coord[0] < min[0]) || (coord[0] > max[0]))
            return false;
        coord[2] = ray.pos[2] + MaxT[1] * ray.fwd_dir[2];
        if ((coord[2] < min[2]) || (coord[2] > max[2]))
            return false;
        return true;
    }
    if (2 == WhichPlane)
    { // 0 & 1
        coord[0] = ray.pos[0] + MaxT[2] * ray.fwd_dir[0];
        if ((coord[0] < min[0]) || (coord[0] > max[0]))
            return false;
        coord[1] = ray.pos[1] + MaxT[2] * ray.fwd_dir[1];
        if ((coord[1] < min[1]) || (coord[1] > max[1]))
            return false;
        return true;
    }
    return false;
}

// turn those verbose intrinsics into something readable.
#define loadps(mem) _mm_load_ps((const float* const)(mem))
#define storess(ss, mem) _mm_store_ss((float* const)(mem), (ss))
#define minss _mm_min_ss
#define maxss _mm_max_ss
#define minps _mm_min_ps
#define maxps _mm_max_ps
#define mulps _mm_mul_ps
#define subps _mm_sub_ps
#define rotatelps(ps) _mm_shuffle_ps((ps), (ps), 0x39) // a,b,c,d -> b,c,d,a
#define muxhps(low, high) _mm_movehl_ps((low), (high)) // low{a,b,c,d}|high{e,f,g,h} = {c,d,g,h}

static constexpr auto flt_plus_inf = std::numeric_limits<float>::infinity();
alignas(16) static constexpr float ps_cst_plus_inf[4] = { flt_plus_inf, flt_plus_inf, flt_plus_inf, flt_plus_inf },
                                   ps_cst_minus_inf[4] = { -flt_plus_inf, -flt_plus_inf, -flt_plus_inf, -flt_plus_inf };

ICF bool isect_sse(const Fbox& bounds, const ray_t& ray, float& dist)
{
    // you may already have those values hanging around somewhere
    const __m128 plus_inf = loadps(ps_cst_plus_inf), minus_inf = loadps(ps_cst_minus_inf);

    // Two overlapping loads stay inside the six floats of the packed
    // bounds. Only xyz are reduced, lane 3 is ignored.
    static_assert(sizeof(Fbox) == 6 * sizeof(float));
    const __m128 box_min = _mm_loadu_ps(&bounds.vMin.x);
    const __m128 tail = _mm_loadu_ps(&bounds.vMin.z);
    const __m128 box_max = _mm_shuffle_ps(tail, tail, _MM_SHUFFLE(0, 3, 2, 1));
    const __m128 pos = loadps(&ray.pos), inv_dir = loadps(&ray.inv_dir);

    // use a div if inverted directions aren't available
    const __m128 l1 = mulps(subps(box_min, pos), inv_dir);
    const __m128 l2 = mulps(subps(box_max, pos), inv_dir);

    // the order we use for those min/max is vital to filter out
    // NaNs that happens when an inv_dir is +/- inf and
    // (box_min - pos) is 0. inf * 0 = NaN
    const __m128 filtered_l1a = minps(l1, plus_inf);
    const __m128 filtered_l2a = minps(l2, plus_inf);

    const __m128 filtered_l1b = maxps(l1, minus_inf);
    const __m128 filtered_l2b = maxps(l2, minus_inf);

    // now that we're back on our feet, test those slabs.
    __m128 lmax = maxps(filtered_l1a, filtered_l2a);
    __m128 lmin = minps(filtered_l1b, filtered_l2b);

    // unfold back. try to hide the latency of the shufps & co.
    const __m128 lmax0 = rotatelps(lmax);
    const __m128 lmin0 = rotatelps(lmin);
    lmax = minss(lmax, lmax0);
    lmin = maxss(lmin, lmin0);

    const __m128 lmax1 = muxhps(lmax, lmax);
    const __m128 lmin1 = muxhps(lmin, lmin);
    lmax = minss(lmax, lmax1);
    lmin = maxss(lmin, lmin1);

    const bool ret = _mm_comige_ss(lmax, _mm_setzero_ps()) & _mm_comige_ss(lmax, lmin);

    storess(lmin, &dist);
    // storess	(lmax, &rs.t_far);

    return ret;
}

#undef loadps
#undef storess
#undef minss
#undef maxss
#undef minps
#undef maxps
#undef mulps
#undef subps
#undef rotatelps
#undef muxhps

template <bool b_use_sse, bool b_first, bool b_nearest>
class alignas(16) ray_walker
{
public:
    ray_t ray;
    u32 mask;
    float range;
    float range2;
    ISpatial_DB* space;

public:
    ray_walker(ISpatial_DB* _space, u32 _mask, const Fvector& _start, const Fvector& _dir, float _range)
    {
        mask = _mask;
        ray.pos.set(_start);
        ray.inv_dir.set(1.f, 1.f, 1.f).div(_dir);
        ray.fwd_dir.set(_dir);
        ray.pos.pad = ray.inv_dir.pad = ray.fwd_dir.pad = 0;
        if constexpr (!b_use_sse)
        {
            // for FPU - zero out inf
            if (_abs(_dir.x) > flt_eps)
            {
            }
            else
                ray.inv_dir.x = 0;
            if (_abs(_dir.y) > flt_eps)
            {
            }
            else
                ray.inv_dir.y = 0;
            if (_abs(_dir.z) > flt_eps)
            {
            }
            else
                ray.inv_dir.z = 0;
        }
        range = _range;
        range2 = _range * _range;
        space = _space;
    }
    void walk(ISpatial_NODE* N)
    {
        // Actual ray/aabb test
        if constexpr (b_use_sse)
        {
            // use SSE
            float d;
            if (!isect_sse(N->bounds, ray, d))
                return;
            if (d > range)
                return;
        }
        else
        {
            // use FPU
            Fvector P;
            if (!isect_fpu(N->bounds.vMin, N->bounds.vMax, ray, P))
                return;
            if (P.distance_to_sqr(ray.pos) > range2)
                return;
        }

        // test items
        for (auto& it : N->items)
        {
            if (mask != (it.data->type & mask))
                continue;
            Fsphere& sS = it.data->sphere;
            int quantity;
            float afT[2];
            Fsphere::ERP_Result result = sS.intersect(ray.pos, ray.fwd_dir, range, quantity, afT);

            if (result == Fsphere::rpOriginInside || ((result == Fsphere::rpOriginOutside) && (afT[0] < range)))
            {
                if constexpr (b_nearest)
                {
                    switch (result)
                    {
                    case Fsphere::rpOriginInside: range = afT[0] < range ? afT[0] : range; break;
                    case Fsphere::rpOriginOutside: range = afT[0]; break;
                    }
                    range2 = range * range;
                }
                space->q_result->push_back(it.object);
                if constexpr (b_first)
                    return;
            }
        }

        // recurse
        for (u32 live = N->childMask; live; live &= live - 1)
        {
            walk(N->children[firstBit(live)]);
            if constexpr (b_first)
            {
                if (!space->q_result->empty())
                    return;
            }
        }
    }
};
} // namespace Spatial

void ISpatial_DB::q_ray(
    xr_vector<ISpatial*>& R, u32 _o, u32 _mask_and, const Fvector& _start, const Fvector& _dir, float _range)
{
    using namespace Spatial;

    ZoneScoped;
    ScopeLock scope(&cs);
    Stats.Query.Begin();
    q_result = &R;
    q_result->clear();
    if (CPU::HasSSE)
    {
        if (_o & O_ONLYFIRST)
        {
            if (_o & O_ONLYNEAREST)
            {
                ray_walker<true, true, true> W(this, _mask_and, _start, _dir, _range);
                W.walk(m_root);
            }
            else
            {
                ray_walker<true, true, false> W(this, _mask_and, _start, _dir, _range);
                W.walk(m_root);
            }
        }
        else
        {
            if (_o & O_ONLYNEAREST)
            {
                ray_walker<true, false, true> W(this, _mask_and, _start, _dir, _range);
                W.walk(m_root);
            }
            else
            {
                ray_walker<true, false, false> W(this, _mask_and, _start, _dir, _range);
                W.walk(m_root);
            }
        }
    }
    else
    {
        if (_o & O_ONLYFIRST)
        {
            if (_o & O_ONLYNEAREST)
            {
                ray_walker<false, true, true> W(this, _mask_and, _start, _dir, _range);
                W.walk(m_root);
            }
            else
            {
                ray_walker<false, true, false> W(this, _mask_and, _start, _dir, _range);
                W.walk(m_root);
            }
        }
        else
        {
            if (_o & O_ONLYNEAREST)
            {
                ray_walker<false, false, true> W(this, _mask_and, _start, _dir, _range);
                W.walk(m_root);
            }
            else
            {
                ray_walker<false, false, false> W(this, _mask_and, _start, _dir, _range);
                W.walk(m_root);
            }
        }
    }
    Stats.Query.End();
}
