#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace copvr::occlusion {
struct Point {double x{},y{},z{};};
struct Triangle {Point a,b,c;std::array<double,4> plane{};bool twoSided{};};
struct Camera {std::array<double,16> clip{};Point position;double nearNdc{-1.};};
struct Box {Point minimum,maximum;};

// CPU inner-coverage map, deliberately biased toward rendering too much.
// It contains no engine globals, RNG, previous-frame reuse or edge connector fill.
// Caller must invalidate on camera/frame/level/source-generation mismatch.
class Raster {
public:
    static constexpr unsigned dimension=64;
    static constexpr std::size_t maximumTriangles=32768,maximumCellTests=131072;
    struct Stats {
        std::uint64_t inputTriangles{},testedTriangles{},acceptedTriangles{},skippedTriangles{},cellTests{},coveredCells{};
        bool budgetExhausted{};
        std::uint64_t queries{},occluded{},uncertain{};
    };
    mutable Stats stats;
private:
    static constexpr double infinity=std::numeric_limits<double>::infinity();
    // At 1344px this is ~0.66 raster pixel, well above the minimum GLES
    // subpixel quantization step. The engine guards its supported VR sizes.
    static constexpr double depthMargin=1.e-5,screenMargin=1./1024.;
    std::array<double,dimension*dimension> depth;
    Camera camera;
    bool valid{};
    struct Projected {double x{},y{},z{},errorX{},errorY{},errorZ{};};
    static bool finite(Point p){constexpr double limit=double(std::numeric_limits<float>::max())/32.;return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z)&&std::abs(p.x)<limit&&std::abs(p.y)<limit&&std::abs(p.z)<limit;}
    static bool finiteCamera(const Camera& c){
        if(!finite(c.position)||!std::isfinite(c.nearNdc)||c.nearNdc < -1.||c.nearNdc>=1.)return false;
        for(double value:c.clip)if(!std::isfinite(value)||std::abs(value)>=double(std::numeric_limits<float>::max())/32.)return false;
        return true;
    }
    bool project(Point p,Projected& out)const {
        if(!finite(p))return false;
        const double v[4]={p.x,p.y,p.z,1.};double result[4]{},error[4]{};
        // A gamma bound wider than a four-term float dot product protects the
        // CPU double test against float projection arithmetic on the GPU.
        constexpr double gamma=16.*std::numeric_limits<float>::epsilon();
        for(unsigned row=0;row<4;++row){double magnitude{};
            for(unsigned column=0;column<4;++column){double term=v[column]*camera.clip[column*4+row];result[row]+=term;magnitude+=std::abs(term);}
            if(magnitude>=double(std::numeric_limits<float>::max())/32.)return false;
            error[row]=gamma*magnitude+1.e-12;
            if(!std::isfinite(result[row])||!std::isfinite(error[row]))return false;
        }
        const double w=result[3],minimumW=w-error[3];
        if(!(minimumW>1.e-8))return false;
        out.x=result[0]/w;out.y=result[1]/w;out.z=result[2]/w;
        out.errorX=(error[0]+std::abs(out.x)*error[3])/minimumW+1.e-12;
        out.errorY=(error[1]+std::abs(out.y)*error[3])/minimumW+1.e-12;
        out.errorZ=(error[2]+std::abs(out.z)*error[3])/minimumW+1.e-12;
        if(!std::isfinite(out.x)||!std::isfinite(out.y)||!std::isfinite(out.z)||
            !std::isfinite(out.errorX)||!std::isfinite(out.errorY)||!std::isfinite(out.errorZ))return false;
        return out.z-out.errorZ>camera.nearNdc+depthMargin&&out.z+out.errorZ<1.-depthMargin;
    }
    static double edge(const Projected& a,const Projected& b,double x,double y){return (b.x-a.x)*(y-a.y)-(b.y-a.y)*(x-a.x);}
    bool frontFacing(const Triangle& t)const {
        for(double value:t.plane)if(!std::isfinite(value))return false;
        if(t.twoSided)return true;
        const double x=t.plane[0]*camera.position.x,y=t.plane[1]*camera.position.y,z=t.plane[2]*camera.position.z;
        const double norm=std::hypot(t.plane[0],std::hypot(t.plane[1],t.plane[2]));
        const double margin=1.e-7*norm+1.e-12*(std::abs(x)+std::abs(y)+std::abs(z)+std::abs(t.plane[3])+1.);
        return norm>0.&&std::isfinite(x+y+z+t.plane[3])&&x+y+z+t.plane[3]>margin;
    }
    void add(const Triangle& t){
        if(!frontFacing(t)){++stats.skippedTriangles;return;}
        Projected a,b,c;
        if(!project(t.a,a)||!project(t.b,b)||!project(t.c,c)){++stats.skippedTriangles;return;}
        // Very ill-conditioned/extreme triangles are simply not occluders.
        for(const auto& p:{a,b,c})if(std::abs(p.x)>1.e4||std::abs(p.y)>1.e4){++stats.skippedTriangles;return;}
        double area=edge(a,b,c.x,c.y);
        if(!std::isfinite(area)||std::abs(area)<1.e-12){++stats.skippedTriangles;return;}
        if(area<0.){std::swap(b,c);area=-area;}
        const double sx=((b.z-a.z)*(c.y-a.y)-(c.z-a.z)*(b.y-a.y))/area;
        const double sy=((b.x-a.x)*(c.z-a.z)-(c.x-a.x)*(b.z-a.z))/area;
        const double offset=a.z-sx*a.x-sy*a.y;
        const double projectionXY=std::max({a.errorX,a.errorY,b.errorX,b.errorY,c.errorX,c.errorY});
        const double erosion=screenMargin+4.*projectionXY;
        const double errorZ=std::max({a.errorZ,b.errorZ,c.errorZ})+depthMargin+
            erosion*(std::abs(sx)+std::abs(sy))+1.e-10*(std::abs(sx)+std::abs(sy)+std::abs(offset)+1.);
        if(!std::isfinite(sx)||!std::isfinite(sy)||!std::isfinite(offset)||!std::isfinite(errorZ)){++stats.skippedTriangles;return;}
        const double minX=std::max(-1.,std::min({a.x,b.x,c.x})),maxX=std::min(1.,std::max({a.x,b.x,c.x}));
        const double minY=std::max(-1.,std::min({a.y,b.y,c.y})),maxY=std::min(1.,std::max({a.y,b.y,c.y}));
        if(!(minX<maxX&&minY<maxY)){++stats.skippedTriangles;return;}
        const int loX=std::clamp(int(std::floor((minX+1.)*dimension*.5)),0,int(dimension)-1);
        const int hiX=std::clamp(int(std::floor((maxX+1.)*dimension*.5)),0,int(dimension)-1);
        const int loY=std::clamp(int(std::floor((minY+1.)*dimension*.5)),0,int(dimension)-1);
        const int hiY=std::clamp(int(std::floor((maxY+1.)*dimension*.5)),0,int(dimension)-1);
        const double limits[3]={erosion*std::hypot(b.x-a.x,b.y-a.y)+area*1.e-12,
            erosion*std::hypot(c.x-b.x,c.y-b.y)+area*1.e-12,
            erosion*std::hypot(a.x-c.x,a.y-c.y)+area*1.e-12};
        ++stats.acceptedTriangles;
        for(int y=loY;y<=hiY;++y)for(int x=loX;x<=hiX;++x){
            if(stats.cellTests>=maximumCellTests){stats.budgetExhausted=true;return;}++stats.cellTests;
            const double x0=-1.+2.*double(x)/dimension,x1=-1.+2.*double(x+1)/dimension;
            const double y0=-1.+2.*double(y)/dimension,y1=-1.+2.*double(y+1)/dimension;
            bool inside=true;double farthest=-infinity;
            for(double py:{y0,y1})for(double px:{x0,x1}){
                if(edge(a,b,px,py)<=limits[0]||edge(b,c,px,py)<=limits[1]||edge(c,a,px,py)<=limits[2])inside=false;
                farthest=std::max(farthest,sx*px+sy*py+offset);
            }
            if(!inside||!std::isfinite(farthest+errorZ))continue;
            auto& cell=depth[std::size_t(y)*dimension+x];
            if(!std::isfinite(cell))++stats.coveredCells;
            cell=std::min(cell,farthest+errorZ);
        }
    }
public:
    Raster(){invalidate();}
    void invalidate(){valid=false;depth.fill(infinity);stats={};}
    bool ready()const{return valid;}
    bool cameraMatches(const Camera& value)const{
        return valid&&finiteCamera(value)&&camera.clip==value.clip&&camera.nearNdc==value.nearNdc&&
            camera.position.x==value.position.x&&camera.position.y==value.position.y&&camera.position.z==value.position.z;
    }
    bool build(const std::vector<Triangle>& triangles,const Camera& value){
        invalidate();stats.inputTriangles=triangles.size();if(!finiteCamera(value))return false;camera=value;valid=true;
        for(const auto& triangle:triangles){
            if(stats.testedTriangles>=maximumTriangles||stats.cellTests>=maximumCellTests){stats.budgetExhausted=true;break;}
            ++stats.testedTriangles;add(triangle);
        }
        return true;
    }
    bool visible(const Box& box)const {
        ++stats.queries;
        const auto uncertain=[&]{++stats.uncertain;return true;};
        if(!valid||!finite(box.minimum)||!finite(box.maximum)||box.minimum.x>box.maximum.x||box.minimum.y>box.maximum.y||box.minimum.z>box.maximum.z)return uncertain();
        if(camera.position.x>=box.minimum.x&&camera.position.x<=box.maximum.x&&camera.position.y>=box.minimum.y&&camera.position.y<=box.maximum.y&&camera.position.z>=box.minimum.z&&camera.position.z<=box.maximum.z)return uncertain();
        double loX=infinity,loY=infinity,hiX=-infinity,hiY=-infinity,nearDepth=infinity;
        for(unsigned corner=0;corner<8;++corner){Projected p;
            if(!project({corner&1?box.maximum.x:box.minimum.x,corner&2?box.maximum.y:box.minimum.y,corner&4?box.maximum.z:box.minimum.z},p))return uncertain();
            loX=std::min(loX,p.x-p.errorX-screenMargin);hiX=std::max(hiX,p.x+p.errorX+screenMargin);
            loY=std::min(loY,p.y-p.errorY-screenMargin);hiY=std::max(hiY,p.y+p.errorY+screenMargin);
            nearDepth=std::min(nearDepth,p.z-p.errorZ-depthMargin);
        }
        if(loX < -1.||loY < -1.||hiX>1.||hiY>1.||!std::isfinite(nearDepth))return uncertain();
        // One COMPLETE cell of outward expansion, plus a harmless extra cell
        // at exact upper boundaries. Never round a query rectangle inward.
        const int x0=int(std::floor((loX+1.)*dimension*.5))-1,x1=int(std::ceil((hiX+1.)*dimension*.5))+1;
        const int y0=int(std::floor((loY+1.)*dimension*.5))-1,y1=int(std::ceil((hiY+1.)*dimension*.5))+1;
        if(x0<0||y0<0||x1>=int(dimension)||y1>=int(dimension))return uncertain();
        for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x)
            if(!(depth[std::size_t(y)*dimension+x]<nearDepth))return true;
        ++stats.occluded;return false;
    }
};
}
