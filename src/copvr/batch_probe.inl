// Diagnostic-only GL owner trace. No timers on OVR multiview. Record the
// actual driver order, including draw callbacks emitted by the renderer.
#ifndef COPVR_GL_SUBMIT_TEST
namespace traceGL {
static FILE* file{};
static bool capturing{};
static unsigned depth{},serial{},fbo{},program{},unit{};
static bool dirty{};
static void event(const char* type,unsigned a=0,unsigned b=0,unsigned c=0,const char* label=""){
    std::fprintf(file,"%u,%u,%u,%s,%u,%u,%u,%u,%u,%s\n",
        currentFrame,currentEye,++serial,type,fbo,program,a,b,c,label);
}
static void attachments(){
    if(!dirty)return;
    dirty=false;
    if(!fbo)return;
    for(GLenum point:{GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,GL_COLOR_ATTACHMENT2,
                       GL_COLOR_ATTACHMENT3,GL_DEPTH_ATTACHMENT,GL_STENCIL_ATTACHMENT}){
        GLint type{},name{};
        native_glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,point,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE,&type);
        if(type==GL_NONE)continue;
        native_glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER,point,GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME,&name);
        event("attachment",point,type,name);
    }
}
static void draw(unsigned n,unsigned instances=1){
    attachments();event("draw",n,instances);
}
struct Label{char name[96];bool open;};
static void stage(const char* name,int open){
    if(!recording()||std::this_thread::get_id()!=producer||!capturing)return;
    Label label{};std::snprintf(label.name,sizeof label.name,"%s",name);label.open=open!=0;
    emit(label,[](const void* ptr){
        const auto& l=*static_cast<const Label*>(ptr);
        if(l.open){
            event("begin",++depth,0,0,l.name);
            if(native_glPushDebugGroup&&native_glPopDebugGroup&&depth<=16)
                native_glPushDebugGroup(GL_DEBUG_SOURCE_APPLICATION,1,-1,l.name);
        }else if(depth){
            if(native_glPushDebugGroup&&native_glPopDebugGroup&&depth<=16)native_glPopDebugGroup();
            event("end",depth--,0,0,l.name);
        }
    });
}
// Installed only during a sampled eye, before the first packet. Restore on
// the worker after draining it, before the main thread regains the context.
static void redirect(bool on){
#include "batch_probe_hooks.inc"
}
static void begin(){
    if(mode!=Mode::probe||!currentFrame||currentFrame%600||!profileDetailedFrame(currentFrame))return;
    if(!file){
        const char* dir=std::getenv("COPVR_PROFILE_DIR");
        if(!dir)return;
        file=std::fopen((std::string(dir)+"/driver.csv").c_str(),"wb");
        if(!file)return;
        std::setvbuf(file,nullptr,_IOFBF,256*1024);
        std::fputs("frame,eye,serial,event,fbo,program,a,b,c,label\n",file);
    }
    GLint n{};
    native_glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&n);fbo=n;
    native_glGetIntegerv(GL_CURRENT_PROGRAM,&n);program=n;
    native_glGetIntegerv(GL_ACTIVE_TEXTURE,&n);unit=n-GL_TEXTURE0;
    dirty=true;serial=depth=0;
    redirect(true);capturing=true;event("start");
}
static void end(){
    if(!capturing)return;
    event("finish",depth);
    while(depth){
        if(native_glPushDebugGroup&&native_glPopDebugGroup&&depth<=16)native_glPopDebugGroup();
        --depth;
    }
    redirect(false);capturing=false;
    std::fflush(file);
}
}
#endif
