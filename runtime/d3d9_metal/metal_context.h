#pragma once
#include "../render/group_packet.h"
#include "../render/state_values.h"
#include "../render/scene_consumer.h"
#include "../render/draw_state.h"
#include "texture_storage.h"
#include "program_storage.h"

namespace fo2metal {
using namespace fo2render;

struct State : StateValues {
  void vertexSlot(std::shared_ptr<ShaderStorage> owner) {
    auto* program=owner.get();
    vertexProgram=program ? ProgramId{program->codeHash,program->bytecode.size()} : ProgramId{};
    vs=std::move(owner);
  }
  void pixelSlot(std::shared_ptr<ShaderStorage> owner) {
    auto* program=owner.get();
    pixelProgram=program ? ProgramId{program->codeHash,program->bytecode.size()} : ProgramId{};
    ps=std::move(owner);
  }
  void textureSlot(unsigned slot,std::shared_ptr<TextureData> data);
  void streamSlot(unsigned slot,std::shared_ptr<BufferStorage> owner,uint32_t offset,uint32_t stride);
  void indexSlot(std::shared_ptr<BufferStorage> owner);
  void surfaceSlot(bool isDepth,std::shared_ptr<SurfaceStorage> owner);
  std::array<std::shared_ptr<TextureData>, 16> textures;
  std::array<std::shared_ptr<BufferStorage>, 16> streams;
  std::shared_ptr<BufferStorage> indices;
  std::shared_ptr<ShaderStorage> vs;
  std::shared_ptr<ShaderStorage> ps;
  std::shared_ptr<DeclarationStorage> declaration;
  std::shared_ptr<SurfaceStorage> target, depth;
};

struct RenderContext : CommandContext, std::enable_shared_from_this<RenderContext>, PixelDevice, StateRecorder<State> {
#ifndef FO2_NATIVE_ONLY
  Draw prepare();
  int32_t draw(const DrawRange&,bool tryFrontend=true);
  int32_t drawInline(const DrawRange&,const void* vertices,const void* indices);
#endif

  std::shared_ptr<Renderer> pixelRenderer() const override { return renderer; }
  std::shared_ptr<BackendSurface> attachment(bool depth) const override {
    return depth ? state.depth : state.target;
  }
  std::shared_ptr<BackendSurface> backBuffer() const override { return back; }
  SceneConsumer<BackendPackets> consumer;
  struct : SceneConsumer<BackendPackets>::Stats {
      unsigned published=0;
  } objectStats;
  const bool auditObjects=[] {
      auto value=std::getenv("FO2_PASS_INVENTORY");
      return value && !std::strcmp(value,"1");
  }();
  std::shared_ptr<Renderer> renderer;
  std::shared_ptr<SurfaceStorage> back, initialDepth;
  ResetResult resetPresentation(const Presentation&) override;
  explicit RenderContext(std::shared_ptr<Renderer> owner) : renderer(std::move(owner)) {}
  virtual std::shared_ptr<RenderContext> retainForSnapshot() { return shared_from_this(); }
  bool apply(const StateUpdate&);
  bool clearRegion(const ClearRegion&,const Scissor*);
  bool declarationValue(DeclarationStorage* declaration) {
    target().layout=declaration ? declaration->layout : VertexLayout{};
    target().declaration=declaration ? declaration->shared_from_this() : nullptr;
    target().fvf = 0;
    if (recording) {
      recordMask.decl = true;
      recordMask.fvf = true;
    }
    return true;
  }
  bool fvfValue(uint32_t f) {
    // Unsupported FVF values retain the compatibility path's draw-time error.
    target().layout=decodeVertexFormat(f);
    target().fvf = f;
    target().declaration.reset();
    if (recording) {
      recordMask.decl = true;
      recordMask.fvf = true;
    }
    return true;
  }
};

struct RecordedState : StateSnapshot, StateEdits<State> {
  std::shared_ptr<RenderContext> session;
  RenderContext* device;
  explicit RecordedState(RenderContext*);
  RecordedState(const RecordedState&)=delete;
  RecordedState& operator=(const RecordedState&)=delete;
  void capture();
  void apply();
};

struct ObjectResources {
  static ResourceBindings::Texture texture(BackendTexture* raw) {
    auto* data=static_cast<TextureData*>(raw);
    if (!data) return {};
    return {data->image,data->descriptor.renderTarget,
            data->descriptor.depth,!data->image};
  }
  static ResourceBindings::Stream stream(BackendGeometry* raw) {
    auto* vb=static_cast<BufferStorage*>(raw);
    return vb ? ResourceBindings::Stream{vb->data,vb->dynamic} : ResourceBindings::Stream{};
  }
  static std::pair<std::shared_ptr<Buffer>,unsigned> indices(BackendGeometry* raw) {
    auto* ib=static_cast<BufferStorage*>(raw);
    return {ib ? ib->data : nullptr,ib ? ib->indexBytes : 0u};
  }
  static ProgramId program(BackendPipelineResource* raw) {
    auto* shader=static_cast<ShaderStorage*>(raw);
    return shader ? ProgramId{shader->codeHash,shader->bytecode.size()} : ProgramId{};
  }
  static VertexLayout layout(BackendPipelineResource* raw) {
    auto* decl=static_cast<DeclarationStorage*>(raw);
    return decl ? decl->layout : VertexLayout{};
  }
};
}
