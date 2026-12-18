#pragma once
// Included in renderer_multiview.hpp's private renderer namespace. Only the
// immutable level primary queue is eligible; dynamic objects/HUD keep callbacks.
struct PacketLeaf {dxRender_Visual* visual{};u32 vertices{},lod{},mask{},eye{};};
struct PacketRun {
    SPass* pass{};copvr::multiview::ViewProgram* program{};
    unsigned firstRecord{},recordCount{},firstIndex{},indexCount{},vertices{},lastStep{};
    std::vector<copvr::materialpacket::TextureEntry*> textures;
    copvr::materialpacket::IndexPacket* packet{};
    bool ready{};
};
struct MaterialPacketEngine {
    copvr::materialpacket::GeometryCache geometry;
    copvr::materialpacket::TextureCache textures;
    copvr::materialpacket::FrameStorage frame;
    copvr::materialpacket::IndexCache indexCache;
    std::vector<copvr::materialpacket::Record> records;
    std::vector<copvr::materialpacket::IndexSpan> spans;
    unsigned indexCount{};
    struct MeshKey {const IRender_Mesh* mesh{};const SGeometry* geometry{};GLuint program{};bool operator==(const MeshKey& b)const{return mesh==b.mesh&&geometry==b.geometry&&program==b.program;}};
    struct MeshHash {size_t operator()(const MeshKey& key)const{return std::hash<const void*>()(key.mesh)^(std::hash<const void*>()(key.geometry)<<1)^(size_t(key.program)<<3);}};
    std::unordered_map<MeshKey,copvr::materialpacket::GeometryEntry*,MeshHash> geometryLookup;
    std::vector<PacketLeaf> leaves;
    std::vector<PacketRun> runs;
    GLuint vao{};uint64_t epoch{1};bool faulted{},uploaded{};
    unsigned groups{},saved{},fallbacks{},busy{},warmVertices{},warmTextures{};double prepareMs{},warmMs{},uploadMs{};
    uint64_t indexHits{},indexMisses{},indexBytes{};
    void reset(){frame.reset();indexCache.reset();geometryLookup.clear();geometry.reset();textures.reset();if(vao)glDeleteVertexArrays(1,&vao);vao=0;++epoch;records.clear();spans.clear();indexCount=0;leaves.clear();runs.clear();uploaded=false;faulted=false;}
    void begin(size_t steps,bool warm){
        groups=saved=fallbacks=busy=warmVertices=warmTextures=0;prepareMs=warmMs=uploadMs=0;uploaded=false;
        indexHits=indexCache.hits;indexMisses=indexCache.misses;indexBytes=indexCache.uploadedBytes;
        records.clear();spans.clear();indexCount=0;leaves.clear();runs.clear();runs.resize(steps);
        if(warm){const auto start=copvr::profileClockMs();warmVertices=geometry.service(8192);warmTextures=textures.service(1);warmMs=copvr::profileClockMs()-start;}
    }
    static CTexture* texture(SPass* pass,unsigned unit){if(pass->T)for(const auto& item:*pass->T)if(item.first==unit)return item.second._get();return nullptr;}
    template<class State> bool material(SPass* pass,const copvr::multiview::ViewProgram& program,PacketRun& run,const State* states,copvr::materialpacket::Record& record){
        run.textures.clear();bool ready=true;
        for(size_t n=0;n<program.bankSamplers.size();++n){auto* t=texture(pass,program.bankSamplers[n].second);
            if(!t||!t->stereo_static_texture()||t->get_target()!=GL_TEXTURE_2D)return false;
            auto* entry=textures.request(t->surface_get(),t->packet_texture_epoch);if(!entry||entry->failed)return false;
            ready=ready&&entry->ready;run.textures.push_back(entry);record.rows[19+n/4][n%4]=float(entry->layer);
        }
        auto* base=pass->constants?pass->constants->get("s_base")._get():nullptr;if(!base||base->type!=RC_sampler)return false;
        auto* t=texture(pass,base->samp.index);if(!t)return false;
        const float hemi=RCache.o_hemi,sun=RCache.o_sun;
        for(unsigned eye=0;eye<2;++eye){RCache.o_hemi=states[eye].hemi;RCache.o_sun=states[eye].sun;const auto value=RCache.packet_lmaterial(t);std::memcpy(record.rows[15+eye],&value,16);}
        RCache.o_hemi=hemi;RCache.o_sun=sun;
        if(auto* detail=pass->constants->get("dt_params")._get()){
            Fvector4 value;if(!CTextureDescrMngr::packet_detail(detail->handler,value))return false;
            for(unsigned eye=0;eye<2;++eye)std::memcpy(record.rows[17+eye],&value,16);
        }
        return ready;
    }
    bool append(const mapNormalItems& left,const mapNormalItems& right,PacketRun& run,const copvr::materialpacket::Record& material){
        using namespace copvr::materialpacket;
        const size_t firstRecord=records.size(),firstIndex=indexCount;bool ready=true;
        for(const auto& leaf:leafPlan){
            const unsigned mask=(leaf.left!=copvr::MaterialStereoStep::missing?1u:0u)|(leaf.right!=copvr::MaterialStereoStep::missing?2u:0u),eye=mask&1?0:1;
            const auto& item=eye?right[leaf.right]:left[leaf.left];auto* visual=item.pVisual;const auto type=visual->getType();
            IRender_Mesh* mesh=run.program->tree?static_cast<IRender_Mesh*>(static_cast<FTreeVisual*>(visual)):static_cast<IRender_Mesh*>(static_cast<Fvisual*>(visual));
            const float lod=drawLod(item.ssa);unsigned first=mesh->iBase,vertices=mesh->vCount,primitives=mesh->dwPrimitives,selected{};
            bool good=std::isfinite(lod)&&mesh->rm_geom&&mesh->p_rm_Vertices&&mesh->p_rm_Indices&&mesh->vCount&&mesh->vCount<=65536;
            if(good&&type==MT_TREE_PM)good=static_cast<FTreeVisual_PM*>(visual)->stereo_stream_range(lod,first,vertices,primitives,selected);
            if(good&&type==MT_PROGRESSIVE)good=static_cast<FProgressive*>(visual)->stereo_packet_range(lod,first,vertices,primitives,selected);
            const u16* source=good?mesh->p_rm_Indices->retained_indices():nullptr;
            good=good&&source&&primitives&&uint64_t(first)+uint64_t(primitives)*3<=mesh->p_rm_Indices->GetSystemMemoryUsage()/2;
            GeometryEntry* converted{};
            if(good){const auto* g=mesh->rm_geom._get();const MeshKey key{mesh,g,run.program->banked};
                const auto known=geometryLookup.find(key);
                if(known!=geometryLookup.end())converted=known->second;
                else{GeometryDescription d;d.buffer=g->vb;d.token=epoch;d.first=mesh->vBase;d.count=mesh->vCount;d.stride=g->vb_stride;
                d.bytes=mesh->p_rm_Vertices->packet_storage_bytes();
                for(const auto& attr:run.program->bankAttributes){AttributeBinding binding;binding.location=attr.second;
                    if(!GetPacketVertexAttribute(g->dcl._get(),binding.location,binding.components,binding.type,binding.normalized,binding.offset)){good=false;break;}d.attributes.push_back(binding);}
                if(good){converted=geometry.request(d);if(converted)geometryLookup.emplace(key,converted);}
                }
                good=good&&converted&&!converted->failed;
            }
            if(!good||!converted||!converted->ready){ready=false;continue;}
            if(records.size()>=maxRecords||uint64_t(indexCount)+uint64_t(primitives)*3>FrameStorage::maxIndices){ready=false;continue;}
            auto record=material;
            if(run.program->tree)static_cast<FTreeVisual*>(visual)->stereo_stream_record(&record.rows[0][0],copvr::stereo::cameras[0].view,copvr::stereo::cameras[1].view,mask);
            record.rows[14][2]=float(mask);record.rows[14][3]=float(converted->baseRow);
            for(const auto& row:record.rows)for(const auto value:row)if(!std::isfinite(value))good=false;
            if(!good){ready=false;continue;}
            spans.push_back({source+first,primitives*3,mesh->vCount});indexCount+=primitives*3;
            records.push_back(record);leaves.push_back({visual,vertices,selected,mask,eye});run.vertices+=vertices;
        }
        if(!ready){records.resize(firstRecord);leaves.resize(firstRecord);spans.resize(firstRecord);indexCount=unsigned(firstIndex);run.vertices=0;return false;}
        run.firstRecord=unsigned(firstRecord);run.recordCount=unsigned(records.size()-firstRecord);run.firstIndex=unsigned(firstIndex);run.indexCount=indexCount-unsigned(firstIndex);return run.recordCount!=0;
    }
    static bool equivalent(const PacketRun& a,const PacketRun& b){
        if(!a.ready||!b.ready||a.program!=b.program||a.pass->state!=b.pass->state||a.pass->M!=b.pass->M||a.pass->C!=b.pass->C||a.textures.size()!=b.textures.size())return false;
        for(size_t n=0;n<a.textures.size();++n)if(a.textures[n]->array!=b.textures[n]->array)return false;
        // All non-2D resources and all remaining constant handlers must match.
        if(!a.pass->T||!b.pass->T||a.pass->T->size()!=b.pass->T->size())return false;
        for(size_t n=0;n<a.pass->T->size();++n){const auto& x=(*a.pass->T)[n];const auto& y=(*b.pass->T)[n];if(x.first!=y.first)return false;
            bool banked=false;for(const auto& sampler:a.program->bankSamplers)if(unsigned(sampler.second)==x.first)banked=true;
            if(!banked&&x.second!=y.second)return false;
        }
        const auto& ca=a.pass->constants->table;const auto& cb=b.pass->constants->table;if(ca.size()!=cb.size())return false;
        for(size_t n=0;n<ca.size();++n){const auto& x=ca[n];const auto& y=cb[n];if(x->name!=y->name||x->type!=y->type||x->pp.cls!=y->pp.cls)return false;
            if(x->type!=RC_sampler&&std::strcmp(x->name.c_str(),"dt_params")&&std::strcmp(x->name.c_str(),"L_material")&&x->handler!=y->handler)return false;}
        return true;
    }
    bool upload(unsigned number){
        if(records.empty())return false;
        const auto start=copvr::profileClockMs();
        for(size_t n=0;n<runs.size();++n){auto& run=runs[n];if(!run.ready)continue;
            if(run.recordCount>1){std::vector<copvr::materialpacket::IndexSpan> own(spans.begin()+run.firstRecord,spans.begin()+run.firstRecord+run.recordCount);run.packet=indexCache.request(own,number);}
            n=run.lastStep;
        }
        indexCache.service();
        if(!frame.begin(number)){++busy;return false;}
        uploaded=frame.uploadRecords(records);uploadMs=copvr::profileClockMs()-start;if(!uploaded){frame.finish();return false;}
        if(!vao)glGenVertexArrays(1,&vao);return vao!=0;
    }
    void finish(){frame.finish();uploaded=false;}
} materialPackets;
struct PacketTextureBindings {
    std::array<GLint,CTexture::mtMaxCombinedShaderTextures> original{};
    std::array<bool,CTexture::mtMaxCombinedShaderTextures> known{};
    GLint active{};
    uint64_t epoch{copvr::materialpacket::arrayCleanupEpoch};
    void bind(const PacketRun& run){
        if(epoch!=copvr::materialpacket::arrayCleanupEpoch){epoch=copvr::materialpacket::arrayCleanupEpoch;known.fill(false);}
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        for(size_t n=0;n<run.textures.size();++n){const auto unit=run.program->bankSamplers[n].second;glActiveTexture(GL_TEXTURE0+unit);
            if(!known[unit]){glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY,&original[unit]);known[unit]=true;}
            glBindTexture(GL_TEXTURE_2D_ARRAY,run.textures[n]->array);
        }
    }
    void restore(const PacketRun& run){for(const auto& sampler:run.program->bankSamplers){glActiveTexture(GL_TEXTURE0+sampler.second);glBindTexture(GL_TEXTURE_2D_ARRAY,original[sampler.second]);}glActiveTexture(active);}
};
