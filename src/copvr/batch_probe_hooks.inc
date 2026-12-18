// Generated from GLAD signatures by stereo_batch_20261212/driver.py
    {
        static decltype(native_glActiveTexture) saved{};
        if(on){
            saved=native_glActiveTexture;
            if(saved)native_glActiveTexture=+[](GLenum texture){
                unit=texture-GL_TEXTURE0;
                saved(texture);
            };
        }else native_glActiveTexture=saved;
    }
    {
        static decltype(native_glBindFramebuffer) saved{};
        if(on){
            saved=native_glBindFramebuffer;
            if(saved)native_glBindFramebuffer=+[](GLenum target, GLuint framebuffer){
                if(target!=GL_READ_FRAMEBUFFER){fbo=framebuffer;dirty=true;event("fbo");}
                saved(target,framebuffer);
            };
        }else native_glBindFramebuffer=saved;
    }
    {
        static decltype(native_glBindTexture) saved{};
        if(on){
            saved=native_glBindTexture;
            if(saved)native_glBindTexture=+[](GLenum target, GLuint texture){
                event("bind",unit,target,texture);
                saved(target,texture);
            };
        }else native_glBindTexture=saved;
    }
    {
        static decltype(native_glBlitFramebuffer) saved{};
        if(on){
            saved=native_glBlitFramebuffer;
            if(saved)native_glBlitFramebuffer=+[](GLint srcX0, GLint srcY0, GLint srcX1, GLint srcY1, GLint dstX0, GLint dstY0, GLint dstX1, GLint dstY1, GLbitfield mask, GLenum filter){
                attachments();event("blit",mask);
                saved(srcX0,srcY0,srcX1,srcY1,dstX0,dstY0,dstX1,dstY1,mask,filter);
            };
        }else native_glBlitFramebuffer=saved;
    }
    {
        static decltype(native_glClear) saved{};
        if(on){
            saved=native_glClear;
            if(saved)native_glClear=+[](GLbitfield mask){
                attachments();event("clear",mask);
                saved(mask);
            };
        }else native_glClear=saved;
    }
    {
        static decltype(native_glCopyImageSubData) saved{};
        if(on){
            saved=native_glCopyImageSubData;
            if(saved)native_glCopyImageSubData=+[](GLuint srcName, GLenum srcTarget, GLint srcLevel, GLint srcX, GLint srcY, GLint srcZ, GLuint dstName, GLenum dstTarget, GLint dstLevel, GLint dstX, GLint dstY, GLint dstZ, GLsizei srcWidth, GLsizei srcHeight, GLsizei srcDepth){
                event("copy",srcName,dstName,srcDepth);
                saved(srcName,srcTarget,srcLevel,srcX,srcY,srcZ,dstName,dstTarget,dstLevel,dstX,dstY,dstZ,srcWidth,srcHeight,srcDepth);
            };
        }else native_glCopyImageSubData=saved;
    }
    {
        static decltype(native_glDrawArrays) saved{};
        if(on){
            saved=native_glDrawArrays;
            if(saved)native_glDrawArrays=+[](GLenum mode, GLint first, GLsizei count){
                draw(count);
                saved(mode,first,count);
            };
        }else native_glDrawArrays=saved;
    }
    {
        static decltype(native_glDrawArraysIndirect) saved{};
        if(on){
            saved=native_glDrawArraysIndirect;
            if(saved)native_glDrawArraysIndirect=+[](GLenum mode, const void * indirect){
                draw(0);
                saved(mode,indirect);
            };
        }else native_glDrawArraysIndirect=saved;
    }
    {
        static decltype(native_glDrawArraysInstanced) saved{};
        if(on){
            saved=native_glDrawArraysInstanced;
            if(saved)native_glDrawArraysInstanced=+[](GLenum mode, GLint first, GLsizei count, GLsizei instancecount){
                draw(count,instancecount);
                saved(mode,first,count,instancecount);
            };
        }else native_glDrawArraysInstanced=saved;
    }
    {
        static decltype(native_glDrawElements) saved{};
        if(on){
            saved=native_glDrawElements;
            if(saved)native_glDrawElements=+[](GLenum mode, GLsizei count, GLenum type, const void * indices){
                draw(count);
                saved(mode,count,type,indices);
            };
        }else native_glDrawElements=saved;
    }
    {
        static decltype(native_glDrawElementsBaseVertex) saved{};
        if(on){
            saved=native_glDrawElementsBaseVertex;
            if(saved)native_glDrawElementsBaseVertex=+[](GLenum mode, GLsizei count, GLenum type, const void * indices, GLint basevertex){
                draw(count);
                saved(mode,count,type,indices,basevertex);
            };
        }else native_glDrawElementsBaseVertex=saved;
    }
    {
        static decltype(native_glDrawElementsIndirect) saved{};
        if(on){
            saved=native_glDrawElementsIndirect;
            if(saved)native_glDrawElementsIndirect=+[](GLenum mode, GLenum type, const void * indirect){
                draw(0);
                saved(mode,type,indirect);
            };
        }else native_glDrawElementsIndirect=saved;
    }
    {
        static decltype(native_glDrawElementsInstanced) saved{};
        if(on){
            saved=native_glDrawElementsInstanced;
            if(saved)native_glDrawElementsInstanced=+[](GLenum mode, GLsizei count, GLenum type, const void * indices, GLsizei instancecount){
                draw(count,instancecount);
                saved(mode,count,type,indices,instancecount);
            };
        }else native_glDrawElementsInstanced=saved;
    }
    {
        static decltype(native_glDrawElementsInstancedBaseVertex) saved{};
        if(on){
            saved=native_glDrawElementsInstancedBaseVertex;
            if(saved)native_glDrawElementsInstancedBaseVertex=+[](GLenum mode, GLsizei count, GLenum type, const void * indices, GLsizei instancecount, GLint basevertex){
                draw(count,instancecount);
                saved(mode,count,type,indices,instancecount,basevertex);
            };
        }else native_glDrawElementsInstancedBaseVertex=saved;
    }
    {
        static decltype(native_glDrawRangeElements) saved{};
        if(on){
            saved=native_glDrawRangeElements;
            if(saved)native_glDrawRangeElements=+[](GLenum mode, GLuint start, GLuint end, GLsizei count, GLenum type, const void * indices){
                draw(count);
                saved(mode,start,end,count,type,indices);
            };
        }else native_glDrawRangeElements=saved;
    }
    {
        static decltype(native_glDrawRangeElementsBaseVertex) saved{};
        if(on){
            saved=native_glDrawRangeElementsBaseVertex;
            if(saved)native_glDrawRangeElementsBaseVertex=+[](GLenum mode, GLuint start, GLuint end, GLsizei count, GLenum type, const void * indices, GLint basevertex){
                draw(count);
                saved(mode,start,end,count,type,indices,basevertex);
            };
        }else native_glDrawRangeElementsBaseVertex=saved;
    }
    {
        static decltype(native_glFramebufferTexture2D) saved{};
        if(on){
            saved=native_glFramebufferTexture2D;
            if(saved)native_glFramebufferTexture2D=+[](GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level){
                if(target!=GL_READ_FRAMEBUFFER)dirty=true;
                saved(target,attachment,textarget,texture,level);
            };
        }else native_glFramebufferTexture2D=saved;
    }
    {
        static decltype(native_glFramebufferTextureLayer) saved{};
        if(on){
            saved=native_glFramebufferTextureLayer;
            if(saved)native_glFramebufferTextureLayer=+[](GLenum target, GLenum attachment, GLuint texture, GLint level, GLint layer){
                if(target!=GL_READ_FRAMEBUFFER)dirty=true;
                saved(target,attachment,texture,level,layer);
            };
        }else native_glFramebufferTextureLayer=saved;
    }
    {
        static decltype(native_glFramebufferTextureMultiviewOVR) saved{};
        if(on){
            saved=native_glFramebufferTextureMultiviewOVR;
            if(saved)native_glFramebufferTextureMultiviewOVR=+[](GLenum target, GLenum attachment, GLuint texture, GLint level, GLint baseViewIndex, GLsizei numViews){
                if(target!=GL_READ_FRAMEBUFFER)dirty=true;
                saved(target,attachment,texture,level,baseViewIndex,numViews);
            };
        }else native_glFramebufferTextureMultiviewOVR=saved;
    }
    {
        static decltype(native_glInvalidateFramebuffer) saved{};
        if(on){
            saved=native_glInvalidateFramebuffer;
            if(saved)native_glInvalidateFramebuffer=+[](GLenum target, GLsizei numAttachments, const GLenum * attachments){
                if(target!=GL_READ_FRAMEBUFFER&&attachments&&numAttachments>0){traceGL::attachments();event("invalidate",numAttachments,attachments[0]);}
                saved(target,numAttachments,attachments);
            };
        }else native_glInvalidateFramebuffer=saved;
    }
    {
        static decltype(native_glUseProgram) saved{};
        if(on){
            saved=native_glUseProgram;
            if(saved)native_glUseProgram=+[](GLuint program){
                traceGL::program=program;event("program");
                saved(program);
            };
        }else native_glUseProgram=saved;
    }
