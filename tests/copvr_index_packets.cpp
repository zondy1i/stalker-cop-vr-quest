// Standalone host test. Use the real FIFO and a small stateful GLES double.
#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <thread>
#include <vector>
#include "../src/copvr/gl_submit_queue.hpp"

#define XR_PLATFORM_ANDROID 1
using GLuint=unsigned;
using GLint=int;
using GLenum=unsigned;
using GLsizei=int;
using GLsizeiptr=std::ptrdiff_t;
enum : unsigned {
    GL_NO_ERROR,GL_COPY_WRITE_BUFFER_BINDING,GL_COPY_WRITE_BUFFER,GL_ELEMENT_ARRAY_BUFFER,
    GL_ARRAY_BUFFER,GL_ARRAY_BUFFER_BINDING,GL_VERTEX_ARRAY_BINDING,GL_BUFFER_SIZE,
    GL_STREAM_DRAW,GL_TRIANGLES,GL_UNSIGNED_SHORT,GL_UNSIGNED_INT,GL_FLOAT,GL_SHORT
};
constexpr int GL_FALSE=0;
using Queue=copvr::glsubmit::Queue;
static std::unique_ptr<Queue> q;
static std::thread::id consumer;
static void owner(){assert(std::this_thread::get_id()==consumer);}
struct Result {GLuint vao;unsigned mask;std::vector<unsigned> indices;};
static std::vector<Result> draws;
static std::map<unsigned,std::vector<std::uint8_t>> buffers;
static std::map<unsigned,unsigned> elements;
static GLuint newName=100,vao=42,arrayBuffer=12,copyWrite=4,mask=0;
static unsigned error,uploads,commands,commandsMax;
static bool allocationFailure=false;
static void glGenBuffers(int n,GLuint* names){owner();while(n--)*names++=++newName;}
static void glGenVertexArrays(int n,GLuint* names){owner();while(n--)*names++=++newName;}
static void glBindVertexArray(GLuint id){owner();vao=id;}
static void glBindBuffer(GLenum target,GLuint id){
    owner();
    if(target==GL_ELEMENT_ARRAY_BUFFER)elements[vao]=id;
    else if(target==GL_COPY_WRITE_BUFFER)copyWrite=id;
    else{assert(target==GL_ARRAY_BUFFER);arrayBuffer=id;}
}
static void glGetIntegerv(GLenum what,int* value){
    owner();
    *value=what==GL_VERTEX_ARRAY_BINDING?int(vao):what==GL_ARRAY_BUFFER_BINDING?int(arrayBuffer):int(copyWrite);
}
static unsigned glGetError(){owner();auto value=error;error=0;return value;}
static void glBufferData(GLenum target,GLsizeiptr size,const void* bytes,GLenum usage){
    owner();assert(usage==GL_STREAM_DRAW&&size>0);
    auto id=target==GL_ELEMENT_ARRAY_BUFFER?elements[vao]:copyWrite;assert(id&&id!=3);
    auto& data=buffers[id];
    if(allocationFailure)return;
    data.resize(size_t(size));
    if(bytes){std::memcpy(data.data(),bytes,data.size());++uploads;}
}
static void glGetBufferParameteriv(GLenum target,GLenum key,int* value){
    owner();assert(target==GL_COPY_WRITE_BUFFER&&key==GL_BUFFER_SIZE);
    *value=int(buffers[copyWrite].size());
}
static void glEnableVertexAttribArray(unsigned n){owner();assert(n==3||n==5||n==8);}
static void glVertexAttribPointer(unsigned n,int count,GLenum type,int normalized,int stride,const void* ptr){
    owner();assert(arrayBuffer>0&&count==4&&!normalized&&stride==40);
    assert((n==3&&type==GL_FLOAT&&!ptr)||
        (n==5&&type==GL_FLOAT&&std::uintptr_t(ptr)==16)||
        (n==8&&type==GL_SHORT&&std::uintptr_t(ptr)==32));
}
static void glUniform1i(GLint location,int value){
    assert(location==8);
    if(std::this_thread::get_id()==consumer)mask=unsigned(value);
    else q->command(value,[](const void* p){owner();mask=unsigned(*static_cast<const int*>(p));});
}
static void glDrawElements(GLenum mode,GLsizei count,GLenum type,const void* offset){
    owner();assert(mode==GL_TRIANGLES&&count>0&&count%3==0);
    assert(type==GL_UNSIGNED_SHORT||type==GL_UNSIGNED_INT);
    auto& bytes=buffers.at(elements.at(vao));auto width=type==GL_UNSIGNED_SHORT?2u:4u;
    auto first=std::uintptr_t(offset);assert(first+width*count<=bytes.size());
    auto& row=draws.emplace_back(Result{vao,mask,{}});
    for(int k=0;k<count;k++){
        unsigned v=0;std::memcpy(&v,bytes.data()+first+k*width,width);row.indices.push_back(v);
    }
}
#include "../src/copvr/leaf_packets.hpp"
extern "C" void copvr_gl_submit_delete_private_vertex_arrays(int n,const unsigned* ids){
    owner();for(int i=0;i<n;++i){assert(ids[i]!=vao);elements.erase(ids[i]);}
}
extern "C" void copvr_gl_submit_delete_private_buffers(int n,const unsigned* ids){
    owner();
    for(int i=0;i<n;++i){
        for(const auto& binding:elements)assert(binding.second!=ids[i]);
        buffers.erase(ids[i]);
    }
}
extern "C" void copvr_gl_submit_invoke(void(*fn)(void*),void* data){q->sync([&]{fn(data);});}
extern "C" void copvr_gl_submit_command(void(*fn)(const void*),const void* data,unsigned bytes){
    assert(bytes<=Queue::maxPayload);
    commandsMax=std::max(commandsMax,bytes);++commands;
    struct Command{void(*func)(const void*);};
    q->command(Command{fn},[](const void* p){static_cast<const Command*>(p)->func(Queue::payload<Command>(p));},data,bytes);
    q->flush();
}
struct Backend{
    struct {struct {unsigned calls{},verts{},polys{};} render;} stat;
    unsigned flushes{};
    void FlushNativePrimaryConstants(){++flushes;}
};
static void test(){
    using namespace copvr;
    constexpr unsigned max=indexpackets::maxRanges;
    q->sync([]{consumer=std::this_thread::get_id();elements[42]=3;draws.clear();uploads=0;});
    Backend backend;
    std::array<std::uint16_t,6> src{0,1,2,2,3,0};
    {
        indexpackets::Store<std::uint32_t> store;
        q->sync([&]{
            assert(!store.create(0)&&!store.create(2000000));
            allocationFailure=true;assert(!store.create(64));allocationFailure=false;
            assert(store.create(3*max)&&copyWrite==4&&vao==42&&arrayBuffer==12);
        });
        indexpackets::Packet<std::uint32_t> packet;
        packet.begin(store,-1,3);
        assert(!packet.submit(backend,42));
        assert(!packet.add(0,src.data(),3,0,3));
        assert(!packet.add(42,nullptr,3,0,3));
        assert(!packet.add(42,src.data(),4,0,4));
        assert(!packet.add(42,src.data(),3,~0u,4));
        for(unsigned i=0;i<max;++i){
            assert(packet.add(42,src.data(),3,70000+3*i,3));
            assert(!packet.add(43,src.data(),3,0,3));
        }
        assert(!packet.add(42,src.data(),3,0,3)&&packet.count()==max&&packet.calls()==1);
        assert(packet.submit(backend,42));
        packet.begin(store); // Caller may overwrite the plan immediately.
        q->sync([&]{
            assert(vao==42&&elements.at(vao)==3&&arrayBuffer==12&&copyWrite==4);
            assert(draws.size()==1&&draws[0].indices.size()==3*max);
            for(unsigned k=0;k<max*3;++k)assert(draws[0].indices[k]==70000+k);
            store.destroy();
        });
    }
    assert(backend.flushes==1&&backend.stat.render.calls==1&&backend.stat.render.polys==max);
    GLint last=-1;
    leafpackets::Counters stats{};
    {
        leafpackets::Pages pages;
        auto source=std::make_shared<std::array<std::uint16_t,6>>(src);
        pages.indices=source;pages.source=source->data();pages.size=6;
        source.reset();
        GLuint a=0,b=0;
        q->sync([&]{
            assert(pages.store.create(12));
            a=pages.createVAO(21);b=pages.createVAO(22);
            assert(a&&b&&a!=b&&vao==42&&arrayBuffer==12&&copyWrite==4);
        });
        leafpackets::Run run{nullptr,8,&last,&stats};
        auto append=[&](unsigned v,unsigned first,unsigned n,unsigned base,unsigned m){
            return run.append(backend,42,&pages,v,first,n,base,4,m);
        };
        assert(append(a,0,3,0,3));
        assert(append(a,3,3,4,3));
        assert(append(a,0,3,8,2));
        assert(append(b,0,3,12,2));
        assert(append(a,0,6,65531,1));  // capacity rollover
        assert(!append(a,0,3,65532,3)); // would introduce a restart index
        assert(!append(a,5,3,0,2));     // invalid source slice
        assert(!append(0,0,3,0,1));     // unavailable private VAO
        for(unsigned i=0;i<128;++i){
            auto m=1+i%3;
            assert(append(a,0,6,8*i,m));
            assert(append(b,3,3,8*i+4,m));
            run.flush(backend,42);
            assert(last==GLint(m));
        }
        // The GL barrier in the destructor must precede the final release.
    }
    q->sync([&]{
        assert(vao==42&&elements.at(vao)==3&&elements.size()==1&&buffers.empty());
        assert(mask==unsigned(last)&&copyWrite==4&&arrayBuffer==12);
        assert(draws.size()==261&&uploads==131);
        assert(draws[1].mask==3&&draws[1].indices==std::vector<unsigned>({0,1,2,6,7,4}));
        assert(draws[2].mask==2&&draws[2].indices==std::vector<unsigned>({8,9,10}));
        assert(draws[3].mask==2&&draws[3].vao!=draws[2].vao);
        assert(draws[4].mask==1&&draws[4].indices==std::vector<unsigned>({65531,65532,65533,65533,65534,65531}));
        for(unsigned i=0;i<128;++i){
            auto& a=draws[5+i*2];auto& b=draws[6+i*2];
            assert(a.mask==i%3+1&&a.mask==b.mask&&a.vao!=b.vao);
            assert(a.indices[2]==8*i+2&&b.indices[1]==8*i+7);
        }
    });
    assert(stats.ranges==261&&stats.draws==260&&stats.uploads==130&&stats.fallback==3);
    assert(backend.stat.render.calls==261&&backend.flushes==131&&stats.indices==18+128*9);
}
int main(){
    for(int i=0;i<3;i++){
        q=std::make_unique<Queue>();q->setFrameMode(i!=0);q->setCompact(i==1);q->setStreaming(i==2);
        test();q.reset();
    }
    std::printf("PASS packets=%u peak_bytes=%u U16 U32 retirement masks VAO EBO FIFO normal compact ahead\n",commands,commandsMax);
}

