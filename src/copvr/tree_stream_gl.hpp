#pragma once
#include "tree_stream_source.hpp"
#include "vr_profile.hpp"
#include <array>
#include <limits>

namespace copvr::treestream
{
inline bool flag(const char* args,const char* token)
{
    const std::string_view text(args?args:"");const std::string_view word(token);
    for(size_t at=0;(at=text.find(word,at))!=text.npos;at+=word.size())
        if((!at||std::isspace(static_cast<unsigned char>(text[at-1])))&&
            (at+word.size()==text.size()||std::isspace(static_cast<unsigned char>(text[at+word.size()]))))return true;
    return false;
}
inline bool requested(const char* args){return flag(args,"-copvr_tree_stream")||flag(args,"-copvr_tree_stream_ab");}
inline bool capable()
{
    static int supported=-1;
    if(supported<0){
        GLint major{},minor{},vertexBlocks{},bindings{},bytes{};
        glGetIntegerv(GL_MAJOR_VERSION,&major);glGetIntegerv(GL_MINOR_VERSION,&minor);
        // The draw backend and reference recovery use GLES 3.2 core calls.
        if(major<3||(major==3&&minor<2))return supported=0;
#ifdef XR_PLATFORM_ANDROID
        if(!glDrawElementsInstanced||!glDrawElementsInstancedBaseVertex||!glCopyImageSubData)return supported=0;
#endif
        glGetIntegerv(GL_MAX_VERTEX_SHADER_STORAGE_BLOCKS,&vertexBlocks);
        glGetIntegerv(GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS,&bindings);
        glGetIntegerv(GL_MAX_SHADER_STORAGE_BLOCK_SIZE,&bytes);
        supported=vertexBlocks>=1&&bindings>=1&&bytes>=int(maxRecords*sizeof(Record))&&glGetError()==GL_NO_ERROR;
    }
    return supported!=0;
}
struct Counters
{
    uint64_t records{},groups{},savedDraws{},uploads{},bytes{},failures{},busy{};
    double prepareMs{},uploadMs{};
};
// Three fixed buffers, bounded at 3.75 MiB each. No blocking fence wait, readback,
// per-tree GL upload, global GL constructor or destructor. Upload the complete
// frame before its first draw: even disjoint updates after draws can serialize
// the whole buffer on mobile drivers.
class Stream
{
    std::array<GLuint,3> buffers{};
    std::array<GLsync,3> fences{};
    unsigned cursor{},used{};
    GLint previousIndexed{},previousGeneric{};
    bool active{},broken{};
public:
    Counters counters;
    static constexpr unsigned missing=std::numeric_limits<unsigned>::max();
    bool begin(u32 frame)
    {
        counters={};used=0;
        if(broken||!capable())return false;
        cursor=frame%buffers.size();
        if(fences[cursor]){
            const auto result=glClientWaitSync(fences[cursor],0,0);
            if(result!=GL_ALREADY_SIGNALED&&result!=GL_CONDITION_SATISFIED){
                if(result==GL_WAIT_FAILED)++counters.failures;else ++counters.busy;
                return false;
            }
            glDeleteSync(fences[cursor]);fences[cursor]=nullptr;
        }
        glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING,0,&previousIndexed);
        glGetIntegerv(GL_SHADER_STORAGE_BUFFER_BINDING,&previousGeneric);
        active=true;
        if(!buffers[cursor]){
            glGenBuffers(1,&buffers[cursor]);glBindBuffer(GL_SHADER_STORAGE_BUFFER,buffers[cursor]);
            glBufferData(GL_SHADER_STORAGE_BUFFER,maxRecords*sizeof(Record),nullptr,GL_STREAM_DRAW);
        }
        else glBindBuffer(GL_SHADER_STORAGE_BUFFER,buffers[cursor]);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER,0,buffers[cursor]);
        if(glGetError()!=GL_NO_ERROR){++counters.failures;finish();return false;}
        return true;
    }
    unsigned upload(const Record* data,size_t count)
    {
        if(!active||used||!count||count>maxRecords)return missing;
        const auto start=copvr::profileClockMs();
        glBufferSubData(GL_SHADER_STORAGE_BUFFER,used*sizeof(Record),count*sizeof(Record),data);
        if(glGetError()!=GL_NO_ERROR){++counters.failures;return missing;}
        const auto result=used;used+=unsigned(count);
        counters.uploadMs+=copvr::profileClockMs()-start;
        ++counters.uploads;counters.bytes+=count*sizeof(Record);counters.records+=count;
        return result;
    }
    void finish()
    {
        if(!active)return;
        if(used){fences[cursor]=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
            if(!fences[cursor]){++counters.failures;broken=true;}}
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER,0,GLuint(previousIndexed));
        glBindBuffer(GL_SHADER_STORAGE_BUFFER,GLuint(previousGeneric));active=false;
    }
    void reset(){finish();for(auto& fence:fences)if(fence){glDeleteSync(fence);fence=nullptr;}glDeleteBuffers(buffers.size(),buffers.data());buffers={};used=0;broken=false;}
};
inline Stream stream;
struct Scope
{
    bool ready{};
    explicit Scope(bool enabled,u32 frame){stream.counters={};if(enabled)ready=stream.begin(frame);}
    ~Scope(){stream.finish();}
};
}
