#pragma once
#include <type_traits>

// Constants of one stock multiview tree draw. The linked shader already
// declares the two view matrices as one mat4x3[2]. No extra vertex fetches,
// shader variants or changes to geometry / LOD / masks are required.
namespace copvr::treeupload {
template<unsigned N>
inline void columns(float* out,const float (&matrix)[4][4]){
    static_assert(N>=2 && N<=4);
    for(unsigned col=0;col<4;++col)
        for(unsigned row=0;row<N;++row)out[col*N+row]=matrix[col][row];
}

struct Batch {
    int views{-1},world{-1},scale{-1},bias{-1},sun{-1};
    float pair[24],model[12],multiplier[4],offset[4],sunlight[4];
    bool empty()const{return views<0 && world<0 && scale<0 && bias<0 && sun<0;}
    template<class Matrix,class Vector4,class Vector2>
    void apply(Matrix matrix,Vector4 vector4,Vector2 vector2)const{
        if(views>=0)matrix(views,2,0,pair);
        if(world>=0)matrix(world,1,0,model);
        if(scale>=0)vector4(scale,1,multiplier);
        if(bias>=0)vector4(bias,1,offset);
        if(sun>=0)vector2(sun,1,sunlight);
    }
};
static_assert(std::is_trivially_copyable_v<Batch> && sizeof(Batch)<=224);

#if defined(XR_PLATFORM_ANDROID)
void submit(const Batch& batch);
#endif
} // namespace copvr::treeupload
