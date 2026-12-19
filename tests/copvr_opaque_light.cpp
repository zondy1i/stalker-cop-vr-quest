#include <cassert>
#include <cstdio>
#include <string>
#include "copvr/opaque_light.hpp"
#include "copvr/sun_cuboid.hpp"

namespace {
using namespace copvr::opaque;
struct Output {
    int cascade=-1;
    unsigned stencil=0;
};
Output reference(bool surface,bool lit,unsigned coverage,unsigned depths)
{
    Output out;
    out.stencil=surface ? (lit ? 5 : 1) : 0;
    for (unsigned i=0;i<3;i++)
    {
        if (!(coverage & depths & (1u<<i)) || out.stencil<5) continue;
        out.cascade=int(i);
        if (i<2) out.stencil&=1u;
    }
    return out;
}
Output integrated(bool surface,bool lit,unsigned coverage,unsigned depths)
{
    Output out;
    out.stencil=surface ? geometry : 0;
    for (unsigned i=0;i<3;i++)
    {
        if (!(coverage & depths & (1u<<i)) || (out.stencil & stencilMask)!=geometry) continue;
        if (lit) out.cascade=int(i);
        if (i<2) out.stencil^=visited;
    }
    return out;
}
void consumers(unsigned a,unsigned b)
{
    // Geometry coverage, deferred resolve, and all later local light IDs.
    assert((a&1)==(b&1));
    assert((a>=1)==(b>=1));
    for (unsigned marker=7;marker<=255;marker+=2)
    {
        assert((a>=marker)==(b>=marker));
        assert((a==marker)==(b==marker));
        // A written light volume replaces the full marker; a stencil or
        // depth failure leaves the prior state unchanged or restores 1.
        assert(((a&1)?marker:a)==((b&1)?marker:b));
    }
}
}
int main()
{
    using namespace copvr::opaque;
    static_assert(geometry==1 && visited==4 && stencilMask==5);
    // Exactly one copy of each oriented edge of a closed cuboid.
    unsigned edges[8][8]{},directed=0;
    for (auto& f:copvr::sunvolume::faces)
        for (int i=0;i<3;i++)
        {
            const auto a=f[i],b=f[(i+1)%3];
            assert(a<8 && b<8 && a!=b);
            ++edges[a][b];
        }
    for (int a=0;a<8;a++)
        for (int b=0;b<8;b++)
        {
            assert(edges[a][b]<=1 && edges[a][b]==edges[b][a]);
            directed+=edges[a][b];
        }
    assert(directed==36);
    assert(identify("accum_sun_mask_nomsaa")==Pass::mask);
    assert(identify("accum_sun_near_nomsaa_nominmax")==Pass::inner);
    assert(identify("accum_sun_far_nomsaa")==Pass::outer);
    assert(identify("combine_1_nomsaa")==Pass::environment);
    for (auto name : {"accum_sun_far_nomsaa_1","accum_sun_near_nomsaa_minmax",
                      "combine_1","accum_sun_mask","accum_sun_near","custom"})
        assert(identify(name)==Pass::other);
    for (auto name : {"accum_sun_mask_nomsaa","accum_sun_near_nomsaa_nominmax",
                      "accum_sun_far_nomsaa","combine_1_nomsaa"})
        for (auto prefix : {"","#define USE_MSAA 1\n","#define USE_SJITTER 1\n","#define SUN_QUALITY 1\n"})
        {
            const std::string mod=std::string(prefix)+"#define GBUFFER_OPTIMIZATION 1\n"
                "#undef MSAA_OPTIMIZATION\n void main(){ /* unknown source */ }";
            auto s=mod;
            assert(!specialize(s,name) && s==mod);
        }
    unsigned count=0;
    for (bool surface : {false,true})
        for (bool lit : {false,true})
            for (unsigned coverage=0;coverage<8;coverage++)
                for (unsigned depths=0;depths<8;depths++)
                {
                    const auto a=reference(surface,lit,coverage,depths);
                    const auto b=integrated(surface,lit,coverage,depths);
                    assert(a.cascade==b.cascade);
                    consumers(a.stencil,b.stencil);
                    count++;
                }
    std::printf("PASS sun coverage/depth paths=%u, later IDs=125, unknown programs unchanged\n",count);
}
