#pragma once
#include "material_packet_resources.hpp"
#include <list>
namespace copvr::materialpacket {
struct IndexSpan {const uint16_t* data{};uint32_t count{},vertices{};};
struct IndexPacket {
    std::string key;
    std::vector<uint32_t> staging;
    GLuint buffer{};uint32_t count{},lastFrame{};bool ready{},failed{};
};
// Immutable packet topology is independent of its current record-buffer base.
// Cached EBOs retain primitive order and the original local vertex indices.
class IndexCache {
    std::list<IndexPacket> entries;
    std::unordered_map<std::string,std::list<IndexPacket>::iterator> lookup;
    size_t reserved{};
public:
    static constexpr size_t budgetBytes=32*1024*1024;
    uint64_t hits{},misses{},uploads{},uploadedBytes{},evictions{},refused{};
    IndexPacket* request(const std::vector<IndexSpan>& spans,uint32_t frame){
        if(spans.empty()||spans.size()>maxRecords)return nullptr;
        size_t count{};std::string key;key.reserve(spans.size()*(sizeof(void*)+8));
        for(const auto& span:spans){if(!span.data||!span.count||span.count%3||!span.vertices||span.vertices>65536)return nullptr;keyAppend(key,span.data);keyAppend(key,span.count);keyAppend(key,span.vertices);count+=span.count;}
        if(count>FrameStorage::maxIndices)return nullptr;
        const auto old=lookup.find(key);if(old!=lookup.end()){auto it=old->second;it->lastFrame=frame;++hits;entries.splice(entries.end(),entries,it);return &*it;}
        const size_t bytes=count*4;if(bytes>budgetBytes)return nullptr;
        while(reserved+bytes>budgetBytes){auto victim=std::find_if(entries.begin(),entries.end(),[&](const auto& e){return e.lastFrame!=frame;});
            if(victim==entries.end()){++refused;return nullptr;}
            if(victim->buffer)glDeleteBuffers(1,&victim->buffer);reserved-=size_t(victim->count)*4;lookup.erase(victim->key);entries.erase(victim);++evictions;
        }
        IndexPacket fresh;fresh.key=key;fresh.count=uint32_t(count);fresh.lastFrame=frame;fresh.staging.reserve(count);
        for(size_t record=0;record<spans.size();++record){const auto& span=spans[record];for(uint32_t n=0;n<span.count;++n){const auto local=span.data[n];
            // A restart sentinel needs a separately proven conversion. The
            // native path keeps all unsupported ranges unchanged.
            if(local==0xffff||local>=span.vertices)return nullptr;
            fresh.staging.push_back((uint32_t(record)<<16)|local);
        }}
        entries.push_back(std::move(fresh));auto it=std::prev(entries.end());lookup.emplace(std::move(key),it);reserved+=bytes;++misses;return &*it;
    }
    void service(){
        if(std::none_of(entries.begin(),entries.end(),[](const auto& e){return !e.ready&&!e.failed;}))return;
        GLint previous{};glGetIntegerv(GL_COPY_WRITE_BUFFER_BINDING,&previous);
        for(auto& e:entries){if(e.ready||e.failed)continue;glGenBuffers(1,&e.buffer);glBindBuffer(GL_COPY_WRITE_BUFFER,e.buffer);glBufferData(GL_COPY_WRITE_BUFFER,size_t(e.count)*4,e.staging.data(),GL_STATIC_DRAW);
            if(glGetError()!=GL_NO_ERROR){e.failed=true;if(e.buffer)glDeleteBuffers(1,&e.buffer);e.buffer=0;}else{e.ready=true;++uploads;uploadedBytes+=size_t(e.count)*4;}
            std::vector<uint32_t>().swap(e.staging);
        }glBindBuffer(GL_COPY_WRITE_BUFFER,previous);
    }
    size_t reservedBytes()const{return reserved;}
    void reset(){for(auto& e:entries)if(e.buffer)glDeleteBuffers(1,&e.buffer);entries.clear();lookup.clear();reserved=0;hits=misses=uploads=uploadedBytes=evictions=refused=0;}
};
}
