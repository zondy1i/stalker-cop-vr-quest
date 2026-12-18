#pragma once
#include <array>
#include <vector>
#include <deque>
#include <unordered_map>
#include <cstring>
#include <cstdint>
#include <cstddef>
#include <limits>
#include <type_traits>

// GL declarations must already be included. No engine objects escape to the
// worker: native geometry stays in its original buffers and original shaders.
namespace copvr::nativeprimary {
struct Locations {GLint world{-1},view[2]{-1,-1},scale{-1},bias{-1},sun{-1};};
struct Attribute {GLuint location{};GLint components{};GLenum type{};GLboolean normalized{};unsigned offset{};};
struct Layout {unsigned stride{},count{};std::array<Attribute,16> attributes{};};
struct Geometry {GLuint vertices{},indices{};uint64_t generation{};Layout layout;};
inline bool same(const Geometry& a,const Geometry& b){
    if(a.vertices!=b.vertices||a.indices!=b.indices||a.generation!=b.generation||a.layout.stride!=b.layout.stride||a.layout.count!=b.layout.count)return false;
    for(unsigned n=0;n<a.layout.count;++n){const auto& x=a.layout.attributes[n];const auto& y=b.layout.attributes[n];
        if(x.location!=y.location||x.components!=y.components||x.type!=y.type||x.normalized!=y.normalized||x.offset!=y.offset)return false;}
    return true;
}
struct GeometryHash {size_t operator()(const Geometry& g)const{
    size_t h=size_t(g.generation);const auto add=[&](uint64_t n){h=(h^size_t(n))*size_t(1099511628211ull);};
    add(g.vertices);add(g.indices);add(g.layout.stride);add(g.layout.count);
    for(unsigned n=0;n<g.layout.count;++n){const auto& a=g.layout.attributes[n];add(a.location);add(a.components);add(a.type);add(a.normalized);add(a.offset);}return h;
}};
struct GeometryEqual {bool operator()(const Geometry& a,const Geometry& b)const{return same(a,b);}};
inline unsigned attributeBytes(const Attribute& a){
    unsigned unit{};switch(a.type){case GL_FLOAT:case GL_INT:case GL_UNSIGNED_INT:unit=4;break;
    case GL_HALF_FLOAT:case GL_SHORT:case GL_UNSIGNED_SHORT:unit=2;break;
    case GL_BYTE:case GL_UNSIGNED_BYTE:unit=1;break;
    case GL_INT_2_10_10_10_REV:case GL_UNSIGNED_INT_2_10_10_10_REV:return a.components==4?4:0;default:return 0;}
    return a.components>=1&&a.components<=4?unsigned(a.components)*unit:0;
}
inline bool valid(const Geometry& g){
    if(!g.vertices||!g.indices||!g.generation||!g.layout.stride||!g.layout.count||g.layout.count>16||g.layout.stride>2048)return false;
    uint64_t used{};for(unsigned n=0;n<g.layout.count;++n){const auto& a=g.layout.attributes[n];const unsigned bytes=attributeBytes(a);
        if(a.location>=32||!bytes||a.offset>g.layout.stride||bytes>g.layout.stride-a.offset||(used&(uint64_t(1)<<a.location)))return false;
        used|=uint64_t(1)<<a.location;}
    return true;
}
struct Entry {Geometry source;GLuint vao{};unsigned frame{};bool failed{};};
class Cache {
    std::unordered_map<Geometry,Entry*,GeometryHash,GeometryEqual> lookup;
    std::deque<Entry> entries;
    unsigned frame_{};
    using Deleter=void(*)(int,const unsigned*);
    Deleter deleter_{};
public:
    static constexpr size_t maximumEntries=4096;
    struct Counters {uint64_t requests{},hits{},misses{},refused{},built{},failed{};GLenum lastError{};} counters;
    void setPrivateDeleter(Deleter fn){deleter_=fn;}
    void beginFrame(unsigned frame){frame_=frame;}
    Entry* request(const Geometry& source,unsigned frame){
        ++counters.requests;if(!valid(source)){++counters.refused;return nullptr;}
        const auto old=lookup.find(source);if(old!=lookup.end()){++counters.hits;old->second->frame=frame;return old->second;}
        if(entries.size()>=maximumEntries){++counters.refused;return nullptr;}
        entries.push_back({source,0,frame,false});auto* entry=&entries.back();lookup.emplace(source,entry);++counters.misses;return entry;
    }
    // Called only inside the GL owner's synchronous preparation invocation.
    // All entry metadata is stable while that invocation blocks the producer.
    bool pending()const{
        for(const auto& e:entries)if(e.frame==frame_&&!e.vao&&!e.failed)return true;
        return false;
    }
    unsigned service(unsigned maximum=32){
        if(!pending())return 0;
        unsigned built{};
        GLint previousVAO{},previousArray{},maximumAttributes{};
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&previousVAO);glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&previousArray);glGetIntegerv(GL_MAX_VERTEX_ATTRIBS,&maximumAttributes);
        for(auto& e:entries){if(built>=maximum)break;if(e.frame!=frame_||e.vao||e.failed)continue;
            bool supported=true;for(unsigned n=0;n<e.source.layout.count;++n)if(e.source.layout.attributes[n].location>=unsigned(maximumAttributes))supported=false;
            if(!supported){e.failed=true;++counters.failed;continue;}
            GLuint vao{};glGenVertexArrays(1,&vao);if(!vao){e.failed=true;++counters.failed;counters.lastError=glGetError();continue;}glBindVertexArray(vao);glBindBuffer(GL_ARRAY_BUFFER,e.source.vertices);glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,e.source.indices);
            for(unsigned n=0;n<e.source.layout.count;++n){const auto& a=e.source.layout.attributes[n];
                glEnableVertexAttribArray(a.location);glVertexAttribPointer(a.location,a.components,a.type,a.normalized,GLsizei(e.source.layout.stride),reinterpret_cast<const void*>(uintptr_t(a.offset)));}
            const GLenum error=glGetError();++built;
            if(!vao||error!=GL_NO_ERROR){e.failed=true;++counters.failed;counters.lastError=error;if(vao){if(deleter_)deleter_(1,&vao);else glDeleteVertexArrays(1,&vao);}}
            else{e.vao=vao;++counters.built;}
        }
        glBindVertexArray(GLuint(previousVAO));glBindBuffer(GL_ARRAY_BUFFER,GLuint(previousArray));return built;
    }
    size_t size()const{return entries.size();}
    void reset(){
        for(auto& e:entries)if(e.vao){if(deleter_)deleter_(1,&e.vao);else glDeleteVertexArrays(1,&e.vao);}
        lookup.clear();entries.clear();counters={};frame_=0;
    }
};

// Exact operand/addition order from xrMiscMath/matrix.cpp::Fmatrix::mul_43.
inline void multiply43(float* out,const float* a,const float* b){
    for(unsigned row=0;row<3;++row){for(unsigned column=0;column<3;++column)
        out[row*4+column]=a[column]*b[row*4]+a[4+column]*b[row*4+1]+a[8+column]*b[row*4+2];out[row*4+3]=0.f;}
    for(unsigned column=0;column<3;++column)out[12+column]=a[column]*b[12]+a[4+column]*b[13]+a[8+column]*b[14]+a[12+column];out[15]=1.f;
}
inline void matrixRows(float* out,const float* a){for(unsigned row=0;row<3;++row)for(unsigned column=0;column<4;++column)out[row*4+column]=a[column*4+row];}
inline void matrixUniform(GLuint program,GLint location,const float* matrix,bool separate){
    if(location<0)return;float rows[12];matrixRows(rows,matrix);
    if(separate)glProgramUniformMatrix4x3fv(program,location,1,GL_TRUE,rows);else glUniformMatrix4x3fv(location,1,GL_TRUE,rows);
}
inline void vectorUniform(GLuint program,GLint location,const float* vector,unsigned components,bool separate){
    if(location<0)return;
    if(components==2){if(separate)glProgramUniform2f(program,location,vector[0],vector[1]);else glUniform2f(location,vector[0],vector[1]);}
    else{if(separate)glProgramUniform4f(program,location,vector[0],vector[1],vector[2],vector[3]);else glUniform4f(location,vector[0],vector[1],vector[2],vector[3]);}
}
struct Draw {
    GLuint vao{};unsigned first{},count{},baseVertex{},mask{},tree{};
    float world[16]{},scale[4]{},bias[4]{},sun[2]{};
};
struct Header {
    GLuint previousVAO{},program{};GLint maskLocation{-1},previousMask{-1};Locations locations;
    float view[2][16]{};unsigned count{},separate{},baseVertexSupported{};
    void (*mul43)(float*,const float*,const float*){};
};
inline constexpr unsigned maximumDraws=192;
struct Packet {Header header;Draw draws[maximumDraws];};
static_assert(std::is_trivially_copyable_v<Packet>);
inline constexpr size_t packetBytes(unsigned draws){return offsetof(Packet,draws)+size_t(draws)*sizeof(Draw);}
static_assert(packetBytes(maximumDraws)<=60*1024);
// Execute only on the owning GL thread, in FIFO order after the ordinary pass
// handlers. Program/frame globals/textures stay unchanged throughout a packet.
inline void execute(const void* data){
    const auto& packet=*static_cast<const Packet*>(data);const auto& h=packet.header;
    if(h.count>maximumDraws||!h.baseVertexSupported)return;
    int mask=h.previousMask;GLuint vao=h.previousVAO;
    bool haveTree=false;float lastWorld[16]{},lastView[2][16]{},lastScale[4]{},lastBias[4]{},lastSun[2]{};
    for(unsigned n=0;n<h.count;++n){const auto& d=packet.draws[n];
        if(h.maskLocation>=0&&mask!=int(d.mask)){glUniform1i(h.maskLocation,GLint(d.mask));mask=int(d.mask);}
        if(d.tree){float views[2][16];const auto mul=h.mul43?h.mul43:multiply43;mul(views[0],h.view[0],d.world);mul(views[1],h.view[1],d.world);
            for(unsigned eye=0;eye<2;++eye)if(!haveTree||std::memcmp(lastView[eye],views[eye],sizeof views[eye])){matrixUniform(h.program,h.locations.view[eye],views[eye],h.separate!=0);std::memcpy(lastView[eye],views[eye],sizeof views[eye]);}
            if(!haveTree||std::memcmp(lastWorld,d.world,sizeof d.world)){matrixUniform(h.program,h.locations.world,d.world,h.separate!=0);std::memcpy(lastWorld,d.world,sizeof d.world);}
            if(!haveTree||std::memcmp(lastScale,d.scale,sizeof d.scale)){vectorUniform(h.program,h.locations.scale,d.scale,4,h.separate!=0);std::memcpy(lastScale,d.scale,sizeof d.scale);}
            if(!haveTree||std::memcmp(lastBias,d.bias,sizeof d.bias)){vectorUniform(h.program,h.locations.bias,d.bias,4,h.separate!=0);std::memcpy(lastBias,d.bias,sizeof d.bias);}
            if(!haveTree||std::memcmp(lastSun,d.sun,sizeof d.sun)){vectorUniform(h.program,h.locations.sun,d.sun,2,h.separate!=0);std::memcpy(lastSun,d.sun,sizeof d.sun);}haveTree=true;
        }
        if(vao!=d.vao){glBindVertexArray(d.vao);vao=d.vao;}
        glDrawElementsBaseVertex(GL_TRIANGLES,GLsizei(d.count),GL_UNSIGNED_SHORT,reinterpret_cast<const void*>(uintptr_t(d.first)*sizeof(GLushort)),GLint(d.baseVertex));
    }
    if(vao!=h.previousVAO)glBindVertexArray(h.previousVAO);
}
}
