#pragma once
// Included inside the GL renderer namespace. Two persistent quality levels
// share intermediate buffers between eyes, but keep both final colors alive
// until the main stereo pair has consumed them.
struct LensBuffers {
    struct Attachment {
        CRT* original{};
        ref_rt scratch;
        GLuint color{},depth{};
        u32 width{},height{};
        bool output{};
    };
    std::array<Attachment,24> slots{};
    ref_rt output[2];
    unsigned count=0, size=0;
    u32 width=0,height=0;
    float halfWidth=0,halfHeight=0;
    bool active=false;

    void release() {
        restore();
        for(auto& slot:slots) {slot.scratch.destroy(); slot.original=nullptr;}
        for(auto& image:output) image.destroy();
        count=size=0;
    }

    bool prepare(int flags) {
        const auto& targets=copvr::stereotarget::targets;
        const unsigned side=copvr::lensSize(flags);
        if(targets.empty() || Device.dwWidth!=Device.dwHeight || side>=Device.dwWidth ||
           RImplementation.o.msaa || std::strstr(Core.Params,"-copvr_lens_fullres")) return false;
        if(size) return size==side;
        // Validate the complete set before rebinding any live engine targets.
        bool haveColor=false,haveDepth=false;
        for(auto* rt:targets) {
            const std::string_view name=rt->cName.c_str();
            if(name=="$user$bloom1" || name=="$user$bloom2") continue;
            if(!rt->pTexture || !rt->pRT || rt->sampleCount!=1 || count==slots.size()) {
                count=0; return false;
            }
            if(rt->dwWidth!=Device.dwWidth || rt->dwHeight!=Device.dwHeight) {
                if(name=="$user$half_depth" && rt->dwWidth*2==Device.dwWidth &&
                   rt->dwHeight*2==Device.dwHeight) {}
                else {count=0;return false;}
            }
            auto& slot=slots[count++];
            slot.original=rt;
            slot.output=name.substr(0,11)=="$user$base_" && name!="$user$base_depth";
            haveColor|=slot.output;
            haveDepth|=name=="$user$base_depth";
        }
        if(!haveColor || !haveDepth) {count=0;return false;}
        const int mode=side==1024?3:2;
        for(unsigned i=0;i<count;++i) {
            auto& slot=slots[i];
            if(slot.output) continue;
            const unsigned dim=slot.original->dwWidth==Device.dwWidth?side:side/2;
            string64 key;
            xr_sprintf(key,"$user$copvr_lens_%u_%u",side,i);
            slot.scratch.create(key,dim,dim,slot.original->fmt);
            if(!slot.scratch || !slot.scratch->pRT) {release();return false;}
        }
        for(int eye=0;eye<2;++eye) {
            output[eye].create(copvr::lensTexture(mode,eye),side,side,D3DFMT_A8R8G8B8);
            if(!output[eye] || !output[eye]->pRT) {release();return false;}
        }
        size=side;
        Msg("* CoPVR lens buffers: %ux%u stereo direct, %u bindings",side,side,count);
        return true;
    }

    static void setViewExtent(u32 w, u32 h) {
        Device.dwWidth=w; Device.dwHeight=h;
        // Updating GL alone is insufficient: CRender::Render calls rmNormal
        // before phase_scene_prepare, which can also defer the G-buffer bind.
        RImplementation.Target->set_view_extent(RCache,w,h);
        glViewport(0,0,w,h);
    }

    void bind(int eye) {
        width=Device.dwWidth; height=Device.dwHeight;
        halfWidth=Device.fWidth_2; halfHeight=Device.fHeight_2;
        copvr::stereotarget::select(0);
        for(unsigned i=0;i<count;++i) {
            auto& slot=slots[i];
            auto* rt=slot.original;
            auto* buffer=slot.output?output[eye]._get():slot.scratch._get();
            slot.width=rt->dwWidth; slot.height=rt->dwHeight;
            slot.color=rt->pRT; slot.depth=rt->pZRT;
            rt->dwWidth=buffer->dwWidth; rt->dwHeight=buffer->dwHeight;
            rt->pRT=buffer->pRT; rt->pZRT=buffer->pZRT;
            rt->pTexture->surface_set(GL_TEXTURE_2D,rt->pRT);
            rt->pTexture->size_set(rt->dwWidth,rt->dwHeight);
            rt->pTexture->curr_slice=static_cast<int>(rt->pRT);
        }
        setViewExtent(size,size);
        Device.fWidth_2=Device.fHeight_2=size*.5f;
        copvr::stereotarget::lensOverride=active=true;
    }
    void restore() {
        if(!active)return;
        for(unsigned i=0;i<count;++i) {
            auto& slot=slots[i]; auto* rt=slot.original;
            rt->dwWidth=slot.width; rt->dwHeight=slot.height;
            rt->pRT=slot.color; rt->pZRT=slot.depth;
            rt->pTexture->size_set(slot.width,slot.height);
            rt->set_slice_read(0);
        }
        setViewExtent(width,height);
        Device.fWidth_2=halfWidth; Device.fHeight_2=halfHeight;
        copvr::stereotarget::lensOverride=active=false;
    }
};
static LensBuffers copvrLensPool[2];
static LensBuffers* copvrBoundLens=nullptr;
