#pragma once
#include "material_packet_source.hpp"
#include "material_packet_binding_epoch.hpp"
#include <array>
#include <chrono>
#include <deque>
#include <unordered_map>
#include <limits>
#include <cstring>

namespace copvr::materialpacket {
inline bool capable(){
    GLint major{},minor{},vertexBlocks{},fragmentBlocks{},bindings{},feedbackComponents{};GLint64 bytes{},element{};
    glGetIntegerv(GL_MAJOR_VERSION,&major);glGetIntegerv(GL_MINOR_VERSION,&minor);
    if(major<3||(major==3&&minor<2))return false;
    glGetIntegerv(GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS,&vertexBlocks);glGetIntegerv(GL_MAX_FRAGMENT_SHADER_STORAGE_BLOCKS,&fragmentBlocks);
    glGetIntegerv(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS,&bindings);glGetInteger64v(GL_MAX_SHADER_STORAGE_BLOCK_SIZE,&bytes);
    glGetIntegerv(GL_MAX_TRANSFORM_FEEDBACK_INTERLEAVED_COMPONENTS,&feedbackComponents);glGetInteger64v(GL_MAX_ELEMENT_INDEX,&element);
    return vertexBlocks>=2&&fragmentBlocks>=1&&bindings>=2&&bytes>=64*1024*1024&&feedbackComponents>=64&&element>=int64_t(maxRecords)*65536-1&&glGetError()==GL_NO_ERROR;
}
inline double milliseconds(){return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();}
template<class T>inline void keyAppend(std::string& key,const T& v){key.append(reinterpret_cast<const char*>(&v),sizeof v);}
// Resource preparation may run between renderer passes. Restore actual GL
// state exactly; the backend's ordinary state shadows are never modified.
struct ResourceState {
    GLint program{},vao{},array{},copyRead{},copyWrite{},feedback{},feedbackBuffer{},draw{},read{},active{},tex2D{},texArray{};GLboolean discard{};
    ResourceState(){glGetIntegerv(GL_CURRENT_PROGRAM,&program);glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao);glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&array);glGetIntegerv(GL_COPY_READ_BUFFER_BINDING,&copyRead);glGetIntegerv(GL_COPY_WRITE_BUFFER_BINDING,&copyWrite);glGetIntegerv(GL_TRANSFORM_FEEDBACK_BINDING,&feedback);glGetIntegerv(GL_TRANSFORM_FEEDBACK_BUFFER_BINDING,&feedbackBuffer);glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw);glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);glGetIntegerv(GL_ACTIVE_TEXTURE,&active);discard=glIsEnabled(GL_RASTERIZER_DISCARD);glActiveTexture(GL_TEXTURE0);glGetIntegerv(GL_TEXTURE_BINDING_2D,&tex2D);glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY,&texArray);}
    ~ResourceState(){glBindTransformFeedback(GL_TRANSFORM_FEEDBACK,feedback);glBindBuffer(GL_TRANSFORM_FEEDBACK_BUFFER,feedbackBuffer);glBindVertexArray(vao);glBindBuffer(GL_ARRAY_BUFFER,array);glBindBuffer(GL_COPY_READ_BUFFER,copyRead);glBindBuffer(GL_COPY_WRITE_BUFFER,copyWrite);glBindFramebuffer(GL_DRAW_FRAMEBUFFER,draw);glBindFramebuffer(GL_READ_FRAMEBUFFER,read);glUseProgram(program);if(discard)glEnable(GL_RASTERIZER_DISCARD);else glDisable(GL_RASTERIZER_DISCARD);glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,tex2D);glBindTexture(GL_TEXTURE_2D_ARRAY,texArray);glActiveTexture(active);}
};
inline GLuint compileConversion(const std::vector<unsigned>& locations,std::string& error){
    std::string vs="#version 310 es\nprecision highp float;\n";
    std::vector<std::string> names;std::vector<const char*> varyings;
    for(size_t n=0;n<locations.size();++n){vs+="layout(location="+std::to_string(locations[n])+")in vec4 a"+std::to_string(n)+";out vec4 c"+std::to_string(n)+";\n";names.push_back("c"+std::to_string(n));}
    vs+="void main(){";for(size_t n=0;n<locations.size();++n)vs+="c"+std::to_string(n)+"=a"+std::to_string(n)+";";vs+="gl_Position=vec4(0,0,0,1);gl_PointSize=1.;}";
    const char* text[]={vs.c_str(),"#version 310 es\nprecision highp float;out vec4 c;void main(){c=vec4(1);}"};GLuint shaders[2]{};
    for(unsigned n=0;n<2;++n){shaders[n]=glCreateShader(n?GL_FRAGMENT_SHADER:GL_VERTEX_SHADER);glShaderSource(shaders[n],1,&text[n],nullptr);glCompileShader(shaders[n]);GLint good{};glGetShaderiv(shaders[n],GL_COMPILE_STATUS,&good);if(!good){char b[1024]{};glGetShaderInfoLog(shaders[n],sizeof b,nullptr,b);error=b;for(auto id:shaders)if(id)glDeleteShader(id);return 0;}}
    GLuint p=glCreateProgram();for(auto id:shaders)glAttachShader(p,id);for(const auto& name:names)varyings.push_back(name.c_str());glTransformFeedbackVaryings(p,varyings.size(),varyings.data(),GL_INTERLEAVED_ATTRIBS);glLinkProgram(p);for(auto id:shaders)glDeleteShader(id);GLint good{};glGetProgramiv(p,GL_LINK_STATUS,&good);if(!good){char b[1024]{};glGetProgramInfoLog(p,sizeof b,nullptr,b);error=b;glDeleteProgram(p);return 0;}return p;
}
struct AttributeBinding {unsigned location{},components{},type{},normalized{},offset{};};
struct GeometryDescription {GLuint buffer{};uint64_t token{};unsigned first{},count{},stride{};size_t bytes{};std::vector<AttributeBinding> attributes;};
struct GeometryEntry {GeometryDescription source;unsigned baseRow{},converted{};GLuint vao{},program{};bool ready{},failed{};};
class GeometryCache {
    std::unordered_map<std::string,size_t> lookup;
    std::deque<GeometryEntry> entries;
    std::unordered_map<std::string,GLuint> programs;
    size_t reservedRows{},allocatedBytes{};GLuint buffer{},feedback{};
    bool grow(size_t required){
        if(required<=allocatedBytes)return true;if(required>budgetBytes)return false;
        size_t bytes=allocatedBytes?allocatedBytes:8*1024*1024;while(bytes<required)bytes=std::min(budgetBytes,bytes*2);GLuint fresh{};glGenBuffers(1,&fresh);glBindBuffer(GL_COPY_WRITE_BUFFER,fresh);glBufferData(GL_COPY_WRITE_BUFFER,bytes,nullptr,GL_STATIC_COPY);
        if(glGetError()!=GL_NO_ERROR){if(fresh)glDeleteBuffers(1,&fresh);return false;}
        if(buffer){glBindBuffer(GL_COPY_READ_BUFFER,buffer);glCopyBufferSubData(GL_COPY_READ_BUFFER,GL_COPY_WRITE_BUFFER,0,0,allocatedBytes);glDeleteBuffers(1,&buffer);}buffer=fresh;allocatedBytes=bytes;return glGetError()==GL_NO_ERROR;
    }
public:
    static constexpr size_t budgetBytes=64*1024*1024;
    std::string lastError;
    size_t conversions{},decodedVertices{};
    GeometryEntry* request(const GeometryDescription& d){
        if(!d.buffer||!d.count||!d.stride||d.attributes.empty()||d.attributes.size()>16||uint64_t(d.first)+d.count>d.bytes/d.stride)return nullptr;
        std::string key;keyAppend(key,d.buffer);keyAppend(key,d.token);keyAppend(key,d.first);keyAppend(key,d.count);keyAppend(key,d.stride);
        for(const auto& a:d.attributes){if(!a.components||a.components>4||a.location>=16||a.offset>=d.stride)return nullptr;for(auto value:{a.location,a.components,a.type,a.normalized,a.offset})keyAppend(key,value);}
        const auto old=lookup.find(key);if(old!=lookup.end())return &entries[old->second];
        const size_t rows=size_t(d.count)*d.attributes.size();if(rows>budgetBytes/16-reservedRows)return nullptr;
        lookup.emplace(std::move(key),entries.size());entries.emplace_back();auto& e=entries.back();e.source=d;e.baseRow=unsigned(reservedRows);reservedRows+=rows;return &e;
    }
    unsigned service(unsigned vertexBudget=8192){
        if(!vertexBudget||std::none_of(entries.begin(),entries.end(),[](const auto& e){return !e.ready&&!e.failed;}))return 0;unsigned done{},attempted{};ResourceState state;
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);glEnable(GL_RASTERIZER_DISCARD);
        if(!feedback)glGenTransformFeedbacks(1,&feedback);glBindTransformFeedback(GL_TRANSFORM_FEEDBACK,feedback);
        for(auto& e:entries){if(e.ready||e.failed)continue;if(++attempted>16)break;const auto& d=e.source;
            if(!grow((size_t(e.baseRow)+size_t(d.count)*d.attributes.size())*16)){e.failed=true;lastError="canonical geometry allocation/copy failed";continue;}
            if(!e.program){std::string key;std::vector<unsigned> locations;for(const auto& a:d.attributes){keyAppend(key,a.location);locations.push_back(a.location);}auto found=programs.find(key);if(found!=programs.end())e.program=found->second;else{e.program=compileConversion(locations,lastError);if(e.program)programs.emplace(std::move(key),e.program);}if(!e.program){e.failed=true;continue;}}
            if(!e.vao){glGenVertexArrays(1,&e.vao);glBindVertexArray(e.vao);glBindBuffer(GL_ARRAY_BUFFER,d.buffer);for(const auto& a:d.attributes){glVertexAttribPointer(a.location,a.components,a.type,a.normalized!=0,d.stride,reinterpret_cast<const void*>(uintptr_t(a.offset)));glEnableVertexAttribArray(a.location);}}
            glUseProgram(e.program);glBindVertexArray(e.vao);const auto count=std::min(vertexBudget-done,d.count-e.converted);const size_t row=size_t(e.baseRow)+size_t(e.converted)*d.attributes.size();glBindBufferRange(GL_TRANSFORM_FEEDBACK_BUFFER,0,buffer,row*16,size_t(count)*d.attributes.size()*16);glBeginTransformFeedback(GL_POINTS);glDrawArrays(GL_POINTS,d.first+e.converted,count);glEndTransformFeedback();glMemoryBarrier(GL_TRANSFORM_FEEDBACK_BARRIER_BIT|GL_SHADER_STORAGE_BARRIER_BIT);
            if(glGetError()!=GL_NO_ERROR){e.failed=true;lastError="native attribute conversion failed";}else{e.converted+=count;decodedVertices+=count;++conversions;e.ready=e.converted==d.count;done+=count;}
            if(done>=vertexBudget)break;
        }return done;
    }
    GLuint storage()const{return buffer;}
    size_t reservedBytes()const{return reservedRows*16;}
    void reset(){for(auto& e:entries)if(e.vao)glDeleteVertexArrays(1,&e.vao);for(auto [key,p]:programs)if(p)glDeleteProgram(p);if(buffer)glDeleteBuffers(1,&buffer);if(feedback)glDeleteTransformFeedbacks(1,&feedback);lookup.clear();entries.clear();programs.clear();buffer=feedback=0;reservedRows=allocatedBytes=0;conversions=decodedVertices=0;lastError.clear();}
};
struct TextureSpec {
    GLint width{},height{},levels{},format{};std::array<GLint,4> swizzle{};std::array<GLint,7> parameters{};std::array<float,3> floats{};
    bool operator==(const TextureSpec&)const=default;
    std::string key()const{std::string s;for(auto x:{width,height,levels,format})keyAppend(s,x);for(auto x:swizzle)keyAppend(s,x);for(auto x:parameters)keyAppend(s,x);for(auto x:floats)keyAppend(s,x);return s;}
};
struct TextureEntry {GLuint source{},array{};uint64_t token{};unsigned layer{};bool ready{},failed{};};
struct TexturePool {TextureSpec spec;GLuint name{};unsigned used{},capacity{};size_t bytes{};};
class TextureCache {
    std::unordered_map<std::string,size_t> lookup;
    std::deque<TextureEntry> entries;
    std::deque<TexturePool> pools;
    size_t allocated{};int anisotropy{-1};
    bool hasAnisotropy(){if(anisotropy<0){anisotropy=0;GLint n{};glGetIntegerv(GL_NUM_EXTENSIONS,&n);for(GLint i=0;i<n;++i)if(std::strcmp(reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS,i)),"GL_EXT_texture_filter_anisotropic")==0)anisotropy=1;}return anisotropy!=0;}
    static size_t layerBytes(const TextureSpec& s){size_t bytes{};for(int mip=0;mip<s.levels;++mip){const auto w=std::max(1,s.width>>mip),h=std::max(1,s.height>>mip);size_t n{};if(s.format>=0x83f0&&s.format<=0x83f3)n=size_t((w+3)/4)*((h+3)/4)*(s.format<=0x83f1?8:16);else n=size_t(w)*h*(s.format==GL_RGB8?3:4);bytes+=std::max(size_t(4096),n);}return bytes;}
    bool describe(TextureSpec& s){
        GLint base{},max{};glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_BASE_LEVEL,&base);glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,&max);if(base||max<0)return false;
        glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_WIDTH,&s.width);glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_HEIGHT,&s.height);glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_INTERNAL_FORMAT,&s.format);if(s.width<=0||s.height<=0)return false;
        int last=0;for(int dimension=std::max(s.width,s.height);dimension>1;dimension>>=1)++last;s.levels=std::min(max,last)+1;
        GLint immutable{};glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_IMMUTABLE_LEVELS,&immutable);if(immutable>0)s.levels=std::min(s.levels,immutable);
        if(s.format!=GL_RGBA8&&s.format!=GL_RGB8&&s.format!=GL_SRGB8_ALPHA8&&!(s.format>=0x83f0&&s.format<=0x83f3))return false;
        for(int mip=0;mip<s.levels;++mip){GLint w{},h{};glGetTexLevelParameteriv(GL_TEXTURE_2D,mip,GL_TEXTURE_WIDTH,&w);glGetTexLevelParameteriv(GL_TEXTURE_2D,mip,GL_TEXTURE_HEIGHT,&h);if(w!=std::max(1,s.width>>mip)||h!=std::max(1,s.height>>mip))return false;}
        const GLenum swizzles[]={GL_TEXTURE_SWIZZLE_R,GL_TEXTURE_SWIZZLE_G,GL_TEXTURE_SWIZZLE_B,GL_TEXTURE_SWIZZLE_A};for(unsigned n=0;n<4;++n)glGetTexParameteriv(GL_TEXTURE_2D,swizzles[n],&s.swizzle[n]);
        const GLenum parameters[]={GL_TEXTURE_MIN_FILTER,GL_TEXTURE_MAG_FILTER,GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R,GL_TEXTURE_COMPARE_MODE,GL_TEXTURE_COMPARE_FUNC};for(unsigned n=0;n<7;++n)glGetTexParameteriv(GL_TEXTURE_2D,parameters[n],&s.parameters[n]);
        if(s.parameters[5]!=GL_NONE)return false;
        for(unsigned n:{2u,3u})if(s.parameters[n]!=GL_REPEAT&&s.parameters[n]!=GL_MIRRORED_REPEAT&&s.parameters[n]!=GL_CLAMP_TO_EDGE)return false;
        glGetTexParameterfv(GL_TEXTURE_2D,GL_TEXTURE_MIN_LOD,&s.floats[0]);glGetTexParameterfv(GL_TEXTURE_2D,GL_TEXTURE_MAX_LOD,&s.floats[1]);s.floats[2]=1.f;if(hasAnisotropy())glGetTexParameterfv(GL_TEXTURE_2D,0x84fe,&s.floats[2]);return glGetError()==GL_NO_ERROR;
    }
public:
    static constexpr size_t budgetBytes=96*1024*1024;
    size_t copies{};std::string lastError;
    TextureEntry* request(GLuint source,uint64_t token){if(!source)return nullptr;std::string key;keyAppend(key,source);keyAppend(key,token);const auto found=lookup.find(key);if(found!=lookup.end())return &entries[found->second];lookup.emplace(std::move(key),entries.size());entries.emplace_back();auto& e=entries.back();e.source=source;e.token=token;return &e;}
    unsigned service(unsigned count=1){
        if(!count||std::none_of(entries.begin(),entries.end(),[](const auto& e){return !e.ready&&!e.failed;}))return 0;ResourceState state;glActiveTexture(GL_TEXTURE0);unsigned done{},attempted{};
        for(auto& e:entries){if(e.ready||e.failed)continue;if(attempted++>=count)break;glBindTexture(GL_TEXTURE_2D,e.source);TextureSpec spec;
            if(!describe(spec)){e.failed=true;lastError="unsupported immutable texture format/state";continue;}
            auto found=std::find_if(pools.begin(),pools.end(),[&](const auto& p){return p.spec==spec&&p.used<p.capacity;});
            if(found==pools.end()){
                const auto bytes=layerBytes(spec);if(!bytes||bytes>16*1024*1024||bytes>budgetBytes-allocated){e.failed=true;lastError="texture pool budget exhausted";continue;}
                GLint layers{};glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS,&layers);
                const auto poolLayers=std::max(size_t(1),size_t(8*1024*1024)/bytes);
                const unsigned capacity=unsigned(std::min({size_t(16),poolLayers,size_t(layers),size_t((budgetBytes-allocated)/bytes)}));if(!capacity){e.failed=true;continue;}
                TexturePool p;p.spec=spec;p.capacity=capacity;p.bytes=bytes*capacity;glGenTextures(1,&p.name);glBindTexture(GL_TEXTURE_2D_ARRAY,p.name);glTexStorage3D(GL_TEXTURE_2D_ARRAY,spec.levels,spec.format,spec.width,spec.height,capacity);glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_BASE_LEVEL,0);glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MAX_LEVEL,spec.levels-1);
                const GLenum swizzles[]={GL_TEXTURE_SWIZZLE_R,GL_TEXTURE_SWIZZLE_G,GL_TEXTURE_SWIZZLE_B,GL_TEXTURE_SWIZZLE_A};for(unsigned n=0;n<4;++n)glTexParameteri(GL_TEXTURE_2D_ARRAY,swizzles[n],spec.swizzle[n]);const GLenum parameters[]={GL_TEXTURE_MIN_FILTER,GL_TEXTURE_MAG_FILTER,GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R,GL_TEXTURE_COMPARE_MODE,GL_TEXTURE_COMPARE_FUNC};for(unsigned n=0;n<7;++n)glTexParameteri(GL_TEXTURE_2D_ARRAY,parameters[n],spec.parameters[n]);glTexParameterf(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MIN_LOD,spec.floats[0]);glTexParameterf(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MAX_LOD,spec.floats[1]);if(hasAnisotropy())glTexParameterf(GL_TEXTURE_2D_ARRAY,0x84fe,spec.floats[2]);
                if(glGetError()!=GL_NO_ERROR){glDeleteTextures(1,&p.name);e.failed=true;lastError="texture pool allocation failed";continue;}allocated+=p.bytes;pools.push_back(p);found=std::prev(pools.end());
            }
            const auto layer=found->used++;for(int mip=0;mip<spec.levels;++mip)glCopyImageSubData(e.source,GL_TEXTURE_2D,mip,0,0,0,found->name,GL_TEXTURE_2D_ARRAY,mip,0,0,layer,std::max(1,spec.width>>mip),std::max(1,spec.height>>mip),1);glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT|GL_TEXTURE_UPDATE_BARRIER_BIT);
            if(glGetError()!=GL_NO_ERROR){e.failed=true;lastError="texture array copy failed";}else{e.array=found->name;e.layer=layer;e.ready=true;++copies;++done;}if(done>=count)break;
        }return done;
    }
    size_t reservedBytes()const{return allocated;}
    void reset(){for(auto& p:pools)if(p.name)glDeleteTextures(1,&p.name);lookup.clear();entries.clear();pools.clear();allocated=copies=0;anisotropy=-1;lastError.clear();}
};
// Upload all records/indices before their first read. Busy frame slots retain
// native rendering instead of waiting for a GPU fence or overwriting data.
class FrameStorage {
    struct Slot{GLuint records{},indices{};GLsync fence{};};std::array<Slot,3> slots{};Slot* current{};GLint oldGeneric{},oldCopyWrite{},oldIndexed[2]{};GLint64 oldStart[2]{},oldSize[2]{};bool used{};
public:
    static constexpr size_t maxIndices=2*1024*1024;
    bool begin(unsigned frame){if(current)return false;auto& slot=slots[frame%slots.size()];if(slot.fence){auto status=glClientWaitSync(slot.fence,0,0);if(status!=GL_ALREADY_SIGNALED&&status!=GL_CONDITION_SATISFIED)return false;glDeleteSync(slot.fence);slot.fence=nullptr;}glGetIntegerv(GL_COPY_WRITE_BUFFER_BINDING,&oldCopyWrite);glGetIntegerv(GL_SHADER_STORAGE_BUFFER_BINDING,&oldGeneric);for(unsigned n=0;n<2;++n){glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING,n,&oldIndexed[n]);oldStart[n]=oldSize[n]=0;if(oldIndexed[n]){glGetInteger64i_v(GL_SHADER_STORAGE_BUFFER_START,n,&oldStart[n]);glGetInteger64i_v(GL_SHADER_STORAGE_BUFFER_SIZE,n,&oldSize[n]);}}current=&slot;used=false;return true;}
    bool upload(const std::vector<Record>& records,const std::vector<uint32_t>& indices){if(!current||records.empty()||records.size()>maxRecords||indices.empty()||indices.size()>maxIndices)return false;if(!current->records){glGenBuffers(1,&current->records);glBindBuffer(GL_COPY_WRITE_BUFFER,current->records);glBufferData(GL_COPY_WRITE_BUFFER,maxRecords*sizeof(Record),nullptr,GL_STREAM_DRAW);}if(!current->indices){glGenBuffers(1,&current->indices);glBindBuffer(GL_COPY_WRITE_BUFFER,current->indices);glBufferData(GL_COPY_WRITE_BUFFER,maxIndices*4,nullptr,GL_STREAM_DRAW);}glBindBuffer(GL_COPY_WRITE_BUFFER,current->records);glBufferSubData(GL_COPY_WRITE_BUFFER,0,records.size()*sizeof(Record),records.data());glBindBuffer(GL_COPY_WRITE_BUFFER,current->indices);glBufferSubData(GL_COPY_WRITE_BUFFER,0,indices.size()*4,indices.data());glBindBuffer(GL_COPY_WRITE_BUFFER,oldCopyWrite);return glGetError()==GL_NO_ERROR;}
    bool uploadRecords(const std::vector<Record>& records){if(!current||records.empty()||records.size()>maxRecords)return false;
        if(!current->records){glGenBuffers(1,&current->records);glBindBuffer(GL_COPY_WRITE_BUFFER,current->records);glBufferData(GL_COPY_WRITE_BUFFER,maxRecords*sizeof(Record),nullptr,GL_STREAM_DRAW);}
        glBindBuffer(GL_COPY_WRITE_BUFFER,current->records);glBufferSubData(GL_COPY_WRITE_BUFFER,0,records.size()*sizeof(Record),records.data());glBindBuffer(GL_COPY_WRITE_BUFFER,oldCopyWrite);return glGetError()==GL_NO_ERROR;
    }
    GLuint indexBuffer()const{return current?current->indices:0;}
    void bind(GLuint canonical){if(!current)return;glBindBufferBase(GL_SHADER_STORAGE_BUFFER,0,current->records);glBindBufferBase(GL_SHADER_STORAGE_BUFFER,1,canonical);used=true;}
    void finish(){if(!current)return;if(used)current->fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);for(unsigned n=0;n<2;++n){if(oldIndexed[n]&&oldSize[n]>0)glBindBufferRange(GL_SHADER_STORAGE_BUFFER,n,oldIndexed[n],oldStart[n],oldSize[n]);else glBindBufferBase(GL_SHADER_STORAGE_BUFFER,n,oldIndexed[n]);}glBindBuffer(GL_SHADER_STORAGE_BUFFER,oldGeneric);glBindBuffer(GL_COPY_WRITE_BUFFER,oldCopyWrite);current=nullptr;used=false;}
    void reset(){finish();for(auto& s:slots){if(s.fence)glDeleteSync(s.fence);if(s.records)glDeleteBuffers(1,&s.records);if(s.indices)glDeleteBuffers(1,&s.indices);s={};}}
};
}
