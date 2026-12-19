#include "../src/copvr/tree_upload.hpp"
#include <cassert>
#include <cstring>
#include <iostream>

using namespace copvr::treeupload;
template<unsigned N>
static void check(const float (&a)[4][4]){
    float old[4*N],packed[4*N];
    columns<N>(packed,a);
    for(unsigned row=0;row<N;++row)
        for(unsigned j=0;j<4;++j)old[row*4+j]=a[j][row];
    for(unsigned col=0;col<4;++col)
        for(unsigned row=0;row<N;++row)
            assert(std::memcmp(&old[row*4+col],&packed[col*N+row],sizeof(float))==0);
}
int main(){
    for(unsigned n=0;n<8192;++n){
        float left[4][4],right[4][4];
        for(unsigned i=0;i<4;i++)for(unsigned j=0;j<4;j++){
            left[i][j]=(float(i*4+j)-5.25f)*(n*.125f);
            right[i][j]=(float(j*4+i)-9.25f)*(n*.5f);
        }
        check<2>(left);check<3>(left);check<4>(left);
        Batch packet{};
        assert(packet.empty());
        auto bits=n&31u;
        if(bits&1)packet.views=11;
        if(bits&2)packet.world=27;
        if(bits&4)packet.scale=8;
        if(bits&8)packet.bias=3;
        if(bits&16)packet.sun=9;
        assert(packet.empty()==(bits==0));
        columns<3>(packet.pair,left);
        columns<3>(packet.pair+12,right);
        columns<3>(packet.model,left);
        unsigned seen=0;
        packet.apply([&](int loc,int count,int transpose,const float* m){
            assert(!transpose);
            if(loc==11){assert(count==2);seen|=1;}
            else{assert(loc==27 && count==1);seen|=2;}
            for(int i=0;i<12;i++){
                assert(m[i]==left[i/3][i%3]);
                if(count==2)assert(m[i+12]==right[i/3][i%3]);
            }
        },[&](int loc,int count,const float* v){
            assert(count==1);
            if(loc==8){assert(v==packet.multiplier);seen|=4;}
            else{assert(loc==3 && v==packet.offset);seen|=8;}
        },[&](int loc,int count,const float* v){
            assert(count==1 && loc==9 && v==packet.sunlight);seen|=16;
        });
        assert(bits==seen);
    }
    std::cout<<"PASS 8192 matrix pairs and all tree uniform update masks\n";
}
