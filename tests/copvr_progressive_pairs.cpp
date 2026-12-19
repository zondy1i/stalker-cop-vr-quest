#include "copvr/progressive_pairs.hpp"
#include <array>
#include <cassert>
#include <iostream>
#include <limits>
#include <random>

namespace
{
constexpr unsigned normal=0,progressive=2;
using Step=copvr::MaterialStereoStep;
constexpr auto none=Step::missing;
struct Visual
{
    unsigned type;
    unsigned getType() const { return type; }
};
struct Mesh : Visual
{
    unsigned vCount=12,iBase=150,iCount=24;
    bool valid=true;
    bool stereo_packet_range(float lod,unsigned& first,unsigned& verts,unsigned& tris,unsigned& selected) const
    {
        if (!valid) return false;
        selected=unsigned((1.f-lod)*2.f+.5f);
        // Distinct SWI entries 0 and 1 deliberately share an index range.
        first=selected==2?162:150;
        verts=selected==2?6:12;
        tris=selected==2?2:4;
        return true;
    }
};
Mesh meshes[]={{progressive},{progressive},{normal}};
struct Item { float ssa; unsigned visualType; Visual* pVisual; };
using Items=std::vector<Item>;
using Plan=std::vector<Step>;
constexpr auto level=[](float s){return s;};
const Item a{1,progressive,meshes},b{1,progressive,meshes+1},c{1,normal,meshes+2};
const Item a1{.5f,progressive,meshes},a2{0,progressive,meshes},b2{0,progressive,meshes+1};
const Item inherit{-1,progressive,meshes};
struct Snapshot
{
    std::array<unsigned,3> last{2,1,0};
    std::array<std::vector<std::array<unsigned,3>>,2> draws;
    std::array<std::vector<std::array<unsigned,2>>,2> captured;
    unsigned triangles{};

    Snapshot(const Items& left,const Items& right,const Plan& plan)
    {
        for (auto s:plan)
        {
            assert(s.left!=none || s.right!=none);
            const auto& item=s.left!=none?left.at(s.left):right.at(s.right);
            auto* mesh=static_cast<Mesh*>(item.pVisual);
            const auto id=unsigned(mesh-meshes);
            unsigned selection=last[id],offset=0,verts=0,count=1;
            const bool pm=mesh->type==progressive;
            if (pm)
            {
                const auto lod=item.ssa>=0.f?item.ssa:1.f-.5f*selection;
                assert(mesh->stereo_packet_range(lod,offset,verts,count,selection));
                last[id]=selection;
            }
            triangles+=count;
            for (unsigned eye=0;eye<2;++eye)
            {
                const auto i=eye?s.right:s.left;
                if (i==none) continue;
                assert(i==draws[eye].size());
                assert((eye?right:left)[i].pVisual==item.pVisual);
                draws[eye].push_back({id,offset,count});
                if (pm) captured[eye].push_back({id,selection});
            }
        }
        assert(draws[0].size()==left.size() && draws[1].size()==right.size());
    }
};
unsigned replay(const Items& left,const Items& right)
{
    Plan plan;
    copvr::materialStereoPlan(left,right,plan,[](auto x,auto y){
        return x.pVisual==y.pVisual && x.visualType==normal;
    },4);
    const auto size=plan.size();
    const auto* data=plan.data();
    const Snapshot base(left,right,plan);
    copvr::progressive::Savings saved;
    copvr::progressive::compact<Mesh>(left,right,plan,progressive,level,saved);
    const Snapshot next(left,right,plan);
    assert(plan.data()==data && size==plan.size()+saved.pairs);
    assert(base.draws==next.draws && base.captured==next.captured);
    assert(base.last==next.last && base.triangles==next.triangles+saved.triangles);
    return saved.pairs;
}
}
int main()
{
    using copvr::progressive::commonTriangles;
    assert(replay({a,b},{a,b})==2 && replay({a,b},{a})==1);
    assert(replay({a,a2},{a})==0 && replay({a,b},{b2,a})==0);
    assert(replay({a,c,b},{a,c,b})==2);
    assert(replay({a},{a1})==0 && replay({a},{a2})==0 && replay({a},{inherit})==0);
    const Item stale{1,progressive,meshes+2},wrong{1,normal,meshes},null{1,progressive,nullptr};
    assert(!commonTriangles<Mesh>(stale,stale,progressive,level));
    assert(!commonTriangles<Mesh>(a,wrong,progressive,level));
    assert(!commonTriangles<Mesh>(null,null,progressive,level));
    assert(!commonTriangles<Mesh>(a,a,progressive,[](float){return -1.f;}));
    for (float f:{std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity(),-1.f,1.1f})
    {
        const Item bad{f,progressive,meshes};
        assert(!commonTriangles<Mesh>(a,bad,progressive,level));
    }
    const Mesh good=meshes[0];
    meshes[0].valid=false;
    assert(!commonTriangles<Mesh>(a,a,progressive,level));
    meshes[0]=good;meshes[0].iBase=155;
    assert(!commonTriangles<Mesh>(a,a,progressive,level));
    meshes[0]=good;meshes[0].iCount=17;
    assert(!commonTriangles<Mesh>(a2,a2,progressive,level));
    meshes[0]=good;meshes[0].vCount=11;
    assert(!commonTriangles<Mesh>(a,a,progressive,level));
    meshes[0]=good;

    // Include repeated pointers, inheriting callbacks and both sides of LOD edges.
    const std::array<Item,7> choices{a,a1,a2,b,b2,c,inherit};
    std::vector<Items> all(1);
    for (auto x:choices)
    {
        all.push_back({x});
        for (auto y:choices)
        {
            all.push_back({x,y});
            for (auto z:choices) all.push_back({x,y,z});
        }
    }
    unsigned merged=0;
    for (const auto& left:all)for (const auto& right:all) merged+=replay(left,right);
    std::mt19937 rng(7231);
    for (unsigned k=0;k<2000;++k)
    {
        Items l(rng()%66),r(rng()%66);
        for (auto& i:l)i=choices[rng()%choices.size()];
        for (auto& i:r)i=choices[rng()%choices.size()];
        merged+=replay(l,r);
    }
    assert(merged>0);
    std::cout<<"PASS "<<all.size()*all.size()+2000<<" PM plans, "<<merged
        <<" pairs, masks, duplicate visuals, SWI and last_lod\n";
}

