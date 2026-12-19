#include <cassert>
#include <cstdio>
#include <limits>
#include <random>
#include "copvr/local_volume.hpp"
#include "copvr/local_light_programs.hpp"

namespace {
using namespace copvr::local;
struct Matrix {
    float _11=1,_12=0,_13=0,_14=0;
    float _21=0,_22=1,_23=0,_24=0;
    float _31=0,_32=0,_33=1,_34=0;
    float _41=0,_42=0,_43=0,_44=1;
};
void projections()
{
    Matrix p,w;
    w._43=2;
    assert(classify(Shape::sphere,w,p)==Mode::standard);
    p._34=1; p._44=0; p._43=-.045f;
    p._31=.12f; p._32=-.07f; p._33=1.00022f;
    assert(classify(Shape::sphere,w,p)==Mode::entry);
    w._43=1.02f;
    assert(classify(Shape::sphere,w,p)==Mode::standard);
    w._43=0;
    w._41=.983f+.032f;
    assert(classify(Shape::sphere,w,p)==Mode::standard);
    w._41=.983f-.032f;
    assert(classify(Shape::sphere,w,p)==Mode::inside);
    w._41=0;
    w._43=-.5f;
    assert(classify(Shape::cone,w,p)==Mode::inside);
    w._41=.245f;
    assert(classify(Shape::cone,w,p)==Mode::standard);
    w._43=.04f;
    assert(classify(Shape::cone,w,p)==Mode::standard);
    w._43=1;
    assert(classify(Shape::cone,w,p)==Mode::entry);
    for (auto v:{&Matrix::_11,&Matrix::_22,&Matrix::_33,&Matrix::_34,&Matrix::_43})
    {
        auto wrong=p;
        wrong.*v=0;
        assert(classify(Shape::cone,w,wrong)==Mode::standard);
    }
    for (auto v:{&Matrix::_13,&Matrix::_14,&Matrix::_23,&Matrix::_24,&Matrix::_44})
    {
        auto wrong=p;
        wrong.*v=.1f;
        assert(classify(Shape::cone,w,wrong)==Mode::standard);
    }
    w._22=0;
    assert(classify(Shape::cone,w,p)==Mode::standard);
    w._22=-1;
    assert(classify(Shape::cone,w,p)==Mode::standard);
    w._22=1;
    w._43=std::numeric_limits<float>::quiet_NaN();
    assert(classify(Shape::cone,w,p)==Mode::standard);
}
void randomPoses()
{
    // Generate independent local camera coordinates, rotate and scale the
    // mesh, then verify every optimistic decision against its exact bounds.
    std::mt19937 gen(78123);
    auto r=[&]{return double(gen()&65535u)/65535.;};
    unsigned decisions[3]{};
    for (unsigned n=0;n<160000;++n)
    {
        const double a=r()*6.283,b=r()*3.1416,s=std::sin(a),c=std::cos(a),u=std::sin(b),v=std::cos(b);
        const double width=.05+16*r(),height=.05+32*r(),nearZ=.015+.2*r();
        const Axis i{width*c,0,-width*s},j{width*s*u,width*v,width*c*u},k{height*s*v,-height*u,height*c*v};
        const double x=2*r()-1,y=2*r()-1,z=4*r()-2;
        const Axis t{-(i.x*x+j.x*y+k.x*z),-(i.y*x+j.y*y+k.y*z),-(i.z*x+j.z*y+k.z*z)};
        for (auto shape:{Shape::sphere,Shape::cone})
        {
            auto result=plan(shape,i,j,k,t,nearZ);
            ++decisions[static_cast<unsigned>(result)];
            if (result==Mode::entry)
            {
                const double r2=i.z*i.z+j.z*j.z;
                if (shape==Shape::sphere) assert(t.z-1.00005*std::sqrt(r2+k.z*k.z)>nearZ);
                else assert(t.z>nearZ && t.z+k.z-.5001*std::sqrt(r2)>nearZ);
            }
            if (result==Mode::inside)
            {
                if (shape==Shape::sphere) assert(x*x+y*y+z*z<.970*.970);
                else assert(z>0 && z<1 && std::hypot(x,y)<.49*z);
            }
        }
    }
    for (auto count:decisions) assert(count>1000);
}
void stencil()
{
    // Equal depths belong to the front entrance and not to the back exit.
    // Marker 5 can follow a clear. Higher odd IDs also occur after the sun.
    for (unsigned marker=5;marker<=255;marker+=2)
        for (unsigned stencil=0;stencil<marker;stencil+=stencil?2:1)
            for (int front=-1;front<3;++front)
                for (int back=0;back<4;++back)
                    for (int scene=0;scene<5;++scene)
                    {
                        unsigned ref=stencil;
                        if ((ref&1) && back>scene) ref=marker;
                        if (ref>=1 && front>=0 && front>scene) ref=1;
                        unsigned fast=stencil;
                        if (front>=0 && front<=scene && (fast&1)) fast=marker;
                        const bool shade=(front<0 ? (fast&1)!=0 : fast==marker) && back>scene;
                        assert(shade==(ref==marker));
                        assert((ref&1)==(fast&1));
                        assert((ref>=1)==(fast>=1));
                        assert(ref<marker+2 && fast<marker+2);
                    }
}
void shaders()
{
    ProgramRegistry r;
    assert(!identify("dumb",'v').bit && !identify("accum_spot_custom",'p').bit);
    assert(!stock(identify("dumb",'p'),"#ifndef COMMON_H\n#define COMMON_H\n#endif\n"));
    r.note(identify("accum_mask",'v'),true);
    r.note(identify("accum_volume",'v'),true);
    r.note(identify("accum_omni_unshadowed_nomsaa",'p'),true);
    assert(!r.ready(pointPS));
    r.note(identify("dumb",'p'),true);
    assert(r.ready(pointPS) && !r.ready(spotPS) && !r.ready(0));
    r.note(identify("accum_spot_unshadowed_nomsaa",'p'),true);
    r.note(identify("accum_spot_normal_nomsaa",'p'),true);
    r.note(identify("accum_spot_fullsize_nomsaa",'p'),true);
    assert(r.ready(spotPS) && r.ready(shadowPS) && r.ready(fullPS));
    auto full=identify("accum_spot_fullsize_nomsaa",'p');
    r.note(full,false);r.note(full,true);
    assert(!r.ready(fullPS) && r.ready(pointPS) && r.ready(shadowPS));
    r.note(identify("accum_mask",'v'),false);
    assert(!r.ready(pointPS) && !r.ready(spotPS) && !r.ready(shadowPS));
}
}
int main()
{
    projections();
    randomPoses();
    stencil();
    shaders();
    std::puts("PASS 320000 light bounds, stereo, clipping, stencil, program vetoes");
}
