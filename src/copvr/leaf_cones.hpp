#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace copvr::leafcones {
struct V {
    double x{},y{},z{};
    V operator+(V v)const{return {x+v.x,y+v.y,z+v.z};}
    V operator-(V v)const{return {x-v.x,y-v.y,z-v.z};}
    V operator*(double s)const{return {x*s,y*s,z*s};}
};
inline double dot(V a,V b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline V cross(V a,V b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline double norm(V a){return std::sqrt(dot(a,a));}
inline double maxabs(V a){return std::max(std::abs(a.x),std::max(std::abs(a.y),std::abs(a.z)));}
inline V read(const float* p){return {p[0],p[1],p[2]};}

struct Config {
    unsigned slices=24;
    double step=.225;
    double angle=.176;
    double amplitude=.008;
    double condition=1.65;
    // A larger budget builds more conservative index ranges. It lets
    // a 4-bit rasterizer use them while retaining the full grid-cell error.
    double displacement=.070;
    double distanceFactor=6.;
    double pixelError=.0055;
    double worldError=.008;
};
struct Window {unsigned first{},count{};};
struct Plane {
    V normal;
    double threshold;
};
struct Transform {
    V center{},ix{},iy{},iz{};
    double radius{},scale{},inverse{},vertical{};
    V local(V eye)const{
        auto a=center-eye;
        return {dot(ix,a),dot(iy,a),dot(iz,a)};
    }
};
struct Eye {
    V position{},horizontal{},vertical{},forward{};
    double nearZ{},farZ{},focal{};
    struct Side {V normal{};double margin{};};
    Side sides[4]{};
    bool make(V origin,V x,V y,V z,double sx,double sy,double bx,double by,double nearPlane,
              double farPlane,unsigned width,unsigned height){
        if (!(maxabs(origin)<1600 && sx>.45 && sx<8 && sy>.45 && sy<8 &&
              std::abs(bx)<.8 && std::abs(by)<.8 && nearPlane>.005 && nearPlane<2 &&
              farPlane>1 && farPlane<4000 && width>=256 && height>=256 &&
              std::abs(dot(x,x)-1)<5.e-6&&std::abs(dot(y,y)-1)<5.e-6&&
              std::abs(dot(z,z)-1)<5.e-6&&std::abs(dot(x,cross(y,z))-1)<5.e-6&&
              std::abs(dot(x,y))<5.e-6&&std::abs(dot(y,z))<5.e-6&&std::abs(dot(z,x))<5.e-6))
            return false;
        position=origin;horizontal=x;vertical=y;forward=z;
        nearZ=nearPlane;farZ=farPlane;
        focal=.5*std::min(width*sx,height*sy);
        auto plane=[](V v){return Side{v,norm(v)*1.0001};};
        sides[0]=plane(z*(1+bx)+x*sx);sides[1]=plane(z*(1-bx)-x*sx);
        sides[2]=plane(z*(1+by)+y*sy);sides[3]=plane(z*(1-by)-y*sy);
        return true;
    }
    // Exclude the entire silhouette fringe. A triangle cut by a clip plane
    // can become an arbitrarily narrow polygon after rasterizer snapping.
    enum Coverage { partial, interior, exterior };
    Coverage coverage(const Transform& t)const {
        const auto d=t.center-position;
        double r=t.radius+.05,z=dot(forward,d);
        // A far depth near the quantized w-z boundary can still clip.
        // Keep 10% of the far range out of the eligible interior.
        if (!(z>nearZ+r && z<.90*farZ-r && nearZ*(farZ-z-r)>.003*(farZ-nearZ))) return partial;
        // A whole sphere outside one common side plane cannot contribute
        // fragments to this eye. The other eye must still be fully interior.
        auto result=interior;
        for(const auto& edge:sides) {
            const auto v=dot(edge.normal,d),bound=edge.margin*r;
            if(v < -bound)return exterior;
            if(!(v>bound))result=partial;
        }
        return result;
    }
};
struct Frame {
    Eye eyes[2];
    double amplitude{},pixelError{};
    bool ready{};
    bool enable(double wind,unsigned subpixelBits){
        amplitude=std::abs(wind);
        pixelError=std::ldexp(1.,-int(std::min(subpixelBits,16u)))+.0015;
        return ready=eyes[0].focal>0&&eyes[1].focal>0&&subpixelBits>=4&&subpixelBits<=32;
    }
};
struct Mesh {
    V center{};
    double radius{},minDistance{};
    unsigned levels{};
    Config cfg;
    std::vector<V> directions;
    std::vector<Window> ranges;
    static double op(V i,V j,V k) {
        // Bound ||A|| by sqrt(max absolute row sum of A^T A).
        const double a=std::abs(dot(i,j)),b=std::abs(dot(i,k)),c=std::abs(dot(j,k));
        return std::sqrt(std::max(dot(i,i)+a+b,std::max(dot(j,j)+a+c,dot(k,k)+b+c)));
    }
    Transform placement(V i,V j,V k,V base)const {
        auto jk=cross(j,k);double det=dot(i,jk);
        if (!(det>1.e-10 && maxabs(base)<1600))return {};
        Transform out;
        out.center=base+i*center.x+j*center.y+k*center.z;
        out.ix=jk*(1/det);out.iy=cross(k,i)*(1/det);out.iz=cross(i,j)*(1/det);
        out.scale=op(i,j,k);out.inverse=op(out.ix,out.iy,out.iz);
        out.vertical=norm({i.y,j.y,k.y});
        out.radius=radius*out.scale;
        if (!(out.inverse*out.vertical<=cfg.condition && out.inverse<20 &&
            out.scale>0 && out.scale<100 && out.scale*norm(center)<3200 &&
            maxabs(out.center)+out.radius<1600)) return {};
        return out;
    }
    unsigned choose(const Transform& t,const Frame& frame)const {
        const Eye* eye=frame.eyes;
        if (!frame.ready||!t.inverse||!(frame.amplitude<=cfg.amplitude))return 0;
        const auto first=eye[0].coverage(t),second=eye[1].coverage(t);
        if (first==Eye::partial || second==Eye::partial || (first==Eye::exterior && second==Eye::exterior))return 0;
        // Screen snap has an equivalent lateral displacement of z * delta / focal
        // in eye space. Bound it using the farthest z in each eye independently.
        const double left=(dot(eye[0].forward,t.center-eye[0].position)+t.radius+.05)/eye[0].focal;
        const double right=(dot(eye[1].forward,t.center-eye[1].position)+t.radius+.05)/eye[1].focal;
        const auto depthOverFocal=std::max(left,right);
        V a=t.local(eye[0].position), b=t.local(eye[1].position);
        const double mn=std::min(dot(a,a),dot(b,b));
        if (!(mn>minDistance*minDistance)) return 0;
        if (!((cfg.worldError+std::max(cfg.pixelError,frame.pixelError)*1.415*depthOverFocal)*t.inverse < cfg.displacement))return 0;
        V mid=a+b;
        unsigned best=0;
        if(cfg.slices==24){
            // Nearest 15-degree sector without trigonometry. The exact
            // cone is checked for both eyes after this cheap lookup.
            const double x=std::abs(mid.x),z=std::abs(mid.z);
            const double l=std::min(x,z),h=std::max(x,z);
            unsigned q=unsigned(l>.1316525*h)+unsigned(l>.4142136*h)+unsigned(l>.7673270*h);
            if(x>z)q=6-q;
            if(mid.z<0)q=12-q;
            if(mid.x<0&&q)q=24-q;
            const double split=dot(mid,directions[24+q])*ringSplit;
            best=q+(mid.y>split?48u:(mid.y< -split?0u:24u));
        }else{
            double top=0;
            for(unsigned j=0;j<directions.size();++j){
                double value=dot(directions[j],mid);
                if(value>top){top=value;best=j;}
            }
        }
        auto dir=directions[best];
        const double bound=angleCos;
        if (!(dot(a,dir)>bound*norm(a) && dot(b,dir)>bound*norm(b)))return 0;
        return best+1;
    }
    template<class P, class R>
    bool build(const P* vert,unsigned nv,const std::uint16_t* idx,unsigned ni,const R* windows,unsigned nw,
               std::vector<std::uint16_t>& out,Config config={}) {
        static_assert(sizeof(P)==32);
        if (!ranges.empty()||!directions.empty())return false;
        cfg=config;
        if (!(cfg.slices && cfg.angle>0. && cfg.angle<1.57 && cfg.step>0. && cfg.step<1.57))return false;
        angleCos=std::cos(cfg.angle);
        const auto angleSin=std::sin(cfg.angle);
        ringSplit=std::tan(.5*cfg.step);
        if (!(vert&&nv&&idx&&ni&&!(ni%3)&&windows&&nw&&nw<=4096&&nv<=65535&&ni<2000000))return false;
        std::vector<V> pos;
        std::vector<double> err;
        V lo{1.e9,1.e9,1.e9},hi=lo*(-1);
        for(unsigned j=0;j<nv;++j){
            float p[3];std::memcpy(p,vert[j].position,12);
            V a=read(p);
            if(!(maxabs(a)<1000 && std::isfinite(dot(a,a))))return false;
            pos.push_back(a);
            lo={std::min(lo.x,a.x),std::min(lo.y,a.y),std::min(lo.z,a.z)};
            hi={std::max(hi.x,a.x),std::max(hi.y,a.y),std::max(hi.z,a.z)};
            std::int16_t f;
            std::memcpy(&f,reinterpret_cast<const unsigned char*>(&vert[j])+28,2);
            // Tree base is m_xform[3].y. Height is the transformed local
            // position's Y component, NOT its distance from the mesh center.
            err.push_back(cfg.displacement+cfg.amplitude*cfg.condition*norm(a)*(std::abs(int(f))/2048.0)*1.001);
        }
        center=(lo+hi)*.5;
        for(unsigned i=0;i<nv;++i){
            pos[i]=pos[i]-center;
            radius=std::max(radius,norm(pos[i])+err[i]);
        }
        minDistance=std::max(.25,cfg.distanceFactor*radius);
        levels=nw;
        std::vector<Plane> planes;
        for(unsigned i=0;i<ni;i+=3){
            unsigned u=idx[i],v=idx[i+1],w=idx[i+2];
            if(u>=nv||v>=nv||w>=nv)return false;
            auto a=pos[u],b=pos[v],c=pos[w];
            double x=err[u],y=err[v],z=err[w];
            V n=cross(b-a,c-a);
            const double area=norm(n);
            // q_i = p_i + D*view. A guaranteed front face is discarded
            // by the stock GL_FRONT cull mode, hence it can be omitted.
            // Expand det(q0+e0,q1+e1,q2+e2) and divide by D. The 1/D
            // term is minimized at infinity or at the distance bound.
            const double lin=x*norm(c-b)+y*norm(a-c)+z*norm(b-a)+x*y+y*z+z*x;
            const double off=x*norm(cross(b,c))+y*norm(cross(a,c))+z*norm(cross(a,b))+
                             x*y*norm(c)+x*z*norm(b)+y*z*norm(a)+x*y*z;
            // The worst facing within a cone is cos(angle)*d - sin(angle)*sqrt(|N|^2-d^2).
            // Solve that inequality for d once. An unreachable threshold keeps every face.
            const double limit=lin+std::max(0.,(off-dot(a,n))/minDistance)+1.e-8;
            const double threshold=limit>=area*angleCos ? area+1.e-8 :
                limit*angleCos + angleSin*std::sqrt(std::max(0.,area*area-limit*limit));
            planes.push_back({n,threshold});
        }
        for(unsigned l=0;l<nw;++l){
            const auto& w=windows[l];
            if(w.first>ni||w.count>ni-w.first||w.first%3||w.count%3||!w.count)return false;
        }
        for(int ring=-1;ring<=1;++ring)
            for(unsigned s=0;s<cfg.slices;++s){
                double a=(6.283185307179586/cfg.slices)*s,r=cfg.step*ring;
                directions.push_back({std::sin(a)*std::cos(r),std::sin(r),std::cos(a)*std::cos(r)});
            }
        std::vector<unsigned> prefix(ni/3+1);
        for(unsigned j=0;j<=directions.size();++j){
            auto dir=j?directions[j-1]:V{};
            for(unsigned i=0;i<ni;i+=3){
                const auto& p=planes[i/3];
                prefix[i/3]=unsigned(out.size());
                if (j&&dot(dir,p.normal)>p.threshold)continue;
                out.push_back(idx[i]);
                out.push_back(idx[i+1]);
                out.push_back(idx[i+2]);
            }
            prefix[ni/3]=unsigned(out.size());
            for(unsigned l=0;l<nw;++l){
                const auto& w=windows[l];
                const auto first=prefix[w.first/3];
                ranges.push_back({first,prefix[(w.first+w.count)/3]-first});
            }
        }
        return true;
    }
    double angleCos{},ringSplit{};
    Window get(unsigned dir,unsigned lod)const{return ranges[levels*dir+lod];}
};
}
