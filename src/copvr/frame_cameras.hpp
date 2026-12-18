#pragma once
#include <cstring>

// Include after the renderer, stereo_camera.hpp and stereo_target_views.hpp.
extern "C" void copvr_set_ui(int, int);
extern "C" int copvr_motion_view_index();

namespace copvr::pipeline
{
// One instance per copvrRenderPrimaryPair call, on the render producer only.
// The first installation of EACH eye must still use copvr_sync_camera(1).
// That path dispatches the same-frame detail task and constructs ViewBase.
class CameraPair
{
    static constexpr unsigned planeCount = 5; // LRTB + FAR
    struct State
    {
        Fvector position, direction, top, right;
        Fmatrix view, project, invView, full, invFull;
        CFrustum::fplane planes[planeCount];
    };
    State eyes[2];
    const u32 frame = Device.dwFrame;
    unsigned captured = 0;

    bool current() const
    {
        return stereo::active && stereo::frame == frame && Device.dwFrame == frame;
    }

    template<class T> static bool equal(const T& a, const T& b)
    {
        return std::memcmp(&a, &b, sizeof(T)) == 0;
    }

public:
    // Called immediately after the ordinary camera refresh, before changing
    // the render graph. Only live frustum planes contain valid values.
    bool capture(unsigned eye, const CFrustum& base)
    {
        if (eye >= 2 || !current() || base.p_count != planeCount ||
            copvr_motion_view_index() != int(eye))
            return false;
        if (captured & (1u << eye))
            return matches(eye, base);
        auto& dst = eyes[eye];
        dst.position = Device.vCameraPosition;
        dst.direction = Device.vCameraDirection;
        dst.top = Device.vCameraTop;
        dst.right = Device.vCameraRight;
        dst.view = Device.mView;
        dst.project = Device.mProject;
        dst.invView = Device.mInvView;
        dst.full = Device.mFullTransform;
        dst.invFull = Device.mInvFullTransform;
        for (unsigned i = 0; i < planeCount; ++i)
            dst.planes[i] = base.planes[i];
        captured |= (1u << eye);
        return true;
    }

    bool ready() const { return captured == 3 && current(); }

    // Restricted to validated static queues after both visibility builds.
    // The caller must select slices before any mono fallback target bind.
    // The multiview FBO writes both eyes, with static-only samplers.
    // The caller must still reset constants, SetCacheXform and restore material.
    bool install(unsigned eye, CFrustum& base) const
    {
        if (eye >= 2 || !ready())
            return false;
        const auto& src = eyes[eye];
        Device.vCameraPosition = src.position;
        Device.vCameraDirection = src.direction;
        Device.vCameraTop = src.top;
        Device.vCameraRight = src.right;
        Device.mView = src.view;
        Device.mProject = src.project;
        Device.mInvView = src.invView;
        Device.mFullTransform = src.full;
        Device.mInvFullTransform = src.invFull;
        copvr_set_ui(0, int(eye));
        base.p_count = planeCount;
        for (unsigned i = 0; i < planeCount; ++i)
            base.planes[i] = src.planes[i];
        return true;
    }

    // For comparison with a subsequent, independently recomputed ordinary
    // installation of this eye. Do not compare unused planes or struct padding.
    bool matches(unsigned eye, const CFrustum& base) const
    {
        if (eye >= 2 || !(captured & (1u << eye)) || !current() ||
            base.p_count != planeCount || copvr_motion_view_index() != int(eye))
            return false;
        const auto& src = eyes[eye];
        if (!equal(src.position, Device.vCameraPosition) ||
            !equal(src.direction, Device.vCameraDirection) ||
            !equal(src.top, Device.vCameraTop) ||
            !equal(src.right, Device.vCameraRight) ||
            !equal(src.view, Device.mView) ||
            !equal(src.project, Device.mProject) ||
            !equal(src.invView, Device.mInvView) ||
            !equal(src.full, Device.mFullTransform) ||
            !equal(src.invFull, Device.mInvFullTransform))
            return false;
        for (unsigned i = 0; i < planeCount; ++i)
        {
            const auto& a = src.planes[i];
            const auto& b = base.planes[i];
            if (!equal(a.n, b.n) || !equal(a.d, b.d) || a.aabb_overlap_id != b.aabb_overlap_id)
                return false;
        }
        return true;
    }
};
}
