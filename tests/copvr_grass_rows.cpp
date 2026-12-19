#include "../src/copvr/grass_uniform_batch.hpp"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <random>
#include <vector>

namespace {
struct Matrix {
    float _11,_12,_13,_14,_21,_22,_23,_24,_31,_32,_33,_34,_41,_42,_43,_44;
};
struct Row {
    float x,y,z,w;
    void set(float a,float b,float c,float d){ x=a;y=b;z=c;w=d; }
};
struct Item { Matrix mRotY; float scale_calculated,c_sun,c_hemi; };
using Bucket=std::vector<Item*>;
struct Part { Bucket* items; };
using Groups=std::vector<std::vector<Part>>;
using Batch=copvr::GrassUniformBatch<Row>;
using Rows=copvr::GrassRows<Row>;
template<class F> void original(const std::vector<Part>& group,unsigned n,F&& flush) {
    Batch batch(n);
    for(const auto& part:group)for(auto p:*part.items)
        batch.append(p->mRotY,p->scale_calculated,p->c_sun,p->c_hemi,flush);
    batch.finish(flush);
}
}

int main(){
    std::mt19937 rng(9418);
    auto value=[&](){return float(int(rng()%2049)-1024)/512.f;};
    std::vector<Item> items(3200);
    for(auto& obj:items)
        obj={{value(),value(),value(),0,value(),value(),value(),0,value(),value(),value(),0,
            value(),value(),value(),1},value(),value(),value()};
    Rows rows;
    auto never=[](const Row*,size_t){assert(false);};
    assert(!rows.draw(0,64,never));
    unsigned checks=0;
    for(unsigned t=0;t<50;++t) {
        Groups groups(t%14+1);
        std::vector<Bucket> buckets(481);
        for(auto& b:buckets) {
            unsigned n=t==0 ? 0u : unsigned(rng()%12);
            for(unsigned k=0;k<n;++k)b.push_back(&items[rng()%items.size()]);
            groups[rng()%groups.size()].push_back({&b});
        }
        rows.build(groups);
        for(unsigned n:{1u,17u,47u,63u,64u}){
            for(unsigned g=0;g<groups.size();++g){
                std::vector<std::vector<Row>> baseline;
                original(groups[g],n,[&](const Row* p,size_t count){baseline.emplace_back(p,p+4*count);});
                for(unsigned eye=0;eye<2;++eye){
                    size_t call=0;
                    const bool replay=rows.draw(g,n,[&](const Row* p,size_t count){
                        assert(call<baseline.size());
                        const auto& expected=baseline[call++];
                        assert(count*4==expected.size());
                        assert(!std::memcmp(p,expected.data(),expected.size()*sizeof(Row)));
                        checks+=unsigned(count);
                    });
                    assert(replay&&call==baseline.size());
                }
            }
        }
        assert(!rows.draw(0,0,never)&&!rows.draw(0,65,never));
        assert(!rows.draw(groups.size(),64,never));
        auto old=items.front().mRotY._11;
        for(auto& obj:items){obj.mRotY._11+=.05f;obj.c_sun+=.25f;}
        assert(items.front().mRotY._11!=old);
        rows.reset();assert(!rows.draw(0,64,never));
    }
    printf("PASS %u grass instances, same rows and batch boundaries across stereo replays\n",checks);
}
