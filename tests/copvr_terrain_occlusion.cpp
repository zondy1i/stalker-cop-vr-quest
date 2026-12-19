#include "copvr/terrain_occlusion_level.hpp"
#include <cassert>
#include <cstdio>

namespace {
using namespace copvr::terrainocclusion;
Camera camera(float offset=0)
{
    Camera c;
    c.x.set({1,0,offset},0);
    c.y.set({0,1,0},0);
    c.w.set({0,0,1},0);
    assert(c.enable(.05f,440.f,1376,1376,4));
    return c;
}
Source square(float depth=30.f,float side=18.f)
{
    Source s;
    s.vertices={{{-side,-side,depth},1},{{-side,side,depth},2},{{side,side,depth},3},{{side,-side,depth},4}};
    s.box={{0,0,depth},{side,side,0}};
    s.indices={0,1,2,2,3,0};
    return s;
}
Bounds target(float x=0,float z=150.f){return {{x,0,z},{1,1,1}};}
void coverage()
{
    auto storage=std::make_unique<Screen>();
    auto& screen=*storage;
    auto c=camera();
    auto src=square();
    auto submit=[&](const Source& s,unsigned start=0,unsigned count=6){
        screen.reset(c);
        screen.submit(s,start,count);
        assert(!screen.hidden(target()));
        screen.seal();
    };
    submit(src);
    assert(screen.ready && screen.stats.edges==4 && screen.stats.triangles==2);
    assert(screen.hidden(target()) && !screen.hidden(target(0,40)) && !screen.hidden(target(0,70)));
    assert(!screen.hidden(target(91)) && !screen.hidden(target(0,396)));
    submit(src,0,3);
    assert(!screen.hidden(target()) && screen.hidden(target(-35)) && !screen.hidden(target(35)));
    submit(src,3,3);
    assert(!screen.hidden(target()) && screen.hidden(target(35)) && !screen.hidden(target(-35)));
    submit(src,3,6);assert(!screen.ready);
    submit(src,0,5);assert(!screen.ready);
    auto reverse=src;
    std::reverse(reverse.indices.begin(),reverse.indices.end());
    submit(reverse);assert(!screen.ready);
    // Shared positions with matching identities stitch, even across draws.
    auto rhs=src;
    screen.reset(c);screen.submit(src,0,3);screen.submit(rhs,3,3);screen.seal();
    assert(screen.hidden(target()));
    // A one-bit position change leaves an open edge, including its 4-bit
    // uncertainty region. The interior of either half remains usable.
    rhs.vertices[2].p.x=std::nextafter(rhs.vertices[2].p.x,40.f);
    rhs.vertices[2].key=5;
    screen.reset(c);screen.submit(src,0,3);screen.submit(rhs,3,3);screen.seal();
    assert(!screen.hidden(target()) && screen.hidden(target(35)));
    auto clipped=src;clipped.vertices[0].p.x=-30.f;
    submit(clipped);assert(!screen.ready);
    submit(square(2.99f,1));assert(!screen.ready);
    submit(square(72.f));assert(!screen.ready);
    submit(square(70.f));assert(!screen.hidden(target(0,100)) && screen.hidden(target()));
    submit(square(30.f,.001f));assert(!screen.ready);
    Camera bad;
    assert(!bad.enable(.05f,440,1376,1376,3));
    assert(!bad.enable(.05f,440,1376,700,4));
    assert(!bad.enable(.005f,440,1376,1376,4));
    screen.reset(bad);screen.submit(src,0,6);screen.seal();assert(!screen.ready);
    screen.reset(c);
    // Fail open when all projected edges cannot be retained.
    for(unsigned i=0;i<1100;++i){
        for(auto& p:src.vertices)p.key+=4;
        screen.submit(src,0,6);
    }
    screen.seal();assert(!screen.ready && !screen.accepting && !screen.hidden(target()));
    submit(src);assert(screen.hidden(target()));
    screen.reset(c);screen.seal();assert(!screen.hidden(target()));
}
void extendedCoverage()
{
    auto storage=std::make_unique<Screen[]>(2);
    auto& screen=storage[0];
    const auto c=camera();
    auto submit=[&](const Source& s,unsigned start=0,unsigned count=6){
        screen.reset(c,true);
        screen.submit(s,start,count);
        screen.seal();
    };
    const auto large=square(30.f,40.f);
    submit(large);
    assert(screen.ready && screen.stats.edges==4 && screen.hidden(target()));
    assert(screen.hidden(target(-149.9f)) && screen.hidden(target(149.9f)));
    assert(!screen.hidden(target(0,70)) && !screen.hidden(target(0,396)));
    submit(large,0,3);
    assert(!screen.hidden(target()) && !screen.hidden(target(149.9f)));
    assert(screen.hidden(target(-149.9f)));
    auto sparse=large;
    sparse.vertices.resize(120);
    sparse.vertices[119]=sparse.vertices[0];
    sparse.indices[0]=sparse.indices[5]=119;
    submit(sparse);assert(screen.hidden(target()));
    sparse.indices[0]=120;
    submit(sparse);assert(!screen.hidden(target()));
    auto reverse=large;
    std::reverse(reverse.indices.begin(),reverse.indices.end());
    submit(reverse);assert(!screen.ready);
    submit(square(1.f,1.3f));assert(!screen.ready);
    submit(square(1.05f,1.4f));assert(screen.ready && screen.hidden(target()));
    const auto middle=screen.compute({{0,0,1.05f},1});
    const auto outside=screen.compute({{2.4f,0,1.05f},2});
    assert(middle.key && outside.key && outside.r>middle.r);
    assert(!screen.compute({{5.25f,0,1.05f},3}).key);
    auto off=large;
    for(auto& p:off.vertices)p.p.x+=80.f;
    off.box.center.x=80.f;
    submit(off);assert(!screen.ready);
    screen.reset(c);screen.submit(large,0,6);screen.seal();
    assert(!screen.ready && !screen.hidden(target()));

    const Camera eyes[]={camera(-.107f),camera(.107f)};
    Run run;
    run.begin(storage.get(),eyes,false,true);
    assert(run.submitGroup(7,3));
    storage[0].submit(large,0,6);
    assert(run.seal(7));
    assert(run.hidden(target(),1,3) && !run.hidden(target(),3,3));
    assert(!run.seal(8) && !run.hidden(target(),1,3));
}
void projectedBox()
{
    auto storage=std::make_unique<Screen>();
    auto& screen=*storage;
    auto c=camera();
    c.x.set({.70710678f,.70710678f,0.f},0.f);
    c.y.set({-.70710678f,.70710678f,0.f},0.f);
    screen.reset(c,true);
    screen.ready=true;
    // A tilted box lies in the diagonal strip. Its full screen-aligned
    // rectangle extends above and below the occluder.
    const Bounds b={{0,0,150},{30,6,1}};
    auto& line=screen.bands[1];
    for(int x=0;x<Limits::columns;x++){
        line[x].size=1;
        line[x].output[0]={.96f-(x+1.f)/Limits::columns,1.04f-float(x)/Limits::columns};
    }
    assert(screen.hidden(b));
    auto larger=b;larger.half.y=12.f;
    assert(!screen.hidden(larger));
    const int hole=Limits::columns/2+3;
    const auto keep=line[hole].output[0];
    line[hole].size=0;
    assert(!screen.hidden(b));
    line[hole].size=2;
    const auto middle=.5f*(keep.lo+keep.hi);
    line[hole].output[0]={keep.lo,middle-.001f};
    line[hole].output[1]={middle+.001f,keep.hi};
    assert(!screen.hidden(b));
}

void generations()
{
    auto storage=std::make_unique<Screen[]>(2);
    const Camera eyes[]={camera(-.107f),camera(.107f)};
    auto src=square();
    Run r;
    r.begin(storage.get(),eyes,true);
    assert(!r.seal(8) && !r.hidden(target(),3,20));
    assert(r.submitGroup(8,3) && !r.submitGroup(8,4));
    storage[0].submit(src,0,6);
    assert(r.seal(8) && !r.submitGroup(8,3));
    assert(r.hidden(target(),1,13) && !r.hidden(target(),2,13) && !r.hidden(target(),3,13));
    assert(!r.hidden(target(),0,1) && !r.hidden(target(),4,1) && !r.hidden(target(),1,0));
    assert(r.attempts==3 && r.skipped==1 && r.triangles==13);
    assert(!r.seal(9) && !r.hidden(target(),1,13));
    Run second;
    second.begin(storage.get(),eyes,false);
    assert(second.submitGroup(10,4));
    for(unsigned eye=0;eye<2;++eye)storage[eye].submit(src,0,6);
    assert(second.seal(10) && second.hidden(target(),3,17) && second.attempts==0);
    Run third;
    third.begin(storage.get(),eyes,false);
    assert(third.submitGroup(11,4));
    assert(!third.submitGroup(12,4) && !third.seal(12) && !third.hidden(target(),3,3));
}
void resources()
{
    Level cache;
    auto src=square();
    struct Packed {Point p;Id unused[5];};
    static_assert(sizeof(Packed)==32);
    Packed data[8]{};
    for(unsigned i=0;i<8;i++)data[i].p=src.vertices[i%4].p;
    const Id left[]={2,0,4,0,0,3},right[]={2,4,4,0,3,3};
    auto bind=[&]{
        cache.add(0,left);cache.add(1,right);
        cache.copyVertices(2,reinterpret_cast<unsigned char*>(data),8,32);
        cache.copyIndices(0,reinterpret_cast<unsigned char*>(src.indices.data()),6);
        cache.bind(0,left,data);cache.bind(1,right,data+4);
        cache.finish();
    };
    bind();
    assert(cache.screens && cache.bindings.size()==2);
    auto check=[&]{
        auto& s=cache.screens[0];s.reset(camera());
        for(const auto& row:cache.ranges)s.submit(row.source,0,3);
        s.seal();return s.hidden(target());
    };
    assert(check());
    cache.clear();assert(!cache.screens && cache.bindings.empty() && cache.ranges.empty());
    data[4].p.x=std::nextafter(data[4].p.x,0.f);
    bind();assert(!check());
    cache.clear();
    src.indices[0]=src.indices[4]=4;
    bind();assert(!cache.screens && cache.ranges.empty());
    assert(option("\t-copvr_terrain_occlusion  -copvr_leaf_cones","-copvr_leaf_cones"));
    assert(!option("-copvr_leaf_cones_ab","-copvr_leaf_cones"));
    assert(!option("-x-copvr_leaf_cones","-copvr_leaf_cones"));
}
}
int main()
{
    coverage();extendedCoverage();projectedBox();generations();resources();
    std::puts("terrain coverage, stereo, clipping, SWI, identities, frame and depth lifetime OK");
}
