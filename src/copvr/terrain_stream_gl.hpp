#pragma once
#include "terrain_stream.hpp"
#include "index_packets.hpp"
#include "r8.hpp"

namespace copvr::terrainstream {
struct Stream {
    Staging staging;
    glsubmit::StaticArray layout{};
    indexpackets::Store<std::uint32_t> indices;
    GLuint vao{},vbo{};
    bool available()const{ return vao && vbo && indices.buffer; }

    template<class Attribute> void bind(size_t row,unsigned declared,Attribute get){
        if(!staging.bytes || row>=staging.slots.size() || !staging.slots[row].copied)return;
        glsubmit::StaticArray current{};
        current.stride=stride;
        for(unsigned i=0;i<16;++i){
            auto& v=current.attributes[current.count];
            if(!get(i,v.components,v.type,v.normalized,v.offset))continue;
            const unsigned width=v.type==GL_FLOAT ? 4u : v.type==GL_SHORT ? 2u : v.type==GL_UNSIGNED_BYTE ? 1u : 0u;
            if(!width || !v.components || v.components>4 || v.offset>stride-v.components*width)return;
            v.location=i;
            ++current.count;
        }
        // The lookup exposes one attribute per location from stream zero.
        // Reject duplicate locations, extra streams and unmapped fields.
        if(!current.count || current.count!=declared)return;
        if(!layout.count)layout=current;
        if(layout.count!=current.count)return;
        for(unsigned i=0;i<current.count;++i){
            const auto& a=current.attributes[i];
            const auto& b=layout.attributes[i];
            if(a.location!=b.location || a.components!=b.components || a.type!=b.type ||
                a.normalized!=b.normalized || a.offset!=b.offset)return;
        }
        staging.slots[row].bound=true;
    }
    void destroy(){
        if(vao)copvr_gl_submit_delete_private_vertex_arrays(1,&vao);
        if(vbo)copvr_gl_submit_delete_private_buffers(1,&vbo);
        vao=vbo=0;
        indices.destroy();
    }
    void upload(){
        if(!indices.create(262144))return;
        GLint previousArray{},previousBuffer{},size{};
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&previousArray);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&previousBuffer);
        glGenVertexArrays(1,&vao);
        glGenBuffers(1,&vbo);
        if(vao && vbo){
            glBindVertexArray(vao);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,indices.buffer);
            glBindBuffer(GL_ARRAY_BUFFER,vbo);
            glBufferData(GL_ARRAY_BUFFER,staging.size,staging.bytes.get(),GL_STATIC_DRAW);
            glGetBufferParameteriv(GL_ARRAY_BUFFER,GL_BUFFER_SIZE,&size);
            for(unsigned i=0;i<layout.count;++i){
                const auto& a=layout.attributes[i];
                glEnableVertexAttribArray(a.location);
                glVertexAttribPointer(a.location,a.components,a.type,a.normalized!=0,stride,
                    reinterpret_cast<const void*>(std::uintptr_t(a.offset)));
            }
            glBindVertexArray(GLuint(previousArray));
            glBindBuffer(GL_ARRAY_BUFFER,GLuint(previousBuffer));
        }
        const auto err=glGetError();
        if(err!=GL_NO_ERROR || GLint(staging.size)!=size)destroy();
    }
    void finish(){
        if(staging.ready() && layout.count)
            copvr_gl_submit_invoke([](void* data){static_cast<Stream*>(data)->upload();},this);
        staging.bytes.reset();
        if(!available())staging=Staging{};
    }
    // Drain queued ranges on the context owner BEFORE dropping level.indices.
    void reset(){
        if(vao || vbo || indices.buffer)
            copvr_gl_submit_invoke([](void* data){static_cast<Stream*>(data)->destroy();},this);
        staging=Staging{};
        layout={};
    }
};
inline Stream stream;
} // namespace copvr::terrainstream
