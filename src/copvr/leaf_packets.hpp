#pragma once
#include "copvr/index_packets.hpp"
#include "copvr/world_leaf.hpp"
#include <array>

// Source indices are the same immutable R7 cone/LOD slices used by
// DrawElementsBaseVertex. The 65,535-vertex pages are unchanged.
namespace copvr::leafpackets
{
using Index=std::uint16_t;
struct Counters
{
    unsigned ranges{},draws{},uploads{},indices{},fallback{};
};
struct Pages
{
    static constexpr unsigned maxIndices=256*1024;
    indexpackets::Store<Index> store;
    indexpackets::Packet<Index> packet;
    const Index* source{};
    unsigned size{},count{};
    std::array<GLuint,64> vaos{};
    std::shared_ptr<void> indices;
    std::array<std::shared_ptr<void>,64> vertices;

    // GL owner at load. Only the exact layout checked in makeLeaf is legal.
    GLuint createVAO(GLuint buffer)
    {
        if (!buffer || !store.buffer || count>=vaos.size()) return 0;
        GLint before{},array{};
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&before);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&array);
        GLuint vao{};
        glGenVertexArrays(1,&vao);
        if (!vao) return 0;
        glBindVertexArray(vao);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,store.buffer);
        glBindBuffer(GL_ARRAY_BUFFER,buffer);
        const auto attr=[](unsigned slot,GLenum type,std::size_t offset){
            glEnableVertexAttribArray(slot);
            glVertexAttribPointer(slot,4,type,GL_FALSE,sizeof(worldleaf::World),reinterpret_cast<const void*>(offset));
        };
        attr(3,GL_FLOAT,offsetof(worldleaf::World,position));
        attr(5,GL_FLOAT,offsetof(worldleaf::World,normal));
        attr(8,GL_SHORT,offsetof(worldleaf::World,uv));
        glBindVertexArray(GLuint(before));
        glBindBuffer(GL_ARRAY_BUFFER,GLuint(array));
        if (glGetError()!=GL_NO_ERROR)
        {
            remove(1,&vao);
            return 0;
        }
        vaos[count++]=vao;
        return vao;
    }
    static void remove(GLsizei n,const GLuint* ids)
    {
#if defined(XR_PLATFORM_ANDROID)
        copvr_gl_submit_delete_private_vertex_arrays(n,ids);
#else
        glDeleteVertexArrays(n,ids);
#endif
    }
    static void retire(void* data)
    {
        auto& self=*static_cast<Pages*>(data);
        if (self.count) remove(GLsizei(self.count),self.vaos.data());
        self.store.destroy();
    }
    ~Pages()
    {
        if (!store.buffer) return;
        // Commands may still reference the cone CPU copy, VAOs and scratch.
        // Drain in FIFO order before any owner is allowed to release them.
#if defined(XR_PLATFORM_ANDROID)
        copvr_gl_submit_invoke(retire,this);
#else
        retire(this);
#endif
    }
};

// One Run for one shared SPass. Masks are written by the GL owner in the
// stream case or immediately before an ordinary fallback, never ahead of a
// queued packet. PM states, terrain and skipped draws stay on the producer.
struct Run
{
    Pages* pending{};
    GLint location{-1};
    GLint* last{};
    Counters* stats{};

    template<class Backend> void flush(Backend& backend,GLuint previousVAO)
    {
        if (!pending) return;
        auto& p=pending->packet;
        if (p.submit(backend,previousVAO))
        {
            *last=p.lastMask();
            ++stats->uploads;
            stats->ranges+=p.count();
            stats->indices+=p.indices();
            stats->draws+=p.calls();
        }
        pending=nullptr;
    }

    template<class Backend> bool append(Backend& backend,GLuint previousVAO,Pages* pages,
        GLuint vao,unsigned first,unsigned count,unsigned base,unsigned vertices,unsigned mask)
    {
        if (pending && pending!=pages) flush(backend,previousVAO);
        if (pages && vao && pages->source && first<=pages->size && count<=pages->size-first)
        {
            auto& p=pages->packet;
            if (!pending) p.begin(pages->store,location);
            if (p.add(vao,pages->source+first,count,base,vertices,mask))
            {
                pending=pages;
                return true;
            }
            if (pending)
            {
                flush(backend,previousVAO);
                p.begin(pages->store,location);
                if (p.add(vao,pages->source+first,count,base,vertices,mask))
                {
                    pending=pages;
                    return true;
                }
            }
        }
        flush(backend,previousVAO);
        if (*last!=GLint(mask)) glUniform1i(location,*last=GLint(mask));
        ++stats->fallback;
        return false;
    }
};
}

