#pragma once
// Included in renderer_multiview.hpp's renderer-private namespace.
struct PackedTreeLeaf {FTreeVisual* visual{};u32 vertices{},lod{},mask{},eye{};float level{};};
struct PackedTreeChunk {unsigned first{},count{},vertices{};copvr::packedtree::Batch* batch{};};
struct PackedTreeStep {unsigned first{},count{};};
class PackedTreeRecordStream {
    struct Slot {GLuint buffer{};GLsync fence{};};std::array<Slot,3> slots{};Slot* current{};
    GLint oldGeneric{},oldIndexed{},oldCopy{};GLint64 oldStart{},oldSize{};bool broken{};
    bool beginNative(u32 number,const std::vector<copvr::packedtree::Record>& records){
        if(current||broken||records.empty()||records.size()>copvr::packedtree::maxRecords)return false;
        auto& slot=slots[number%slots.size()];if(slot.fence){const auto status=glClientWaitSync(slot.fence,0,0);
            if(status==GL_WAIT_FAILED){broken=true;return false;}if(status!=GL_ALREADY_SIGNALED&&status!=GL_CONDITION_SATISFIED)return false;
            glDeleteSync(slot.fence);slot.fence=nullptr;
        }
        glGetIntegerv(GL_SHADER_STORAGE_BUFFER_BINDING,&oldGeneric);glGetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING,0,&oldIndexed);
        oldStart=oldSize=0;if(oldIndexed){glGetInteger64i_v(GL_SHADER_STORAGE_BUFFER_START,0,&oldStart);glGetInteger64i_v(GL_SHADER_STORAGE_BUFFER_SIZE,0,&oldSize);}
        glGetIntegerv(GL_COPY_WRITE_BUFFER_BINDING,&oldCopy);
        if(!slot.buffer){glGenBuffers(1,&slot.buffer);glBindBuffer(GL_COPY_WRITE_BUFFER,slot.buffer);glBufferData(GL_COPY_WRITE_BUFFER,copvr::packedtree::maxRecords*sizeof(copvr::packedtree::Record),nullptr,GL_STREAM_DRAW);}
        glBindBuffer(GL_COPY_WRITE_BUFFER,slot.buffer);glBufferSubData(GL_COPY_WRITE_BUFFER,0,records.size()*sizeof(records[0]),records.data());glBindBuffer(GL_COPY_WRITE_BUFFER,oldCopy);
        if(glGetError()!=GL_NO_ERROR){broken=true;return false;}
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER,0,slot.buffer);glBindBuffer(GL_SHADER_STORAGE_BUFFER,oldGeneric);current=&slot;return true;
    }
    void finishNative(){if(!current)return;current->fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);if(!current->fence)broken=true;
        if(oldIndexed&&oldSize>0)glBindBufferRange(GL_SHADER_STORAGE_BUFFER,0,oldIndexed,oldStart,oldSize);else glBindBufferBase(GL_SHADER_STORAGE_BUFFER,0,oldIndexed);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER,oldGeneric);glBindBuffer(GL_COPY_WRITE_BUFFER,oldCopy);current=nullptr;
    }
public:
    bool begin(u32 frame,const std::vector<copvr::packedtree::Record>& records){
        struct Call {PackedTreeRecordStream* self;u32 frame;const std::vector<copvr::packedtree::Record>* records;bool result;};Call call{this,frame,&records,false};
        const auto execute=+[](void* data){auto& p=*static_cast<Call*>(data);p.result=p.self->beginNative(p.frame,*p.records);};
#ifdef XR_PLATFORM_ANDROID
        copvr_gl_submit_invoke(execute,&call);
#else
        execute(&call);
#endif
        return call.result;
    }
    void finish(){if(!current)return;const auto execute=+[](void* data){static_cast<PackedTreeRecordStream*>(data)->finishNative();};
#ifdef XR_PLATFORM_ANDROID
        copvr_gl_submit_invoke(execute,this);
#else
        execute(this);
#endif
    }
    void reset(){finish();for(auto& s:slots){if(s.fence)glDeleteSync(s.fence);if(s.buffer){
#ifdef XR_PLATFORM_ANDROID
        copvr_gl_submit_delete_private_buffers(1,&s.buffer);
#else
        glDeleteBuffers(1,&s.buffer);
#endif
        }s={};}broken=false;}
};
struct PackedTreeSystem {
    copvr::packedtree::Cache cache;PackedTreeRecordStream stream;
    std::vector<copvr::packedtree::Record> records;std::vector<PackedTreeLeaf> leaves;std::vector<PackedTreeChunk> chunks;std::vector<PackedTreeStep> steps;
    uint64_t generation{1};bool faulted{},uploaded{};unsigned groups{},saved{},drawn{},fallback{},requested{};double prepareMs{},uploadMs{};copvr::packedtree::ServiceResult work;
    void reset(){stream.reset();cache.reset();records.clear();leaves.clear();chunks.clear();steps.clear();++generation;faulted=false;uploaded=false;}
    void begin(size_t count){records.clear();leaves.clear();chunks.clear();steps.assign(count,{});uploaded=false;groups=saved=drawn=fallback=requested=0;prepareMs=uploadMs=0;work={};
        cache.beginFrame(Device.dwFrame);
#ifdef XR_PLATFORM_ANDROID
        cache.setPrivateDeleters(copvr_gl_submit_delete_private_buffers,copvr_gl_submit_delete_private_vertex_arrays);
#else
        cache.setPrivateDeleters(glDeleteBuffers,glDeleteVertexArrays);
#endif
    }
    static bool equalLayout(const copvr::packedtree::Layout& a,const copvr::packedtree::Layout& b){if(a.stride!=b.stride||a.objectIdLocation!=b.objectIdLocation||a.attributes.size()!=b.attributes.size())return false;
        for(size_t n=0;n<a.attributes.size();++n){const auto& x=a.attributes[n];const auto& y=b.attributes[n];if(x.location!=y.location||x.components!=y.components||x.type!=y.type||x.normalized!=y.normalized||x.offset!=y.offset)return false;}return true;}
    static bool anchor(const FTreeVisual* visual){uintptr_t key=reinterpret_cast<uintptr_t>(visual)>>4;key^=key>>17;key*=uintptr_t(0x9e3779b1);key^=key>>13;return (key&15)==0;}
    bool prepare(size_t stepIndex,const mapNormalItems& left,const mapNormalItems& right,const copvr::multiview::ViewProgram& program){
        if(leafPlan.empty()||leafPlan.size()>copvr::packedtree::maxRecords-records.size())return false;
        const auto firstChunk=unsigned(chunks.size());unsigned chunkFirst=unsigned(records.size()),chunkVertices{};size_t chunkBytes{};std::vector<copvr::packedtree::MeshSpan> spans;spans.reserve(32);copvr::packedtree::Layout layout;
        const auto emit=[&](){if(spans.empty())return;auto* batch=cache.request(layout,spans,Device.dwFrame);chunks.push_back({chunkFirst,unsigned(spans.size()),chunkVertices,batch});++requested;spans.clear();chunkFirst=unsigned(records.size());chunkVertices=0;chunkBytes=0;};
        for(const auto& leaf:leafPlan){
            const unsigned mask=(leaf.left!=copvr::MaterialStereoStep::missing?1u:0u)|(leaf.right!=copvr::MaterialStereoStep::missing?2u:0u),eye=mask&1?0:1;
            const auto& item=eye?right[leaf.right]:left[leaf.left];auto* visual=static_cast<FTreeVisual*>(item.pVisual);const float lod=drawLod(item.ssa);
            unsigned first=visual->iBase,vertices=visual->vCount,primitives=visual->dwPrimitives,selected{};
            bool good=std::isfinite(lod)&&visual->rm_geom&&visual->p_rm_Vertices&&visual->p_rm_Indices;
            if(good&&visual->getType()==MT_TREE_PM)good=static_cast<FTreeVisual_PM*>(visual)->stereo_stream_range(lod,first,vertices,primitives,selected);
            copvr::packedtree::Layout own;own.objectIdLocation=program.packedLocation;
            copvr::packedtree::MeshSpan source;
            if(good){auto* geometry=visual->rm_geom._get();own.stride=geometry->vb_stride;
                for(const auto& attr:program.packedAttributes){copvr::packedtree::AttributeBinding a;a.location=attr.second;
                    if(!GetPacketVertexAttribute(geometry->dcl._get(),a.location,a.components,a.type,a.normalized,a.offset)){good=false;break;}own.attributes.push_back(a);}
                source={geometry->vb,geometry->ib,generation,visual->vBase,visual->vCount,visual->p_rm_Vertices->packet_storage_bytes(),visual->p_rm_Indices->retained_indices(),visual->p_rm_Indices->GetSystemMemoryUsage()/2,first,primitives*3};
                good=good&&source.indices&&vertices&&primitives&&primitives<=std::numeric_limits<u32>::max()/3;
            }
            const size_t ownBytes=size_t(source.vertexCount)*(own.stride+4)+size_t(source.indexCount)*4;
            if(!spans.empty()&&(!good||!equalLayout(layout,own)||chunkBytes+ownBytes>256*1024))emit();
            const unsigned record=unsigned(records.size());records.emplace_back();visual->stereo_stream_record(records.back().data,copvr::stereo::cameras[0].view,copvr::stereo::cameras[1].view,mask);
            for(float value:records.back().data)if(!std::isfinite(value))good=false;
            leaves.push_back({visual,vertices,selected,mask,eye,lod});
            if(!good){emit();chunks.push_back({record,1,vertices,nullptr});chunkFirst=unsigned(records.size());continue;}
            if(spans.empty()){layout=std::move(own);chunkFirst=record;}spans.push_back(source);chunkVertices+=vertices;chunkBytes+=ownBytes;
            if(spans.size()>=copvr::packedtree::Cache::maxObjects||anchor(visual))emit();
        }
        emit();steps[stepIndex]={firstChunk,unsigned(chunks.size())-firstChunk};return true;
    }
    void service(){struct Call {PackedTreeSystem* self;};Call call{this};const auto execute=+[](void* data){auto& self=*static_cast<Call*>(data)->self;self.work=self.cache.service();};
#ifdef XR_PLATFORM_ANDROID
        copvr_gl_submit_invoke(execute,&call);
#else
        execute(&call);
#endif
    }
    void upload(){bool ready=false;for(const auto& c:chunks)if(c.batch&&c.batch->ready){ready=true;break;}if(!ready)return;
        const auto start=copvr::profileClockMs();uploaded=stream.begin(Device.dwFrame,records);uploadMs=copvr::profileClockMs()-start;
    }
} packedTrees;
