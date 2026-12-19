#include "copvr/grass_uniform_batch.hpp"
#include "copvr/grass_shader.hpp"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <random>

// Match the CPU detail instance format and the shader's float4 reconstruction.
namespace {
struct Matrix {
    float _11,_12,_13,_14,_21,_22,_23,_24,_31,_32,_33,_34,_41,_42,_43,_44;
};
struct Row {
    float x,y,z,w;
    void set(float a,float b,float c,float d){x=a;y=b;z=c;w=d;}
};
struct Item { Matrix mRotY; float scale_calculated,c_sun,c_hemi; };
using Bucket=std::vector<Item*>;
struct Part { Bucket* items; };
using Groups=std::vector<std::vector<Part>>;
using Pairs=copvr::GrassPairs<Row>;
struct Detail {unsigned number_vertices;};
}
int main(){
    std::string shader=R"(
        uniform float4 array[61*4];
        v2p_flat _main(v_detail v){
            v2p_flat O;
            int i=int(v.misc.w);
            float4 m0=array[i+0];
            float4 m1=array[i+1];
            float4 m2=array[i+2];
            float4 c0=array[i+3];
            return O;
        })";
    for(auto marker:{"61","array[i+0]","v.misc.w","v_detail"}) {
        auto wrong=shader;wrong.replace(wrong.find(marker),std::strlen(marker),"invalid");
        const auto initial=wrong;
        assert(!copvr::grass::specialize(wrong) && wrong==initial);
    }
    assert(copvr::grass::specialize(shader));
    assert(shader.find("copvrGrassPairs[i+1]")!=shader.npos);
    assert(shader.find("copvrGrassPairs[j+3]")!=shader.npos);
    assert(!copvr::grass::specialize(shader));
    Detail model{65535/122};std::vector<Detail*> defs{&model};
    assert(Pairs::geometryCapacity(61,defs)==122);
    assert(Pairs::geometryCapacity(60,defs)==60);
    ++model.number_vertices;assert(Pairs::geometryCapacity(61,defs)==61);
    std::mt19937 rng(7619);
    auto value=[&](){return float(int(rng()%2049)-1024)/512.f;};
    std::vector<Item> items(3304);
    for(auto& obj:items){
        const auto ang=value(),a=std::cos(ang),b=std::sin(ang);
        obj={{a,0,-b,0,0,1,0,0,b,0,a,0,value(),value(),value(),1},1.5f+.5f*value(),value(),value()};
    }
    copvr::GrassRows<Row> rows;
    auto never=[](const Row*,size_t) {assert(false);};
    for(size_t n:{0,1,60,61,62,121,122,123,244,245,700,3304}){
        Groups groups(3);
        Bucket left,right;
        for(size_t i=0;i<n;++i)(i<n/2?left:right).push_back(&items[i]);
        groups[1]={{&left},{&right}};
        rows.build(groups,false);
        assert(!rows.drawPairs(1,122,never));
        rows.build(groups,true);
        assert(!rows.draw(1,61,never));
        assert(!rows.drawPairs(1,0,never)&&!rows.drawPairs(1,123,never));
        assert(rows.drawPairs(0,122,never)&&rows.drawPairs(2,122,never));
        for(size_t limit:{1,8,61,122})for(int eye:{0,1}){
            size_t seen=0,calls=0;
            assert(rows.drawPairs(1,limit,[&](const Row* packed,size_t num){
                ++calls;assert(num>0 && num<=limit);
                for(size_t k=0;k<num;++k,++seen){
                    const auto& item=items[seen];
                    Row original[4];
                    copvr::GrassUniformBatch<Row>::pack(original,item.mRotY,item.scale_calculated,item.c_sun,item.c_hemi);
                    const auto& a=packed[k*2];const auto& b=packed[k*2+1];
                    const Row restored[4]={{a.x,0,a.y,b.x},{0,a.z,0,b.y},{-a.y,0,a.x,b.z},{a.w,a.w,a.w,b.w}};
                    assert(!std::memcmp(original,restored,sizeof(original)));
                }
            }));
            assert(seen==n && calls==(n+limit-1)/limit);
        }
        rows.reset();assert(!rows.drawPairs(1,122,never));
    }
}
