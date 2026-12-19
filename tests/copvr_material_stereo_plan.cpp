#include <cassert>
#include <random>
#include <vector>
#include "../src/copvr/material_stereo_plan.hpp"

using Items=std::vector<unsigned>;
using Step=copvr::MaterialStereoStep;
using Plan=std::vector<Step>;
constexpr auto none=Step::missing;

// Original bounded row-major search is the oracle for every output index.
static void reference(const Items& a,const Items& b,Plan& out,size_t depth)
{
    size_t i=0,j=0;
    out.clear();
    while(i<a.size()&&j<b.size()){
        if(a[i]==b[j]){out.push_back({i++,j++});continue;}
        size_t bestI=none,bestJ=none,cost=none;
        for(size_t x=0;x<=depth&&i+x<a.size();++x)
            for(size_t y=0;y<=depth&&j+y<b.size();++y)
                if(x+y<cost&&a[i+x]==b[j+y]){
                    bestI=i+x;bestJ=j+y;cost=x+y;
                }
        if(bestI==none){out.push_back({i++,none});continue;}
        while(i<bestI)out.push_back({i++,none});
        while(j<bestJ)out.push_back({none,j++});
    }
    while(i<a.size())out.push_back({i++,none});
    while(j<b.size())out.push_back({none,j++});
}

int main()
{
    Plan expected,actual;
    const auto check=[&](const Items& a,const Items& b,size_t depth){
        reference(a,b,expected,depth);
        copvr::materialStereoPlan(a,b,actual,[](unsigned l,unsigned r){return l==r;},depth);
        assert(expected.size()==actual.size());
        for(size_t k=0;k<actual.size();++k){
            assert(expected[k].left==actual[k].left);
            assert(expected[k].right==actual[k].right);
        }
    };
    // Every pair of binary sequences up to six elements, including the empty sequence.
    Items sequence[128];
    for(unsigned n=1;n<128;++n)
        for(unsigned bits=n;bits>1;bits>>=1)sequence[n].push_back(bits&1);
    for(size_t depth:std::vector<size_t>{0,1,2,4,8,none}){
        for(unsigned i=1;i<128;++i)
            for(unsigned j=1;j<128;++j)check(sequence[i],sequence[j],depth);
        check({0,1,2,3,4},{1,0,3,2,4},depth);
        check({1,1,1,1,1,1},{2,2,2,2,2},depth);
    }
    std::mt19937 rng(308517);
    for(unsigned n=0;n<8192;++n){
        const unsigned range=1+rng()%80;
        Items a(rng()%230),b(rng()%230);
        for(auto& k:a)k=rng()%range;
        for(auto& k:b)k=rng()%range;
        check(a,b,n&1?4:8);
    }
}
