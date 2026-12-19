#pragma once
#include <string>
#include <string_view>

namespace copvr::cable
{
// Only the round, opaque cables have radial normals. _04 is an alpha card.
inline bool material(std::string_view name)
{
    constexpr std::string_view prefix = "prop/prop_provod_0";
    return name.size() == prefix.size() + 1 &&
        (name.substr(0, prefix.size()) == prefix || name.substr(0, prefix.size()) == "prop\\prop_provod_0") &&
        name.back() >= '1' && name.back() <= '3';
}

inline bool specialize(std::string& source)
{
    constexpr std::string_view position = "gl_Position = O.hpos;";
    const auto at = source.find(position);
    if (at == std::string::npos || source.find(position, at + position.size()) != std::string::npos ||
        source.find("I.Nh") == std::string::npos || source.find("v_static_Nh") == std::string::npos ||
        source.find("pos_decompression_params2") == std::string::npos ||
        source.find("copvrCablePixel") != std::string::npos)
        return false;

    // A subpixel cable can miss every sample on a stretch of wire. Expand
    // only its projected outline, leaving depth, UVs and shadow casters alone.
    // Approximate a 36 mm diameter at Quest FOV and cap growth at 0.41 px/side.
    source.insert(at + position.size(), R"GLSL(
    vec2 copvrCablePixel = max(gl_Position.w, 0.0) * pos_decompression_params2.zw;
    vec2 copvrCableGrowth = clamp(1.14 * copvrCablePixel - 0.018, vec2(0.0), 0.82 * copvrCablePixel);
    vec3 copvrCableNormal = mul(float3x3(m_WV), unpack_bx2(unpack_D3DCOLOR(v_static_Nh)));
    gl_Position.xy += copvrCableNormal.xy * copvrCableGrowth;
)GLSL");
    return true;
}
}
