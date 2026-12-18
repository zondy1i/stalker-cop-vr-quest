#pragma once
// Included in the renderer's private namespace after native_primary_resources
// at file scope, and after the original leaf/LOD helpers and queues.
class NativePrimarySystem {
    using Geometry=copvr::nativeprimary::Geometry;
    using Entry=copvr::nativeprimary::Entry;
    struct MetadataKey {const SGeometry* geometry{};GLuint program{};
        bool operator==(const MetadataKey& b)const{return geometry==b.geometry&&program==b.program;}};
    struct MetadataHash {size_t operator()(const MetadataKey& k)const{return (reinterpret_cast<uintptr_t>(k.geometry)>>4)^size_t(k.program)*size_t(0x9e3779b1);}};
    std::unordered_map<MetadataKey,Entry*,MetadataHash> metadata;
    copvr::nativeprimary::Cache cache;
    copvr::nativeprimary::Packet packet;
    float views[2][16]{};
    u32 frame_{};uint64_t generation_{1};
    Entry* geometry(IRender_Mesh& mesh,const copvr::multiview::ViewProgram& program){
        if(!mesh.rm_geom)return nullptr;auto* geometry=mesh.rm_geom._get();
        const MetadataKey key{geometry,program.object};const auto found=metadata.find(key);
        if(found!=metadata.end()){found->second->frame=frame_;++counters.metadataHits;return found->second;}
        if(metadata.size()>=copvr::nativeprimary::Cache::maximumEntries)return nullptr;
        if(!geometry->dcl||!geometry->vb||!geometry->ib||!geometry->vb_stride||
            GetDeclVertexSize(geometry->dcl->dcl_code.data(),0)!=geometry->vb_stride||
            program.nativeAttributes.empty()||program.nativeAttributes.size()>16||IsStreamVertexBuffer(geometry->vb))return nullptr;
        Geometry source;source.vertices=geometry->vb;source.indices=geometry->ib;source.generation=generation_;source.layout.stride=geometry->vb_stride;
        for(const auto& item:program.nativeAttributes){auto& a=source.layout.attributes[source.layout.count];u32 components{},type{},normalized{},offset{};
            if(item.second<0||!GetPacketVertexAttribute(geometry->dcl._get(),u32(item.second),components,type,normalized,offset))return nullptr;
            a={GLuint(item.second),GLint(components),GLenum(type),GLboolean(normalized),offset};++source.layout.count;}
        auto* entry=cache.request(source,frame_);if(entry)metadata.emplace(key,entry);return entry;
    }
public:
    struct Record {copvr::nativeprimary::Draw draw;Entry* entry{};dxRender_Visual* visual{};u32 vertices{},primitives{},selected{},eye{},mask{};bool stateful{},tree{};};
    struct Step {size_t first{},count{};bool valid{};};
    std::vector<Record> records;std::vector<Step> steps;
    struct Counters {uint64_t groups{},draws{},trees{},normal{},progressive{},fallback{},chunks{},bytes{},metadataHits{};double prepareMs{},serviceMs{},submitMs{};unsigned built{};} counters;
    bool faulted{};
    void reset(){cache.reset();metadata.clear();records.clear();steps.clear();counters={};faulted=false;++generation_;}
    void begin(u32 frame,const copvr::stereo::Camera (&cameras)[2]){
        frame_=frame;counters={};records.clear();steps.assign(materialPlan.size(),{});cache.beginFrame(frame);
#ifdef XR_PLATFORM_ANDROID
        cache.setPrivateDeleter(copvr_gl_submit_delete_private_vertex_arrays);
#endif
        for(unsigned eye=0;eye<2;++eye)std::memcpy(views[eye],&cameras[eye].view,sizeof views[eye]);
    }
    bool prepare(size_t step,const mapNormalItems& left,const mapNormalItems& right,const copvr::multiview::ViewProgram& program){
        if(faulted||step>=steps.size()||!program.nativeReady||!program.object||!HW.BaseVertexDrawSupported||!glDrawElementsBaseVertex||leafPlan.empty())return false;
        const double start=copvr::profileClockMs();const size_t first=records.size();
        const auto fail=[&](){records.resize(first);counters.prepareMs+=copvr::profileClockMs()-start;return false;};
        if(leafPlan.size()>65536-records.size())return fail();
        for(const auto& leaf:leafPlan){
            const unsigned mask=(leaf.left!=copvr::MaterialStereoStep::missing?1u:0u)|(leaf.right!=copvr::MaterialStereoStep::missing?2u:0u),eye=(mask&1)?0u:1u;
            const auto& item=eye?right[leaf.right]:left[leaf.left];auto* visual=item.pVisual;const auto type=visual->getType();const float lod=drawLod(item.ssa);
            if(!std::isfinite(lod)||(program.tree?(type!=MT_TREE_ST&&type!=MT_TREE_PM):(type!=MT_NORMAL&&type!=MT_PROGRESSIVE)))return fail();
            IRender_Mesh* mesh{};Record record;record.visual=visual;record.eye=eye;record.mask=mask;record.tree=program.tree;record.stateful=type==MT_PROGRESSIVE||type==MT_TREE_PM;
            if(program.tree){auto* tree=static_cast<FTreeVisual*>(visual);mesh=tree;
                tree->stereo_native_record(record.draw.world,record.draw.scale,record.draw.bias,record.draw.sun);
            }else{auto* normal=static_cast<Fvisual*>(visual);mesh=normal;if(type==MT_NORMAL&&normal->m_fast&&ps_r1_force_geomx)mesh=normal->m_fast;}
            record.draw.first=mesh->iBase;record.vertices=mesh->vCount;record.primitives=mesh->dwPrimitives;record.draw.baseVertex=mesh->vBase;
            if(type==MT_TREE_PM&&!static_cast<FTreeVisual_PM*>(visual)->stereo_stream_range(lod,record.draw.first,record.vertices,record.primitives,record.selected))return fail();
            if(type==MT_PROGRESSIVE&&!static_cast<FProgressive*>(visual)->stereo_packet_range(lod,record.draw.first,record.vertices,record.primitives,record.selected))return fail();
            if(!record.vertices||!record.primitives||record.primitives>unsigned(std::numeric_limits<GLsizei>::max()/3)||record.draw.baseVertex>unsigned(std::numeric_limits<GLint>::max()))return fail();
            if(record.draw.first>std::numeric_limits<u32>::max()/2||record.draw.first>std::numeric_limits<u32>::max()-record.primitives*3)return fail();
            for(float f:record.draw.world)if(program.tree&&!std::isfinite(f))return fail();
            for(float f:record.draw.scale)if(program.tree&&!std::isfinite(f))return fail();
            for(float f:record.draw.bias)if(program.tree&&!std::isfinite(f))return fail();
            for(float f:record.draw.sun)if(program.tree&&!std::isfinite(f))return fail();
            record.entry=geometry(*mesh,program);if(!record.entry||record.entry->failed)return fail();
            record.draw.mask=mask;record.draw.tree=unsigned(program.tree);record.draw.count=record.primitives*3;records.push_back(record);
        }
        steps[step]={first,records.size()-first,true};counters.prepareMs+=copvr::profileClockMs()-start;return true;
    }
    void service(){
        // Never synchronize a warm frame. Prepare new VAOs after the original
        // fallback draws so the next frame can submit them asynchronously.
        if(!cache.pending())return;
        const double start=copvr::profileClockMs();const auto execute=+[](void* data){auto& self=*static_cast<NativePrimarySystem*>(data);self.counters.built=self.cache.service(32);};
#ifdef XR_PLATFORM_ANDROID
        copvr_gl_submit_invoke(execute,this);
#else
        execute(this);
#endif
        counters.serviceMs+=copvr::profileClockMs()-start;
    }
    bool ready(size_t step)const{if(faulted||step>=steps.size()||!steps[step].valid||!steps[step].count)return false;
        const auto& s=steps[step];for(size_t n=s.first;n<s.first+s.count;++n)if(!records[n].entry||!records[n].entry->vao||records[n].entry->failed)return false;return true;}
    dxRender_Visual* firstVisual(size_t step)const{return step<steps.size()&&steps[step].valid&&steps[step].count?records[steps[step].first].visual:nullptr;}
    bool submit(size_t step,CBackend& backend,copvr::multiview::ViewProgram& program){
        if(!ready(step)){++counters.fallback;return false;}
        const double start=copvr::profileClockMs();const auto& s=steps[step];
        // Keep frame invariant handlers on their original producer. This base
        // call has no draw callback; its first object values are overwritten.
        if(program.tree)static_cast<FTreeVisual*>(records[s.first].visual)->FTreeVisual::Render(backend,0.f,false);
        backend.FlushNativePrimaryConstants();
        copvr::nativeprimary::Header header;header.previousVAO=g_boundVertexArray;header.program=program.object;header.maskLocation=program.maskLocation;
        header.previousMask=program.lastMask;header.locations=program.nativeLocations;header.separate=GLAD_GL_ARB_separate_shader_objects?1u:0u;header.baseVertexSupported=1;
        std::memcpy(header.view,views,sizeof views);
        // Call the ORIGINAL compiled scalar helper on the worker. Only local
        // Fmatrix objects are touched; no Device/backend/shadow state is read.
        header.mul43=+[](float* out,const float* a,const float* b){Fmatrix left,right,result;std::memcpy(&left,a,sizeof left);std::memcpy(&right,b,sizeof right);result.mul_43(left,right);std::memcpy(out,&result,sizeof result);};
        const size_t limit=s.first+s.count;
        for(size_t begin=s.first;begin<limit;){const unsigned count=unsigned(std::min<size_t>(copvr::nativeprimary::maximumDraws,limit-begin));
            packet.header=header;packet.header.count=count;
            for(unsigned n=0;n<count;++n){const auto& r=records[begin+n];packet.draws[n]=r.draw;packet.draws[n].vao=r.entry->vao;}
            const unsigned bytes=unsigned(copvr::nativeprimary::packetBytes(count));
#ifdef XR_PLATFORM_ANDROID
            copvr_gl_submit_command(copvr::nativeprimary::execute,&packet,bytes);
#else
            copvr::nativeprimary::execute(&packet);
#endif
            header.previousMask=int(records[begin+count-1].mask);++counters.chunks;counters.bytes+=bytes;begin+=count;
        }
        // Only the producer owns these shadows. All future ordinary setters
        // must upload object values even when their old CPU shadow matched.
        if(program.tree){const auto& l=program.nativeLocations;for(GLint location:{l.world,l.view[0],l.view[1],l.scale,l.bias,l.sun})g_uniformShadow.Invalidate(program.object,location);}
        program.lastMask=header.previousMask;
        for(size_t n=s.first;n<limit;++n){const auto& r=records[n];++backend.stat.render.calls;backend.stat.render.verts+=r.vertices;backend.stat.render.polys+=r.primitives;
            if(r.tree){backend.stat.r.s_flora.add(r.vertices);++counters.trees;}else{backend.stat.r.s_static.add(r.vertices);++counters.normal;}
            if(r.stateful){if(r.tree)static_cast<FTreeVisual_PM*>(r.visual)->restore_stereo_lod_state(r.selected);else static_cast<FProgressive*>(r.visual)->restore_stereo_lod_state(r.selected);
                const LodState state{r.visual,r.selected};(r.eye?rightLods:leftLods).push_back(state);if(r.mask==3)rightLods.push_back(state);++counters.progressive;}
        }
        ++counters.groups;counters.draws+=s.count;counters.submitMs+=copvr::profileClockMs()-start;return true;
    }
    void end(){if(!copvr::profileDetailedFrame(frame_))return;char text[1024];const auto& c=cache.counters;
        std::snprintf(text,sizeof text,"frame=%u groups=%llu draws=%llu trees=%llu normal=%llu progressive=%llu fallbacks=%llu chunks=%llu bytes=%llu metadata_hits=%llu prepare_ms=%.6f service_ms=%.6f submit_ms=%.6f built=%u cache_entries=%zu cache_hits=%llu cache_misses=%llu refused=%llu failed=%llu error=%u",frame_,
            static_cast<unsigned long long>(counters.groups),static_cast<unsigned long long>(counters.draws),static_cast<unsigned long long>(counters.trees),static_cast<unsigned long long>(counters.normal),static_cast<unsigned long long>(counters.progressive),static_cast<unsigned long long>(counters.fallback),static_cast<unsigned long long>(counters.chunks),static_cast<unsigned long long>(counters.bytes),static_cast<unsigned long long>(counters.metadataHits),counters.prepareMs,counters.serviceMs,counters.submitMs,counters.built,cache.size(),static_cast<unsigned long long>(c.hits),static_cast<unsigned long long>(c.misses),static_cast<unsigned long long>(c.refused),static_cast<unsigned long long>(c.failed),unsigned(c.lastError));
        copvr::profileEvent("optimization","native_primary",text);}
} nativePrimary;
