// Included in glsubmit after the dispatch functions. Only the producer mutates
// trial data. Diagnostic readbacks run on the context owner with producer paused.
#ifndef COPVR_GL_SUBMIT_TEST
extern "C" void copvr_texture_copy_source(unsigned,unsigned*,unsigned*,unsigned*);
using copvr::batch::Mode;
static Mode mode{};
static bool trialOn{},failed{},deferred{},checking{},validated{};
static unsigned processed{},leftStorage{};
static std::vector<unsigned char> originalLeft;
static void selectTrial(unsigned frame){
    static const batch::Options options(Core.Params);
    mode=options.mode;
    if(mode==Mode::none)return;
    measureSync=mode==Mode::probe && frame%8==0;
    checking=validated=deferred=false;
    processed=0;
    trialOn=!failed&&mode!=Mode::probe;
    if(options.ab){
        static PerfABBlocks blocks;
        if(blocks.update(profileClockMs()/2.)){
            char msg[160];
            std::snprintf(msg,sizeof msg,"frame=%u block=%llu control=%u block_ms=16000",frame,
                static_cast<unsigned long long>(blocks.block()),unsigned(blocks.control()));
            profileEvent("optimization","batch_ab_block",msg);
        }
        trialOn=trialOn&&!blocks.control();
    }
    queueInvalidate=trialOn&&mode==Mode::discard;
    invalidations=0;
}
static bool readLayer(unsigned storage,unsigned layer,std::vector<unsigned char>& bytes){
    const auto w=Device.dwWidth,h=Device.dwHeight;
    if(!storage||!w||!h||w>4096||h>4096||glGetError()!=GL_NO_ERROR)return false;
    GLint read{},pbo{},pack{},row{},skipX{},skipY{};
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&pbo);
    glGetIntegerv(GL_PACK_ALIGNMENT,&pack);glGetIntegerv(GL_PACK_ROW_LENGTH,&row);
    glGetIntegerv(GL_PACK_SKIP_PIXELS,&skipX);glGetIntegerv(GL_PACK_SKIP_ROWS,&skipY);
    GLuint fbo{};
    glGenFramebuffers(1,&fbo);
    if(!fbo)return false;
    glBindFramebuffer(GL_READ_FRAMEBUFFER,fbo);
    glFramebufferTextureLayer(GL_READ_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,storage,0,layer);
    const bool ready=glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
    if(ready){
        glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        glPixelStorei(GL_PACK_ALIGNMENT,1);glPixelStorei(GL_PACK_ROW_LENGTH,0);
        glPixelStorei(GL_PACK_SKIP_PIXELS,0);glPixelStorei(GL_PACK_SKIP_ROWS,0);
        bytes.resize(size_t(w)*h*4);
        glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,bytes.data());
        glPixelStorei(GL_PACK_ALIGNMENT,pack);glPixelStorei(GL_PACK_ROW_LENGTH,row);
        glPixelStorei(GL_PACK_SKIP_PIXELS,skipX);glPixelStorei(GL_PACK_SKIP_ROWS,skipY);
        glBindBuffer(GL_PIXEL_PACK_BUFFER,pbo);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER,read);
    glDeleteFramebuffers(1,&fbo);
    return ready&&glGetError()==GL_NO_ERROR;
}
static bool resolve(void* texture,unsigned eye,unsigned& storage){
    unsigned target{},layer{};
    if(!texture)return false;
    copvr_texture_copy_source(unsigned(reinterpret_cast<uintptr_t>(texture)),&storage,&target,&layer);
    return storage&&target==GL_TEXTURE_2D_ARRAY&&layer==eye;
}
static bool betweenEyes(void* texture,bool eligible){
    if(mode==Mode::none||mode==Mode::probe||!trialOn)return false;
    const bool layered=resolve(texture,0,leftStorage);
    const bool keep=batch::canDefer(mode==Mode::pair&&eligible,
        copvr_gl_submit_virtual_context()!=0,foreignCaller.load(),layered,0,leftStorage);
    if(checking){
        originalLeft.clear();
        copvr_gl_submit_invoke(+[](void*){
            if(!readLayer(leftStorage,0,originalLeft))originalLeft.clear();
        },nullptr);
        if(!layered||originalLeft.empty()){failed=true;return false;}
    }
    if(!keep)return false;
    // No sync at this point on timing runs. The two eyes share the command
    // stream and worker CPU total is accounted on the second row of the pair.
    queue->flush();
    deferred=true;
    return true;
}
static void finishTrial(void* texture){
    if(mode==Mode::none||mode==Mode::probe)return;
    if(mode==Mode::discard)processed=invalidations;
    else processed=unsigned(deferred);
    if(checking){
        std::vector<unsigned char> after,right;
        unsigned storage{};
        const bool ok=validated&&!failed&&!originalLeft.empty()&&resolve(texture,1,storage)&&
            readLayer(leftStorage,0,after)&&readLayer(storage,1,right)&&
            originalLeft.size()==after.size()&&after.size()==right.size();
        size_t changed=0,stereo=0;
        if(ok)for(size_t i=0;i<after.size();++i){
            changed+=originalLeft[i]!=after[i];stereo+=after[i]!=right[i];
        }
        failed=failed||!ok||changed||!stereo||!processed;
        char msg[220];
        std::snprintf(msg,sizeof msg,"frame=%u processed=%u valid=%u bytes=%zu changed=%zu stereo=%zu",
            currentFrame,processed,unsigned(!failed),after.size(),changed,stereo);
        profileEvent("validation","batch_layers",msg);
        originalLeft.clear();
    }
    if(failed)profileEvent("validation","batch_disabled","layer or primary validation failed");
    if(profileDetailedFrame(currentFrame)){
        char msg[160];
        std::snprintf(msg,sizeof msg,"frame=%u enabled=%u faulted=%u draws=%u mode=%u",
            currentFrame,unsigned(trialOn),unsigned(failed),processed,unsigned(mode));
        profileEvent("optimization","batch_submission",msg);
    }
    queueInvalidate=false;
}
#endif
