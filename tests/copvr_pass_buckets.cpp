#include "copvr/pass_buckets.hpp"
#include <cassert>
#include <random>
#include <map>
#include <cstdio>

struct Pass { std::uintptr_t data[8]; };
struct Items: std::vector<unsigned> { float ssa{}; };
using Buckets=copvr::PassBuckets<Pass,Items>;
struct Reference {
    std::map<Pass*,std::size_t> slots;
    std::vector<std::pair<Pass*,Items>> items;
    Items& operator[](Pass* key){
        auto r=slots.emplace(key,items.size());
        if(r.second)items.emplace_back(key,Items{});
        return items[r.first->second].second;
    }
};
void compare(Buckets& a,Reference& b){
    std::vector<Buckets::value_type*> p;
    a.get_any_p(p);
    assert(a.size()==b.items.size() && a.empty()==b.items.empty() && p.size()==a.size());
    std::size_t i=0;
    for(auto& row:a){
        const auto& original=b.items.at(i);
        assert(row.first==original.first && row.second.ssa==original.second.ssa && row.second==original.second);
        assert(p.at(i)==&row && &a.at_index(i)==&row);
        ++i;
    }
    assert(i==a.size());
}
int main(){
    std::vector<Pass> passes(70000);
    std::mt19937 rnd(7620);
    unsigned total=0;
    Buckets a[2];
    Reference b[2];
    for(unsigned frame=0;frame<900;++frame){
        unsigned n=frame%90==0 ? 72001 : rnd()%4812;
        const auto distinct=frame%90==0 ? 70000 : 1+rnd()%360;
        unsigned eye=frame%2;
        for(unsigned j=0;j<n;++j){
            Pass* key=(j%239==0)?nullptr:&passes[frame%90==0 ? j%distinct : rnd()%distinct];
            auto& x=a[eye][key];
            auto& y=b[eye][key];
            float ssa=float(rnd()%1100)*.001f;
            x.push_back(total);y.push_back(total++);
            if(x.ssa<ssa)x.ssa=ssa;
            if(y.ssa<ssa)y.ssa=ssa;
            if(j==255){
                a[0].swap_storage(a[1]);std::swap(b[0],b[1]);eye^=1;
                compare(a[eye],b[eye]);
            }
        }
        compare(a[eye],b[eye]);
        if(frame%37==0)a[eye].destroy();
        else{
            for(auto& it:a[eye]){it.second.clear();it.second.ssa=0;}
            a[eye].clear();
        }
        b[eye]=Reference{};
        compare(a[eye],b[eye]);
    }
    std::printf("PASS pass buckets %u lookups, both eyes, growth, order, swap and reset\n",total);
}
