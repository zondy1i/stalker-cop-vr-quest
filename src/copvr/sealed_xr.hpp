#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include "temporal_frame.hpp"

// Included after the platform OpenXR host. Build the pointer graph in its
// final storage. No XR pointers may refer to a producer stack frame.
namespace copvr {
struct FrameLayers {
    FrameLayers() = default;
    FrameLayers(const FrameLayers&) = delete;
    FrameLayers& operator=(const FrameLayers&) = delete;
    std::array<XrCompositionLayerProjectionView, 2> projection{{
        {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}, {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}}};
    XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
#if defined(__ANDROID__)
    std::array<XrCompositionLayerSpaceWarpInfoFB,2> warp{};
    XrCompositionLayerSettingsFB layerSettings{XR_TYPE_COMPOSITION_LAYER_SETTINGS_FB};
#endif
    XrCompositionLayerQuad panel{XR_TYPE_COMPOSITION_LAYER_QUAD};
    std::array<XrCompositionLayerQuad, 2> beamLayers{{
        {XR_TYPE_COMPOSITION_LAYER_QUAD}, {XR_TYPE_COMPOSITION_LAYER_QUAD}}};
    XrCompositionLayerQuad watchLayer{XR_TYPE_COMPOSITION_LAYER_QUAD};
    XrCompositionLayerQuad pdaPassiveLayer{XR_TYPE_COMPOSITION_LAYER_QUAD};
    std::array<const XrCompositionLayerBaseHeader*, 6> layers{};
    XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
};

#if defined(__ANDROID__)
// One slot, published by the GL queue and reclaimed after its join. Host,
// swapchains and source storage remain alive until the producer retires it.
struct SealedXr {
    struct Packet {
        FrameLayers composition;
        temporal::Frame motion;
        Host* owner{};
        GLuint storage{};
        uint64_t frame{};
    };
    std::optional<Packet> packet;
    char error[320]{};
};
#endif
}
