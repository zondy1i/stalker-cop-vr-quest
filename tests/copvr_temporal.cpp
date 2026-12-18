// Standalone C++17 regression tests. No GL or XR runtime required.
#include "../src/copvr/temporal_frame.hpp"
#include <cassert>
#include <cstdio>
#include <limits>

using namespace copvr::temporal;

static Basis pose(V p) { return {{1,0,0},{0,1,0},{0,0,1},p}; }
static void setup(Frame& f, unsigned id)
{
    f.reset();
    f.active=f.warp=f.taa=true;
    f.id=id;
    f.time=1000000000LL+id*27777778LL;
    f.app=pose({});
    f.serial=3;
    f.cameras=3;
    for(auto& c:f.camera) {
        c.lens[0]=1.f;
        c.lens[1]=.9f;
        c.lens[2]=c.lens[3]=0;
    }
}

static void cadence()
{
    Frame a,b;
    for (float hz : {60.f,72.f,80.f,90.f,120.f}) {
        for (unsigned revision : {1u,2u}) {
            for (int ticks : {1,2,3,4,8}) {
                setup(a,1);
                setup(b,2);
                b.time=a.time+std::llround(1.e9*ticks/hz);
                b.sequence(a,true,0,1376,1376,hz,revision);
                b.checkProjection(a,1);
                assert(b.continuous==(ticks<=2));
                assert(b.skipWarp==(revision==2 && ticks>2));
                assert((b.jitter[0]!=0)==b.continuous);
                Frame next;
                setup(next,3);
                next.time=b.time+std::llround(2.e9/hz);
                next.sequence(b,true,0,1376,1376,hz,revision);
                assert(next.continuous && !next.skipWarp);
            }
        }
    }
    for (int cause=0;cause<10;++cause) {
        setup(a,10);setup(b,11);
        switch(cause) {
        case 0: b.id++;break;
        case 1: b.serial++;break;
        case 2: b.time=a.time;break;
        case 3: b.time=a.time-1;break;
        case 4: b.app.o.z=1.f;break;
        case 5: b.app.x={0,0,-1};b.app.z={1,0,0};break;
        case 6: b.camera[0].lens[2]=.04f;break;
        case 7: b.camera[1].lens[1]=.8f;break;
        case 8: b.camera[1].lens[0]=std::numeric_limits<float>::quiet_NaN();break;
        }
        b.sequence(a,cause!=9,0,1376,1376,72,2);
        b.checkProjection(a,1);
        assert(!b.continuous && !b.skipWarp);
    }
    setup(a,100);setup(b,101);
    b.stable=true;
    b.sequence(a,true,2,1376,1376,72,2);
    assert(b.continuous && b.jitter[0]==0.f && b.jitter[1]==0.f);
    b.time=a.time+55000000;
    b.warp=false;
    b.sequence(a,true,2,1376,1376,72,2);
    assert(b.continuous && !b.skipWarp);
}

static void relativeMotion()
{
    const Basis start=pose({1024,2,-1024});
    auto end=start;
    end.o.z+=.125f;
    const auto d=start.relative(end);
    assert(d.o.z==.125f);
    Camera a{},b{};
    for(auto c:{&a,&b}){
        c->inverse[0]=c->inverse[5]=c->inverse[10]=c->inverse[15]=1;
        c->inverse[12]=start.o.x;c->inverse[13]=start.o.y;c->inverse[14]=start.o.z;
    }
    b.inverse[14]=end.o.z;
    const auto m=b.toPrevious(a);
    assert(m[12]==0 && m[13]==0 && m[14]==.125f && m[15]==1);
    // App-space origins map OpenXR -Z to X-Ray +Z.
    auto left=start,right=end;
    left.z.z=right.z.z=-1;
    assert(left.relative(right).o.z==-.125f);
}

static void capture()
{
    Frame a,b;
    setup(a,1);setup(b,2);
    b.continuous=true;
    for(auto* frame:{&a,&b}) {
        assert(!frame->latePoints(frame->id,0,3));
        assert(!frame->latePoints(frame->id,17,3));
        assert(!frame->latePoints(frame->id,8,7));
        assert(!frame->latePoints(frame->id,8,3075));
        assert(!frame->latePoints(frame->id-1,8,6));
        auto* vertices=frame->latePoints(frame->id,9,1200);
        assert(vertices && !frame->latePoints(frame->id,9,1200));
        std::fill_n(vertices,3600,frame==&b?.1f:0.f);
    }
    std::vector<StrapVertex> stream;
    auto wristCount=strapVertices(b,a,stream);
    assert(wristCount==1200 && stream.size()==1200 && stream[777].now.y==.1f && stream[888].old.y==0);
    b.straps[8].back()=99.f;
    strapVertices(b,a,stream);
    assert(stream.empty());

    // Only opaque wrist surfaces may seed an edge vector. Check all slot
    // boundaries, including glass between the bands and watch case.
    for(auto* frame:{&a,&b})for(unsigned slot=1;slot<=16;++slot)
        frame->straps[slot-1].assign(9,float(slot));
    wristCount=strapVertices(b,a,stream);
    assert(wristCount==8*3 && stream.size()==16*3);
    const int expected[]={5,6,7,9,10,11,12,13,1,2,3,4,8,14,15,16};
    for(size_t i=0;i<stream.size();++i)
        assert(stream[i].now.x==expected[i/3] && stream[i].old.z==expected[i/3]);
    a.straps[4].clear();
    wristCount=strapVertices(b,a,stream);
    assert(wristCount==7*3 && stream.size()==15*3 && stream[0].now.x==6.f);
    b.continuous=false;
    wristCount=strapVertices(b,a,stream);
    assert(wristCount==0 && stream.empty());
    b.continuous=true;
    for(auto* frame:{&a,&b})for(auto& part:frame->straps)part.clear();

    // A changed LOD changes only the submitted index range. Old/current
    // vertex correspondence is preserved, and mismatched owners are rejected.
    auto p=a.addSkin(1,2,3,0,6,6,true);
    auto q=b.addSkin(1,2,3,6,3,6,true);
    assert(p && q && !b.addSkin(1,2,3,6,3,6,true));
    std::fill_n(p,18,.15f);
    std::fill_n(q,18,.25f);
    std::vector<SkinDraw> draws;
    appendSkins(b,a,stream,draws);
    assert(draws.size()==1 && draws[0].first==6 && draws[0].count==3 && stream.size()==6);
    stream.clear();
    b.skins[0].data.owner=11;
    appendSkins(b,a,stream,draws);
    assert(draws.empty() && stream.empty());
    b.skins[0].data.owner=1;b.skins[0].data.ib=22;
    appendSkins(b,a,stream,draws);
    assert(draws.empty() && stream.empty());

    b.skins[0].data.ib=3;
    b.skins[0].data.xyz.back()=2.f;
    appendSkins(b,a,stream,draws);
    assert(draws.empty() && stream.empty()); // reacquired tracking
    b.skins[0].data.xyz.back()=std::numeric_limits<float>::quiet_NaN();
    appendSkins(b,a,stream,draws);
    assert(draws.empty() && stream.empty());

    b.reset();
    assert(!b.latePoints(2,9,1200));
    assert(b.localCount==0 && b.localVertices==0 && b.skinCount==0);
    assert(b.addSkin(1,1,1,0,3,32768,true));
    assert(!b.addSkin(1,2,1,0,3,3,true));
    assert(b.addSkin(2,2,1,0,3,32768));
    assert(!b.addSkin(2,3,1,0,3,3));
}

static void sources()
{
    Frame f;
    for (unsigned first : {0u,1u}) {
        for (unsigned depth : {0u,19u}) {
            setup(f,1);
            assert(f.setSource(first,15,depth));
            assert(f.sources==(1u<<first) && f.position==(depth?depth:15u));
            assert(f.setSource(first^1,15,depth) && f.sources==3);
            assert(!f.setSource(first^1,16,depth?20:0));
            assert(!f.active && !f.setSource(first,15,depth));
        }
    }
    setup(f,2);
    assert(f.setSource(0,0,9));
    assert(!f.setSource(1,9,0)); // same name, different depth representation
    setup(f,3);
    assert(!f.setSource(2,7,0));
    setup(f,4);
    assert(!f.setSource(0,0,0));
}

static void rigid()
{
    Frame a,b;
    setup(a,1);setup(b,2);
    b.continuous=true;
    for(auto* f:{&a,&b}){
        RigidMesh m{13,7,9,36,0,12,false,{}};
        m.pose[0]=m.pose[5]=m.pose[10]=m.pose[15]=1.f;
        f->meshes[12]=m;
        f->meshOwners.insert(m.owner);
        f->volumes[{13,equipmentKey}]={pose({0,0,.4f}),{.08f,.035f,.04f}};
    }
    std::vector<MeshDraw> pair;
    std::vector<Instance> proxies;
    b.meshes[12].first=18;
    b.meshes[12].count=6;
    matchMeshes(b,a,pair);
    assert(pair.size()==1 && pair[0].mesh->first==18);
    instances(b,a,proxies,{},pair);
    assert(proxies.size()==1 && proxies[0].data[27]==4.f);
    auto current=b.meshes[12];
    for(int cause=0;cause<8;++cause){
        auto& m=b.meshes[12];m=current;
        switch(cause){
        case 0: ++m.owner;break;
        case 1: ++m.vb;break;
        case 2: ++m.ib;break;
        case 3: ++m.stride;break;
        case 4: m.compact=true;break;
        case 5: m.pose[12]=2.f;break;
        case 6: m.pose[12]=std::numeric_limits<float>::quiet_NaN();break;
        case 7: a.meshes.clear();break;
        }
        matchMeshes(b,a,pair);
        instances(b,a,proxies,{},pair);
        assert(pair.empty() && proxies.size()==1 && proxies[0].data[27]==2.f);
    }
    b.continuous=false;
    instances(b,a,proxies,{},pair);
    assert(proxies.empty());
}

static void wind()
{
    Frame f;setup(f,2);
    float wave[4]={.1f,.2f,.3f,3.8f},dir[4]={-.6f,0,.1f,0},params[4]={.0001f,0,10,20};
    std::array<float,16*64> rows{};
    auto push=[&](unsigned variant,unsigned n,unsigned offset=0){
        f.addGrass(variant,wave,dir,params,3,7,offset,10,6,rows.data(),n);
    };
    push(1,4);
    assert(f.grass.empty() && f.winds[0].quant==params[0]);
    f.continuous=true;
    push(0,1);push(3,1);push(1,65);push(1,0);
    assert(f.grass.empty());
    rows[3]=9.f;rows[16+7]=3.f;
    push(1,2);push(1,2);
    assert(f.grass.size()==2 && f.grass[0][7]==3.f && f.grassDraws.size()==1);
    assert(f.grassDraws[0].instances==2 && f.winds[0].direction[1]==dir[2]);
    push(2,2);
    assert(f.grassDraws.size()==2 && f.grassDraws[1].start==2);
    f.sources=1;push(1,64);
    assert(f.grass.size()==3);
    f.sources=0;
    for(unsigned i=0;i<10;++i)push(2,64);
    assert(f.grass.size()==512 && f.grassDraws.back().instances==510);
    setup(f,3);
    assert(!f.winds[0].quant && f.grass.empty() && f.grassDraws.empty());
    f.continuous=true;
    for(unsigned i=0;i<80;++i)push(2,2,i);
    assert(f.grassDraws.size()==64 && f.grass.size()==64);
}

int main()
{
    cadence();
    relativeMotion();
    capture();
    sources();
    rigid();
    wind();
    std::puts("PASS stereo history, skipped frames, camera origin, late triangles, skin LOD, depth sources, rigid meshes and wind budgets");
}
