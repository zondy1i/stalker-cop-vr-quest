#pragma once
#include "copvr/alpha_reject_source.hpp"

namespace copvr::tilepost {
// A 2D view of one layer, with exactly one level and one sample. The mask
// and the final pass may only share a target if all inputs match that eye.
template<class Target>
inline bool matchingViews(int eye, unsigned width, unsigned height, const Target* output,
    const Target* image, const Target* mask, const Target* position, const Target* depth)
{
    if (eye < 0 || eye > 1) return false;
    for (auto rt : {output, image, mask, position, depth})
    {
        if (!rt || rt->dwWidth != width || rt->dwHeight != height || rt->sampleCount != 1 ||
            !rt->layered.storage() || !rt->pRT || rt->layered.view(unsigned(eye)) != rt->pRT ||
            rt->layered.readView() != rt->pRT)
            return false;
        if (rt != output && rt->layered.storage() == output->layered.storage()) return false;
    }
    return output != image && output != mask && output != position && output != depth &&
        output->fmt == mask->fmt && output->fmt == image->fmt && depth->pZRT == depth->pRT;
}

// Only the stock, include-expanded ES 3.0 NAA+D pair, after post::specialize.
// The quad UVs and VS half-pixel translation must still cancel exactly. Refuse
// shifted UVs, different interpolators and modified distortion/AA code.
inline std::string adapt(const std::string& vs, const std::string& ps)
{
    using namespace alphareject::detail;
    if (ps.compare(0, 15, "#version 300 es") != 0 ||
        ps.find("shader_framebuffer_fetch") != ps.npos || ps.find("copvrTileTap") != ps.npos)
        return {};
    const auto v = lex(vs), f = lex(ps);
    auto signature = [](const std::vector<Token>& tokens, const std::vector<std::string_view>& head,
                        std::uint64_t expected, bool includeAA = false)
    {
        const auto start = find(tokens, head, 0, tokens.size());
        if (start == tokens.size() || find(tokens, head, start + 1, tokens.size()) != tokens.size())
            return false;
        auto open = start + head.size() - 1;
        if (includeAA)
        {
            const auto body = find(tokens, {"c2_out","_main","(","v2p_aa_AA","I",")","{"}, open, tokens.size());
            if (body == tokens.size()) return false;
            open = body + 6;
        }
        unsigned depth = 1;
        for (auto i = open + 1; i < tokens.size(); ++i)
        {
            if (tokens[i].text == "{") ++depth;
            if (tokens[i].text == "}" && !--depth) return hash(tokens, start, i + 1) == expected;
        }
        return false;
    };
    if (!signature(v, {"void","main","(",")","{"}, 0x7a45d4c835cd156aull) ||
        !signature(v, {"v2p_aa_AA","_main","(","v_aa_AA","I",")","{"}, 0xc4720f4dd492ad8eull) ||
        !signature(f, {"void","main","(",")","{"}, 0xe3db71cb043ecb95ull) ||
        !signature(f, {"uniform","float4","copvr_post_aa",";"}, 0xbf0ad3e2f4514043ull, true) ||
        find(f, {"#","define","USE_DISTORT"}, 0, f.size()) == f.size() ||
        find(f, {"#","define","USE_MSAA"}, 0, f.size()) != f.size())
        return {};

    std::string modified = ps;
    auto once = [&](std::string_view from, std::string_view to)
    {
        const auto i = modified.find(from);
        if (i == modified.npos || modified.find(from, i + from.size()) != modified.npos)
            return false;
        modified.replace(i, from.size(), to);
        return true;
    };
    if (!once("#version 300 es", "#version 300 es\n#extension GL_EXT_shader_framebuffer_fetch : require") ||
        !once("layout(location = 0) out vec4 SV_Target;", "layout(location = 0) inout highp vec4 SV_Target;") ||
        !once("float4 distort = tex2D(s_distort, I.Tex0);", R"GLSL(float4 distort = SV_Target;
if (copvr_post_aa.x <= 0.5 && all(equal(distort.xy, vec2(127.0/255.0)))) {
    res.Color = vec4(texelFetch(s_image, ivec2(gl_FragCoord.xy), 0).rgb, 1.0);
    return res;
}
)GLSL"))
        return {};
    // This pass is eligible only with bloom off. Keep the FXAA decision
    // dynamic since history can reset between otherwise identical frames.
    const auto bloom = modified.find("if (copvr_post_aa.y > 0.5)");
    if (bloom == modified.npos) return {};
    modified.resize(bloom);
    modified += "res.Color = float4(img, 1.0);\nreturn res;\n}\n";
    // UVs depend on the fetched tile value. Explicit LOD avoids undefined
    // derivatives, including in the FXAA walk on temporal history resets.
    const auto aa = modified.find("uniform float4 copvr_post_aa;");
    if (aa == modified.npos) return {};
    unsigned taps = 0;
    for (auto at = aa; (at = modified.find("tex2D(", at)) != modified.npos; ++taps)
        modified.replace(at, 5, "copvrTileTap");
    if (taps != 20) return {};
    modified.insert(aa, "vec4 copvrTileTap(sampler2D t,vec2 p){return textureLod(t,p,0.0);}\n");
    return modified;
}
} // namespace copvr::tilepost
