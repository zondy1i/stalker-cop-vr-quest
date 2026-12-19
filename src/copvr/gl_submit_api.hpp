#pragma once
// Engine-facing API contains no GLES/SDL types. All frame pose/input/gameplay
// code stays on its original thread. Only GL execution migrates.
#if defined(XR_PLATFORM_ANDROID)
extern "C" int copvr_gl_submit_begin(unsigned frame, int eye);
extern "C" void copvr_gl_submit_end();
extern "C" unsigned long long copvr_gl_submit_count();
extern "C" int copvr_gl_submit_virtual_context();
extern "C" void copvr_gl_submit_shutdown();
// The static renderer owns both buffer names. Only byte offsets, never
// client array pointers, are allowed in this descriptor.
namespace copvr::glsubmit {
struct StaticArray {
    struct Attribute { unsigned location, components, type, normalized, offset; };
    unsigned vertices, elements, stride, baseOffset, count;
    Attribute attributes[16];
};
}
// Nonzero means the complete binding was submitted and the returned VAO
// belongs to the caller. Zero leaves all GL state to the ordinary path.
extern "C" int copvr_gl_submit_static_arrays_enabled();
extern "C" void copvr_gl_forget_static_arrays();
extern "C" unsigned copvr_gl_submit_static_array(const copvr::glsubmit::StaticArray* description);
// Creates storage if texture is zero. Temporary input is consumed before return.
extern "C" unsigned copvr_gl_submit_watch_sync(unsigned texture, unsigned width, unsigned height, const void* pixels);
// The producer holds this static source immutable until copvr_watch_begin_write.
extern "C" int copvr_gl_submit_watch_rgba(unsigned texture, unsigned width, unsigned height, const void* staticCanvas);
extern "C" void copvr_gl_submit_invoke(void(*fn)(void*),void* data);
// Copies a POD payload before returning; callback executes in GL queue order.
extern "C" void copvr_gl_submit_command(void(*fn)(const void*),const void* data,unsigned bytes);
// For renderer-owned buffers referenced ONLY by renderer-owned VAOs. Delete
// those VAOs first. Call on the producer, or inside a synchronous invoke scope.
extern "C" void copvr_gl_submit_delete_private_buffers(int n,const unsigned* ids);
extern "C" void copvr_gl_submit_delete_private_vertex_arrays(int n,const unsigned* ids);
extern "C" int copvr_batch_wants_left();
extern "C" int copvr_batch_between(void* left, int eligible);
extern "C" void copvr_batch_validation(unsigned frame,int passed);
extern "C" void copvr_batch_finish(void* right);
#endif
