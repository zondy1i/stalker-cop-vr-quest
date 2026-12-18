#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace copvr::coverage {
// Only these diffuse cutouts were measured. Never touch normal maps or UI.
inline bool candidate(const char* path) {
    auto name = path;
    for (auto p=path; *p; ++p) if (*p=='/' || *p=='\\') name=p+1;
    for (auto mask : {"prop_provod_04","mtl_fence_01","mtl_fence_03","prop_mask_setka","trees_vetkasux3"}) {
        const auto n=std::strlen(mask);
        if (!std::strncmp(name,mask,n) && (!name[n] || !std::strcmp(name+n,".dds"))) return true;
    }
    return false;
}

// Fit a bounded alpha gain to the base coverage after bilinear filtering.
// Include subtexel phases to avoid fitting a single raster alignment.
inline float adjust(uint8_t* rgba,int w,int h,float& reference) {
    const float cut=0.64f-0.20f*std::min(1.f,56.f/std::min(w,h));
    const int n=w*h;
    if (reference<0) {
        int count=0;
        for(int i=0;i<n;++i) count+=rgba[4*i+3]>=cut*255.f;
        reference=float(count)/n;
        return 1.f;
    }
    if (reference<=.005f || reference>=.995f || w<4 || h<4) return 1.f;
    int histogram[256]={};
    const int phases=std::max(w,h)>128 ? 2 : 4;
    for(int y=0;y<h;++y) for(int x=0;x<w;++x) {
        auto a=[&](int i,int j){return float(rgba[4*((j%h)*w+i%w)+3]);};
        const float tl=a(x,y),tr=a(x+1,y),bl=a(x,y+1),br=a(x+1,y+1);
        for(int j=0;j<phases;++j) for(int i=0;i<phases;++i) {
            float u=float(i)/phases,v=float(j)/phases;
            ++histogram[int((tl+(tr-tl)*u)*(1-v)+(bl+(br-bl)*u)*v+.5f)];
        }
    }
    float gain=1.f, best=2.f;
    int sum=0;
    for(int k=255;k>0;--k) {
        sum+=histogram[k];
        float g=255.f*cut/k;
        if(g<.72f || g>1.95f) continue;
        float score=std::abs(float(sum)/(n*phases*phases)-reference)+.008f*std::abs(g-1.f);
        if(score<best){gain=g;best=score;}
    }
    if(std::abs(gain-1.f)<.025f) return 1.f;
    for(int i=0;i<n;++i) {
        auto& alpha=rgba[4*i+3];
        alpha=uint8_t(std::min(255.f,std::ceil(float(alpha)*gain)));
    }
    return gain;
}
}
