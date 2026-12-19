#pragma once
#include "copvr/gl_submit_api.hpp"
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <new>
#include <type_traits>

// The producer submits only ordered ranges, never a megabyte-scale streaming
// upload. Both the immutable u16 sources and the Store must live through the
// GL-owner retirement barrier. No backend, tree or frame pointer is queued.
namespace copvr::indexpackets
{
template<class T> struct Store
{
    static_assert(std::is_same_v<T,std::uint16_t> || std::is_same_v<T,std::uint32_t>);
    GLuint buffer{};
    unsigned capacity{};
    std::unique_ptr<T[]> scratch;

    // GL owner, at level load. Release private VAOs before destroying their
    // element buffer in a synchronous copvr_gl_submit_invoke at level exit.
    bool create(unsigned maxIndices)
    {
        if (buffer || !maxIndices || maxIndices>4u*1024u*1024u/sizeof(T)) return false;
        scratch.reset(new (std::nothrow) T[maxIndices]);
        if (!scratch) return false;
        GLint before{},size{};
        glGetIntegerv(GL_COPY_WRITE_BUFFER_BINDING,&before);
        glGenBuffers(1,&buffer);
        const auto bytes=GLsizeiptr(maxIndices)*sizeof(T);
        if (buffer)
        {
            glBindBuffer(GL_COPY_WRITE_BUFFER,buffer);
            glBufferData(GL_COPY_WRITE_BUFFER,bytes,nullptr,GL_STREAM_DRAW);
            glGetBufferParameteriv(GL_COPY_WRITE_BUFFER,GL_BUFFER_SIZE,&size);
            glBindBuffer(GL_COPY_WRITE_BUFFER,GLuint(before));
        }
        const auto err=glGetError();
        if (!buffer || size!=GLint(bytes) || err!=GL_NO_ERROR)
        {
            destroy();
            return false;
        }
        capacity=maxIndices;
        return true;
    }
    void destroy()
    {
        if (buffer)
        {
#if defined(XR_PLATFORM_ANDROID)
            copvr_gl_submit_delete_private_buffers(1,&buffer);
#else
            glDeleteBuffers(1,&buffer);
#endif
        }
        buffer=capacity=0;
        scratch.reset();
    }
};

inline constexpr unsigned maxRanges=2048;
struct Range
{
    const std::uint16_t* source;
    GLuint vao;
    unsigned count,base,mask;
};
template<class T> struct Packet
{
    struct Header
    {
        T* scratch;
        GLuint buffer,restoreElements,previousVAO;
        GLint maskLocation;
        unsigned capacity,ranges,total,vertices,draws;
    };
    Header header{};
    Range ranges[maxRanges];

    // With restoreElements==0 each private VAO must already reference
    // store.buffer. A borrowed VAO must stay the same for the whole packet
    // and is restored to the supplied original EBO before returning.
    void begin(Store<T>& store,GLint maskLocation=-1,GLuint restoreElements=0)
    {
        header={store.scratch.get(),store.buffer,restoreElements,0,maskLocation,store.capacity,0,0,0,0};
    }
    unsigned count() const { return header.ranges; }
    unsigned indices() const { return header.total; }
    unsigned calls() const { return header.draws; }
    GLint lastMask() const { return count()?GLint(ranges[count()-1].mask):-1; }

    // The owner validates the source range and its local vertex bounds
    // once while building the immutable level resources. Never reorder or
    // coalesce across a change of eye mask, material, pass or VAO.
    bool add(GLuint vao,const std::uint16_t* first,unsigned n,unsigned base,unsigned vertices,unsigned eyeMask=0)
    {
        auto& h=header;
        constexpr unsigned limit=sizeof(T)==2?65535u:0x7fffffffu;
        if (!vao || !first || !h.buffer || !n || n%3 || !vertices ||
            base>=limit || vertices>limit-base || n>h.capacity-h.total ||
            h.ranges>=maxRanges || vertices>std::numeric_limits<unsigned>::max()-h.vertices ||
            (h.maskLocation>=0 && (!eyeMask || eyeMask>3)) ||
            (h.restoreElements && h.ranges && ranges[0].vao!=vao)) return false;
        if (h.maskLocation<0) eyeMask=0;
        if (!h.ranges || ranges[h.ranges-1].vao!=vao || ranges[h.ranges-1].mask!=eyeMask)
            ++h.draws;
        ranges[h.ranges++]={first,vao,n,base,eyeMask};
        h.total+=n;
        h.vertices+=vertices;
        return true;
    }

    // GL owner. The VAO selected on entry, its EBO and the generic array
    // buffer are unchanged on return. Only the producer updates the cached
    // eye-mask value, to lastMask(), after successful submission.
    static void execute(const void* data)
    {
        const auto& h=*static_cast<const Header*>(data);
        auto* r=reinterpret_cast<const Range*>(static_cast<const std::byte*>(data)+offsetof(Packet,ranges));
        auto* dst=h.scratch;
        for (unsigned i=0;i<h.ranges;++i)
        {
            const auto& d=r[i];
            for (unsigned k=0;k<d.count;++k) dst[k]=T(d.source[k]+d.base);
            dst+=d.count;
        }
        GLuint vao=r[0].vao;
        if (vao!=h.previousVAO) glBindVertexArray(vao);
        if (h.restoreElements) glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,h.buffer);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,GLsizeiptr(h.total)*sizeof(T),h.scratch,GL_STREAM_DRAW);
        unsigned first=0,mask=0;
        for (unsigned i=0;i<h.ranges;)
        {
            const auto& d=r[i++];
            unsigned n=d.count;
            while (i<h.ranges && r[i].mask==d.mask && r[i].vao==d.vao) n+=r[i++].count;
            if (d.vao!=vao) glBindVertexArray(vao=d.vao);
            if (h.maskLocation>=0 && d.mask!=mask) glUniform1i(h.maskLocation,GLint(mask=d.mask));
            glDrawElements(GL_TRIANGLES,GLsizei(n),sizeof(T)==2?GL_UNSIGNED_SHORT:GL_UNSIGNED_INT,
                reinterpret_cast<const void*>(std::uintptr_t(first)*sizeof(T)));
            first+=n;
        }
        if (h.restoreElements) glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,h.restoreElements);
        if (vao!=h.previousVAO) glBindVertexArray(h.previousVAO);
    }
    template<class Backend> bool submit(Backend& backend,GLuint previousVAO)
    {
        static_assert(std::is_standard_layout_v<Packet> && std::is_trivially_copyable_v<Packet>);
        static_assert(sizeof(Packet)<=63*1024); // Queue::maxPayload, never a synchronous upload.
        if (!count()) return false;
        backend.FlushNativePrimaryConstants();
        header.previousVAO=previousVAO;
        backend.stat.render.calls+=calls();
        backend.stat.render.verts+=header.vertices;
        backend.stat.render.polys+=indices()/3;
#if defined(XR_PLATFORM_ANDROID)
        const auto bytes=offsetof(Packet,ranges)+count()*sizeof(Range);
        copvr_gl_submit_command(execute,this,unsigned(bytes));
#else
        execute(this);
#endif
        return true;
    }
};
}

