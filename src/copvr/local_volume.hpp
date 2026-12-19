#pragma once
#include <cmath>

namespace copvr::local {
enum class Mode { standard, entry, inside };
enum class Shape { sphere, cone };
struct Axis { double x,y,z; };
inline double dot(Axis a,Axis b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline Axis cross(Axis a,Axis b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}

// wv is the actual eye's world-view transform for the light volume. Use
// local bounds of du_sphere/du_cone, not the visibility system's sphere.
// A partly clipped entrance must keep the original two z-fail masks.
inline Mode plan(Shape shape,Axis i,Axis j,Axis k,Axis center,double nearZ)
{
    if (!(nearZ>0 && nearZ<10)) return Mode::standard;
    const auto jk=cross(j,k);
    const double det=dot(i,jk);
    const double scale2=dot(i,i)+dot(j,j)+dot(k,k);
    if (!(det>1.e-9 && scale2<1.e9 && std::isfinite(dot(center,center)))) return Mode::standard;

    // Project the whole convex mesh onto camera Z. The largest sphere
    // vertex radius is 1.000042. The cone base radius is below 0.50007.
    const double clearance=center.z-nearZ-.01;
    const double radial2=i.z*i.z+j.z*j.z;
    if (shape==Shape::sphere)
    {
        if (clearance>0 && clearance*clearance>1.003*(radial2+k.z*k.z)) return Mode::entry;
    }
    else
    {
        const double base=clearance+k.z;
        if (clearance>0 && base>0 && base*base>.252*radial2) return Mode::entry;
    }

    // The true camera origin in the light's local space. Only drop the
    // entrance entirely when the eye is inside every face by a margin.
    const double x=-dot(center,jk)/det;
    const double y=-dot(center,cross(k,i))/det;
    const double z=-dot(center,cross(i,j))/det;
    if (shape==Shape::sphere)
    {
        if (x*x+y*y+z*z<.96*.96) return Mode::inside;
    }
    else if (z>.025 && z<.98 && x*x+y*y<.48*.48*z*z)
        return Mode::inside;
    return Mode::standard;
}

template<class Matrix> inline Mode classify(Shape shape,const Matrix& wv,const Matrix& p)
{
    // Standard forward perspective only, including asymmetric FOVs.
    if (!(p._11>0 && p._22>0 && p._34==1.f && p._44==0.f &&
          p._14==0.f && p._24==0.f && p._13==0.f && p._23==0.f &&
          p._12==0.f && p._21==0.f && p._41==0.f && p._42==0.f &&
          p._33>=1.f && p._43<0.f)) return Mode::standard;
    return plan(shape,{wv._11,wv._12,wv._13},{wv._21,wv._22,wv._23},
        {wv._31,wv._32,wv._33},{wv._41,wv._42,wv._43},-double(p._43)/p._33);
}
} // namespace copvr::local
