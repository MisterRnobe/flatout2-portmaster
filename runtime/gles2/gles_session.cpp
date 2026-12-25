#include "drawable.h"
#include "bindings.h"
#include "../scene/frontend.h"
#include "../render/scene_consumer.h"
#include "../host/frame_stats.h"
#include "../render/activity_gate.h"
#include "../render/backend.h"
#include "../render/display.h"
#include "../render/host_window.h"
#include "../render/pixel_input.h"
#include "../render/state_values.h"
#include <atomic>
#include "render_replay.h"
#include "cpu_race.h"

namespace fo2render {
namespace {
ActivityGate activity;
gles2::WindowViewPtr view;
std::atomic<bool> racing{false};
// The guest owns one ordered session. Access this pointer only under activity.
gles2::Drawable* activeDrawable = nullptr;

Presentation resolveSize(Presentation request) {
    const auto profile = displayProfile();
    if (!request.width) request.width = profile.width;
    if (!request.height) request.height = profile.height;
    return request;
}

struct FrameContext final : CommandContext, StateRecorder<gles2::State> {
    SceneConsumer<BackendPackets> consumer;
    gles2::RenderReplay replay;
    gles2::CpuRace cpuRace;
    unsigned rejectedDraws = 0;
    std::unique_ptr<gles2::Drawable> drawable;
    std::shared_ptr<BackendSurface> color, depth;

    void configure(const Presentation& request) {
        color = backendAllocateSurface(this,request.width,request.height,
                                       attachmentDescriptor(request.colorFormat,false));
        depth = request.enableDepth ? backendAllocateSurface(this,request.width,request.height,
                                      attachmentDescriptor(request.depthFormat,true)) : nullptr;
        if (!color || (request.enableDepth && !depth))
            throw std::runtime_error("Invalid GLES2 attachment format");
        state = {};
        state.target = color;
        state.depth = depth;
        state.colorTarget = color->view;
        state.depthTarget = depth ? depth->view : nullptr;
        state.viewport = {0, 0, request.width, request.height, 0, 1};
        state.scissor = {0, 0, int32_t(request.width), int32_t(request.height)};
        initializeState(state, request.enableDepth);
    }

    ~FrameContext() override {
        auto lease = activity.enter();
        if (activeDrawable == drawable.get()) activeDrawable = nullptr;
        drawable.reset();
    }

    ResetResult resetPresentation(const Presentation& settings) override {
        auto lease = activity.enter();
        const auto request = resolveSize(settings);
        const auto result = drawable->resetPresentation(request);
        if (result == ResetResult::Ready) configure(request);
        return result;
    }

    void presentQueuedFrame() override {
        auto lease = activity.enter();
        replay.present(*drawable);
        const bool ok=cpuRace.cpuOnly || drawable->present();
        // Keep the host scenario and frame counters advancing in the null pass.
        if (ok) fo2host::publishFrame();
        cpuRace.present(ok);
        lease.unlock();
        if (replay.pending) replay.play(*drawable,activity);
    }
};

void setActive(bool active) {
    activity.setActive(active, [] {
        if (activeDrawable) activeDrawable->drain();
    });
}
}

const BackendControls& backendControls() {
    static const BackendControls controls{
        [] { return racing.load(); }, [](bool value) { racing.store(value); }, setActive
    };
    return controls;
}

int checkBackendArguments(int, char**, bool) { return -1; }

void prepareWindowView(void* window) {
    view = gles2::attachWindowView(window);
    if (!view) throw std::runtime_error("Cannot attach GLES2 view to SDL window");
}

void destroyWindowView() { view.reset(); }

DisplayProfile backendDisplayProfile(uint32_t width, uint32_t height) {
    constexpr auto limits = profileLimits(RenderProfile::GLES2);
    return {width, height, 60, "OpenGL ES 2.0", "Apple OpenGL ES", "Display",
            0x106b, limits.textureDimension, 1, true, false, false, false};
}

Session openSession(void* window, const Presentation& settings) {
    auto lease = activity.enter();
    if (!window || window != hostWindow() || !view || activeDrawable) return {};
    const auto request = resolveSize(settings);
    auto drawable = gles2::openDrawable(view, request);
    if (!drawable) return {};
    const auto budget = drawable->limits().textureBudgetBytes;
    auto context = std::make_shared<FrameContext>();
    context->configure(request);
    context->drawable = std::move(drawable);
    activeDrawable = context->drawable.get();
    return {std::move(context), budget};
}
}

using namespace fo2render;

void backendClear(CommandContext* raw, const ClearRegion& region, const Scissor* rects) {
    auto lease = activity.enter();
    auto& context = *static_cast<FrameContext*>(raw);
    const auto& state = context.state;
    if (context.cpuRace.cpuOnly && state.target) return;
    if (!state.target || !context.drawable->clearFrame(state.target == context.color ? nullptr : state.colorTarget,
                                                       region, state.viewport, rects))
        throw std::runtime_error("Unsupported GLES2 framebuffer clear");
    if (context.replay.recording) context.replay.clear(state.target==context.color ? nullptr : state.colorTarget,region,state.viewport,rects);
}

RasterPass backendRasterPass(CommandContext* raw) {
    return static_cast<FrameContext*>(raw)->state.rasterPass();
}

std::shared_ptr<BackendSurface> backendAttachment(CommandContext* raw, bool depth) {
    auto& context = *static_cast<FrameContext*>(raw);
    return depth ? context.state.depth : context.state.target;
}

void backendApplyState(CommandContext* raw, const StateUpdate& update) {
    auto& context = *static_cast<FrameContext*>(raw);
    auto& state = context.target();
    auto& mask = context.recordMask;
    using F = StateField;
    auto* program = static_cast<BackendPipelineResource*>(update.resource);
    auto* geometry = static_cast<BackendGeometry*>(update.resource);
    switch (update.field) {
    case F::Texture:
        state.textureSlot(update.slot,pinStorage(static_cast<BackendTexture*>(update.resource)));
        if (context.recording) mask.textures.set(update.slot);
        return;
    case F::VertexProgram:
        state.vertexSlot(pinStorage(program));
        if (context.recording) mask.vs = true;
        return;
    case F::PixelProgram:
        state.pixelSlot(pinStorage(program));
        if (context.recording) mask.ps = true;
        return;
    case F::Declaration: case F::VertexFormat:
        if (update.field == F::Declaration) state.layoutSlot(pinStorage(program));
        else {
            state.layoutSlot({});
            state.layout = decodeVertexFormat(update.value);
            state.fvf = update.value;
        }
        if (context.recording) mask.decl = mask.fvf = true;
        return;
    case F::Stream:
        state.streamSlot(update.slot,gles2::Resources::stream(geometry),update.key,update.value);
        if (context.recording) mask.streams.set(update.slot);
        return;
    case F::StreamRate:
        if (update.slot >= state.rates.size()) throw std::invalid_argument("Invalid stream rate");
        state.streamRate(update.slot,update.value);
        if (context.recording) mask.frequencies.set(update.slot);
        return;
    case F::Indices:
        state.indexSlot(gles2::Resources::indices(geometry));
        if (context.recording) mask.indices = true;
        return;
    case F::ColorTarget: case F::DepthTarget: {
        auto surface = pinStorage(static_cast<BackendSurface*>(update.resource));
        auto image = surface ? surface->view : nullptr;
        if (update.field == F::ColorTarget) {
            state.target = surface;
            state.colorTarget = image;
            if (image) state.viewport = {0,0,image->width,image->height,0,1};
        } else {
            state.depth = surface;
            state.depthTarget = image;
        }
        return;
    }
    default: break;
    }
    if (!context.applyValue(update))
        throw std::runtime_error("Unsupported GLES2 resource state");
}

bool backendReadState(const CommandContext* raw, const StateRead& read, void* out) {
    return readStateValues(static_cast<const FrameContext*>(raw)->state,read,out);
}

void backendMaterialPass(CommandContext* raw, MaterialRun run) {
    for (unsigned i=0; i<run.count; ++i) backendApplyState(raw,run.fields[i]);
}

void backendMaterialBindings(CommandContext* raw, MaterialBindings* bindings, bool restore) {
    auto& state = static_cast<FrameContext*>(raw)->state;
    for (unsigned i=0; i<bindings->slots.size(); ++i) {
        auto& slot = bindings->slots[i];
        if (restore) {
            state.textureSlot(i,std::move(slot.texture));
            for (unsigned k=0; k<slot.sampler.size(); ++k) state.samplerValue(i,k+1,slot.sampler[k]);
        } else {
            slot.texture = state.textures[i];
            std::copy_n(state.ss[i].begin()+1,slot.sampler.size(),slot.sampler.begin());
        }
    }
}

namespace {
struct Snapshot final : StateSnapshot, StateEdits<gles2::State> {};

bool frontend(FrameContext& context, const DrawState& state, const MaterialState& properties,
              const DrawRange& range, const fo2scene::MaterialBatch* batch=nullptr) {
    Draw draw;
    auto pass = fo2scene::frontendPass(state,properties.clip());
    using Sprite=fo2scene::Sprite;
    if (pass==fo2scene::FrontendPass::None && state.colorTarget && state.depthTarget &&
        !state.pipeline.raster.stencilOn && !state.rates[0].nonDefault) {
        // The producer can identify the program even if no shader bytecode
        // is retained. Validate the ordered bindings just as Metal does.
        MaterialSelection selected;
        if (batch) {
            state.bindTargets(draw);
            state.bindRaster(draw);
            const MaterialSelector selector(state,*batch,draw,properties.clip(),fo2scene::materialRoutes(),
                                            false,false,racing.load(),true,false);
            selected=selector.select();
        }
        if (selected.empty()) selected.sprite=sceneSprite(state,properties.clip(),true);
        if (selected.sprite!=Sprite::None || selected.lit==fo2scene::LitMaterial::Texture) {
            pass=fo2scene::FrontendPass::Modulate;
            if (selected.sprite!=Sprite::None) {
                auto params=properties.sprite(selected.sprite);
                if (selected.sprite!=Sprite::Modulate)
                    for (int c=0;c<3;++c) params.tint[c]*=2;
                draw.streamKind=Draw::StreamKind::Sprites;
                storeParameters(draw.vsConstants,params);
            }
        }
    }
    pass=fo2scene::prepareGeometry(state,pass,range,draw);
    if (state.colorTarget && pass != fo2scene::FrontendPass::None) {
        auto lease = activity.enter();
        if (context.cpuRace.enabled) context.cpuRace.sprite();
        if (context.cpuRace.cpuOnly) return true;
        if (context.drawable->drawFrontend(state.colorTarget != context.color->view,draw,pass,properties.clip())) {
            if (context.replay.recording)
                context.replay.frontend(state.colorTarget!=context.color->view,draw,pass,properties.clip());
            return true;
        }
    }
    if (racing.load() && batch) {
        static bool reported[64]{};
        const unsigned id=unsigned(batch->program);
        if (id<64 && !reported[id]) {
            reported[id]=true;
            std::fprintf(stderr,"[FO2 GLES2] Unsupported scene material=%u stride=%u vs=%llx ps=%llx\n",
                         id,state.strides[0],(unsigned long long)state.vertexProgram.hash,
                         (unsigned long long)state.pixelProgram.hash);
        }
    }
    if (++context.rejectedDraws <= 8) {
        std::fprintf(stderr,"[FO2 GLES2] Rejected draw pass=%u stride=%u vs=%llx ps=%llx\n",
                     unsigned(pass),state.strides[0],(unsigned long long)state.vertexProgram.hash,
                     (unsigned long long)state.pixelProgram.hash);
    }
    return false;
}
}

std::shared_ptr<StateSnapshot> backendAllocateSnapshot(CommandContext*) {
    return std::make_shared<Snapshot>();
}

void backendStateBlock(CommandContext* raw, StateSnapshot* block, BlockAction action, StateScope scope) {
    auto& context = *static_cast<FrameContext*>(raw);
    auto* saved = static_cast<Snapshot*>(block);
    if (!saved && action != BlockAction::Begin) throw std::invalid_argument("Missing state snapshot");
    switch (action) {
    case BlockAction::Begin:
        if (!context.begin()) throw std::logic_error("Nested state block");
        break;
    case BlockAction::Finish:
        if (!context.finish(*saved)) throw std::logic_error("Missing state block");
        break;
    case BlockAction::Snapshot: saved->initialize(context.state,context.allMask(scope)); break;
    case BlockAction::Capture: saved->captureFrom(context.state); break;
    case BlockAction::Apply: saved->applyTo(context.state); break;
    }
}

void backendSubmit(CommandContext* raw, const DrawPacket& packet, const void* vertices,
                   const void* indices, const MaterialSampling* sampling) {
    auto& context = *static_cast<FrameContext*>(raw);
    if (!packet.elements) return;
    DrawState state = context.state;
    auto range = packet.geometry();
    if (sampling) sampling->apply(state,gles2::Resources{});
    if (packet.route == DrawPacket::Route::Inline) {
        auto copy = [](const void* input, unsigned bytes) {
            if (!input || !bytes) throw std::invalid_argument("Missing inline data");
            auto buffer = std::make_shared<Buffer>();
            buffer->bytes.resize(bytes);
            std::memcpy(buffer->bytes.data(),input,bytes);
            return buffer;
        };
        state.vertices[0] = {copy(vertices,range.vertexBytes),true};
        state.offsets[0] = 0;
        state.strides[0] = range.stride;
        context.state.streamSlot(0,{},0,0);
        if (range.indexed) {
            if (!range.count || range.indexBytes%range.count) throw std::invalid_argument("Invalid indices");
            state.indexBuffer = copy(indices,range.indexBytes);
            state.indexBytes = range.indexBytes/range.count;
            context.state.indexSlot({});
        }
    }
    frontend(context,state,context.state.properties,range);
}

GroupState fo2render::bindGroupResources(CommandContext* raw,const ObjectMaterial& material,
                                         const ObjectGeometry& geometry) {
    auto& state = static_cast<FrameContext*>(raw)->state;
    for (unsigned i=0; i<material.textures.size(); ++i)
        if (material.textures[i]) state.textureSlot(i,pinStorage(*material.textures[i]));
    if (material.layout) state.layoutSlot(pinStorage(*material.layout));
    if (material.vertex) state.vertexSlot(pinStorage(*material.vertex));
    if (material.pixel) state.pixelSlot(pinStorage(*material.pixel));
    if (const auto& stream = geometry.vertices)
        state.streamSlot(0,gles2::Resources::stream(stream->buffer),stream->offset,stream->stride);
    if (geometry.indices) state.indexSlot(gles2::Resources::indices(*geometry.indices));
    return {state,nullptr};
}

ResolvedObject backendResolveSingle(CommandContext* raw,const GroupPacket& group) {
    const auto& state = static_cast<FrameContext*>(raw)->state;
    return resolveSingle(state,state.properties,group,gles2::Resources{});
}

MaterialDefaults backendMaterialDefaults(CommandContext* raw) {
    const auto& state = static_cast<FrameContext*>(raw)->state;
    return {state,state.properties};
}

bool fo2DrawScene(CommandContext* raw, const ScenePacket& packet) {
    auto& context = *static_cast<FrameContext*>(raw);
    // Preserve the published group tail even when a garage object needs a
    // 3D material. Later menu packets inherit that state.
    return context.consumer.submit(packet,gles2::Resources{},
        [&](const MeshPacket& mesh,const char* error) {
            auto lease = activity.enter();
            if (!error && context.cpuRace.enabled) {
                context.cpuRace.mesh(mesh.submission->raceVisible.value_or(false),mesh.submission->items.size());
                if (context.cpuRace.cpuOnly) return true;
            }
            if (error || !context.drawable->drawMeshes(mesh.pass.color != context.color->view,mesh)) {
                std::fprintf(stderr,"[FO2 GLES2] Mesh rejected: %s\n",error ? error : "geometry or storage");
                return false;
            }
            context.replay.mesh(mesh.pass.color!=context.color->view,mesh);
            return true;
        },
        [&](const auto& source,const auto&,const ResolvedObject& object) {
            if (frontend(context,object.bindings,object.properties,materialRange(object.range),&object.range)) {
                if (source.checks) ++source.checks->frontend;
            } else if (source.checks) {
                if (source.group.publishState) ++source.checks->groupFallbacks;
                else ++source.checks->singleFallbacks;
            }
        });
}

bool backendReadBackBuffer(CommandContext* raw, BackendSurface* to) {
    auto& context = *static_cast<FrameContext*>(raw);
    auto target = backendSurfacePixels(to);
    PixelInfo info{};
    if (!backendPixelInfo(target,info) || info.width != context.color->view->width ||
        info.height != context.color->view->height) return false;
    Bytes pixels;
    {
        auto lease = activity.enter();
        context.cpuRace.readback();
        if (!context.drawable->readFrame(pixels)) return false;
    }
    const auto format = info.descriptor.encoding;
    if (format == PixelEncoding::BGRA8 || format == PixelEncoding::BGRX8) {
        for (size_t i=0; i<pixels.size(); i+=4) std::swap(pixels[i],pixels[i+2]);
    } else if (format != PixelEncoding::RGBA8) return false;
    return target.upload({pixels.data(),pixels.size(),info.width*4,info.height,info.width*4});
}

std::shared_ptr<BackendSurface> backendCaptureFrame(CommandContext* raw, TextureDescriptor spec) {
    const auto& image = static_cast<FrameContext*>(raw)->color->view;
    auto surface = backendAllocateSurface(raw,image->width,image->height,spec);
    if (!backendReadBackBuffer(raw,surface.get())) return {};
    return surface;
}
