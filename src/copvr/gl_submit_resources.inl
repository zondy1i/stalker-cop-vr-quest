// Included in gl_submit_thread.cpp after the generated native entry points.
// The driver owns the namespace. Never hand a fabricated name to the engine.
struct ArrayReserve {
    static constexpr unsigned capacity = 128;
    std::array<GLuint,capacity> names{};
    unsigned count{};
    std::mutex lock;

    // Called on the GL owner once during the existing context handoff.
    // A failed allocation leaves zeroes and falls back to ordinary creation.
    void refill(){
        std::lock_guard guard(lock);
        if(count >= capacity/2 || !native_glGenVertexArrays || !native_glDeleteVertexArrays)return;
        const auto room = capacity - count;
        for(unsigned i=count;i<capacity;++i)names[i]=0;
        native_glGenVertexArrays(GLsizei(room), names.data()+count);
        for(unsigned i=count;i<capacity;++i)
            if(names[i])names[count++]=names[i];
    }
    GLuint take(){
        std::lock_guard guard(lock);
        return count ? names[--count] : 0;
    }
    // Also called for native control code and unexpected foreign deletions.
    // A name released by someone else must never be handed out on reuse.
    void forget(GLsizei n,const GLuint* ids){
        if(n<=0 || !ids)return;
        std::lock_guard guard(lock);
        for(GLsizei i=0;i<n;++i){
            for(unsigned j=0;j<count;++j)if(names[j]==ids[i]){
                names[j]=names[--count];
                break;
            }
        }
    }
    void release(bool sameContext){
        std::lock_guard guard(lock);
        if(sameContext && count)native_glDeleteVertexArrays(GLsizei(count),names.data());
        count=0;
    }
};
static ArrayReserve arrayReserve;
#ifdef COPVR_GL_SUBMIT_TEST
static const void* testContextKey=&arrayReserve;
static const void* currentGLContext(){return testContextKey;}
#else
static const void* currentGLContext(){return SDL_GL_GetCurrentContext();}
#endif
static const void* resourceContext{};
static bool checkResourceContext(){
    const void* current=currentGLContext();
    const bool replaced=resourceContext && current!=resourceContext;
    if(replaced){
        // A replaced/lost context has its own VAO namespace. Never delete
        // old integers on the replacement or trust its cached bindings.
        arrayReserve.release(false);
        vaos.clear();
    }
    resourceContext=current;
    return replaced;
}
static void deleteArrayNames(GLsizei n,const GLuint* names){
    arrayReserve.forget(n,names);
    native_glDeleteVertexArrays(n,names);
}
static bool queueResources{};
struct ResourceCounts { unsigned created{},exhausted{},uploads{}; };
static ResourceCounts resourceCounts{};

static bool canSubmitResources(){
    return recording() && std::this_thread::get_id()==producer && queueResources &&
        !foreignCaller.load(std::memory_order_relaxed);
}

// Only the renderer's immutable GLES declarations are admitted. GLES 3
// guarantees 16 attribute slots. A fresh VAO has no enabled client arrays.
static unsigned staticArrayMask(const StaticArray& d){
    if(!d.vertices || !d.elements || !d.stride || d.stride>2048 || !d.count || d.count>16)return 0;
    unsigned mask{};
    for(unsigned i=0;i<d.count;++i){
        const auto& a=d.attributes[i];
        if(a.location>=16 || (mask&(1u<<a.location)) || !a.components ||
           a.components>4 || a.normalized>1 || a.offset>=d.stride)return 0;
        unsigned unit{};
        switch(a.type){
        case GL_FLOAT: unit=4;break;
        case GL_SHORT: case GL_UNSIGNED_SHORT: case GL_HALF_FLOAT: unit=2;break;
        case GL_UNSIGNED_BYTE: unit=1;break;
        default: return 0;
        }
        if(unit*a.components>d.stride-a.offset || d.baseOffset>~0u-a.offset ||
           d.stride%unit || (d.baseOffset+a.offset)%unit)return 0;
        mask|=1u<<a.location;
    }
    return mask;
}

struct BindStatic { GLuint name; StaticArray d; };
static void bindStatic(const void* ptr){
    const auto& command=*static_cast<const BindStatic*>(ptr);
    const auto& d=command.d;
    native_glBindVertexArray(command.name);
    native_glBindBuffer(GL_ARRAY_BUFFER,d.vertices);
    native_glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,d.elements);
    for(unsigned i=0;i<d.count;++i)native_glEnableVertexAttribArray(d.attributes[i].location);
    for(unsigned i=0;i<d.count;++i){
        const auto& a=d.attributes[i];
        native_glVertexAttribPointer(a.location,GLint(a.components),a.type,GLboolean(a.normalized),
            GLsizei(d.stride),reinterpret_cast<const void*>(uintptr_t(d.baseOffset)+a.offset));
    }
}
static GLuint submitStaticArray(const StaticArray& d){
    const unsigned mask=staticArrayMask(d);
    if(!mask || !native_glBindVertexArray || !native_glBindBuffer ||
       !native_glEnableVertexAttribArray || !native_glVertexAttribPointer)return 0;
    const auto name=arrayReserve.take();
    if(!name){++resourceCounts.exhausted;return 0;}
    // This is the same state GetVertexArray leaves bound. The packet and
    // subsequent draws/deletions are in one FIFO. Every later mutation is
    // still handled by the normal VAO invalidation and client-array checks.
    emit(BindStatic{name,d},bindStatic);
    vao=name;
    arrayBuffer=d.vertices;
    vaos[vao]=Vao{d.elements,false,mask};
    ++resourceCounts.created;
    return name;
}

// Static storage in renderWristGadgets, one producer. The worker releases
// the read lease after glTexSubImage2D consumes the CPU pointer. Queue::sync
// in stop() also drains this packet on teardown, including a failed XR pair.
static std::atomic<bool> readingWatch{};
struct WatchUpdate { GLuint texture; GLsizei width,height; const void* pixels; };
// Called only by the actual GL owner. Dispatch is direct on that thread,
// including before the first queue start or after restoring the hooks.
static GLuint transferWatch(const WatchUpdate& d){
    GLuint texture=d.texture;
    if(!texture)glGenTextures(1,&texture);
    if(!texture)return 0;
    GLint activeUnit{},tex{},pbo{},alignment{},row{},x{},y{};
    glGetIntegerv(GL_ACTIVE_TEXTURE,&activeUnit);
    if(activeUnit!=GL_TEXTURE0)glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&tex);
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&pbo);
    glGetIntegerv(GL_UNPACK_ALIGNMENT,&alignment);
    glGetIntegerv(GL_UNPACK_ROW_LENGTH,&row);
    glGetIntegerv(GL_UNPACK_SKIP_PIXELS,&x);
    glGetIntegerv(GL_UNPACK_SKIP_ROWS,&y);
    // The canvas contains tight RGBA8. Never interpret its address as a
    // buffer offset, or apply the caller's row pitch or unpack subrectangle.
    if(pbo)glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
    if(alignment!=4)glPixelStorei(GL_UNPACK_ALIGNMENT,4);
    if(row)glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
    if(x)glPixelStorei(GL_UNPACK_SKIP_PIXELS,0);
    if(y)glPixelStorei(GL_UNPACK_SKIP_ROWS,0);
    glBindTexture(GL_TEXTURE_2D,texture);
    if(!d.texture){
        glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA8,d.width,d.height);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    }
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,d.width,d.height,GL_RGBA,GL_UNSIGNED_BYTE,d.pixels);
    glBindTexture(GL_TEXTURE_2D,GLuint(tex));
    if(y)glPixelStorei(GL_UNPACK_SKIP_ROWS,y);
    if(x)glPixelStorei(GL_UNPACK_SKIP_PIXELS,x);
    if(row)glPixelStorei(GL_UNPACK_ROW_LENGTH,row);
    if(alignment!=4)glPixelStorei(GL_UNPACK_ALIGNMENT,alignment);
    if(pbo)glBindBuffer(GL_PIXEL_UNPACK_BUFFER,GLuint(pbo));
    if(activeUnit!=GL_TEXTURE0)glActiveTexture(GLenum(activeUnit));
    return texture;
}
static void uploadWatch(const void* ptr){
    transferWatch(*static_cast<const WatchUpdate*>(ptr));
    readingWatch.store(false,std::memory_order_release);
}
static bool submitWatch(GLuint texture,unsigned width,unsigned height,const void* pixels){
    if(!texture || !pixels || width!=512 || height!=512 || !native_glGetIntegerv ||
       !native_glActiveTexture || !native_glBindBuffer || !native_glPixelStorei ||
       !native_glBindTexture || !native_glTexSubImage2D)return false;
    if(readingWatch.exchange(true,std::memory_order_acq_rel))return false;
    emit(WatchUpdate{texture,GLsizei(width),GLsizei(height),pixels},uploadWatch);
    ++resourceCounts.uploads;
    return true;
}
