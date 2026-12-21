// Small physical-device probe for the legacy SDK. No window or game resources.
#include "../runtime/render/frame_commands.h"
#include <cstdio>
#import <Foundation/Foundation.h>
#if defined(FO2_PROBE_ES2)
#import <OpenGLES/EAGL.h>
#import <OpenGLES/ES2/gl.h>
#elif defined(FO2_PROBE_METAL)
#import <Metal/Metal.h>
#else
#error Select the Apple probe backend
#endif

static bool readColor(const fo2render::Image& target,fo2render::ClearRegion clear,
                      fo2render::SurfaceTransfer transfer,fo2render::Image& out) {
    if (clear.flags!=1 || clear.count || transfer.kind!=fo2render::SurfaceTransfer::Kind::Readback ||
        !transfer.valid(target,out)) return false;
    auto channel=[&](unsigned shift) { return ((clear.argb>>shift)&255)/255.f; };
    const auto w=target.width,h=target.height;
    out.rgba.resize(1);
    out.rgba[0].resize(w*h*4);
#ifdef FO2_PROBE_ES2
    EAGLContext* context=[[EAGLContext alloc] initWithAPI:kEAGLRenderingAPIOpenGLES2];
    if (!context || ![EAGLContext setCurrentContext:context]) return false;
    GLuint texture=0,frame=0;
    glGenTextures(1,&texture);
    glBindTexture(GL_TEXTURE_2D,texture);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    glGenFramebuffers(1,&frame);
    glBindFramebuffer(GL_FRAMEBUFFER,frame);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);
    bool ok=glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
    if (ok) {
        glDisable(GL_DITHER);
        glClearColor(channel(16),channel(8),channel(0),channel(24));
        glClear(GL_COLOR_BUFFER_BIT);
        glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,out.rgba[0].data());
        ok=glGetError()==GL_NO_ERROR;
    }
    glDeleteFramebuffers(1,&frame);
    glDeleteTextures(1,&texture);
    [EAGLContext setCurrentContext:nil];
    return ok;
#else
    id<MTLDevice> device=MTLCreateSystemDefaultDevice();
    MTLTextureDescriptor* desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
        width:w height:h mipmapped:NO];
    desc.storageMode=MTLStorageModeShared;
    desc.usage=MTLTextureUsageRenderTarget;
    id<MTLTexture> tex=[device newTextureWithDescriptor:desc];
    if (!tex) return false;
    MTLRenderPassDescriptor* pass=[MTLRenderPassDescriptor renderPassDescriptor];
    auto color=pass.colorAttachments[0];
    color.texture=tex;
    color.loadAction=MTLLoadActionClear;
    color.storeAction=MTLStoreActionStore;
    color.clearColor=MTLClearColorMake(channel(16),channel(8),channel(0),channel(24));
    id<MTLCommandQueue> queue=[device newCommandQueue];
    id<MTLCommandBuffer> cmd=[queue commandBuffer];
    id<MTLRenderCommandEncoder> encoder=[cmd renderCommandEncoderWithDescriptor:pass];
    if (!encoder) return false;
    [encoder endEncoding];
    [cmd commit];
    [cmd waitUntilCompleted];
    if (cmd.status!=MTLCommandBufferStatusCompleted) return false;
    [tex getBytes:out.rgba[0].data() bytesPerRow:w*4 fromRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:0];
    return true;
#endif
}

int main() {
    @autoreleasepool {
        fo2render::Image target;
        target.width=37; target.height=19;
        auto out=target;
        if (!readColor(target,{0,1,0x7937a4ec,1,0},{fo2render::SurfaceTransfer::Kind::Readback},out)) return 1;
        const uint8_t expected[]={0x37,0xa4,0xec,0x79};
        for (size_t i=0;i<out.rgba[0].size();++i)
            if (out.rgba[0][i]!=expected[i%4]) return 2;
        std::puts("37x19 Apple clear and readback passed");
        return 0;
    }
}
