#pragma once
#include <array>
#include <cassert>
#include <cstddef>

namespace copvr {
// Matches DetailManager's pre-expanded geometry: four vec4 rows per instance,
// at most 64 instances per draw. No allocation, reordering or approximation.
template<class Row>
class GrassUniformBatch {
public:
    static constexpr std::size_t maxInstances=64;
    explicit GrassUniformBatch(std::size_t limit):limit_(limit) {
        static_assert(sizeof(Row)==4*sizeof(float),"Uniform rows must be tightly packed vec4s");
        assert(limit_>0&&limit_<=maxInstances);
    }
    template<class Matrix,class Flush>
    void append(const Matrix& matrix,float scale,float sun,float hemi,Flush&& flush) {
        assert(count_<limit_);
        Row* row=rows_.data()+count_*4;
        row[0].set(matrix._11*scale,matrix._21*scale,matrix._31*scale,matrix._41);
        row[1].set(matrix._12*scale,matrix._22*scale,matrix._32*scale,matrix._42);
        row[2].set(matrix._13*scale,matrix._23*scale,matrix._33*scale,matrix._43);
        row[3].set(sun,sun,sun,hemi);
        if(++count_==limit_)finish(flush);
    }
    template<class Flush>
    void finish(Flush&& flush) {
        if(!count_)return;
        // Upload ONLY initialized rows. A partial batch must never upload a
        // previous batch's tail or read uninitialized stack memory.
        flush(rows_.data(),count_);
        count_=0;
    }
private:
    std::array<Row,maxInstances*4> rows_;
    std::size_t limit_,count_{};
};
}
