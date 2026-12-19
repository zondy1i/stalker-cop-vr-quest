#include "copvr/terrain_stream.hpp"
#include <cassert>
#include <limits>
#include <vector>

using namespace copvr::terrainstream;
int main()
{
    Staging data;
    occ::Level level;
    data.begin(level);
    assert(!data.bytes && !data.ready() && !data.lookup(0));
    const unsigned a[]={2,3,7,4,0,9};
    const unsigned b[]={1,8,2,4,9,3};
    const unsigned c[]={2,0,3,5,0,3};
    level.add(17,a);
    level.add(22,b);
    level.add(35,c);
    data.begin(level);
    const auto size=12u*stride;
    assert(data.bytes && data.size==size && !data.ready());
    std::vector<unsigned char> first(10*stride),second(10*stride);
    for(unsigned i=0;i<first.size();++i){
        first[i]=static_cast<unsigned char>(i*253u);
        second[i]=static_cast<unsigned char>(i*5u+7u);
    }
    data.copy(level,1,first.data(),9,stride); // too short
    data.copy(level,1,nullptr,10,stride);
    data.copy(level,1,first.data(),10,28);
    assert(!data.slots[1].copied && !data.ready());
    data.copy(level,2,second.data(),10,stride);
    assert(data.slots[0].copied && data.slots[2].copied && !data.slots[1].copied);
    assert(!data.lookup(0));
    data.slots[0].bound=true;
    assert(data.lookup(0) && !data.ready());
    data.copy(level,1,first.data(),10,stride);
    assert(data.ready() && !data.lookup(1) && !data.lookup(3));
    assert(!std::memcmp(data.bytes.get(),second.data()+3*stride,7*stride));
    assert(!std::memcmp(data.bytes.get()+7*stride,first.data()+8*stride,2*stride));
    assert(!std::memcmp(data.bytes.get()+9*stride,second.data(),3*stride));
    assert(data.slots[2].base==9 && data.slots[1].base==7);
    auto& r=level.ranges[1];
    assert(!acceptsWindow(r,9,2,1));
    r.source.indices={1,0,1};
    assert(acceptsWindow(r,9,2,1));
    assert(!acceptsWindow(r,8,2,1) && !acceptsWindow(r,10,2,1));
    assert(!acceptsWindow(r,9,3,1) && !acceptsWindow(r,9,2,0));
    assert(!acceptsWindow(r,9,2,std::numeric_limits<unsigned>::max()));
    level.ranges[1].vertices=std::numeric_limits<unsigned>::max();
    data.begin(level);
    assert(!data.bytes && data.slots.empty() && !data.ready());
    return 0;
}
