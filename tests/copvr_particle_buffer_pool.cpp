#include "copvr/particle_buffer_pool.hpp"
#include "copvr/exact_vertex_upload.hpp"
#include <cassert>
#include <array>
#include <random>
#include <unordered_set>

int main() {
    using Pool = copvr::ParticleBufferPool;
    Pool pool;
    struct Effect { unsigned buffer{}; std::size_t charge{}; };
    unsigned created{}, deleted{};
    std::unordered_set<unsigned> names;
    auto create = [&] { names.insert(++created); return created; };
    auto destroy = [&](unsigned id) { assert(id && names.erase(id) == 1); ++deleted; };
    auto reserve = [&](Effect& e, std::size_t bytes) { return pool.reserve(e.buffer,e.charge,bytes,create,destroy); };
    auto retire = [&](Effect& e) { pool.retire(e.buffer,e.charge,destroy); assert(!e.buffer && !e.charge); };
    Effect first,second;
    assert(!pool.reserve(first.buffer,first.charge,8,[]{return 0u;},destroy));
    assert(!reserve(first,0) && !reserve(first,Pool::budget+1));
    assert(reserve(first,128)); retire(first); retire(first);
    assert(names.empty() && deleted==1 && pool.idleBytes()==0);
    pool.enable(true,destroy);
    assert(reserve(first,100)); const unsigned old=first.buffer;
    assert(reserve(first,60) && first.charge==100);
    retire(first);
    assert(pool.liveBytes()==0 && pool.idleBytes()==100);
    assert(reserve(second,48) && second.buffer==old && second.charge==48);
    assert(reserve(first,Pool::idleLimit) && first.buffer!=old);
    retire(first);
    assert(pool.idleBytes()==Pool::idleLimit);
    assert(reserve(second,Pool::budget)); // evict idle names first
    assert(!pool.idleNames() && pool.liveBytes()==Pool::budget);
    assert(!reserve(first,1) && !first.buffer);
    retire(second); assert(names.empty());
    // An identical sprite must be uploaded again after ownership changes.
    copvr::ExactVertexUpload saved;
    std::array<unsigned,16> vertices{};
    unsigned uploads=0;
    for (unsigned i=0;i<1000;++i) {
        auto upload=[&](const void*,std::size_t size) { ++uploads; return reserve(first,size); };
        assert(saved.update(vertices.data(),sizeof vertices,upload)==copvr::ExactVertexUpload::Uploaded);
        assert(saved.update(vertices.data(),sizeof vertices,upload)==copvr::ExactVertexUpload::Reused);
        saved.reset();
        retire(first);
    }
    assert(names.size()==1 && uploads==1000);
    pool.enable(false,destroy);assert(names.empty());
    pool.enable(true,destroy);
    std::array<Effect,160> effects{};
    for(auto& e:effects)assert(reserve(e,64));
    for(auto& e:effects)retire(e);
    assert(pool.idleNames()==Pool::maxNames && names.size()==Pool::maxNames);
    std::mt19937 gen(7290);
    for(unsigned i=0;i<100000;++i) {
        if(i%4096==0)pool.enable((gen()&3)!=0,destroy);
        auto& e=effects[gen()%effects.size()];
        if(gen()%3==0)retire(e);
        else {
            const auto bytes=1+(gen()%(1u<<18));
            const bool fits=pool.liveBytes()-e.charge+bytes<=Pool::budget;
            const auto prev=e;
            assert(reserve(e,bytes)==fits);
            if(!fits)assert(prev.charge==e.charge && prev.buffer==e.buffer);
        }
        assert(pool.liveBytes()+pool.idleBytes()<=Pool::budget);
        assert(pool.idleBytes()<=Pool::idleLimit && pool.idleNames()<=Pool::maxNames);
        if(i%37==0) {
            std::size_t total=0;
            std::unordered_set<unsigned> busy;
            for(const auto& item:effects)if(item.buffer) {
                total+=item.charge;
                assert(names.count(item.buffer) && busy.insert(item.buffer).second);
            }
            assert(total==pool.liveBytes() && busy.size()+pool.idleNames()==names.size());
        }
    }
    pool.enable(false,destroy);
    for(auto& e:effects)retire(e);
    assert(names.empty() && created==deleted && pool.liveBytes()==0);
}
