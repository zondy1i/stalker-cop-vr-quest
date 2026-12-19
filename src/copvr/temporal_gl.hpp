#pragma once
#include <string>
#include <stdexcept>
#include <optional>
#include "temporal_frame.hpp"
#include "temporal_shaders.hpp"
#include "sealed_xr.hpp"
#if defined(__ANDROID__)
#include "r8.hpp"
#endif

namespace copvr::temporal {
// Called only with the engine's EGL context, outside recorded renderer calls.
// Keep the driver's state identical to what the engine cache expects.
struct State {
    GLint program,draw,read,viewport[4],vao,vbo,active,depthFn;
    GLfloat depthRange[2];
    GLboolean mask[4],writeZ;
    static constexpr GLenum caps[]={GL_SCISSOR_TEST,GL_BLEND,GL_CULL_FACE,GL_STENCIL_TEST,GL_DEPTH_TEST,
        GL_POLYGON_OFFSET_FILL,GL_SAMPLE_ALPHA_TO_COVERAGE,GL_RASTERIZER_DISCARD,GL_DITHER};
    GLboolean enabled[sizeof(caps)/sizeof(caps[0])];
    GLint array[4],plain[4],sampler[4];
    State(){
        glGetIntegerv(GL_CURRENT_PROGRAM,&program);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);
        glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao);
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&vbo);
        glGetIntegerv(GL_DEPTH_FUNC,&depthFn);
        glGetFloatv(GL_DEPTH_RANGE,depthRange);
        glDepthRangef(0.f,1.f);
        glGetIntegerv(GL_VIEWPORT,viewport);
        glGetBooleanv(GL_COLOR_WRITEMASK,mask);
        glGetBooleanv(GL_DEPTH_WRITEMASK,&writeZ);
        glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
        for(unsigned i=0;i<4;i++){
            glActiveTexture(GL_TEXTURE0+i);
            glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY,array+i);
            glGetIntegerv(GL_TEXTURE_BINDING_2D,plain+i);
            glGetIntegerv(GL_SAMPLER_BINDING,sampler+i);
        }
        for(unsigned i=0;i<sizeof(enabled)/sizeof(enabled[0]);i++){
            enabled[i]=glIsEnabled(caps[i]);if(enabled[i])glDisable(caps[i]);
        }
        glColorMask(1,1,1,1);glDepthMask(1);
    }
    ~State(){
        glUseProgram(program);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,draw);
        glBindFramebuffer(GL_READ_FRAMEBUFFER,read);
        glBindVertexArray(vao);glBindBuffer(GL_ARRAY_BUFFER,vbo);
        glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
        glDepthRangef(depthRange[0],depthRange[1]);glDepthFunc(depthFn);glDepthMask(writeZ);glColorMask(mask[0],mask[1],mask[2],mask[3]);
        for(unsigned i=0;i<sizeof(enabled)/sizeof(enabled[0]);i++){
            if(enabled[i]) glEnable(caps[i]); else glDisable(caps[i]);
        }
        for(unsigned i=0;i<4;i++){
            glActiveTexture(GL_TEXTURE0+i);
            glBindSampler(i,sampler[i]);
            glBindTexture(GL_TEXTURE_2D_ARRAY,array[i]);glBindTexture(GL_TEXTURE_2D,plain[i]);
        }
        glActiveTexture(active);
    }
};

inline GLuint compile(GLenum stage,const char* src){
    auto shader=glCreateShader(stage);
    glShaderSource(shader,1,&src,nullptr);glCompileShader(shader);
    GLint ok=0;glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
    if(!ok){
        char err[1024]{};glGetShaderInfoLog(shader,sizeof err,nullptr,err);glDeleteShader(shader);
        throw std::runtime_error(std::string("temporal shader: ")+err);
    }
    return shader;
}

struct Program {
    GLuint id{};
    GLint lens,view,invView,planes,jitter,eye,previous,oldLens,oldPlanes,valid,hardwareDepth,invMotionSize,hasObjects,eyeToOld;
    void create(const char* vs,const std::string& fs) {
        id=glCreateProgram();
        auto attach=[&](GLenum type,const char* src){
            GLuint s=compile(type,src);glAttachShader(id,s);glDeleteShader(s);
        };
        attach(GL_VERTEX_SHADER,vs); attach(GL_FRAGMENT_SHADER,fs.c_str());
        glLinkProgram(id);
        GLint ok=0;glGetProgramiv(id,GL_LINK_STATUS,&ok);
        if(!ok){
            char err[1024]{};glGetProgramInfoLog(id,sizeof err,nullptr,err);
            throw std::runtime_error(std::string("temporal link: ")+err);
        }
        glUseProgram(id);
        auto loc=[&](const char* n){return glGetUniformLocation(id,n);};
        glUniform1i(loc("colorTex"),0);glUniform1i(loc("posTex"),1);
        glUniform1i(loc("objects"),2);glUniform1i(loc("history"),3);
        invMotionSize=loc("invMotionSize");hasObjects=loc("hasObjects");eyeToOld=loc("eyeToOld");
        lens=loc("lens");view=loc("view");invView=loc("invView");planes=loc("planes");
        jitter=loc("jitter");eye=loc("eye");previous=loc("previous");oldLens=loc("oldLens");
        oldPlanes=loc("oldPlanes");valid=loc("valid");hardwareDepth=loc("hardwareDepth");
    }
    void use(const Frame& f,const Frame& prev,int i)const{
        auto& cam=f.camera[i];auto& old=prev.camera[i];
        glUseProgram(id);
        glUniform4fv(lens,1,cam.lens);glUniformMatrix4fv(view,1,GL_FALSE,cam.view);
        glUniformMatrix4fv(invView,1,GL_FALSE,cam.inverse);
        glUniform2f(planes,f.n,f.f);glUniform2f(jitter,.5f*f.jitter[0],.5f*f.jitter[1]);
        glUniform1i(eye,i);glUniformMatrix4fv(previous,1,GL_FALSE,old.view);
        if(eyeToOld>=0)glUniformMatrix4fv(eyeToOld,1,GL_FALSE,cam.toPrevious(old).data());
        glUniform4fv(oldLens,1,old.lens);glUniform2f(oldPlanes,prev.n,prev.f);
        glUniform1i(valid,int(f.continuous));glUniform1i(hardwareDepth,int(f.hardwareDepth));
    }
};

// MV and depth chains need not issue matching indices.
struct Lease {
    Eye& target;
    PFN_xrReleaseSwapchainImage release;
    uint32_t index{};
    bool held{};
    Lease(Host& h,Eye& e):target(e),release(h.fn<PFN_xrReleaseSwapchainImage>("xrReleaseSwapchainImage")){
        auto wait=h.fn<PFN_xrWaitSwapchainImage>("xrWaitSwapchainImage");
        XrSwapchainImageAcquireInfo a{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        xr(h.fn<PFN_xrAcquireSwapchainImage>("xrAcquireSwapchainImage")(e.swapchain,&a,&index),"MV acquire");
        XrSwapchainImageWaitInfo w{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        w.timeout=XR_INFINITE_DURATION;
        XrResult status;
        do{status=wait(e.swapchain,&w);}while(status==XR_TIMEOUT_EXPIRED);
        xr(status,"MV wait");held=true;
    }
    GLuint name()const{
        if(index>=target.images.size() || !target.images[index].image) throw std::runtime_error("invalid AppSW image");
        return target.images[index].image;
    }
    XrResult close(){
        held=false;XrSwapchainImageReleaseInfo r{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        return release(target.swapchain,&r);
    }
    ~Lease(){if(held)close();}
};

inline void checkGL(const char* op){
    if(auto error=glGetError()) {
        while(glGetError()!=GL_NO_ERROR){}
        throw std::runtime_error(std::string(op)+" GL error "+std::to_string(error));
    }
}

struct Pipeline {
    Frame last;
    bool valid{},disabled{},ready{},fused{},direct{},srgb{};
    unsigned delivered{};
    unsigned submissions{},phase{},done{},warped{},resolved{},ping{},mw{},mh{},outW{},outH{};
    unsigned incomplete{},skipped{};
    GLuint fbo{},vao{},vbo{},sampler[2]{},history[4]{},objects{},matchDepth{};
    Program box,taa,warp,surface,grass,cameraResolve;
    Program referenceTaa,referenceCamera;
    unsigned cameraMask{};
    GLuint grassVao{},grassBuffer{};
    GLint wave{},oldWave{},directions{},quant{};
    GLuint surfaceVao{},strapBuffer{};
    GLint model{},oldModel{},unitScale{},strap{};
    std::vector<StrapVertex> webbing;
    std::vector<SkinDraw> skinDraws;
    std::vector<MeshDraw> pairedMeshes;
    unsigned strapPoints{},wristPoints{},meshDraws{};
    std::vector<Instance> boxes;
    void shutdown(){
        glDeleteTextures(4,history);glDeleteTextures(1,&objects);glDeleteTextures(1,&matchDepth);
        glDeleteSamplers(2,sampler);glDeleteFramebuffers(1,&fbo);
        glDeleteVertexArrays(1,&vao);glDeleteBuffers(1,&vbo);
        glDeleteVertexArrays(1,&surfaceVao);glDeleteBuffers(1,&strapBuffer);
        glDeleteVertexArrays(1,&grassVao);glDeleteBuffers(1,&grassBuffer);
        for(auto id:{box.id,taa.id,cameraResolve.id,referenceTaa.id,referenceCamera.id,warp.id,surface.id,grass.id})
            if(id)glDeleteProgram(id);
        *this=Pipeline{};
    }
    void start(){
        pairedMeshes.clear();
        done=warped=resolved=delivered=cameraMask=0;
    }
    void commit(Frame& f,bool submitted) {
        // A missing eye can occur during a scene change. Invalidate this
        // history only; permanent disable is reserved for actual GL errors.
        if(submitted && f.active && !disabled && (f.sources!=3 || done!=3 || f.cameras!=3))
            ++incomplete;
        valid=submitted && !disabled && f.active && done==3 && f.sources==3 && f.cameras==3 &&
            (!f.taa || resolved==3);
        if(valid){
            if(f.taa) ping^=1;
            phase=f.continuous?(phase+1)%4:0;
            std::swap(last,f);
        }
    }
    void target(GLuint color,GLuint depth,int width,int height){
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fbo);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,color,0);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,depth,0);
        if(glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)
            throw std::runtime_error("incomplete temporal FBO");
        glViewport(0,0,width,height);
    }
    // X-Ray already produces display-encoded RGB. A second output must
    // preserve these bytes in an sRGB swapchain, including on dark edges.
    static constexpr GLenum srgbWrite=0x8DB9; // GL_FRAMEBUFFER_SRGB_EXT
    static bool controlsSRGB(){
        GLint count=0;
        glGetIntegerv(GL_NUM_EXTENSIONS,&count);
        for(GLint i=0;i<count;++i){
            auto ext=reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS,i));
            if(ext && std::strcmp(ext,"GL_EXT_sRGB_write_control")==0)return true;
        }
        return false;
    }
    void initResolve(Host& h){
        const auto format=h.eyes[0].format;
        srgb=format==GL_SRGB8_ALPHA8;
        fused=h.temporalMode==4;
        bool nativeResolve=fused && !h.warpReady && outW==h.inputWidth && outH==h.inputHeight;
        bool reference=false,compare=false;
#if defined(__ANDROID__)
        reference=r8::mode()==r8::Mode::off;
        compare=r8::comparing();
#endif
        direct=fused && format==h.eyes[1].format &&
            !h.eyes[0].images.empty() && !h.eyes[1].images.empty() &&
            (format==GL_RGBA8 || (srgb && controlsSRGB()));
        for(;;){
            try{
                std::string source=std::string(common)+reprojection;
                if(h.temporalMode>=3)source+="\n#define COPVR_STABLE\n";
                if(fused)source+="\n#define COPVR_FUSED\n";
                if(nativeResolve)source+="\n#define COPVR_NATIVE_RESOLVE\n";
                if(direct)source+="\n#define COPVR_DUAL_COLOR\n";
                if(nativeResolve && reference)source+="\n#define COPVR_REFERENCE_SEARCH\n";
                taa.create(fullscreen,source+taaFragment);
                // Keep the universal program for object motion, resets and
                // position buffers. Build both programs during initialization.
                if(nativeResolve){
                    // Compile the old search only for the isolated A/B test.
                    // No program construction or relinking on a block boundary.
                    if(compare && !reference){
                        std::string base=source+"\n#define COPVR_REFERENCE_SEARCH\n";
                        referenceTaa.create(fullscreen,base+taaFragment);
                        base.insert(base.find('\n')+1,"#define COPVR_CAMERA_ONLY\n");
                        referenceCamera.create(fullscreen,base+taaFragment);
                    }
                    try{
                        source.insert(source.find('\n')+1,"#define COPVR_CAMERA_ONLY\n");
                        cameraResolve.create(fullscreen,source+taaFragment);
                    }catch(const std::runtime_error& error){
                        if(cameraResolve.id)glDeleteProgram(cameraResolve.id);
                        cameraResolve.id=0;
                        xrLog(std::string("Optional camera resolve unavailable: ")+error.what());
                    }
                }
                return;
            }catch(const std::runtime_error& error){
                if(!fused)throw;
                for(auto* pr:{&taa,&referenceTaa,&referenceCamera}){
                    if(pr->id)glDeleteProgram(pr->id);
                    pr->id=0;
                }
                if(nativeResolve && !reference){
                    xrLog(std::string("Retrying native AA with original search: ")+error.what());
                    reference=true;
                    continue;
                }
                if(nativeResolve)nativeResolve=false;
                else if(direct)direct=false;
                else fused=false;
                xrLog(std::string("Retrying AA without optional path: ")+error.what());
            }
        }
    }
    void init(Host& h){
        mw=h.warpReady?h.motion[0].width:(h.inputWidth+2)/3;
        mh=h.warpReady?h.motion[0].height:(h.inputHeight+2)/3;
        outW=h.eyes[0].width;outH=h.eyes[0].height;
        if(outW!=h.eyes[1].width || outH!=h.eyes[1].height || outW<h.inputWidth || outH<h.inputHeight)
            throw std::runtime_error("unexpected eye dimensions");
        glGenFramebuffers(1,&fbo);
        glGenVertexArrays(1,&vao);glBindVertexArray(vao);
        glGenBuffers(1,&vbo);glBindBuffer(GL_ARRAY_BUFFER,vbo);
        for(int i=0;i<7;++i){
            glEnableVertexAttribArray(i);
            glVertexAttribPointer(i,4,GL_FLOAT,GL_FALSE,sizeof(Instance),reinterpret_cast<void*>(uintptr_t(i*16)));
            glVertexAttribDivisor(i,1);
        }
        glGenSamplers(2,sampler);
        for(int i=0;i<2;++i){
            glSamplerParameteri(sampler[i],GL_TEXTURE_MIN_FILTER,i?GL_LINEAR:GL_NEAREST);
            glSamplerParameteri(sampler[i],GL_TEXTURE_MAG_FILTER,i?GL_LINEAR:GL_NEAREST);
            glSamplerParameteri(sampler[i],GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glSamplerParameteri(sampler[i],GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        }
        auto allocate=[](GLuint& tex,GLenum format,unsigned w,unsigned height){
            glGenTextures(1,&tex);glBindTexture(GL_TEXTURE_2D,tex);
            glTexStorage2D(GL_TEXTURE_2D,1,format,w,height);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        };
        allocate(objects,GL_RGBA16F,mw,mh);allocate(matchDepth,GL_DEPTH_COMPONENT24,mw,mh);
        target(objects,matchDepth,mw,mh);
        // Only AppSW replays meshes and needs silhouette support checks.
        box.create(boxVertex,std::string(common)+(h.warpReady ? "" : "\n#define COPVR_PROXY_ONLY\n")+boxFragment);
        if(h.temporalMode){
            for(auto& image:history)allocate(image,GL_RGBA8,outW,outH);
            initResolve(h);
        }
        if(h.warpReady){
            warp.create(fullscreen,std::string(common)+reprojection+warpFragment);
            surface.create(surfaceVertex,std::string(common)+surfaceFragment);
            glGenVertexArrays(1,&surfaceVao);glGenBuffers(1,&strapBuffer);
            model=glGetUniformLocation(surface.id,"model");
            oldModel=glGetUniformLocation(surface.id,"oldModel");
            unitScale=glGetUniformLocation(surface.id,"unitScale");
            strap=glGetUniformLocation(surface.id,"strap");
            // Wind is optional. If a driver rejects this extra program, the
            // original depth-based motion is still valid for the background.
            try{
                grass.create(grassVertex,std::string(common)+grassFragment);
            }catch(const std::runtime_error& e){
                if(grass.id)glDeleteProgram(grass.id);
                grass.id=0;
                xrLog(std::string("AppSW grass using scene depth: ")+e.what());
            }
            if(grass.id){
                wave=glGetUniformLocation(grass.id,"wave");oldWave=glGetUniformLocation(grass.id,"oldWave");
                directions=glGetUniformLocation(grass.id,"directions");quant=glGetUniformLocation(grass.id,"quant");
                glGenVertexArrays(1,&grassVao);glBindVertexArray(grassVao);
                glGenBuffers(1,&grassBuffer);
                for(unsigned i=0;i<5;++i){
                    glEnableVertexAttribArray(i);
                    if(i>=2)glVertexAttribDivisor(i,1);
                }
            }
        }
        checkGL("temporal init");
        xrLog("Temporal initialized AA="+std::to_string(h.temporalMode)+" AppSW="+std::to_string(h.warpReady)+
            " output="+std::to_string(outW)+"x"+std::to_string(outH)+
            " fused="+std::to_string(fused)+" direct="+std::to_string(direct)+
            " cameraResolve="+std::to_string(cameraResolve.id!=0));
        ready=true;
    }

    void drawSurfaces(const Frame& f,int eye){
        if(!f.continuous || !f.warp || !surface.id || (webbing.empty() && pairedMeshes.empty()))return;
        glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LESS);
        glBindVertexArray(surfaceVao);glEnableVertexAttribArray(0);
        surface.use(f,last,eye);
        glUniform2f(surface.invMotionSize,1.f/mw,1.f/mh);
        glUniform1i(strap,0);
        glDisableVertexAttribArray(1);
        for(const auto& draw:pairedMeshes){
            const auto& mesh=*draw.mesh;
            const auto& old=*draw.old;
            glUniformMatrix4fv(model,1,GL_FALSE,mesh.pose.data());
            glUniformMatrix4fv(oldModel,1,GL_FALSE,old.pose.data());
            glUniform1f(unitScale,mesh.compact?12.f/32768.f:1.f);
            glBindBuffer(GL_ARRAY_BUFFER,mesh.vb);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,mesh.ib);
            glVertexAttribPointer(0,3,mesh.compact?GL_SHORT:GL_FLOAT,GL_FALSE,mesh.stride,nullptr);
            glDrawElements(GL_TRIANGLES,mesh.count,GL_UNSIGNED_SHORT,
                reinterpret_cast<void*>(uintptr_t(mesh.first)*sizeof(GLushort)));
            if(!done)++meshDraws;
        }
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,0);
        glBindBuffer(GL_ARRAY_BUFFER,strapBuffer);
        if(!webbing.empty()){
            if(!done)glBufferData(GL_ARRAY_BUFFER,webbing.size()*sizeof(StrapVertex),webbing.data(),GL_STREAM_DRAW);
            glEnableVertexAttribArray(1);
            auto worldVertices=[](size_t offset){
                glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,sizeof(StrapVertex),reinterpret_cast<void*>(offset));
                glVertexAttribPointer(1,3,GL_FLOAT,GL_FALSE,sizeof(StrapVertex),reinterpret_cast<void*>(offset+sizeof(V)));
            };
            if(strapPoints){
                worldVertices(0);
                if(wristPoints){
                    glUniform1i(strap,3);
                    glDrawArrays(GL_TRIANGLES,0,GLsizei(wristPoints));
                }
                if(strapPoints>wristPoints){
                    glUniform1i(strap,1);
                    glDrawArrays(GL_TRIANGLES,GLint(wristPoints),GLsizei(strapPoints-wristPoints));
                }
            }
            if(!skinDraws.empty()){
                glUniform1i(strap,2);
                for(const auto& draw:skinDraws){
                    worldVertices(draw.offset);
                    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,draw.ib);
                    glDrawElements(GL_TRIANGLES,draw.count,GL_UNSIGNED_SHORT,
                        reinterpret_cast<void*>(uintptr_t(draw.first)*sizeof(GLushort)));
                }
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,0);
            }
        }else{
            // Don't retain a reference to the last level's mesh in our VAO.
            glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,sizeof(StrapVertex),nullptr);
        }
    }

    void drawGrass(const Frame& f,int eye){
        if(!f.continuous || !f.warp || !f.hardwareDepth || !grass.id || f.grass.empty())return;
        glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LESS);
        glBindVertexArray(grassVao);glBindBuffer(GL_ARRAY_BUFFER,grassBuffer);
        if(!done)glBufferData(GL_ARRAY_BUFFER,f.grass.size()*sizeof(GrassTransform),f.grass.data(),GL_STREAM_DRAW);
        grass.use(f,last,eye);
        glUniform2f(grass.invMotionSize,1.f/mw,1.f/mh);
        unsigned variant=0;
        for(const auto& draw:f.grassDraws){
            const auto& cur=f.winds[draw.variant-1];
            const auto& old=last.winds[draw.variant-1];
            if(!(old.quant>0.f && old.quant==cur.quant))continue;
            if(variant!=draw.variant){
                glUniform4fv(wave,1,cur.wave);glUniform4fv(oldWave,1,old.wave);
                glUniform4f(directions,cur.direction[0],cur.direction[1],old.direction[0],old.direction[1]);
                glUniform1f(quant,cur.quant);variant=draw.variant;
            }
            glBindBuffer(GL_ARRAY_BUFFER,grassBuffer);
            for(unsigned i=0;i<3;++i)
                glVertexAttribPointer(2+i,4,GL_FLOAT,GL_FALSE,sizeof(GrassTransform),
                    reinterpret_cast<void*>(draw.start*sizeof(GrassTransform)+i*16));
            // First copy in the pre-expanded DetailManager VB/IB. Further
            // instances use the compact, per-frame model row stream above.
            glBindBuffer(GL_ARRAY_BUFFER,draw.vb);
            glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,20,reinterpret_cast<void*>(uintptr_t(draw.base)*20));
            glVertexAttribPointer(1,1,GL_SHORT,GL_FALSE,20,reinterpret_cast<void*>(uintptr_t(draw.base)*20+16));
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,draw.ib);
            glDrawElementsInstanced(GL_TRIANGLES,draw.count,GL_UNSIGNED_SHORT,
                reinterpret_cast<void*>(uintptr_t(draw.first)*2),GLsizei(draw.instances));
        }
        // Keep no references to the level's detail buffers in our VAO.
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,0);glBindBuffer(GL_ARRAY_BUFFER,grassBuffer);
        glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,0,nullptr);
        glVertexAttribPointer(1,1,GL_FLOAT,GL_FALSE,0,nullptr);
    }

    void drawHistory(){
        // Full viewport and write mask, no scissor, blending or depth test.
        // This is the new ping image. The sampled history is the other one.
        const GLenum color=GL_COLOR_ATTACHMENT0;
        glInvalidateFramebuffer(GL_DRAW_FRAMEBUFFER,1,&color);
        glDrawArrays(GL_TRIANGLES,0,3);
    }
    bool drawPair(GLuint destination){
        // The FBO belongs to this pipeline. Attachment zero always contains
        // the eye's persistent history. Never keep a released XR attachment.
        const GLenum colors[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1};
        const bool encode=srgb && glIsEnabled(srgbWrite);
        if(encode)glDisable(srgbWrite);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,colors[1],GL_TEXTURE_2D,destination,0);
        glDrawBuffers(2,colors);
        const GLenum status=glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
        GLenum error=glGetError();
        if(status==GL_FRAMEBUFFER_COMPLETE && !error){
            // Both the new history and the acquired eye are overwritten.
            glInvalidateFramebuffer(GL_DRAW_FRAMEBUFFER,2,colors);
            glDrawArrays(GL_TRIANGLES,0,3);
            error=glGetError();
        }
        glDrawBuffers(1,colors);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,colors[1],GL_TEXTURE_2D,0,0);
        if(encode)glEnable(srgbWrite);
        checkGL("temporal MRT cleanup");
        if(status==GL_FRAMEBUFFER_COMPLETE && !error)return true;
        xrLog("Temporal direct output rejected, using copy. status="+std::to_string(status)+
            " error="+std::to_string(error));
        return false;
    }
    void produce(Host& h,const Frame& f,int eye,GLuint color,const State* stereoGuard){
        std::optional<State> restore;
        if(!stereoGuard)restore.emplace();
        if(!ready)init(h);
        auto bind=[&](unsigned unit,GLenum type,GLuint tex,bool linear){
            glActiveTexture(GL_TEXTURE0+unit);glBindTexture(type,tex);
            glBindSampler(unit,sampler[linear?1:0]);
        };
        // A sealed stereo pair uses the same two immutable arrays and
        // samplers throughout. Only the shader's eye index changes.
        if(!stereoGuard || !done){
            bind(0,GL_TEXTURE_2D_ARRAY,color,true);
            bind(1,GL_TEXTURE_2D_ARRAY,f.position,false);
        }
        if(!done){
            // Pair once, from the sealed frames. Never suppress the fallback
            // for a changed buffer, missing pose or rejected teleport.
            wristPoints=strapVertices(f,last,webbing);
            strapPoints=unsigned(webbing.size());
            appendSkins(f,last,webbing,skinDraws);
            meshDraws=0;
            matchMeshes(f,last,pairedMeshes);
            instances(f,last,boxes,skinDraws,pairedMeshes);
        }
        // An empty motion map used to cost a render-target switch, two
        // clears and a lookup at every display pixel. The uniform makes all
        // readers see exactly zero, even if a previous eye left data here.
        const bool hasObjects=!boxes.empty() || !webbing.empty() || !pairedMeshes.empty() ||
            (grass.id && !f.grass.empty());
        if(hasObjects){
            target(objects,matchDepth,mw,mh);
            const GLfloat zero[4]={},one=1.f;
            glClearBufferfv(GL_COLOR,0,zero);glClearBufferfv(GL_DEPTH,0,&one);
            if(!boxes.empty()){
                glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LESS);
                glBindVertexArray(vao);glBindBuffer(GL_ARRAY_BUFFER,vbo);
                if(!done)glBufferData(GL_ARRAY_BUFFER,boxes.size()*sizeof(Instance),boxes.data(),GL_STREAM_DRAW);
                box.use(f,last,eye);
                glUniform2f(box.invMotionSize,1.f/mw,1.f/mh);
                glDrawArraysInstanced(GL_TRIANGLE_STRIP,0,4,GLsizei(boxes.size()));
            }
            drawSurfaces(f,eye);
            drawGrass(f,eye);
            // Only object velocities leave this pass. Never discard XR depth.
            const GLenum unused=GL_DEPTH_ATTACHMENT;
            glInvalidateFramebuffer(GL_DRAW_FRAMEBUFFER,1,&unused);
        }
        glBindVertexArray(0);
        bind(2,GL_TEXTURE_2D,objects,false);
        if(f.taa){
            bind(3,GL_TEXTURE_2D,history[(ping^1)*2+eye],true);
            target(history[ping*2+eye],0,outW,outH);
            glDisable(GL_DEPTH_TEST);
            const bool cameraOnly=cameraResolve.id && f.continuous && f.hardwareDepth && !hasObjects;
            bool original=false;
#if defined(__ANDROID__)
            original=referenceTaa.id && !r8::enabled(f.id);
#endif
            const auto& resolve=original ? (cameraOnly ? referenceCamera : referenceTaa)
                                         : (cameraOnly ? cameraResolve : taa);
            if(cameraOnly)cameraMask|=1u<<eye;
            resolve.use(f,last,eye);
            if(resolve.hasObjects>=0)glUniform1i(resolve.hasObjects,int(hasObjects));
            if(direct){
                checkGL("temporal inputs");
                Lease output(h,h.eyes[eye]);
                const GLuint dest=output.name();
                if(!drawPair(dest)){
                    direct=false;
                    drawHistory();
                    checkGL("temporal resolve retry");
                    h.copyHistory(history[ping*2+eye],dest,outW,outH);
                    checkGL("temporal copy retry");
                }
                xr(output.close(),"color release");
                delivered|=1u<<eye;
            }else{
                drawHistory();
                checkGL("temporal resolve");
            }
            resolved|=1u<<eye;
        }
        if(f.warp && (f.continuous || f.skipWarp) && h.warpReady){
            try{
                Lease mv(h,h.motion[eye]),depth(h,h.warpDepth[eye]);
                target(mv.name(),depth.name(),mw,mh);
                glEnable(GL_DEPTH_TEST);glDepthFunc(GL_ALWAYS);warp.use(f,last,eye);
                glUniform2f(warp.invMotionSize,1.f/mw,1.f/mh);
                glUniform1i(warp.hasObjects,int(hasObjects));
                glDrawArrays(GL_TRIANGLES,0,3);
                glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,0,0);
                glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,0,0);
                checkGL("AppSW draw");
                xr(depth.close(),"depth release");xr(mv.close(),"MV release");
                warped|=1u<<eye;
            }catch(const std::exception& e){
                h.warpReady=false;
                xrLog(std::string("AppSW disabled for session: ")+e.what());
            }
        }
        checkGL("temporal draw");
        done|=1u<<eye;
    }

    void copy(Host& h,const Frame& f,unsigned i,GLuint name,GLenum type,GLuint layer,const State* stereoGuard=nullptr){
        if(f.active && f.cameras==3 && !disabled && (f.sources&(1u<<i)) && type==GL_TEXTURE_2D_ARRAY && layer==i){
            try{
                produce(h,f,i,name,stereoGuard);
            }catch(const std::exception& e){
                disabled=true;
                xrLog(std::string("Temporal disabled for session: ")+e.what());
            }
        }
        if(delivered&(1u<<i))return;
        if(resolved&(1u<<i)) h.copyResolved(h.eyes[i],history[ping*2+i],GL_TEXTURE_2D,0,true);
        else h.copyResolved(h.eyes[i],name,type,layer);
    }
    void attach(Host& h,const Frame& f,FrameLayers& out,XrPosef delta){
        const bool pair=!disabled && f.active && f.cameras==3 && f.sources==3 && done==3;
        const bool submitWarp=pair && f.warp && (f.continuous || f.skipWarp) && warped==3 && h.warpReady;
        if(submitWarp && f.skipWarp)++skipped;
        if(pair && (submissions++%300)==0)
            xrLog("Temporal frame="+std::to_string(f.id)+" resolved="+std::to_string(resolved)+
                " directMask="+std::to_string(delivered)+
                " cameraMask="+std::to_string(cameraMask)+
                " mv="+std::to_string(warped)+" movingBoxes="+std::to_string(boxes.size())+
                " continuous="+std::to_string(f.continuous)+" skipWarp="+std::to_string(f.skipWarp)+" owners="+std::to_string(f.owners.size())+
                " volumes="+std::to_string(f.volumes.size())+
                " skipped="+std::to_string(skipped)+" incomplete="+std::to_string(incomplete)+
                " rawDepth="+std::to_string(f.hardwareDepth)+" gear="+std::to_string(std::count_if(f.volumes.begin(),f.volumes.end(),
                    [](const auto& entry){return entry.first.index==equipmentKey;}))+
                " meshDraws="+std::to_string(meshDraws)+" strapTris="+std::to_string(strapPoints/3)+
                " pdaGlass="+std::to_string(f.straps[7].size()/9)+" skinDraws="+std::to_string(skinDraws.size())+" skinVertices="+std::to_string(f.skinVertices)+
                " windInstances="+std::to_string(grass.id?f.grass.size():0)+" localParts="+std::to_string(f.localCount)+" localVertices="+std::to_string(f.localVertices)+
                " wrists="+std::to_string(int(!f.straps[7].empty())+int(!f.straps[13].empty()))+
                " jitter="+std::to_string(f.jitter[0])+","+std::to_string(f.jitter[1])+" dtMs="+std::to_string((f.time-last.time)*1.e-6)+
                " appShift="+std::to_string(std::sqrt(f.delta.o.dot(f.delta.o))));
        if(submitWarp && submissions==2)
            xrLog("AppSW submitting stereo MV/depth on projection views");
        for(int i=0;i<2;++i){
            auto& projection=out.projection[i];
            if(resolved&(1u<<i)) projection.subImage.imageRect.extent={int(outW),int(outH)};
            if(submitWarp){
                auto& w=out.warp[i];
                w={XR_TYPE_COMPOSITION_LAYER_SPACE_WARP_INFO_FB};
                w.next=projection.next;
                if(f.skipWarp)w.layerFlags=XR_COMPOSITION_LAYER_SPACE_WARP_INFO_FRAME_SKIP_BIT_FB;
                w.motionVectorSubImage={h.motion[i].swapchain,{{0,0},{int(mw),int(mh)}},0};
                w.depthSubImage={h.warpDepth[i].swapchain,{{0,0},{int(mw),int(mh)}},0};
                w.minDepth=0.f;w.maxDepth=1.f;w.nearZ=f.n;w.farZ=f.f;
                w.appSpaceDeltaPose=delta;projection.next=&w;
            }
        }
    }
};
}
