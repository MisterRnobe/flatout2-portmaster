#include "../runtime/gles2/drawable.h"
#include "../runtime/render/backend.h"
#include "../runtime/render/display.h"
#include "../runtime/render/host_window.h"
#include "../runtime/render/pixel_input.h"
#include "../runtime/render/group_execution.h"
#include "../runtime/scene/frontend.h"
#include "../runtime/render/dxt_shadow.h"
#include <cassert>
#include <future>
#include "../runtime/gles2/render_replay.h"
#include "../runtime/gles2/cpu_race.h"

using namespace fo2render;
using namespace std::chrono_literals;

namespace fo2render::gles2 {
struct WindowView {};
int drains = 0;
bool show = false;
struct TestDrawable : Drawable {
    RenderLimits caps = profileLimits(RenderProfile::GLES2);
    const RenderLimits& limits() const override { return caps; }
    uint32_t frameBuffer() const override { return 1; }
    ResetResult resetPresentation(const Presentation& request) override {
        return caps.fitsTexture(request.width, request.height) ? ResetResult::Ready : ResetResult::Invalid;
    }
    void drain() override { ++drains; }
    bool drawMeshes(bool, const MeshPacket&) override { return false; }
    bool drawFrontend(bool offscreen, const Draw& draw, fo2scene::FrontendPass pass, const float* clip) override {
        if (draw.streamKind==Draw::StreamKind::Sprites) {
            SpriteParameters params{};
            assert(draw.vsConstants.size()==sizeof params);
            std::memcpy(&params,draw.vsConstants.data(),sizeof params);
            return pass==fo2scene::FrontendPass::Modulate && params.tint[0]==2 &&
                   params.tint[3]==1 && draw.raster.depthWrite!=draw.raster.blendOn &&
                   draw.effects[2]==float(192)/255;
        }
        return pass == fo2scene::FrontendPass::Modulate && draw.count == 3 && clip[15] == 1 &&
               draw.textures[0]->rgba[0][0] == 42 && draw.raster.blendOn;
    }
    bool readFrame(Bytes& bytes) override {
        bytes.resize(640*360*4);
        bytes[0] = 100;
        return true;
    }
    bool present() override { return show; }
    bool clearFrame(const std::shared_ptr<Image>& target, const ClearRegion& region, const Viewport& vp, const Scissor* rects) override {
        if (target) return target->width == 64 && vp.width == 64 && region.flags == 3;
        return vp.x == 10 && vp.width == 320 && region.count == 1 && rects && rects->top == 12;
    }
};
WindowViewPtr attachWindowView(void*) { return std::make_shared<WindowView>(); }
std::unique_ptr<Drawable> openDrawable(const WindowViewPtr&, const Presentation& request) {
    assert(request.width == 640 && request.height == 360);
    return std::make_unique<TestDrawable>();
}
}

static void checkReplay(bool mismatch,bool compare=false,bool isolate=false,bool raster=false) {
    struct Mock final : gles2::TestDrawable {
        unsigned presents=0,reads=0,draws=0,clears=0,meshes=0;
        bool drawMeshes(bool offscreen,const MeshPacket& m) override {
            assert(!offscreen && m.prepared && m.prepared->hidden.size()==1);
            // The synthetic capture marks an identity mesh hidden only in
            // the stored mask. Recomputing visibility always makes it visible.
            const auto arm=meshes/(48*4);
            if (auto* probe=gles2::RasterProbe::active) {
                ++probe->draws;
                assert(m.prepared->hidden.front());
                assert(probe->pixel==(meshes>=60 && meshes<180));
            } else assert(m.prepared->hidden.front()==(arm==1 || arm==2));
            ++meshes;
            return true;
        }
        bool clearFrame(const std::shared_ptr<Image>& target,const ClearRegion& region,
                        const Viewport&,const Scissor* rects) override {
            assert(target && target->width==64 && region.count==1 && rects[0].top==7);
            ++clears;
            return true;
        }
        std::vector<unsigned> budgets;
        gles2::CacheSample cacheSample() const override { return {40,40,4096,4096}; }
        void resetGeometryCache(unsigned mib) override { budgets.push_back(mib); }
        bool corrupt=false;
        bool drawFrontend(bool offscreen,const Draw& d,fo2scene::FrontendPass,const float* clip) override {
            assert(!offscreen && clip[15]==1 && d.offsets[0]==0 && d.indexStart==0);
            assert(d.baseVertex==-2 && d.indices->bytes[0]==2 && d.indices->bytes.size()==6);
            assert(d.streams[0]->bytes.size()==12 && d.streams[0]->bytes[0]==42);
            ++draws;
            return true;
        }
        bool readFrame(Bytes& pixels) override {
            auto* probe=gles2::RasterProbe::active;
            pixels.push_back(probe && probe->pixel ? 2 : (corrupt && reads>=48 ? 1 : 0));
            ++reads;
            return true;
        }
        bool present() override { ++presents; return true; }
    } drawable;
    drawable.corrupt=mismatch;
    setenv("FO2_GLES_REPLAY","1",1);
    if (compare) setenv("FO2_GLES_CACHE_AB","1",1);
    if (raster) setenv("FO2_RASTER_AB","1",1);
    if (isolate) setenv("FO2_ISOLATE_RENDER","1",1);
    gles2::RenderReplay replay;
    unsetenv("FO2_ISOLATE_RENDER");
    unsetenv("FO2_RASTER_AB");
    unsetenv("FO2_GLES_REPLAY");
    fo2scene::Submission scene;
    scene.raceVisible=true;
    RasterPass pass{};
    for (unsigned i=0;i<140 && !replay.recording;++i) {
        replay.mesh(false,{&scene,nullptr,pass});
        replay.present(drawable);
    }
    assert(replay.recording);
    Draw d;
    d.streams[0]=std::make_shared<Buffer>();
    d.streams[0]->bytes.resize(20);
    d.offsets[0]=4;
    d.strides[0]=4;
    d.indices=std::make_shared<Buffer>();
    d.indexStart=1;
    d.indexSize=2;
    d.baseVertex=-1;
    d.count=3;
    for (unsigned i=0;i<(raster?6u:48u);++i) {
        auto target=std::make_shared<Image>();
        target->width=64;
        Scissor rect{0,7,10,10};
        replay.clear(target,{1,3,0,1,0},{},&rect);
        if (isolate) {
            scene.items.resize(1);
            scene.items.front().mesh.world=fo2scene::identity;
            fo2scene::PreparedGeometry mask;
            mask.hidden={1};
            replay.mesh(false,{&scene,&mask,pass});
            mask.hidden.clear();
        }
        rect.top=0;
        d.indices->bytes={0,0,2,0,3,0,4,0};
        d.streams[0]->bytes[8]=42;
        replay.frontend(false,d,fo2scene::FrontendPass::Modulate,fo2scene::identity.data());
        d.indices->bytes.clear();
        d.streams[0]->bytes[8]=0;
        replay.present(drawable);
    }
    assert(replay.pending);
    ActivityGate gate;
    replay.play(drawable,gate);
    unsetenv("FO2_GLES_CACHE_AB");
    if (compare) {
        const std::vector<unsigned> expected=mismatch ? std::vector<unsigned>{12,12,16}
                                                      : std::vector<unsigned>{12,12,16,16,12,16};
        assert(drawable.budgets==expected);
    } else assert(drawable.budgets.empty());
    assert(!replay.pending && !replay.recording);
    assert(drawable.clears==drawable.presents);
    assert(drawable.draws==drawable.presents && drawable.presents==(mismatch?1:raster?240:isolate?768:compare?576:288));
    assert(drawable.reads==(mismatch?49:raster?30:(compare || isolate)?240:96));
    if (isolate) assert(drawable.meshes==drawable.presents);
}

static void checkCpuRace() {
    using namespace gles2;
    setenv("FO2_CPU_RACE","1",1);
    auto start=[](CpuRace& run) {
        for (int i=0;i<180;i++) run.present(true);
        assert(!raceUncapped && !run.cpuOnly);
        for (int i=0;i<120;i++) {
            run.mesh(true,1);
            run.present(true);
        }
        assert(raceUncapped);
    };
    CpuRace run;
    start(run);
    for (bool skip:{false,true,true,false,true,false,false,true}) {
        for (int i=0;i<68;i++) {
            assert(run.cpuOnly==skip && raceUncapped);
            run.mesh(true,3);
            run.sprite();
            run.present(true);
        }
    }
    assert(!run.enabled && !run.cpuOnly && !raceUncapped);
    CpuRace abort;
    start(abort);
    abort.present(true);
    assert(!abort.enabled && !raceUncapped);
    setenv("FO2_CPU_FIRST","1",1);
    CpuRace capture;
    start(capture);
    assert(capture.cpuOnly);
    capture.readback();
    unsetenv("FO2_CPU_FIRST");
    assert(!capture.enabled && !raceUncapped);
    setenv("FO2_CPU_PROFILE","1",1);
    CpuRace profile;
    start(profile);
    for (int i=0;i<32*68;i++) {
        assert(profile.cpuOnly && raceUncapped);
        profile.mesh(true,1);
        profile.present(true);
    }
    assert(!profile.enabled && !profile.cpuOnly && !raceUncapped);
    unsetenv("FO2_CPU_PROFILE");
    setenv("FO2_GLES_PROFILE","1",1);
    CpuRace rendered;
    start(rendered);
    for (int i=0;i<16*68;i++) {
        assert(!rendered.cpuOnly && raceUncapped);
        rendered.mesh(true,1);
        rendered.present(true);
    }
    assert(!rendered.enabled && !raceUncapped);
    unsetenv("FO2_GLES_PROFILE");
    unsetenv("FO2_CPU_RACE");
}

int main() {
    checkCpuRace();
    checkReplay(false);
    checkReplay(true);
    checkReplay(false,true);
    checkReplay(true,true);
    checkReplay(false,false,true);
    checkReplay(true,false,true);
    checkReplay(false,false,true,true);
    assert(!gles2::RasterProbe::active);
    int window;
    setRenderSize(640, 360);
    setHostWindow(&window);
    assert(displayProfile().depth16 && !displayProfile().depth24Stencil8);
    auto session = openSession(&window, {0, 0, 0, true, 0});
    auto* context = session.context.get();
    assert(context && session.textureBudgetBytes == (64u << 20));
    assert(!openSession(&window, {}).context);
    const auto pass = backendRasterPass(context);
    assert(pass.depth && pass.depth->depth && pass.color->width == 640);
    assert(backendAttachment(context, false)->view == pass.color);
    Viewport vp{10, 0, 320, 180, 0, 1};
    backendApplyState(context, {StateField::Viewport, 0, 0, 0, nullptr, &vp});
    Scissor rect{12, 12, 100, 100};
    backendClear(context, {1, 3, 0xff000000, 1, 0}, &rect);
    context->presentQueuedFrame();
    assert(presentedFrames() == 0);

    auto screen = backendAttachment(context,false);
    auto offscreen = backendAllocateSurface(context,64,64,{PixelEncoding::RGBA8});
    backendApplyState(context,{StateField::ColorTarget,0,0,0,offscreen.get()});
    backendClear(context,{0,3,0xff000000,1,0},nullptr);
    backendApplyState(context,{StateField::ColorTarget,0,0,0,screen.get()});
    backendApplyState(context,{StateField::Viewport,0,0,0,nullptr,&vp});

    // The compressed shadow survives release of the incoming decoded mip.
    auto bc = backendAllocateTexture(context,4,4,1,1,{PixelEncoding::RGBA8},TextureInit::DecodedDXT);
    bc->guestDXT = std::make_shared<CompressedTexture>(0x31545844,4,4,1,1);
    auto& blocks = bc->guestDXT->bytes(0,0);
    blocks[1] = 0xf8;
    auto decoded = decodeDXT(1,4,4,blocks.data(),blocks.size());
    assert(bc->uploadRGBA(0,4,4,decoded.data(),decoded.size()));
    assert(backendImage(bc.get())->rgba[0].empty());
    assert(backendImage(bc.get())->blocks.get() == &bc->guestDXT->data);
    Bytes readback(64);
    assert(bc->readLevel(0,0,readback.data(),readback.size(),16) && readback==decoded);

    auto capture = backendCaptureFrame(context,{PixelEncoding::BGRA8});
    PixelAccess pixels{};
    auto read = backendMapPixels(backendSurfacePixels(capture.get()),pixels,nullptr,false);
    assert(read && pixels.bytes[2] == 100 && read->finish());

    // A movie writes a rectangle inside a padded BGRX atlas. The guest
    // must still see exact packed bytes after the renderer consumes it.
    auto texture = backendAllocateTexture(context,4,2,0,1,{PixelEncoding::BGRX8});
    auto image = backendImage(texture.get());
    assert(image->levels == 3 && image->rgba[0].empty());
    uint8_t rows[12]{1,2,42,0,0,0,0,0,3,4,99,0};
    assert(texture->uploadRows(0,0,{0,0,4,2},{rows,sizeof rows,8,2,4}));
    assert(image->rgba[0][0] == 42 && image->rgba[0][3] == 255 && image->rgba[0][16] == 99);
    assert(!texture->uploadRows(0,0,{0,14,4,2},{rows,sizeof rows,8,2,4}));
    uint8_t packed[8]{};
    assert(texture->readRows(0,0,{0,0,4,2},packed,sizeof packed,4));
    assert(packed[2] == 42 && packed[3] == 0 && packed[6] == 99);
    auto mip = backendMip(texture.get(),0,1);
    auto mapping = backendMapPixels(backendSurfacePixels(mip.get()),pixels,nullptr,true);
    assert(mapping && pixels.pitch == 8);
    pixels.bytes[2] = 31;
    assert(mapping->finish() && image->rgba[1][0] == 31);
    auto copy = backendAllocateTexture(context,4,2,0,1,{PixelEncoding::BGRX8});
    assert(backendCopyTexture(texture.get(),copy.get()));
    assert(backendImage(copy.get())->rgba == image->rgba);

    GroupPacket group;
    group.publishState = false;
    group.materials.emplace_back();
    auto& item = group.objects.emplace_back();
    item.range.triangles = 1;
    auto object = backendResolveSingle(context,group);
    auto& state = object.bindings;
    state.vertexProgram = {0xe539ac0c9672e9baull,84};
    state.pixelProgram = {0x12ac2783e5b09938ull,32};
    state.sampled[0].image = image;
    state.pipeline.raster.blendOn = true;
    state.layout.fields = {{0,0,Element::Float3,VertexSemantic::Position},
                           {0,12,Element::Color,VertexSemantic::Color},
                           {0,16,Element::Float2,VertexSemantic::TexCoord}};
    state.strides[0] = 24;
    state.vertices[0].data = backendAllocateGeometry(72,0,true)->data;
    object.properties.projectionMatrix[15] = 1;
    MaterialChecks checks{};
    assert(fo2DrawScene(context,SinglePacket{group,object,&checks}) && checks.frontend == 1);

    object.properties.projectionMatrix[14]=1;
    object.range.program=fo2scene::GroupProgram::Static2x;
    state.pixelProgram={0x1b4eadc83a994796ull,48};
    state.depthTarget=std::make_shared<Image>();
    state.pipeline.raster.depthOn=true;
    state.pipeline.alpha.enabled=true;
    state.pipeline.alpha.reference=float(192)/255;
    for (bool write:{true,false}) {
        state.pipeline.raster.depthWrite=write;
        state.pipeline.raster.blendOn=!write;
        MaterialChecks foliage{};
        assert(fo2DrawScene(context,SinglePacket{group,object,&foliage}) && foliage.frontend==1);
    }

    const auto& controls = backendControls();
    controls.setAppActive(false);
    controls.setAppActive(false);
    assert(gles2::drains == 1);
    std::promise<void> started;
    auto worker = std::async(std::launch::async, [&] {
        started.set_value();
        context->presentQueuedFrame();
    });
    started.get_future().wait();
    assert(worker.wait_for(30ms) == std::future_status::timeout);
    gles2::show = true;
    controls.setAppActive(true);
    worker.get();
    assert(presentedFrames() == 1);
    assert(resetPresentation(context, {4096, 480}) == ResetResult::Invalid);
    assert(backendRasterPass(context).color == pass.color);
    assert(resetPresentation(context, {800, 480}) == ResetResult::Ready);
    const auto updated = backendRasterPass(context);
    assert(updated.color != pass.color && !updated.depth && updated.viewport.width == 800);
    session = {};
    controls.setAppActive(false);
    assert(gles2::drains == 1);
    controls.setAppActive(true);
    assert(openSession(&window, {}).context);
    setHostWindow(nullptr);
}
