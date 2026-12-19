#include <cassert>
#include <random>
#include "../src/copvr/renderable_order.hpp"

struct Spatial
{
    float x,y,z;
};

int main()
{
    using List=std::vector<Spatial*>;
    copvr::RenderableOrder<Spatial> order;
    std::mt19937 rnd(0x712985);
    std::vector<Spatial> objects(2048);
    List input;
    for (unsigned frame=0;frame<2048;++frame)
    {
        const unsigned count=frame<256?frame:rnd()%objects.size();
        const int range=1+int(rnd()%60);
        input.clear();
        for (unsigned i=0;i<count;++i)
        {
            auto coord=[&](){return float(int(rnd())%range);};
            objects[i]={coord(),coord(),coord()};
            input.push_back(&objects[i]);
            if (i%43==17) input.push_back(&objects[i]);
        }
        std::shuffle(input.begin(),input.end(),rnd);
        const float eye=frame%4==0?0.f:.032f;
        for (float view:{-eye,eye})
        {
            if (!input.empty()) input.back()->z+=view;
            auto expected=input;
            const auto distance=[&](Spatial* p){
                const float dx=p->x-view;
                return dx*dx+p->y*p->y+p->z*p->z;
            };
            std::sort(expected.begin(),expected.end(),[&](Spatial* a,Spatial* b){
                return distance(a)<distance(b);
            });
            size_t calls=0;
            order.sort(input,[&](Spatial* s){++calls;return distance(s);});
            assert(input==expected);
            assert(calls==(input.size()<2?0:input.size()));
        }
    }
}
