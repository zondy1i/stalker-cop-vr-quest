#pragma once
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <limits>
#include <list>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace copvr::packedtree {
struct AttributeBinding {uint32_t location{},components{},type{},normalized{},offset{};};
struct Layout {uint32_t stride{},objectIdLocation{};std::vector<AttributeBinding> attributes;};
struct MeshSpan {
    GLuint vertexBuffer{},indexBuffer{};uint64_t generation{};
    uint32_t firstVertex{},vertexCount{};size_t vertexBufferBytes{};
    const uint16_t* indices{};size_t indexCapacity{};uint32_t firstIndex{},indexCount{};
};
struct Budget {size_t copyBytes{256*1024};uint32_t vertices{8192},indices{12288},jobs{4};double milliseconds{1.0};};
struct ServiceResult {size_t copiedBytes{},uploadedBytes{};uint32_t vertices{},indices{},uploadedIndices{},completed{},failed{},allocations{};double elapsedMs{};};
struct Batch {
    GLuint vao{},verticesBuffer{},objectIdsBuffer{},indexBuffer{};
    uint32_t totalVertices{},indexCount{},objectCount{},lastFrame{};
    bool ready{},failed{};
    Layout layout;std::vector<MeshSpan> sources;std::vector<uint32_t> vertexBases,encoded;
    std::string key;size_t gpuBytes{},charge{},metadataCharge{};
    uint32_t validatedSpan{},validatedOffset{},copiedSpan{},copiedOffset{},uploadedIndices{};
    bool validated{},allocated{},gpuCharged{};
};
// Invoke service/reset on the GL owner (or through one owned/synchronous worker
// callback). Request is CPU-only. Source level buffers and retained indices must
// remain immutable/alive until reset; generation must change across level loads.
class Cache {
public:
    static constexpr size_t budgetBytes=64*1024*1024,maxBatchGpuBytes=1024*1024;
    static constexpr size_t validationHeadroom=4*1024*1024;
    static constexpr uint32_t maxObjects=32,maxEntries=256,maxPending=16,maxIndices=2*1024*1024;
    using DeleteNames=void(*)(GLsizei,const GLuint*);
    struct Counters {uint64_t hits{},misses{},refused{},invalid{},evicted{},completed{},failed{};};
    Counters counters;
private:
    std::list<Batch> batches;
    std::unordered_map<std::string,std::list<Batch>::iterator> lookup;
    size_t reserved{};uint32_t frame{};bool pendingPressure{};
    DeleteNames deleteBuffers{},deleteArrays{};
    static double now(){return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();}
    template<class T>static void append(std::string& key,const T& value){key.append(reinterpret_cast<const char*>(&value),sizeof value);}
    static uint32_t bytesPerComponent(GLenum type){switch(type){case GL_BYTE:case GL_UNSIGNED_BYTE:return 1;case GL_SHORT:case GL_UNSIGNED_SHORT:case GL_HALF_FLOAT:return 2;case GL_FLOAT:case GL_INT:case GL_UNSIGNED_INT:return 4;default:return 0;}}
    static bool validLayout(const Layout& l){
        if(!l.stride||l.stride>2048||l.objectIdLocation>=16||l.attributes.empty()||l.attributes.size()>15)return false;
        uint32_t mask=1u<<l.objectIdLocation;
        for(const auto& a:l.attributes){const auto bytes=bytesPerComponent(a.type);
            if(a.location>=16||(mask&(1u<<a.location))||!bytes||!a.components||a.components>4||a.normalized>1||uint64_t(a.offset)+uint64_t(a.components)*bytes>l.stride)return false;
            mask|=1u<<a.location;
        }return true;
    }
    // GPU names are private to the batch. Delete VAO FIRST, then its buffers.
    void releaseNames(Batch& b,bool levelReset=false){
        if(b.vao){if(deleteArrays)deleteArrays(1,&b.vao);else if(levelReset)glDeleteVertexArrays(1,&b.vao);b.vao=0;}
        const GLuint ids[]={b.verticesBuffer,b.objectIdsBuffer,b.indexBuffer};
        for(auto id:ids)if(id){if(deleteBuffers)deleteBuffers(1,&id);else if(levelReset)glDeleteBuffers(1,&id);}
        b.verticesBuffer=b.objectIdsBuffer=b.indexBuffer=0;b.allocated=false;
    }
    bool canDelete(const Batch& b)const{return (!b.vao&& !b.verticesBuffer&&!b.objectIdsBuffer&&!b.indexBuffer)||(deleteArrays&&deleteBuffers);}
    void erase(std::list<Batch>::iterator it){releaseNames(*it);reserved-=it->charge;lookup.erase(it->key);batches.erase(it);++counters.evicted;}
    void fail(Batch& b){
        // If safe deleters are unavailable retain GL names/charges until reset.
        const bool released=canDelete(b);if(released)releaseNames(b);
        std::vector<uint32_t>().swap(b.encoded);const size_t keep=b.metadataCharge+(released?0:b.gpuBytes);
        reserved-=b.charge-keep;b.charge=keep;b.failed=true;++counters.failed;
    }
    bool allocate(Batch& b){
        GLuint ids[3]{};glGenBuffers(3,ids);b.verticesBuffer=ids[0];b.objectIdsBuffer=ids[1];b.indexBuffer=ids[2];
        const size_t sizes[]={size_t(b.totalVertices)*b.layout.stride,size_t(b.totalVertices)*4,size_t(b.indexCount)*4};
        for(unsigned n=0;n<3;++n){glBindBuffer(GL_COPY_WRITE_BUFFER,ids[n]);glBufferData(GL_COPY_WRITE_BUFFER,sizes[n],nullptr,GL_STATIC_DRAW);}
        glGenVertexArrays(1,&b.vao);glBindVertexArray(b.vao);glBindBuffer(GL_ARRAY_BUFFER,b.verticesBuffer);
        for(const auto& a:b.layout.attributes){glVertexAttribPointer(a.location,a.components,a.type,a.normalized!=0,b.layout.stride,reinterpret_cast<const void*>(uintptr_t(a.offset)));glEnableVertexAttribArray(a.location);}
        glBindBuffer(GL_ARRAY_BUFFER,b.objectIdsBuffer);glVertexAttribIPointer(b.layout.objectIdLocation,1,GL_UNSIGNED_INT,4,nullptr);glEnableVertexAttribArray(b.layout.objectIdLocation);glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,b.indexBuffer);
        b.allocated=true;return b.vao&&ids[0]&&ids[1]&&ids[2]&&glGetError()==GL_NO_ERROR;
    }
    bool contents(Batch& b,ServiceResult& result,const Budget& budget){
        while(b.validatedSpan<b.sources.size()&&result.indices<budget.indices){const auto& s=b.sources[b.validatedSpan];
            const auto take=std::min(s.indexCount-b.validatedOffset,budget.indices-result.indices);
            for(uint32_t n=0;n<take;++n){const auto local=s.indices[size_t(s.firstIndex)+b.validatedOffset+n];++result.indices;
                // Conservative fallback for 16-bit restart ambiguity.
                if(local==0xffff||local>=s.vertexCount)return false;
                b.encoded.push_back(b.vertexBases[b.validatedSpan]+local);
            }b.validatedOffset+=take;
            if(b.validatedOffset==s.indexCount){++b.validatedSpan;b.validatedOffset=0;}
        }b.validated=b.validatedSpan==b.sources.size();return true;
    }
    struct Bindings {
        GLint vao{},array{},read{},write{};
        Bindings(){glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao);glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&array);glGetIntegerv(GL_COPY_READ_BUFFER_BINDING,&read);glGetIntegerv(GL_COPY_WRITE_BUFFER_BINDING,&write);}
        ~Bindings(){glBindVertexArray(vao);glBindBuffer(GL_ARRAY_BUFFER,array);glBindBuffer(GL_COPY_READ_BUFFER,read);glBindBuffer(GL_COPY_WRITE_BUFFER,write);}
    };
public:
    void beginFrame(uint32_t number){frame=number;}
    void setPrivateDeleters(DeleteNames buffers,DeleteNames arrays){deleteBuffers=buffers;deleteArrays=arrays;}
    // Content-defined chunks at <=32 leaves limit topology churn and warming.
    // Structural rejection never evicts or allocates GPU resources.
    Batch* request(const Layout& l,const std::vector<MeshSpan>& sources,uint32_t currentFrame){
        frame=currentFrame;
        if(!validLayout(l)||sources.empty()||sources.size()>maxObjects){++counters.invalid;return nullptr;}
        uint64_t vertices{},indices{};std::string key;key.reserve(64+l.attributes.size()*20+sources.size()*80);
        append(key,l.stride);append(key,l.objectIdLocation);const uint32_t attributeCount=uint32_t(l.attributes.size()),sourceCount=uint32_t(sources.size());append(key,attributeCount);append(key,sourceCount);for(const auto& a:l.attributes)for(auto x:{a.location,a.components,a.type,a.normalized,a.offset})append(key,x);
        for(const auto& s:sources){
            if(!s.vertexBuffer||!s.indexBuffer||!s.generation||!s.vertexCount||s.vertexCount>65536||!s.indices||!s.indexCount||s.indexCount%3||uint64_t(s.firstVertex)+s.vertexCount>s.vertexBufferBytes/l.stride||uint64_t(s.firstIndex)+s.indexCount>s.indexCapacity){++counters.invalid;return nullptr;}
            append(key,s.vertexBuffer);append(key,s.indexBuffer);append(key,s.generation);append(key,s.firstVertex);append(key,s.vertexCount);append(key,s.vertexBufferBytes);append(key,s.indices);append(key,s.indexCapacity);append(key,s.firstIndex);append(key,s.indexCount);
            vertices+=s.vertexCount;indices+=s.indexCount;
        }
        if(vertices>std::numeric_limits<uint32_t>::max()||indices>maxIndices){++counters.invalid;return nullptr;}
        const uint64_t gpu=vertices*(l.stride+4ull)+indices*4;
        if(gpu>maxBatchGpuBytes){++counters.refused;return nullptr;}
        const auto old=lookup.find(key);if(old!=lookup.end()){auto it=old->second;it->lastFrame=currentFrame;batches.splice(batches.end(),batches,it);++counters.hits;return &*it;}
        uint32_t pending{};size_t validationBytes{};
        for(const auto& b:batches)if(!b.ready&&!b.failed){++pending;if(!b.gpuCharged)validationBytes+=b.charge;}
        const size_t metadata=1024+2*key.capacity()+2*sources.size()*sizeof(MeshSpan)+l.attributes.size()*sizeof(AttributeBinding)+sources.size()*4;
        // A bounded CPU-only admission pool can validate candidates even when
        // the GPU cache is full. An unknown/invalid index stream never causes
        // eviction of a useful GPU batch.
        const size_t charge=metadata+size_t(indices)*4;
        if(pending>=maxPending){pendingPressure=true;++counters.refused;return nullptr;}
        if(batches.size()>=maxEntries+maxPending||charge>validationHeadroom-validationBytes||charge>budgetBytes-reserved){++counters.refused;return nullptr;}
        Batch b;b.layout=l;b.sources=sources;b.key=std::move(key);b.totalVertices=uint32_t(vertices);b.indexCount=uint32_t(indices);b.objectCount=uint32_t(sources.size());b.lastFrame=currentFrame;b.gpuBytes=size_t(gpu);b.charge=charge;b.metadataCharge=metadata;
        uint32_t base{};for(const auto& s:sources){b.vertexBases.push_back(base);base+=s.vertexCount;}
        batches.push_back(std::move(b));auto it=std::prev(batches.end());lookup.emplace(it->key,it);reserved+=charge;++counters.misses;return &*it;
    }
    // Call AFTER all requests of this frame: selected entries are protected.
    // One large GL allocation cannot be preempted; <=1MiB batches cap admission.
    ServiceResult service(const Budget& budget={}){
        ServiceResult result;const double start=now();
        const auto expired=[&]{return budget.milliseconds>0&&now()-start>=budget.milliseconds;};
        // CPU-only stale pending entries may be dropped; never work an old
        // unseen backlog while current-frame jobs are waiting.
        for(auto it=batches.begin();it!=batches.end();){if(!it->ready&&!it->failed&&it->lastFrame!=frame&&(pendingPressure||frame-it->lastFrame>3)&&canDelete(*it)){auto old=it++;erase(old);}else ++it;}pendingPressure=false;
        std::vector<Batch*> work;for(auto& b:batches)if(!b.ready&&!b.failed&&b.lastFrame==frame)work.push_back(&b);
        // Current work only. Recently referenced jobs will be requested again
        // before service; otherwise native rendering is the honest fallback.
        uint32_t jobs{};std::optional<Bindings> state;
        for(auto* item:work){if(jobs>=budget.jobs||expired())break;auto& b=*item;++jobs;
            if(!b.validated){if(b.encoded.capacity()<b.indexCount)b.encoded.reserve(b.indexCount);
                if(!contents(b,result,budget)){fail(b);++result.failed;continue;}
                if(!b.validated||expired())continue;
            }
            if(!b.gpuCharged){
                const auto allocatedCount=[&]{size_t count{};for(const auto& entry:batches)count+=entry.gpuCharged&&!entry.failed;return count;};
                const auto needsSpace=[&]{const size_t limit=budgetBytes-validationHeadroom;return reserved>limit||b.gpuBytes>limit-reserved||allocatedCount()>=maxEntries;};
                // Only a fully validated candidate may retire old resources.
                // Current-frame pointers were all protected before service.
                for(auto it=batches.begin();it!=batches.end()&&needsSpace();){
                    if(&*it!=&b&&it->lastFrame!=frame&&canDelete(*it)){auto old=it++;erase(old);}else ++it;
                }
                if(needsSpace())continue;
                reserved+=b.gpuBytes;b.charge+=b.gpuBytes;b.gpuCharged=true;
            }
            if(!state)state.emplace();
            if(!b.allocated){if(result.allocations)continue;if(!allocate(b)){fail(b);++result.failed;continue;}++result.allocations;if(expired())continue;}
            while(b.copiedSpan<b.sources.size()&&result.vertices<budget.vertices&&result.copiedBytes+result.uploadedBytes<budget.copyBytes&&!expired()){
                const auto& s=b.sources[b.copiedSpan];const size_t left=budget.copyBytes-result.copiedBytes-result.uploadedBytes;
                const uint32_t take=uint32_t(std::min({size_t(s.vertexCount-b.copiedOffset),size_t(budget.vertices-result.vertices),left/(b.layout.stride+4)}));if(!take)break;
                const size_t source=(size_t(s.firstVertex)+b.copiedOffset)*b.layout.stride,dest=(size_t(b.vertexBases[b.copiedSpan])+b.copiedOffset)*b.layout.stride;
                glBindBuffer(GL_COPY_READ_BUFFER,s.vertexBuffer);glBindBuffer(GL_COPY_WRITE_BUFFER,b.verticesBuffer);glCopyBufferSubData(GL_COPY_READ_BUFFER,GL_COPY_WRITE_BUFFER,source,dest,size_t(take)*b.layout.stride);
                std::vector<uint32_t> ids(take,b.copiedSpan);glBindBuffer(GL_COPY_WRITE_BUFFER,b.objectIdsBuffer);glBufferSubData(GL_COPY_WRITE_BUFFER,(size_t(b.vertexBases[b.copiedSpan])+b.copiedOffset)*4,size_t(take)*4,ids.data());
                result.copiedBytes+=size_t(take)*b.layout.stride;result.uploadedBytes+=size_t(take)*4;result.vertices+=take;b.copiedOffset+=take;
                if(b.copiedOffset==s.vertexCount){++b.copiedSpan;b.copiedOffset=0;}
                if(glGetError()!=GL_NO_ERROR){fail(b);++result.failed;break;}
            }
            if(b.failed)continue;
            if(b.copiedSpan==b.sources.size()&&result.copiedBytes+result.uploadedBytes<budget.copyBytes&&!expired()){
                const size_t left=budget.copyBytes-result.copiedBytes-result.uploadedBytes;
                const uint32_t take=uint32_t(std::min({size_t(b.indexCount-b.uploadedIndices),left/4,size_t(budget.indices-result.uploadedIndices)}));
                if(take){glBindBuffer(GL_COPY_WRITE_BUFFER,b.indexBuffer);glBufferSubData(GL_COPY_WRITE_BUFFER,size_t(b.uploadedIndices)*4,size_t(take)*4,b.encoded.data()+b.uploadedIndices);result.uploadedBytes+=size_t(take)*4;result.uploadedIndices+=take;b.uploadedIndices+=take;if(glGetError()!=GL_NO_ERROR){fail(b);++result.failed;continue;}}
            }
            if(b.copiedSpan==b.sources.size()&&b.uploadedIndices==b.indexCount){std::vector<uint32_t>().swap(b.encoded);reserved-=size_t(b.indexCount)*4;b.charge-=size_t(b.indexCount)*4;b.ready=true;++counters.completed;++result.completed;}
        }
        result.elapsedMs=now()-start;return result;
    }
    size_t residentBytes()const{return reserved;}
    size_t pendingBytes()const{size_t bytes{};for(const auto& b:batches)if(!b.ready&&!b.failed)bytes+=b.charge;return bytes;}
    size_t entryCount()const{return batches.size();}
    size_t pendingCount()const{size_t count{};for(const auto& b:batches)count+=!b.ready&&!b.failed;return count;}
    void reset(){for(auto& b:batches)releaseNames(b,true);batches.clear();lookup.clear();reserved=0;frame=0;counters={};}
};
}
