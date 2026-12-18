// Primary pass only. This object owns producer-side scratch and resources.
// Its private EBOs cannot be seen by the normal scene renderer.
struct SolidDepth {
    using Span=copvr::solid::Span;
    struct Match{dxRender_Visual* visual{};SPass* pass{};float ssa{};unsigned epoch{};};
    std::array<Match,4096> matches{};
    unsigned generation{};
    copvr::solid::Plan plan;
    copvr::solid::Command command{};
    bool faulted{};
    unsigned eligible{},matched{},limited{};
    double ms{};
    std::vector<Span> spans;
    static size_t key(const void* ptr){
        return ((uint64_t(reinterpret_cast<uintptr_t>(ptr)>>4)*0x9e3779b97f4a7c15ull)>>52);
    }
    void reset(){
        if(command.program){
            copvr_gl_submit_invoke([](void*){copvr::solid::worker.release();},nullptr);
            copvr::multiview::uniformLocations.erase(command.program);
            g_uniformShadow.Forget(command.program);glDeleteProgram(command.program);
            command={};
        }
        plan.reset();spans.clear();
    }
    bool ready(){
        if(faulted||copvr::solid::worker.failed.load())return false;
        if(!command.program){
            command.program=copvr::multiview::linkViewProgram(copvr::solid::vs,copvr::solid::fs);
            command.location=command.program?glGetUniformLocation(command.program,"worldClip[0]"):-1;
            if(command.location<0){faulted=true;return false;}
        }
        return true;
    }
    bool accept(const MaterialRun& run)const{
        auto* p=run.pass;
        if(run.index||!p||!p->pp||!p->state||!p->state->state||!p->state->state->solidDepthWriter())return false;
        const auto it=copvr::multiview::programs.find(p->pp->pp);
        return it!=copvr::multiview::programs.end()&&it->second.solidDepth;
    }
    bool collect(dxRender_Visual* v,float ls,float rs,Span& span){
        const auto type=v->getType();
        if(type!=MT_NORMAL&&type!=MT_PROGRESSIVE)return false;
        const auto& sphere=v->vis.sphere;
        const auto& camera=copvr::stereo::cameras[0];
        const float distance=sphere.P.distance_to_sqr(camera.position);
        // Ignore small potential occluders; all ordinary draws still execute.
        if(!std::isfinite(distance)||!std::isfinite(sphere.R)||sphere.R<=0||
            sphere.R*sphere.R<0.0025f*distance)return false;
        auto* m=static_cast<Fvisual*>(v);
        if(!m->rm_geom||!m->p_rm_Vertices||!m->p_rm_Indices||(m->m_fast&&ps_r1_force_geomx))return false;
        u32 first=m->iBase,verts=m->vCount,tris=m->dwPrimitives;
        if(type==MT_PROGRESSIVE){
            const auto* pm=static_cast<FProgressive*>(v);
            const float l=drawLod(ls),r=drawLod(rs);
            u32 a{},b{},rf{},rv{},rt{};
            if(!std::isfinite(l)||!std::isfinite(r)||l<0||r<0||
               !pm->stereo_packet_range(l,first,verts,tris,a)||!pm->stereo_packet_range(r,rf,rv,rt,b)||
               a!=b||first!=rf||verts!=rv||tris!=rt)return false;
        }
        const auto* g=m->rm_geom._get();const auto* indices=m->p_rm_Indices->retained_indices();
        if(!indices||!g->dcl||!g->vb||!g->ib||!tris||verts>m->vCount||IsStreamVertexBuffer(g->vb)||
            uint64_t(first)+uint64_t(tris)*3>m->p_rm_Indices->GetSystemMemoryUsage()/2)return false;
        u32 size{},format{},normalized{},offset{};
        if(!GetPacketVertexAttribute(g->dcl._get(),3,size,format,normalized,offset)||
            size!=3||format!=GL_FLOAT||normalized)return false;
        copvr::solid::Layout layout{g->vb,g->vb_stride,offset};
        if(!copvr::solid::valid(layout,m->vBase,verts,m->p_rm_Vertices->packet_storage_bytes()))return false;
        span={layout,indices+first,m->vBase,verts,tris*3};return true;
    }
    void begin(){
        eligible=matched=limited=0;ms=0;command.frame.count=0;plan.begin();spans.clear();
        if(!++generation){for(auto& x:matches)x.epoch=0;++generation;}
    }
    bool build(GLuint fbo){
        const double start=copvr::profileClockMs();
        // Direct-mapped collisions only drop opportunities. Pointer and pass
        // equality are checked again before the per-eye LOD test.
        for(const auto& run:rightRuns)if(accept(run))for(const auto& x:*run.items){
            auto& match=matches[key(x.pVisual)];
            match={x.pVisual,run.pass,x.ssa,generation};
        }
        unsigned remaining=90000;
        for(const auto& run:leftRuns)if(accept(run))for(const auto& x:*run.items){
            ++eligible;
            auto& match=matches[key(x.pVisual)];
            if(match.epoch!=generation||match.visual!=x.pVisual||match.pass!=run.pass)continue;
            ++matched;match.epoch=0;
            Span s{};
            if(!collect(x.pVisual,x.ssa,match.ssa,s))continue;
            if(s.count>remaining||s.count>copvr::solid::maxIndices||spans.size()>=copvr::solid::maxMeshes){++limited;continue;}
            remaining-=s.count;spans.push_back(s);
        }
        // Stabilize cached EBO contents when head motion changes SSA order.
        std::sort(spans.begin(),spans.end(),[](const auto& a,const auto& b){
            if(a.layout.vb!=b.layout.vb)return a.layout.vb<b.layout.vb;
            if(a.base!=b.base)return a.base<b.base;
            return std::less<const uint16_t*>()(a.data,b.data);
        });
        for(const auto& s:spans)plan.add(s);
        if(!plan.meshes||!ready())return false;
        for(unsigned i=0;i<2;++i){
            const auto& eye=copvr::stereo::cameras[i];
            Fmatrix wv,wvp;wv.mul_43(eye.view,Fidentity);wvp.mul(eye.project,wv);
            std::memcpy(command.frame.wvp[i],&wvp,sizeof(Fmatrix));
            for(float x:command.frame.wvp[i])if(!std::isfinite(x))return false;
        }
        if(!plan.finish(command.frame,[](const auto& payload,unsigned size){
            copvr_gl_submit_command(copvr::solid::update,&payload,size);
        })){faulted=true;return false;}
        command.target=fbo;
        ms=copvr::profileClockMs()-start;
        return command.frame.count!=0;
    }
    void report(bool validation,bool enabled){
        char text[320];
        std::snprintf(text,sizeof text,"frame=%u enabled=%u faulted=%u eligible=%u matched=%u meshes=%u groups=%u triangles=%u cached=%u bytes=%u skipped=%u plan_ms=%.6f",
            Device.dwFrame,unsigned(enabled),unsigned(faulted||copvr::solid::worker.failed.load()),eligible,matched,
            plan.meshes,command.frame.count,plan.triangles,plan.hits,plan.bytes,limited+plan.skipped,ms);
        copvr::profileEvent(validation?"validation":"optimization",validation?"solid_depth_active":"solid_depth_submission",text);
    }
};
SolidDepth solidDepth;
