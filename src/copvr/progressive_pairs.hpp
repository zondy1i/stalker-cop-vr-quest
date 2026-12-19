#pragma once
#include "material_stereo_plan.hpp"
#include <cmath>

namespace copvr::progressive
{
struct Savings
{
    unsigned pairs{},triangles{};
};

// Render(..., false) uses this non-fast slide window and writes last_lod.
// Equal index ranges alone are insufficient when SWI IDs differ.
template<class Mesh,class Item,class Lod>
inline unsigned commonTriangles(const Item& a,const Item& b,unsigned type,Lod lod)
{
    if (!a.pVisual || a.pVisual!=b.pVisual || a.visualType!=type ||
        b.visualType!=type || a.pVisual->getType()!=type ||
        !(a.ssa>=0.f && b.ssa>=0.f) || !std::isfinite(a.ssa) || !std::isfinite(b.ssa)) return 0;
    const auto* v=static_cast<const Mesh*>(a.pVisual);
    const auto x=lod(a.ssa),y=lod(b.ssa);
    if (!(x>=0.f && x<=1.f && y>=0.f && y<=1.f)) return 0;
    unsigned first{},verts{},tris{},selected{},other{},nv{},nt{},index{};
    if (!v->stereo_packet_range(x,first,verts,tris,selected) ||
        !v->stereo_packet_range(y,other,nv,nt,index) ||
        selected!=index || first!=other || verts!=nv || tris!=nt ||
        !verts || verts>v->vCount || !tris || tris>v->iCount/3u ||
        first<v->iBase || first-v->iBase>v->iCount-3u*tris) return 0;
    return tris;
}

// Collapse a right-only PM into the last matching left draw. Cross only
// left-only PMs of *other* visuals. Those last_lod writes commute and
// neither eye can observe any change of draw order. Stop at a duplicate,
// mixed type, any other right-eye draw or the bounded look-behind.
template<class Mesh,class Items,class Lod>
inline void compact(const Items& left,const Items& right,std::vector<MaterialStereoStep>& plan,
    unsigned type,Lod lod,Savings& savings)
{
    constexpr auto none=MaterialStereoStep::missing;
    std::size_t out=0;
    for (std::size_t i=0;i<plan.size();++i)
    {
        const auto j=plan[i].right;
        if (plan[i].left==none && right[j].visualType==type)
        {
            bool merged=false;
            for (std::size_t n=1;n<=out && n<=24;++n)
            {
                auto& p=plan[out-n];
                if (p.right!=none) break;
                const auto& a=left[p.left];
                if (a.visualType!=type || !a.pVisual) break;
                if (a.pVisual==right[j].pVisual)
                {
                    if (const auto tris=commonTriangles<Mesh>(a,right[j],type,lod))
                    {
                        p.right=j;
                        savings.triangles+=tris;
                        merged=true;
                    }
                    break;
                }
                if (a.pVisual->getType()!=type) break;
            }
            if (merged) continue;
        }
        if (out!=i) plan[out]=plan[i];
        ++out;
    }
    if (out<plan.size())
    {
        savings.pairs+=unsigned(plan.size()-out);
        plan.resize(out);
    }
}
}

