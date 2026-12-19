#include "copvr/leaf_cones.hpp"
#include <cassert>
#include <limits>
#include <cstdio>

namespace {
using namespace copvr::leafcones;
struct Vertex {
    float position[3];
    unsigned normal, t, b;
    std::int16_t tex[4];
};
constexpr V x{1,0,0},y{0,1,0},z{0,0,1};
constexpr Vertex vertices[]={
    {{-.8f,-.5f,0},0,0,0,{0,0,2048,0}},
    {{ .8f,-.5f,0},0,0,0,{0,0,2048,0}},
    {{  0,  .5f,0},0,0,0,{0,0,2048,0}},
    {{-.8f,-.5f,0},1,1,1,{0,0,2048,0}},
    {{ .8f,-.5f,0},1,1,1,{0,0,2048,0}},
    {{  0,  .5f,0},1,1,1,{0,0,2048,0}}
};
constexpr std::uint16_t indices[]={0,1,2,3,5,4,0,2,1,3,4,5};
constexpr Window windows[]={{0,12},{3,6},{6,6}};
Frame frame(double amplitude=.005,unsigned bits=8){
    Frame f{};
    assert(f.eyes[0].make(x*.032,x,y,z,1.,1.,.1,.02,.045,400,1376,1376));
    assert(f.eyes[1].make(x*(-.032),x,y,z,1.,1.,-.1,.02,.045,400,1376,1376));
    f.enable(amplitude,bits);
    return f;
}
void identityAndOrientation(){
    Mesh m;
    std::vector<std::uint16_t> out{55,66,77};
    assert(m.build(vertices,6,indices,12,windows,3,out));
    const auto t=m.placement(x,y,z,{0,0,18});
    const auto front=m.choose(t,frame());
    assert(front);
    const auto orig=m.get(0,0), chosen=m.get(front,0);
    assert(orig.first==3&&orig.count==12&&chosen.count==6);
    assert(std::memcmp(out.data()+orig.first,indices,24)==0);
    assert(std::memcmp(out.data()+chosen.first,indices+3,12)==0);
    for(unsigned i=0;i<3;i++){
        auto source=m.get(0,i);
        assert(source.first==3+windows[i].first&&source.count==windows[i].count);
        auto used=m.get(front,i);
        assert((used.count==std::array<unsigned,3>{6,6,3}[i]));
        assert(!std::memcmp(out.data()+used.first,indices+(i==2?6:3),used.count*2));
    }
    const auto reversed=m.placement(x*(-1.),y,z*(-1.),{0,0,18});
    const auto back=m.choose(reversed,frame());
    assert(back&&front!=back);
    auto other=m.get(back,0);
    assert(other.count==6&&!std::memcmp(out.data()+other.first,indices,6)&&
           !std::memcmp(out.data()+other.first+3,indices+9,6));
    assert(!m.choose(t,frame(.01)));
    assert(!m.choose(t,frame(.0081)));
    assert(!m.choose(t,frame(.003,0)));
    assert(!m.choose(t,Frame{}));
    assert(!m.choose(m.placement(x,y,z,{0,0,.42}),frame()));
    assert(!m.choose(m.placement(x,y,z,{0,0,375}),frame()));
    assert(!m.choose(m.placement(x,y,z,{0,0,-12}),frame()));
    assert(!m.choose(m.placement(x,y,z,{19,0,12}),frame()));
    assert(!m.choose(m.placement(x,y,z*(-1.),{0,0,14}),frame()));
    assert(!m.choose(m.placement(x,y*4.,z,{0,0,14}),frame()));
    auto f=frame();
    f.eyes[1].position={0,0,27};
    assert(!m.choose(t,f));
    f=frame();
    f.eyes[1].position={14,0,0};
    assert(!m.choose(t,f));
    Eye bad{};
    assert(!bad.make({},x,y,z*(-1.),1,1,0,0,.045,400,1376,1376));
    assert(!bad.make({},x,y,z,-1,1,0,0,.045,400,1376,1376));
    assert(!bad.make({},x,y,z,1,1,0,0,.045,400,0,0));
}
void fourBitStereo(){
    Mesh m;
    std::vector<std::uint16_t> out;
    assert(m.build(vertices,6,indices,12,windows,3,out));
    const auto f=frame(.008,4);
    assert(f.ready && f.pixelError>1./16.);
    for (double distance:{12.,210.,350.}){
        const auto t=m.placement(x,y,z,{0,0,distance});
        const auto dir=m.choose(t,f);
        assert(dir && m.get(dir,0).count==6);
        // Every independent +/- one full raster grid unit in both eyes.
        // The rejected triangle must be GL_FRONT even at these extrema.
        for(unsigned e=0;e<2;++e)for(unsigned mask=0;mask<64;++mask){
            V screen[3]{};
            for(unsigned k=0;k<3;++k){
                V p=read(vertices[k].position)+t.center-f.eyes[e].position;
                screen[k].x=688.*(1.+p.x/p.z+(e?-.1:.1))+(mask&(1u<<(2*k))?1.:-1.)/16.;
                screen[k].y=688.*(1.+p.y/p.z+.02)+(mask&(2u<<(2*k))?1.:-1.)/16.;
            }
            assert(cross(screen[1]-screen[0],screen[2]-screen[0]).z>0.);
        }
    }
    const auto small=m.placement(x*.5,y*.5,z*.5,{0,0,350});
    assert(!m.choose(small,f));
    assert(m.choose(small,frame(.008,8)));
    const auto distant=m.placement(x,y,z,{0,0,350});
    auto wide=f;
    assert(wide.eyes[1].make(x*(-.032),x,y,z,.7,1.,-.1,.02,.045,400,1376,1376));
    assert(!m.choose(distant,wide));
    auto closeFar=f;
    assert(closeFar.eyes[1].make(x*(-.032),x,y,z,1.,1.,-.1,.02,.01,400,1376,1376));
    assert(!m.choose(distant,closeFar));
    assert(!m.choose(m.placement(x,y,z,{0,0,4.}),f));
    assert(!m.choose(m.placement(x,y,z,{0,0,359.}),f));
    for(double sign:{-1.,1.}){
        auto clipped=m.placement(x,y,z,{sign*90.,0,100.});
        assert(f.eyes[sign<0].coverage(clipped)==Eye::partial);
        assert(!m.choose(clipped,f));
        auto side=m.placement(x,y,z,{sign*325.,0,350.});
        assert(f.eyes[sign<0].coverage(side)==Eye::exterior);
        assert(f.eyes[sign>0].coverage(side)==Eye::interior);
        assert(m.choose(side,f));
        assert(!m.choose(m.placement(x,y,z,{sign*130.,0,100.}),f));
    }
}
void malformed(){
    std::vector<std::uint16_t> out;
    std::uint16_t bad[]{0,6,3};
    Window w{0,3};
    assert(!Mesh().build(vertices,6,bad,3,&w,1,out));
    assert(!Mesh().build(vertices,6,indices,2,&w,1,out));
    assert(!Mesh().build(vertices,6,indices,3,&w,0,out));
    Config cfg{};
    cfg.angle=1.7;
    assert(!Mesh().build(vertices,6,indices,3,&w,1,out,cfg));
    cfg=Config{};
    cfg.slices=0;
    assert(!Mesh().build(vertices,6,indices,3,&w,1,out,cfg));
    for(auto invalid:{Window{1,3},Window{0,7},Window{0,0},Window{3,12}})
        assert(!Mesh().build(vertices,6,indices,12,&invalid,1,out));
    auto v=std::array<Vertex,3>{vertices[0],vertices[1],vertices[2]};
    v[1].position[0]=std::numeric_limits<float>::quiet_NaN();
    assert(!Mesh().build(v.data(),3,indices,3,&w,1,out));
    assert(out.empty());
}
}
int main(){
    identityAndOrientation();
    fourBitStereo();
    malformed();
    std::puts("Leaf sectors passed both orientations, 4-bit stereo, LOD windows and conservative fallbacks");
}
