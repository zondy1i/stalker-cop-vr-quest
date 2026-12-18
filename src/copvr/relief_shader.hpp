#pragma once
#include <string>

namespace copvr::relief {
// Insert after include expansion, before ESSL conversion. Leave custom shaders
// alone when the corresponding stock function/block is absent.
inline bool roots(std::string& shader)
{
    const auto position = shader.find("O.position", shader.find("tuftDist"));
    const auto at = shader.find("return O;", position);
    if (at == shader.npos || shader.find("c0.w", position) >= at || shader.find("v.misc * consts") == shader.npos ||
        shader.find("copvrRoot") != shader.npos)
        return false;
    // The detail vertex stream already stores local height / clump height.
    // Use this instead of wind-displaced Y or eye depth. Affect only skylight.
    shader.insert(at, R"GLSL(
    float copvrRoot = 1.0 - smoothstep(0.0, 0.80, v.misc.z * consts.x);
    O.position.w *= 1.0 - 0.105 * copvrRoot;
    )GLSL");
    return true;
}

// Rotate the depth cross so straight contacts taper over two distances.
// Cancel opposite slopes on a plane independently of the material normal.
// Reject the entire pair across silhouettes. Only nearby indirect diffuse
// lighting is affected.
inline constexpr char contactTerm[] = R"GLSL(
#if defined(GBUFFER_OPTIMIZATION) && !defined(USE_MSAA) && !defined(SSAO_QUALITY) && !defined(USE_HBAO) && !defined(USE_HDAO) && !defined(USE_SSAO_BLUR)
    if (P.z > 0.08 && P.z < 16.0)
    {
        highp ivec2 copvrPixel = ivec2(gl_FragCoord.xy);
        highp ivec2 copvrEnd = textureSize(s_position, 0) - ivec2(1);
        highp vec4 copvrDelta = P.z - vec4(
            texelFetch(s_position, min(copvrPixel + ivec2(4,2), copvrEnd), 0).z,
            texelFetch(s_position, clamp(copvrPixel + ivec2(-2,4), ivec2(0), copvrEnd), 0).z,
            texelFetch(s_position, max(copvrPixel - ivec2(4,2), ivec2(0)), 0).z,
            texelFetch(s_position, clamp(copvrPixel - ivec2(-2,4), ivec2(0), copvrEnd), 0).z);
        highp vec2 copvrStep = max(abs(copvrDelta.xy), abs(copvrDelta.zw));
        highp vec2 copvrRange = clamp(2.0 - copvrStep / min(0.11, P.z * 0.04), 0.0, 1.0);
        highp vec4 copvrSlope = clamp(copvrDelta * (72.0 / P.z), -1.0, 1.0);
        highp vec2 copvrContact = clamp(copvrSlope.xy + copvrSlope.zw - 0.12, 0.0, 1.0);
        hdiffuse *= 1.0 - 0.055 * dot(copvrContact, copvrRange) * (1.0 - smoothstep(7.0, 16.0, P.z));
    }
#endif
)GLSL";

inline bool contacts(std::string& shader)
{
    constexpr char anchor[] = "hdiffuse *= occ;";
    const auto at = shader.find(anchor);
    if (at == shader.npos || shader.find("gbuffer_load_data( GLD_P(I.tc0.xy") == shader.npos ||
        shader.find("copvrContact") != shader.npos)
        return false;
    shader.insert(at + sizeof(anchor) - 1, contactTerm);
    return true;
}

// Five bilinear lobes approximate a bicubic reconstruction when the original
// texel spans several pixels. Keep the hardware sample for minification,
// grazing angles and alpha. Bound overshoot near high-contrast markings.
inline constexpr char modelSample[] = R"GLSL(
    highp vec2 copvrSize = vec2(textureSize(s_base, 0));
    highp vec2 copvrTexel = tc * copvrSize;
    highp vec2 copvrDx = dFdx(copvrTexel);
    highp vec2 copvrDy = dFdy(copvrTexel);
    highp float copvrSpan = max(dot(copvrDx, copvrDx), dot(copvrDy, copvrDy));
    vec4 copvrBase = tex2D(s_base, tc);
    if (copvrSpan < 1.0)
    {
        highp vec2 p = floor(copvrTexel - 0.5) + 0.5;
        highp vec2 f = copvrTexel - p;
        highp vec2 a = -0.5 * f * (1.0 - f) * (1.0 - f);
        highp vec2 b = -0.5 * f * f * (1.0 - f);
        highp vec2 m = 1.0 - a - b;
        highp vec2 shift = f * (0.5 + f * (2.0 - 1.5 * f)) / m;
        highp vec2 center = (p + shift) / copvrSize;
        highp vec2 lo = (p - 1.0) / copvrSize;
        highp vec2 hi = (p + 2.0) / copvrSize;
        vec3 copvrFine = textureLod(s_base, center, 0.0).rgb * (m.x * m.y)
            + textureLod(s_base, vec2(lo.x, center.y), 0.0).rgb * (a.x * m.y)
            + textureLod(s_base, vec2(hi.x, center.y), 0.0).rgb * (b.x * m.y)
            + textureLod(s_base, vec2(center.x, lo.y), 0.0).rgb * (m.x * a.y)
            + textureLod(s_base, vec2(center.x, hi.y), 0.0).rgb * (m.x * b.y);
        copvrFine /= 1.0 - (a.x + b.x) * (a.y + b.y);
        vec3 copvrCorrection = clamp(copvrFine - copvrBase.rgb, -0.038, 0.038);
        copvrBase.rgb = clamp(copvrBase.rgb + copvrCorrection *
            (0.62 * (1.0 - smoothstep(0.24, 0.94, copvrSpan))), 0.0, 1.0);
    }
    return copvrBase;
)GLSL";

inline bool model(std::string& shader)
{
    constexpr char signature[] = "float4 tbase( float2 tc )";
    constexpr char sample[] = "tex2D( s_base, tc );";
    if (shader.find("copvrSpan") != shader.npos)
        return false;
    bool changed = false;
    // The include expander may repeat the guarded function. Match only the
    // unmodified one-line body in each copy.
    const auto skip = [&](std::size_t pos) { return shader.find_first_not_of(" \t\r\n", pos); };
    for (std::size_t i = 0; (i = shader.find(signature, i)) != shader.npos;)
    {
        i += sizeof(signature) - 1;
        const auto open = skip(i);
        if (open == shader.npos || shader[open] != '{')
            continue;
        const auto start = skip(open + 1);
        if (start == shader.npos || shader.compare(start, 6, "return") != 0)
            continue;
        const auto at = skip(start + 6);
        if (at == shader.npos || shader.compare(at, sizeof(sample) - 1, sample) != 0)
            continue;
        const auto end = skip(at + sizeof(sample) - 1);
        if (end == shader.npos || shader[end] != '}')
            continue;
        shader.replace(start, end - start, modelSample);
        i = start + sizeof(modelSample) - 1;
        changed = true;
    }
    return changed;
}
} // namespace copvr::relief
