#pragma once
#include "baked_replay.h"
#include <array>
#include <algorithm>
namespace fo2render::gles2 {
template<class F, class... A> void bakeCall(F fn,A... a) {
    if (auto* f=BakedFrame::recording)
        f->calls.emplace_back([=]{ fn(a...); });
    fn(a...);
}
inline void bakeRows(GLint loc,GLsizei n,const GLfloat* rows) {
    if (auto* f=BakedFrame::recording) {
        if (n!=4 && n!=1) f->valid=false;
        else {
            std::array<float,16> copy{};
            std::copy_n(rows,n*4,copy.begin());
            f->calls.emplace_back([=]{ glUniform4fv(loc,n,copy.data()); });
        }
    }
    glUniform4fv(loc,n,rows);
}
inline void bakeMutation() {
    if (auto* f=BakedFrame::recording) f->valid=false;
}
template<class F,class... A> void bakeDraw(F fn,A... a) {
    if (auto* f=BakedFrame::recording) {
        ++f->seen;
#ifdef FO2_EFFECT_SPLIT
        if (f->drop) { f->drop=false; return; }
#endif
        if (f->thin && !(f->seen%2)) return;
        ++f->draws;
    }
    bakeCall(fn,a...);
}
template<class F> void bakeRect(F fn,GLint x,GLint y,GLsizei w,GLsizei h) {
    auto* f=BakedFrame::recording;
    if (f && f->half) bakeCall(fn,x/2,y/2,w/2,h/2);
    else bakeCall(fn,x,y,w,h);
}
}
#define glUniform4fv bakeRows
#define glActiveTexture(...) bakeCall(glActiveTexture,__VA_ARGS__)
#define glBindBuffer(...) bakeCall(glBindBuffer,__VA_ARGS__)
#define glBindTexture(...) bakeCall(glBindTexture,__VA_ARGS__)
#define glBindFramebuffer(...) bakeCall(glBindFramebuffer,__VA_ARGS__)
#define glBlendColor(...) bakeCall(glBlendColor,__VA_ARGS__)
#define glBlendEquationSeparate(...) bakeCall(glBlendEquationSeparate,__VA_ARGS__)
#define glBlendFuncSeparate(...) bakeCall(glBlendFuncSeparate,__VA_ARGS__)
#define glColorMask(...) bakeCall(glColorMask,__VA_ARGS__)
#define glClearColor(...) bakeCall(glClearColor,__VA_ARGS__)
#define glClearDepthf(...) bakeCall(glClearDepthf,__VA_ARGS__)
#define glClear(...) bakeCall(glClear,__VA_ARGS__)
#define glCullFace(...) bakeCall(glCullFace,__VA_ARGS__)
#define glDepthFunc(...) bakeCall(glDepthFunc,__VA_ARGS__)
#define glDepthMask(...) bakeCall(glDepthMask,__VA_ARGS__)
#define glDepthRangef(...) bakeCall(glDepthRangef,__VA_ARGS__)
#define glDisable(...) bakeCall(glDisable,__VA_ARGS__)
#define glDisableVertexAttribArray(...) bakeCall(glDisableVertexAttribArray,__VA_ARGS__)
#define glEnable(...) bakeCall(glEnable,__VA_ARGS__)
#define glEnableVertexAttribArray(...) bakeCall(glEnableVertexAttribArray,__VA_ARGS__)
#define glFrontFace(...) bakeCall(glFrontFace,__VA_ARGS__)
#define glScissor(...) bakeRect(glScissor,__VA_ARGS__)
#define glTexParameterf(...) bakeCall(glTexParameterf,__VA_ARGS__)
#define glTexParameteri(...) bakeCall(glTexParameteri,__VA_ARGS__)
#define glUniform1i(...) bakeCall(glUniform1i,__VA_ARGS__)
#define glUniform2f(...) bakeCall(glUniform2f,__VA_ARGS__)
#define glUniform4f(...) bakeCall(glUniform4f,__VA_ARGS__)
#define glUseProgram(...) bakeCall(glUseProgram,__VA_ARGS__)
#define glVertexAttrib4f(...) bakeCall(glVertexAttrib4f,__VA_ARGS__)
#define glVertexAttribPointer(...) bakeCall(glVertexAttribPointer,__VA_ARGS__)
#define glViewport(...) bakeRect(glViewport,__VA_ARGS__)
#define glDrawElements(...) bakeDraw(glDrawElements,__VA_ARGS__)
#define glDrawArrays(...) bakeDraw(glDrawArrays,__VA_ARGS__)
#define glBufferData(...) (bakeMutation(),glBufferData(__VA_ARGS__))
#define glBufferSubData(...) (bakeMutation(),glBufferSubData(__VA_ARGS__))
#define glTexImage2D(...) (bakeMutation(),glTexImage2D(__VA_ARGS__))
#define glTexSubImage2D(...) (bakeMutation(),glTexSubImage2D(__VA_ARGS__))
#define glDeleteBuffers(...) (bakeMutation(),glDeleteBuffers(__VA_ARGS__))
#define glDeleteTextures(...) (bakeMutation(),glDeleteTextures(__VA_ARGS__))
