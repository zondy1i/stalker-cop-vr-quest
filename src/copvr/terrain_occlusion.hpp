#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

// Terrain depths from this eye's already submitted opaque geometry only.
// No temporal reuse, readback or guesses across gaps in the projected mesh.
namespace copvr::terrainocclusion {
using Index=std::uint16_t;
using Id=std::uint32_t;
struct Point {
    float x{},y{},z{};
    Point operator+(Point b)const{return {x+b.x,y+b.y,z+b.z};}
    Point operator-(Point b)const{return {x-b.x,y-b.y,z-b.z};}
    Point operator*(float s)const{return {x*s,y*s,z*s};}
};
inline Point absolute(Point v){return {std::abs(v.x),std::abs(v.y),std::abs(v.z)};}
inline float dot(Point a,Point b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline bool bounded(Point a,float limit){
    return std::abs(a.x)<limit && std::abs(a.y)<limit && std::abs(a.z)<limit;
}
struct Bounds {Point center,half;};
struct Box {
    Point lo{1.e8f,1.e8f,1.e8f},hi{-1.e8f,-1.e8f,-1.e8f};
    void add(Point p){
        lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
        hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
    }
    Bounds bounds()const{return {(hi+lo)*.5f,(hi-lo)*.5f+Point{.001f,.001f,.001f}};}
};
struct Position {Point p;Id key;};
struct Source {
    std::vector<Position> vertices;
    std::vector<Index> indices;
    Bounds box{};
};
struct Row {
    Point n,extent;float w{};
    float value(Point p)const{return dot(n,p)+w;}
    float radius(Point half)const{return dot(extent,half);}
    void set(Point a,float t){n=a;extent=absolute(n);w=t;}
};
struct Camera {
    Row x,y,w;
    float nearPlane{},farPlane{},minSnap{};
    bool enable(float zNear,float zFar,unsigned width,unsigned height,unsigned bits) {
        if(!(zNear>=.035f && zNear<=.25f && zFar>20.f && zFar<=1200.f &&
             width>=1024 && width<=2304 && height>=1024 && height<=2304 && bits>=4 && bits<=32))
            return false;
        nearPlane=zNear;farPlane=zFar;
        // A whole subpixel cell per axis, even for truncating hardware.
        minSnap=.065f/float(std::min(width,height));
        return true;
    }
};
struct Projected {
    float x{},y{},r{},depth{};
    Id key{};
};
struct Limits {
    static constexpr int columns=96;
    static constexpr unsigned layers=2;
    static constexpr unsigned maxEvents=80,maxSegments=32;
    static constexpr unsigned buckets=8192,maxEdges=4096,maxProbes=32;
    static constexpr unsigned maxLocal=4096;
    static constexpr unsigned maxTriangles=4096;
    static constexpr float distances[layers]={45.f,72.f};
    static constexpr float minExtendedDepth=1.f;
    // Highp transform/divide guard for bounded level coordinates. Depth
    // also includes arithmetic on clip-z, ndc mapping and D24 rounding.
    static constexpr float clipError=.008f;
    static constexpr float depthError=.012f;
};
struct Event { float lo,hi;int step; };
struct Interval {float lo,hi;};
struct Column {
    Event input[Limits::maxEvents];
    Interval output[Limits::maxSegments];
    unsigned count{},size{};
    void clear(){count=size=0;}
    void insert(float lo,float hi,int winding){
        if(count<Limits::maxEvents)input[count++]={lo,hi,winding};
        else count=Limits::maxEvents+1;
    }
    void close(const Column* earlier){
        size=0;
        if(count>=2&&count<=Limits::maxEvents){
            std::sort(input,input+count,[](const Event& a,const Event& b){return a.lo<b.lo;});
            float h=-1.f;int winding=0;
            for(unsigned k=0;k<count;k++){
                const auto& e=input[k];
                if(winding>0 && h<e.lo && size<Limits::maxSegments)output[size++]={h,e.lo};
                h=std::max(h,e.hi);
                winding+=e.step;
            }
            if(winding!=0)size=0;
        }
        if(!earlier||!earlier->size)return;
        Interval tmp[Limits::maxSegments];
        unsigned a=0,b=0,n=0;
        while(a<size||b<earlier->size){
            const auto v=(b==earlier->size||(a<size&&output[a].lo<earlier->output[b].lo))?output[a++]:earlier->output[b++];
            if(n && tmp[n-1].hi>v.lo)tmp[n-1].hi=std::max(tmp[n-1].hi,v.hi);
            else if(n<Limits::maxSegments)tmp[n++]=v;
            else break;
        }
        size=n;
        std::copy_n(tmp,n,output);
    }
    bool covered(float y0,float y1)const{
        for(unsigned j=0;j<size;++j){
            if(output[j].lo>=y0)return false;
            if(output[j].hi>y1)return true;
        }
        return false;
    }
};
struct Screen {
    using L=Limits;
    struct Edge {Projected a,b;int balance[L::layers];};
    struct Cell { Id stamp{},location{}; };
    struct Cached {Id code{};Projected p{};};
    struct Stats {unsigned calls{},draws{},points{},triangles{},edges{},events{},covered{},tested{};};
    Edge edges[L::maxEdges]{};
    Cell cache[L::buckets]{};
    Cached local[L::maxLocal]{};
    Column bands[L::layers][L::columns];
    Id epoch{};
    unsigned size{},indices{};
    Camera view{};
    Stats stats{};
    bool accepting{},sealed{},ready{},extended{};
    void reset(const Camera& frame,bool extra=false){
        extended=extra;
        view=frame;
        accepting=view.minSnap>0;sealed=ready=false;
        size=indices=0;stats={};
        if(!++epoch){
            std::fill_n(cache,L::buckets,Cell{});++epoch;
        }
        for(auto& line:bands)for(auto& x:line)x.clear();
    }
    void invalidate(){accepting=ready=false;sealed=true;}
    // Opposite edges cancel only for identical position inputs, active
    // ranges, shader and transform. An omitted neighbor always leaves
    // an open edge, so the complete uncertainty strip stays visible.
    void link(const Projected& first,const Projected& second,int layer){
        const bool reversed=first.key>second.key;
        const int side=reversed?-1:1;
        const auto& a=reversed?second:first;
        const auto& b=reversed?first:second;
        Id slot=(a.key*0x85ebca6bu)^(b.key*0x9e3779b1u);
        slot=(slot^(slot>>16))&(L::buckets-1);
        for(unsigned j=0;j<L::maxProbes;j++){
            auto& cell=cache[(slot+j)&(L::buckets-1)];
            if(cell.stamp!=epoch){
                if(size>=L::maxEdges){invalidate();return;}
                cell={epoch,size};
                edges[size++]={a,b,{}};
            }
            auto& edge=edges[cell.location];
            if(edge.a.key!=a.key||edge.b.key!=b.key)continue;
            for(unsigned i=layer;i<L::layers;i++)edge.balance[i]+=side;
            return;
        }
        invalidate();
    }
    Projected compute(Position v)const {
        return extended?project<true>(v):project<false>(v);
    }
    template<bool wide> Projected project(Position v)const {
        const auto p=v.p;
        const float z=view.w.value(p);
        if(!(z>(wide?L::minExtendedDepth:3.f) && z<L::distances[L::layers-1] && view.nearPlane*(view.farPlane-z)>.013f*(view.farPlane-view.nearPlane)))return {};
        const float inv=.5f/z;
        float x=.5f+inv*view.x.value(p),y=.5f+inv*view.y.value(p);
        // Work in the original positive-w plane. The viewport cuts this
        // polygon, but clipping must not introduce cracks along common edges.
        // For offscreen endpoints the bound for .5*(1+X/W) grows with
        // .5*(1+abs(X/W)). Limit the extension to two view widths per side.
        const float dx=std::abs(x-.5f),dy=std::abs(y-.5f);
        const float scale=wide?std::max(1.f,.5f+std::max(dx,dy)):1.f;
        const float r=view.minSnap+L::clipError*scale/(z-L::clipError)+.000005f;
        if(wide){
            if(!(dx<2.5f-r && dy<2.5f-r))return {};
        }else if(!(x>r&&y>r&&x<1.f-r&&y<1.f-r))return {};
        return {x,y,r,z,v.key};
    }
    void submit(const Source& source,unsigned first,unsigned count){
        if(extended)submitRanges<true>(source,first,count);
        else submitRanges<false>(source,first,count);
    }
    template<bool wide> void submitRanges(const Source& source,unsigned first,unsigned count){
        if(!accepting||sealed)return;
        ++stats.calls;
        if(!(source.vertices.size()<=L::maxLocal && first<=source.indices.size() &&
             count<=source.indices.size()-first && count%3==0))return;
        const auto& box=source.box;
        auto depth=view.w.value(box.center),rad=view.w.radius(box.half);
        if(depth-rad>L::distances[L::layers-1]+.05f||depth+rad<(wide?L::minExtendedDepth-.1f:2.9f))return;
        if(std::abs(view.x.value(box.center))>depth+rad+view.x.radius(box.half)+.01f ||
           std::abs(view.y.value(box.center))>depth+rad+view.y.radius(box.half)+.01f)return;
        if(count>24000u-indices)return;
        indices+=count;
        ++stats.draws;
        // A contiguous transform pass replaces three generation checks per
        // triangle. For sparse SWI windows cap the work by the index count.
        constexpr Id invalid=16u;
        const auto n=unsigned(source.vertices.size());
        auto prepare=[&](unsigned i){
            auto& cell=local[i];
            cell.p=project<wide>(source.vertices[i]);
            const auto& p=cell.p;
            cell.code=(p.key?0u:invalid) | Id(p.x<=0.f) | (Id(p.x>=1.f)<<1) |
                      (Id(p.y<=0.f)<<2) | (Id(p.y>=1.f)<<3);
        };
        if(n<=count){
            for(unsigned i=0;i<n;++i)prepare(i);
        }else{
            for(unsigned i=first;i<first+count;++i)if(source.indices[i]<n)prepare(source.indices[i]);
        }
        stats.points+=std::min(n,count);
        for(unsigned i=first;i<first+count;i+=3){
            const auto ia=source.indices[i],ib=source.indices[i+1],ic=source.indices[i+2];
            if(std::max(ia,std::max(ib,ic))>=n)continue;
            const auto ma=local[ia].code,mb=local[ib].code,mc=local[ic].code;
            // Keep every edge of a crossing triangle, including edges
            // outside the viewport. Only a shared outside plane rejects it.
            if((((ma|mb|mc)&invalid)|(ma&mb&mc))!=0)continue;
            const auto& a=local[ia].p;const auto& b=local[ib].p;const auto& c=local[ic].p;
            const auto x1=b.x-a.x,x2=c.x-a.x,y1=b.y-a.y,y2=c.y-a.y;
            const auto r=std::max(a.r,std::max(b.r,c.r));
            const auto err=r*(std::abs(x1-x2)+std::abs(x1)+std::abs(x2)+
                              std::abs(y1-y2)+std::abs(y1)+std::abs(y2))+6*r*r;
            if(!(x1*y2-x2*y1 < -err))continue;
            if(++stats.triangles>L::maxTriangles){invalidate();return;}
            int layer=std::max(a.depth,std::max(b.depth,c.depth))<L::distances[0]?0:1;
            link(a,b,layer);link(b,c,layer);link(c,a,layer);
            if(!accepting)return;
        }
    }
    // For every intersected vertical strip, keep the full uncertain
    // y-interval of the edge. Winding between these intervals is constant
    // across the strip and all permitted perturbations of its vertices.
    void raster(const Edge& edge){
        if(!(edge.balance[0]||edge.balance[1]))return;
        ++stats.edges;
        const bool reversed=edge.a.x>edge.b.x;
        const int sign=reversed?1:-1;
        const auto& a=reversed?edge.b:edge.a;
        const auto& b=reversed?edge.a:edge.b;
        float r=std::max(a.r,b.r);
        float x0=(a.x-r)*L::columns,x1=(b.x+r)*L::columns;
        if(x1<0.f||x0>L::columns)return;
        int left=std::max(0,int(x0)),right=std::min(L::columns-1,int(x1));
        const float slope=b.x>a.x+.00001f?(b.y-a.y)/(b.x-a.x):0.f;
        for(int x=left;x<=right;x++){
            float s=x*(1.f/L::columns)-r,t=(x+1)*(1.f/L::columns)+r,q=(x+.5f)*(1.f/L::columns);
            float lo=(s<=a.x||!slope)?a.y:a.y+(s-a.x)*slope;
            float hi=(t>=b.x||!slope)?b.y:a.y+(t-a.x)*slope;
            if(lo>hi)std::swap(lo,hi);
            int step=(q>=a.x&&q<b.x)?sign:0;
            for(unsigned k=0;k<L::layers;k++)if(edge.balance[k]){
                bands[k][x].insert(lo-r,hi+r,step*edge.balance[k]);
                ++stats.events;
            }
        }
    }
    void seal(){
        if(!accepting||sealed)return;
        sealed=true;
        for(unsigned i=0;i<size;i++)raster(edges[i]);
        for(unsigned k=0;k<L::layers;k++)for(int x=0;x<L::columns;x++){
            auto& v=bands[k][x];
            v.close(k?&bands[k-1][x]:nullptr);
            ready|=v.size!=0;
        }
    }
    // For offset d within the tree's full wind-padded box, k = X(c)/W(c):
    // x(c+d)-x(c) = .5 * dot(X.n-k*W.n,d) / W(c+d). Replacing W by its
    // positive minimum enlarges the centrally symmetric projected box.
    // Its silhouette is bounded by the normals of three projected axes.
    bool coveredBox(const Bounds& b,int layer,float center,float z)const {
        const float inv=1.f/center;
        const float kx=view.x.value(b.center)*inv,ky=view.y.value(b.center)*inv;
        const float mx=.5f+.5f*kx,my=.5f+.5f*ky;
        if(!(std::abs(kx)<3.f && std::abs(ky)<3.f && bounded(b.half,128.f) &&
             b.half.x>=0.f && b.half.y>=0.f && b.half.z>=0.f))return false;
        const auto& line=bands[layer];
        if(mx>=0.f&&mx<1.f&&my>=0.f&&my<1.f&&!line[int(mx*L::columns)].covered(my,my))return false;
        const auto nx=view.x.n-view.w.n*kx,ny=view.y.n-view.w.n*ky;
        const float scale=.5f/z;
        // Only points that can reach the viewport matter. Their normalized
        // clip coordinate is at most one plus the snap uncertainty.
        const float pad=view.minSnap+L::clipError/(z-L::clipError)+.000010f;
        const float rx=scale*dot(absolute(nx),b.half)+pad;
        const float ry=scale*dot(absolute(ny),b.half)+pad;
        if(!(rx>0.f && rx<1.f && ry>0.f && ry<1.f))return false;
        const float x0=std::max(0.f,mx-rx),x1=std::min(1.f,mx+rx);
        const float y0=std::max(0.f,my-ry),y1=std::min(1.f,my+ry);
        if(x1<x0||y1<y0)return true;
        const int first=std::min(L::columns-1,int(x0*L::columns));
        const int last=std::min(L::columns-1,int(x1*L::columns));
        struct Plane {float y,x,limit;};
        Plane planes[3];
        bool prepared=false;
        for(int i=first;i<=last;i++){
            const auto& col=line[i];
            if(col.covered(y0,y1))continue;
            if(!col.size)return false;
            if(!prepared){
                // Support along (-ny_j,nx_j) is the sum of absolute
                // determinants, weighted by the world half extents. Include
                // the entire strip width and both pixel error components.
                const float xy=std::abs(nx.x*ny.y-nx.y*ny.x);
                const float xz=std::abs(nx.x*ny.z-nx.z*ny.x);
                const float yz=std::abs(nx.y*ny.z-nx.z*ny.y);
                auto plane=[&](float x,float y,float support)->Plane{
                    const float ax=std::abs(x),ay=std::abs(y);
                    return {ax,x<0.f?-y:y,scale*support+(ax+ay)*pad+ay*(.5f/L::columns)+.000010f};
                };
                planes[0]=plane(nx.x,ny.x,xy*b.half.y+xz*b.half.z);
                planes[1]=plane(nx.y,ny.y,xy*b.half.x+yz*b.half.z);
                planes[2]=plane(nx.z,ny.z,xz*b.half.x+yz*b.half.y);
                prepared=true;
            }
            const float dx=(i+.5f)*(1.f/L::columns)-mx;
            bool inside=false;
            for(unsigned j=0;j<col.size;j++){
                const auto& v=col.output[j];
                bool lower=y0>v.lo,upper=y1<v.hi;
                if(!lower)for(const auto& p:planes)lower|=p.y*(my-v.lo)+p.x*dx>p.limit;
                if(!upper)for(const auto& p:planes)upper|=p.y*(v.hi-my)-p.x*dx>p.limit;
                if(lower&&upper){inside=true;break;}
            }
            if(!inside)return false;
        }
        return true;
    }
    bool hidden(const Bounds& b) {
        if(!ready)return false;
        ++stats.tested;
        const auto center=view.w.value(b.center),radius=view.w.radius(b.half);
        const auto z=center-radius;
        if(!(z>L::distances[0] && center+radius<view.farPlane*.90f))return false;
        const float need=(view.nearPlane+L::depthError)/z+.000002f;
        int k=L::layers-1;
        for(;k>=0;k--)if((view.nearPlane-L::depthError)/L::distances[k]>need)break;
        if(k<0)return false;
        if(extended){
            if(!coveredBox(b,k,center,z))return false;
            ++stats.covered;
            return true;
        }
        const float nearInv=.5f/z,farInv=.5f/(center+radius);
        const float pad=view.minSnap+L::clipError/(z-L::clipError)+.000005f;
        auto low=[&](float v){return .5f+v*(v<0?nearInv:farInv)-pad;};
        auto high=[&](float v){return .5f+v*(v>0?nearInv:farInv)+pad;};
        auto cx=view.x.value(b.center),rx=view.x.radius(b.half);
        auto cy=view.y.value(b.center),ry=view.y.radius(b.half);
        float x0=low(cx-rx),x1=high(cx+rx),y0=low(cy-ry),y1=high(cy+ry);
        if(!(x0>0.f && x1<1.f && y0>0.f && y1<1.f))return false;
        int a=int(x0*L::columns),d=int(x1*L::columns);
        if(!(a>=0&&d<L::columns&&a<=d&&y0<=y1))return false;
        for(int i=a;i<=d;i++)if(!bands[k][i].covered(y0,y1))return false;
        ++stats.covered;
        return true;
    }
};
}
