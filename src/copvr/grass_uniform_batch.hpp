#pragma once
#include <array>
#include <cassert>
#include <cstddef>
#include <vector>

namespace copvr {
// DetailManager_Decompress generates rotateY plus translation and uniform
// scale only. Store the two independent sine/cosine components verbatim.
// The last row is a repeated sunlight scalar and a hemisphere scalar.
template<class Row>
struct GrassPairs {
    static constexpr std::size_t capacity=122;
    template<class Matrix>
    static void pack(Row* dest,const Matrix& matrix,float scale,float sun,float hemi) {
        dest[0].set(matrix._11*scale,matrix._31*scale,matrix._22*scale,sun);
        dest[1].set(matrix._41,matrix._42,matrix._43,hemi);
    }
    template<class Objects>
    static std::size_t geometryCapacity(std::size_t regular,const Objects& objects) {
        // Keep 16-bit indices within one expanded object, even on modded
        // levels. A smaller geometry still accepts the two-row format.
        if(regular!=61)return regular;
        for(const auto& item:objects)
            if(item->number_vertices>65535/capacity)return regular;
        return capacity;
    }
};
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
        pack(rows_.data()+count_*4,matrix,scale,sun,hemi);
        if(++count_==limit_)finish(flush);
    }
    template<class Matrix>
    static void pack(Row* row,const Matrix& matrix,float scale,float sun,float hemi) {
        row[0].set(matrix._11*scale,matrix._21*scale,matrix._31*scale,matrix._41);
        row[1].set(matrix._12*scale,matrix._22*scale,matrix._32*scale,matrix._42);
        row[2].set(matrix._13*scale,matrix._23*scale,matrix._33*scale,matrix._43);
        row[3].set(sun,sun,sun,hemi);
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

// Built by the detail visibility task and published by its existing Wait.
// The two eyes have the same object lists but different view constants.
// Retain storage at its high water mark and own all rows, never pointers
// into slots that the streaming cache can recycle.
template<class Row>
class GrassRows {
    std::vector<std::size_t> offsets_;
    std::vector<Row> rows_;
    bool havePairs_{};
public:
    void reset() { offsets_.clear(); havePairs_=false; }
    template<class Groups>
    void build(const Groups& groups,bool pairs=false) {
        offsets_.resize(groups.size()+1);
        std::size_t total=0;
        offsets_[0]=0;
        for(std::size_t i=0;i<groups.size();++i) {
            for(const auto& part:groups[i])total+=part.items->size();
            offsets_[i+1]=total;
        }
        // The native path never consumes the four-row wind history. Generate
        // just one representation. Old shaders and bounded lights can always
        // use the original walk over the visibility list.
        havePairs_=pairs;
        const auto rowCount=total*(pairs?2:4);
        if(rowCount>rows_.size())rows_.resize(rowCount);
        std::size_t next=0;
        for(const auto& group:groups)
            for(const auto& part:group)
                for(const auto* item:*part.items) {
                    if(pairs)
                        GrassPairs<Row>::pack(rows_.data()+next,item->mRotY,
                            item->scale_calculated,item->c_sun,item->c_hemi);
                    else
                        GrassUniformBatch<Row>::pack(rows_.data()+next,item->mRotY,
                            item->scale_calculated,item->c_sun,item->c_hemi);
                    next+=pairs?2:4;
                }
        assert(next==rowCount);
    }
    template<class Flush>
    bool drawPairs(std::size_t group,std::size_t limit,Flush&& flush) const {
        if(!havePairs_||!limit||limit>GrassPairs<Row>::capacity||group>=offsets_.size()||
           group+1>=offsets_.size())return false;
        const auto end=offsets_[group+1];
        for(auto pos=offsets_[group];pos<end;){
            const auto count=end-pos<limit ? end-pos : limit;
            flush(rows_.data()+pos*2,count);
            pos+=count;
        }
        return true;
    }
    template<class Flush>
    bool draw(std::size_t group,std::size_t limit,Flush&& flush) const {
        if(havePairs_||limit==0||limit>GrassUniformBatch<Row>::maxInstances||group>=offsets_.size()||
           group+1>=offsets_.size())return false;
        const auto end=offsets_[group+1];
        for(auto pos=offsets_[group];pos<end;){
            const auto count=end-pos<limit ? end-pos : limit;
            flush(rows_.data()+pos*4,count);
            pos+=count;
        }
        return true;
    }
};
}
