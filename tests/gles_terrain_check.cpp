#define SDL_USE_BUILTIN_OPENGL_DEFINITIONS
#include "SDL_egl.h"
#include "frontend.h"
#include "runtime/scene/submission.h"
#include <cassert>
#include <cstdio>
using namespace fo2render;

int main() {
    auto display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if(!eglInitialize(display,nullptr,nullptr)){printf("egl error %x\n",eglGetError()); return 2;}
    EGLint cfg[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    EGLConfig config;
    EGLint num;
    assert(eglChooseConfig(display,cfg,&config,1,&num)&&num);
    EGLint attr[]={EGL_WIDTH,16,EGL_HEIGHT,16,EGL_NONE};
    auto surface=eglCreatePbufferSurface(display,config,attr);
    EGLint contextAttr[]={EGL_CONTEXT_CLIENT_VERSION,2,EGL_NONE};
    auto context=eglCreateContext(display,config,EGL_NO_CONTEXT,contextAttr);
    assert(eglMakeCurrent(display,surface,surface,context));
    printf("GL %s\n",glGetString(GL_RENDERER));
    gles2::Frontend frontend;
    RasterPass pass;
    pass.color=std::make_shared<Image>();
    pass.viewport.width=pass.viewport.height=pass.color->width=pass.color->height=16;
    fo2scene::Submission scene{};
    scene.projection=fo2scene::identity;
    scene.images.base=std::make_shared<Image>();
    scene.images.base->rgba={{128,255,255,255}};
    scene.images.detail=std::make_shared<Image>();
    scene.images.detail->width=2;
    scene.images.detail->rgba={{255,0,0,255,0,255,0,255}};
    auto vb=std::make_shared<fo2scene::Resource>();
    auto ib=std::make_shared<fo2scene::Resource>();
    ib->index=true;
    struct Vertex { float x,y,z,u,v,s,t; };
    Vertex verts[]={{},{},{-1,-1,0,.25,0,.75,0},{3,-1,0,.25,0,.75,0},{-1,3,0,.25,0,.75,0}};
    uint16_t ids[]={99,1,2,3};
    vb->bytes.resize(sizeof verts);
    ib->bytes.resize(sizeof ids);
    memcpy(vb->bytes.data(),verts,sizeof verts);
    memcpy(ib->bytes.data(),ids,sizeof ids);
    auto& item=scene.items.emplace_back();
    item.vertex=vb;
    item.index=ib;
    item.resolvedFirst=2;
    item.mesh={3,1,sizeof(Vertex),0,1,1,0,0,0,fo2scene::identity};
    item.mesh.uvOffset=12;
    auto check=[&](int red,int green) {
        glClearColor(0,0,0,0);
        glClear(GL_COLOR_BUFFER_BIT);
        assert(frontend.meshes({&scene,nullptr,pass},profileLimits(RenderProfile::GLES2)));
        unsigned char pixel[4];
        glReadPixels(8,8,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
        assert(pixel[0]==red && pixel[1]==green && pixel[3]==255);
    };
    check(0,255);
    check(0,255);
    for(auto& v:verts) v.s=.25f;
    memcpy(vb->bytes.data(),verts,sizeof verts);
    ++vb->revision;
    check(128,0);
    ib->dynamic=true;
    check(128,0);
    vb->dynamic=true;
    scene.images.detail.reset();
    check(128,255);
    puts("Terrain UV sets, static offsets, revision change and streamed fallback passed");
}
