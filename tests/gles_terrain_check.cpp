#define SDL_USE_BUILTIN_OPENGL_DEFINITIONS
#include "SDL_egl.h"
#include "frontend.h"
#include "blend_mask.h"
#include "raster_probe.h"
#include "backend_probe.h"
#include "runtime/scene/submission.h"
#include "runtime/scene/prepared_geometry.h"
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
        assert(pixel[0]==red && pixel[1]==green && pixel[3]==(scene.material.cutout ? 128 : 255));
    };
    auto checkSinglePixel=[] {
        unsigned char pixels[16*16*4];
        glReadPixels(0,0,16,16,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
        for (int i=0;i<256;++i) assert(bool(pixels[4*i+1])==(i==8*16+8));
    };
    glClear(GL_COLOR_BUFFER_BIT);
    {
        gles2::RasterProbe probe(true,true);
        check(0,255);
        checkSinglePixel();
        assert(probe.draws==1);
    }
    {
        gles2::RasterProbe skip(true,true,true);
        glDisable(GL_SCISSOR_TEST);
        glClear(GL_COLOR_BUFFER_BIT);
        assert(frontend.meshes({&scene,nullptr,pass},profileLimits(RenderProfile::GLES2)));
        unsigned char pixel[4];
        glReadPixels(8,8,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
        assert(skip.draws==1 && pixel[1]==0);
    }
    check(0,255);
    assert(!glIsEnabled(GL_SCISSOR_TEST));
    GLint plain = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM,&plain);
    assert(plain && glGetUniformLocation(plain,"alphaTest")==-1);
    assert(glGetUniformLocation(plain,"mode")==-1 && glGetUniformLocation(plain,"mask")>=0);
    {
        gles2::BackendProbe stock(gles2::BackendProbe::Stock);
        check(0,255);
        GLint generic=0;
        glGetIntegerv(GL_CURRENT_PROGRAM,&generic);
        assert(generic!=plain && glGetUniformLocation(generic,"mode")>=0);
    }
    check(0,255);
    // Alternate vertex streams within one packet. The last static draw
    // must rebind both buffers after the streamed draw.
    auto mixed = scene;
    auto streamed = std::make_shared<fo2scene::Resource>();
    streamed->bytes = vb->bytes;
    streamed->dynamic = true;
    Vertex redVerts[5];
    memcpy(redVerts,verts,sizeof verts);
    for (auto& v:redVerts) v.s=.25f;
    memcpy(streamed->bytes.data(),redVerts,sizeof redVerts);
    mixed.items.push_back(item);
    mixed.items.push_back(item);
    mixed.items.back().vertex = streamed;
    assert(frontend.meshes({&mixed,nullptr,pass},profileLimits(RenderProfile::GLES2)));
    unsigned char restored[4];
    glReadPixels(8,8,1,1,GL_RGBA,GL_UNSIGNED_BYTE,restored);
    assert(restored[0]==128 && restored[1]==0);
    mixed.items.push_back(item);
    assert(frontend.meshes({&mixed,nullptr,pass},profileLimits(RenderProfile::GLES2)));
    glReadPixels(8,8,1,1,GL_RGBA,GL_UNSIGNED_BYTE,restored);
    assert(restored[0]==0 && restored[1]==255);
    // Two live snapshots above the old 12 MiB combined limit must coexist.
    vb->bytes.resize(7u << 20);
    ++vb->revision;
    check(0,255);
    GLint firstBuffer = 0, secondBuffer = 0;
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&firstBuffer);
    auto other = std::make_shared<fo2scene::Resource>();
    other->bytes = vb->bytes;
    item.vertex = other;
    check(0,255);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&secondBuffer);
    assert(firstBuffer != secondBuffer && glIsBuffer(firstBuffer));
    item.vertex = vb;
    check(0,255);
    GLint reused = 0;
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&reused);
    assert(reused == firstBuffer);
    for(auto& v:verts) v.s=.25f;
    memcpy(vb->bytes.data(),verts,sizeof verts);
    ++vb->revision;
    check(128,0);
    ib->dynamic=true;
    check(128,0);
    vb->dynamic=true;
    scene.images.detail.reset();
    check(128,255);
    {
        fo2scene::PreparedGeometry prepared;
        fo2scene::Visibility view;
        auto batch=scene;
        auto renderPrepared=[&](bool textured) {
            prepared.prepare(batch,view,false);
            assert(prepared.textured==textured);
            glClear(GL_COLOR_BUFFER_BIT);
            assert(frontend.meshes({&batch,&prepared,pass},profileLimits(RenderProfile::GLES2)));
            GLint program=0;
            glGetIntegerv(GL_CURRENT_PROGRAM,&program);
            assert((glGetUniformLocation(program,"mode")==-1)==textured);
            unsigned char pixel[4];
            glReadPixels(8,8,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
            assert(pixel[0]==(textured ? 128 : 255) && pixel[1]==255);
        };
        renderPrepared(true);
        batch.items.push_back(item);
        batch.items.back().mesh.uvOffset=0;
        renderPrepared(false);
        batch.items.pop_back();
        renderPrepared(true);
    }
    for (auto mode:{gles2::BackendProbe::Full,gles2::BackendProbe::Client}) {
        gles2::BackendProbe probe(mode);
        probe.begin(false);
        check(128,255);
        const bool client=mode==gles2::BackendProbe::Client;
        assert(probe.uploads==(client ? 0u : 2u) && probe.bytes>0);
        GLint vertex=-1,index=-1;
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&vertex);
        glGetIntegerv(GL_ELEMENT_ARRAY_BUFFER_BINDING,&index);
        assert((vertex==0)==client && (index==0)==client);
    }
    puts("Terrain UV sets, static offsets, revision change and streamed fallback passed");

    {
        gles2::BackendProbe probe(gles2::BackendProbe::Resident);
        for (auto& stream:probe.stream) stream.capacity=4096;
        for (bool warm:{true,false}) {
            probe.begin(warm);
            check(128,255);
            check(128,255);
            assert(!probe.uploads);
            for (auto& stream:probe.stream) assert(stream.cursor==2);
        }
        for (auto& stream:probe.stream) glDeleteBuffers(1,&stream.name);
    }
    {
        gles2::BackendProbe probe(gles2::BackendProbe::Simple);
        check(128,128);
    }
    check(128,255);
    Draw sprite;
    sprite.color=pass.color;
    sprite.raster.viewport[2]=sprite.raster.viewport[3]=16;
    sprite.streamKind=Draw::StreamKind::Sprites;
    sprite.strides[0]=24;
    sprite.count=3;
    struct Leaf { float x,y,z; uint32_t bgra; float u,v; };
    Leaf leaves[]={{-1,-1,0,0xff804020,0,0},{3,-1,0,0xff804020,0,0},{-1,3,0,0xff804020,0,0}};
    sprite.streams[0]=std::make_shared<Buffer>();
    sprite.streams[0]->bytes.resize(sizeof leaves);
    memcpy(sprite.streams[0]->bytes.data(),leaves,sizeof leaves);
    SpriteParameters params{};
    params.tint[0]=params.tint[1]=params.tint[2]=2;
    storeParameters(sprite.vsConstants,params);
    sprite.textures[0]=std::make_shared<Image>();
    sprite.textures[0]->rgba={{255,255,255,128}};
    sprite.effects[0]=1;
    sprite.effects[1]=7;
    sprite.effects[2]=192.f/255;
    auto leaf=[&](int red,int green) {
        assert(frontend.draw(sprite,fo2scene::FrontendPass::Modulate,fo2scene::identity.data(),
                             profileLimits(RenderProfile::GLES2)));
        unsigned char pixel[4];
        glReadPixels(8,8,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
        assert(pixel[0]==red && pixel[1]==green);
    };
    glClear(GL_COLOR_BUFFER_BIT);
    leaf(0,0);
    GLint tested = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM,&tested);
    assert(tested != plain && glGetUniformLocation(tested,"alphaTest")>=0);
    // The same sprite must survive a disabled test, then fail again when
    // switching back. Both programs need their own transform and mode.
    sprite.effects[0]=0;
    {
        gles2::RasterProbe probe(true,true);
        leaf(255,128);
        checkSinglePixel();
        assert(probe.draws==1);
    }
    leaf(255,128);
    assert(!glIsEnabled(GL_SCISSOR_TEST));
    GLint current = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM,&current);
    assert(current!=plain && glGetUniformLocation(current,"mode")>=0);
    glClear(GL_COLOR_BUFFER_BIT);
    sprite.effects[0]=1;
    leaf(0,0);
    sprite.effects[2]=128.f/255;
    leaf(255,128);
    glGetIntegerv(GL_CURRENT_PROGRAM,&current);
    assert(current!=tested && glGetUniformLocation(current,"mode")==-1);
    glClear(GL_COLOR_BUFFER_BIT);
    sprite.effects[2]=64.f/255;
    sprite.raster.depthWrite=false;
    sprite.raster.blendOn=true;
    sprite.raster.src=Blend::SrcAlpha;
    sprite.raster.dst=Blend::InvSrcAlpha;
    leaf(128,64);
    auto& r=sprite.raster;
    assert(!gles2::canBlendMask(r,true)); // Alpha still replaces destination alpha.
    r.dstAlpha=Blend::InvSrcAlpha;
    assert(gles2::canBlendMask(r,true));
    r.depthWrite=true;
    assert(!gles2::canBlendMask(r,true) && gles2::canBlendMask(r,false));
    r.depthWrite=false;
    r.stencilOn=true;
    assert(!gles2::canBlendMask(r,true));
    r.stencilOn=false;
    r.blend=BlendOp::Subtract;
    assert(!gles2::canBlendMask(r,true));
    r.blend=BlendOp::Add;
    r.dst=Blend::Zero;
    assert(!gles2::canBlendMask(r,true));
    r.dst=Blend::InvSrcAlpha;
    glClearColor(0,1,0,1);
    glClear(GL_COLOR_BUFFER_BIT);
    // Generic shader and leaf shader must both preserve all channels on rejection.
    sprite.textures[0]->rgba[0][3]=127;
    ++sprite.textures[0]->version;
    for (float ref : {192.f,128.f}) {
        sprite.effects[2]=ref/255;
        leaf(0,255);
        unsigned char rgba[4];
        glReadPixels(8,8,1,1,GL_RGBA,GL_UNSIGNED_BYTE,rgba);
        assert(rgba[2]==0 && rgba[3]==255);
    }
    glClearColor(0,0,0,0);
    glClear(GL_COLOR_BUFFER_BIT);
    sprite.textures[0]->rgba[0][3]=128;
    ++sprite.textures[0]->version;
    leaf(128,64);
    sprite.effects[2]=64.f/255;
    r.dstAlpha=Blend::Zero;
    sprite.raster.blendOn=false;
    leaf(255,128);
    for (bool linear : {false,true,false,true}) {
        sprite.samplers[0].magLinear=linear;
        leaf(255,128);
        GLint filter=0;
        glGetTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,&filter);
        assert(filter==(linear ? GL_LINEAR : GL_NEAREST));
    }
    scene.material.tree=true;
    scene.material.cutout=true;
    scene.images.base->rgba[0][3]=127;
    ++scene.images.base->version;
    glClear(GL_COLOR_BUFFER_BIT);
    assert(frontend.meshes({&scene,nullptr,pass},profileLimits(RenderProfile::GLES2)));
    unsigned char clear[4];
    glReadPixels(8,8,1,1,GL_RGBA,GL_UNSIGNED_BYTE,clear);
    assert(!clear[0] && !clear[1] && !clear[3]);
    glGetIntegerv(GL_CURRENT_PROGRAM,&current);
    assert(current!=tested && glGetUniformLocation(current,"mode")==-1);
    scene.images.base->rgba[0][3]=128;
    ++scene.images.base->version;
    check(128,255);
    puts("Leaf alpha cutoff, edge blending, RGB gain and tint reset passed");

    scene.raceVisible=true;
    scene.material.tree=scene.material.cutout=false;
    scene.images.base=std::make_shared<Image>();
    auto& ground=*scene.images.base;
    ground.width=1024;
    ground.levels=2;
    ground.rgba={Bytes(1024*4,11),Bytes(512*4,255)};
    check(255,255); // Prefer the existing decoded mip.
    glGetIntegerv(GL_CURRENT_PROGRAM,&current);
    assert(current!=plain && glGetUniformLocation(current,"mask")==-1);
    sprite.textures[0]=std::make_shared<Image>();
    auto& atlas=*sprite.textures[0];
    atlas.width=1024;
    atlas.rgba={Bytes(1024*4,255)};
    for (unsigned i=0;i<1024;++i)
        atlas.rgba[0][4*i]=i%4 ? 0 : 255;
    leaf(64,128); // A 4:1 reduction also works on single-row images.
    frontend.endFrame();
    puts("Decoded race mip and sprite filtering passed");
}
