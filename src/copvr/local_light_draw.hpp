#pragma once
#include "local_volume.hpp"
#include "local_light_programs.hpp"

namespace xray::render::RENDER_NAMESPACE {
inline bool copvrHasLightProgram(const ref_shader& shader,unsigned index,std::string_view expected)
{
    if (!shader || !shader->E[index]) return false;
    const auto& passes=shader->E[index]->passes;
    if (passes.size()!=1 || !passes[0] || !passes[0]->pp) return false;
    auto& program=*passes[0]->pp;
    return program.pp && program.cName.c_str() && expected==program.cName.c_str();
}

// The stock mask draws the back and front faces separately on depth failure.
// Outside a closed, unclipped volume we can instead mark on entry <= scene Z
// and test exit > scene Z during lighting. With the eye inside there is no
// entrance in front of it. Near-plane intersections need both original masks.
template<class Draw>
inline copvr::local::Mode copvrLocalMasks(CBackend& cmd, light* source, bool point, const ref_shader& shader,
    ref_shader& masks, unsigned marker, Draw&& draw)
{
    using namespace copvr::local;
    static const bool enabled=strstr(Core.Params,"-copvr_native_light")!=nullptr;
    const auto& options=RImplementation.o;
    if (!enabled || options.msaa || options.nvstencil || !options.fp16_blend || !options.gbuffer_opt ||
        marker<5 || marker>255 || (marker&1)==0 || options.mt_render)
        return Mode::standard;
    if (point ? (source->flags.type!=IRender_Light::POINT || source->flags.bShadow) :
        (source->flags.type!=IRender_Light::SPOT || (source->flags.bShadow && source->X.S.transluent)))
        return Mode::standard;

    const bool shadow=source->flags.bShadow;
    const bool full=shadow && source->X.S.size==u32(options.smapsize);
    const unsigned element=shadow ? (full ? SE_L_FULLSIZE : SE_L_NORMAL) : SE_L_UNSHADOWED;
    const unsigned bit=point ? pointPS : !shadow ? spotPS : full ? fullPS : shadowPS;
    const unsigned mask=point ? SE_MASK_POINT : SE_MASK_SPOT;
    if (!programs.ready(bit) || !copvrHasLightProgram(masks,mask,"accum_mask|dumb|null") ||
        !copvrHasLightProgram(shader,element,point ? "accum_volume|accum_omni_unshadowed_nomsaa|null" :
            !shadow ? "accum_volume|accum_spot_unshadowed_nomsaa|null" :
            full ? "accum_volume|accum_spot_fullsize_nomsaa|null" : "accum_volume|accum_spot_normal_nomsaa|null"))
        return Mode::standard;
    const Mode mode=classify(point ? Shape::sphere : Shape::cone,cmd.xforms.m_wv,cmd.xforms.m_p);
    if (mode==Mode::entry)
    {
        cmd.set_Element(masks->E[mask]);
        cmd.set_CullMode(CULL_CCW);
        cmd.set_Stencil(TRUE,D3DCMP_LESSEQUAL,marker,0x01,0xff,
            D3DSTENCILOP_KEEP,D3DSTENCILOP_REPLACE,D3DSTENCILOP_KEEP);
        draw();
    }
    if (mode!=Mode::standard)
    {
        static unsigned logged=0;
        const unsigned flag=1u<<static_cast<unsigned>(mode);
        if (!(logged&flag))
        {
            logged|=flag;
            Msg("* CoPVR local light: %s draws=%d",point?"point":"spot",mode==Mode::inside ? 1 : 2);
        }
    }
    return mode;
}

template<class Draw>
inline void copvrLightExit(CBackend& cmd,unsigned marker,copvr::local::Mode mode,Draw&& draw)
{
    // All supported lighting passes normally use ALWAYS and no depth writes.
    // The accumulator is additive. Only the marker's low bit survives as
    // scene membership for subsequent lights, which have a higher ID.
    const bool inside=mode==copvr::local::Mode::inside;
    cmd.set_ZFunc(D3DCMP_GREATER);
    cmd.set_Stencil(TRUE,D3DCMP_EQUAL,inside ? 1u : marker,inside ? 0x01 : 0xff,0x00);
    draw();
    cmd.set_ZFunc(D3DCMP_ALWAYS);
}
} // namespace xray::render::RENDER_NAMESPACE
