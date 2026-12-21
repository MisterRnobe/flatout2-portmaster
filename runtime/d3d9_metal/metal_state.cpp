#include "metal_context.h"
#include "../render/display.h"
#include "../render/frame_commands.h"

using namespace fo2render;
namespace fo2metal {
void State::textureSlot(unsigned slot,std::shared_ptr<TextureData> data) {
  sampled[slot]=ObjectResources::texture(data.get());
  textures[slot]=std::move(data);
}
void State::streamSlot(unsigned slot,std::shared_ptr<BufferStorage> owner,uint32_t offset,uint32_t stride) {
  vertices[slot]=ObjectResources::stream(owner.get());
  offsets[slot]=offset;
  strides[slot]=stride;
  streams[slot]=std::move(owner);
}
void State::indexSlot(std::shared_ptr<BufferStorage> owner) {
  std::tie(indexBuffer,indexBytes)=ObjectResources::indices(owner.get());
  indices=std::move(owner);
}
void State::surfaceSlot(bool isDepth,std::shared_ptr<SurfaceStorage> owner) {
  (isDepth ? depthTarget : colorTarget)=owner ? owner->view : nullptr;
  (isDepth ? depth : target)=std::move(owner);
}
ResetResult RenderContext::resetPresentation(const Presentation& request) {
  renderer->wait();
  const auto profile = fo2render::displayProfile();
  const auto w = request.width ? request.width : profile.width;
  const auto h = request.height ? request.height : profile.height;
  state = {};
  auto attachment=[&](uint32_t format,bool depth) {
    auto texture=std::make_shared<TextureData>(w,h,1,1,attachmentDescriptor(format,depth),renderer);
    return std::make_shared<SurfaceStorage>(std::move(texture));
  };
  back=attachment(request.colorFormat,false);
  state.surfaceSlot(false,back);
  initialDepth=request.enableDepth ? attachment(request.depthFormat,true) : nullptr;
  state.surfaceSlot(true,initialDepth);
  state.viewport = {0, 0, w, h, 0, 1};
  state.scissor = {0, 0, int32_t(w), int32_t(h)};
  initializeState(state,request.enableDepth);
  renderer->resize(w, h);
  return ResetResult::Ready;
}
bool RenderContext::clearRegion(const ClearRegion& region,const Scissor* rects) {
  const auto [count,flags,c,z,st]=region;
  if (count && !rects)
    return false;
  float rgba[] = {float((c >> 16) & 255) / 255, float((c >> 8) & 255) / 255,
                  float(c & 255) / 255, float(c >> 24) / 255};
  auto color = state.colorTarget,
       depth = state.depthTarget;
  auto vp = state.viewport;
  if (!count && vp.x == 0 && vp.y == 0 && color && vp.width == color->width &&
      vp.height == color->height) {
    renderer->clear(color, depth, flags, rgba, z, st);
    return true;
  }
  for (unsigned i = 0; i < std::max(1u, count); ++i) {
    int left = vp.x, top = vp.y, right = vp.x + vp.width,
        bottom = vp.y + vp.height;
    if (count) {
      left = std::max(left, rects[i].left);
      top = std::max(top, rects[i].top);
      right = std::min(right, rects[i].right);
      bottom = std::min(bottom, rects[i].bottom);
    }
    if (right > left && bottom > top) {
      uint32_t r[] = {uint32_t(left), uint32_t(top), uint32_t(right - left),
                      uint32_t(bottom - top)};
      renderer->clear(color, depth, flags, rgba, z, st, r);
    }
  }
  return true;
}

RecordedState::RecordedState(RenderContext* d) : device(d) {
  if (!device) throw std::invalid_argument("Missing state recording context");
  session=device->retainForSnapshot();
}
void RecordedState::capture() { captureFrom(device->state); }
void RecordedState::apply() { applyTo(device->state); }
}

void backendClear(fo2render::CommandContext* raw,const fo2render::ClearRegion& region,const fo2render::Scissor* rects) {
  static_cast<fo2metal::RenderContext*>(raw)->clearRegion(region,rects);
}
// Packed materials leave shaders bound. Save only the contiguous texture
// slots and sampler keys selected by the material compiler.
static void materialBoundary(fo2metal::State& state,fo2render::MaterialBindings* saved,bool restore) {
  for (unsigned i=0;i<saved->slots.size();++i) {
    auto& slot=saved->slots[i];
    if (!restore) {
      slot.texture=state.textures[i];
      std::copy_n(state.ss[i].begin()+1,slot.sampler.size(),slot.sampler.begin());
    } else {
      for (unsigned k=1;k<=slot.sampler.size();++k)
        if (state.ss[i][k]!=slot.sampler[k-1]) state.samplerValue(i,k,slot.sampler[k-1]);
      state.textureSlot(i,std::move(slot.texture));
    }
  }
}

void backendMaterialBindings(fo2render::CommandContext* context,fo2render::MaterialBindings* saved,bool restore) {
  materialBoundary(static_cast<fo2metal::RenderContext*>(context)->state,saved,restore);
}

void backendStateBlock(fo2render::CommandContext* device,fo2render::StateSnapshot* raw,
                       fo2render::BlockAction action,fo2render::StateScope scope) {
  using A=fo2render::BlockAction;
  auto* block=static_cast<fo2metal::RecordedState*>(raw);
  auto* d=block ? block->device : static_cast<fo2metal::RenderContext*>(device);
  switch (action) {
  case A::Begin:
    if (!d->begin()) throw std::runtime_error("Nested state recording");
    break;
  case A::Finish:
    if (!d->finish(*block)) throw std::runtime_error("No active state recording");
    break;
  case A::Snapshot:
    block->initialize(d->state,d->allMask(scope));
    break;
  case A::Capture: block->capture();break;
  case A::Apply: block->apply();break;
  }
}
bool backendReadBinding(const fo2render::CommandContext* context,const fo2render::StateRead& read,
                        BackendBinding& out) {
  using F=fo2render::StateField;
  const auto& s=static_cast<const fo2metal::RenderContext*>(context)->state;
  out={};
  switch (read.field) {
  case F::Texture:
    if (read.slot>=s.textures.size()) return false;
    out.texture=s.textures[read.slot];break;
  case F::Declaration: out.pipeline=s.declaration;break;
  case F::VertexProgram: out.pipeline=s.vs;break;
  case F::PixelProgram: out.pipeline=s.ps;break;
  case F::Indices: out.geometry=s.indices;break;
  case F::Stream:
    if (read.slot>=s.streams.size()) return false;
    out.geometry=s.streams[read.slot];
    out.offset=s.offsets[read.slot];
    out.stride=s.strides[read.slot];
    break;
  default: return false;
  }
  return true;
}

bool backendReadState(const fo2render::CommandContext* context,const fo2render::StateRead& read,void* out) {
  using F=fo2render::StateField;
  if (!out) return false;
  const auto& s=static_cast<const fo2metal::RenderContext*>(context)->state;
  const auto slot=read.slot,key=read.key;
  auto registers=[&](const auto& bank,unsigned width) {
    if (slot>bank.size()/width || read.count>bank.size()/width-slot) return false;
    std::memcpy(out,bank.data()+slot*width,read.count*width*4);
    return true;
  };
  switch (read.field) {
  case F::StreamRate:
    if (slot>=s.frequencies.size()) return false;
    std::memcpy(out,&s.frequencies[slot],4);break;
  case F::Material: std::memcpy(out,&s.material,sizeof s.material);break;
  case F::Transform: {
    auto it=s.transforms.find(key);
    if (it==s.transforms.end()) std::memset(out,0,sizeof(fo2render::TransformMatrix));
    else std::memcpy(out,&it->second,sizeof(fo2render::TransformMatrix));
    break;
  }
  case F::Viewport: std::memcpy(out,&s.viewport,sizeof s.viewport);break;
  case F::Scissor: std::memcpy(out,&s.scissor,sizeof s.scissor);break;
  case F::Raster:
    if (key>=s.rs.size()) return false;
    std::memcpy(out,&s.rs[key],4);break;
  case F::TextureStage:
    if (slot>=s.tss.size() || key>=s.tss[slot].size()) return false;
    std::memcpy(out,&s.tss[slot][key],4);break;
  case F::Sampler:
    if (slot>=s.ss.size() || key>=s.ss[slot].size()) return false;
    std::memcpy(out,&s.ss[slot][key],4);break;
  case F::VertexFormat: std::memcpy(out,&s.fvf,4);break;
  case F::VertexFloat: return s.readFloats(true,slot,out,read.count);
  case F::PixelFloat: return s.readFloats(false,slot,out,read.count);
  case F::VertexInt: return registers(s.vsI,4);
  case F::PixelInt: return registers(s.psI,4);
  case F::VertexBool: return registers(s.vsB,1);
  case F::PixelBool: return registers(s.psB,1);
  default: return false;
  }
  return true;
}

static bool bindPipelineResource(fo2metal::RenderContext* d,fo2render::StateField field,
                                    BackendPipelineResource* resource) {
  using F=fo2render::StateField;
  if (resource && resource->field!=field) return false;
  if (field==F::Declaration)
    return d->declarationValue(static_cast<fo2metal::DeclarationStorage*>(resource));
  auto* program=static_cast<fo2metal::ShaderStorage*>(resource);
  auto storage=program ? program->shared_from_this() : nullptr;
  if (field==F::VertexProgram) {
    d->target().vertexSlot(std::move(storage));
    if (d->recording) d->recordMask.vs=true;
  } else {
    d->target().pixelSlot(std::move(storage));
    if (d->recording) d->recordMask.ps=true;
  }
  return true;
}
static bool bindSurfaceStorage(fo2metal::RenderContext* d,bool depth,uint32_t slot,BackendSurface* resource) {
  if (slot) return false;
  auto& state=d->state;
  auto* storage=static_cast<fo2metal::SurfaceStorage*>(resource);
  state.surfaceSlot(depth,storage ? storage->shared_from_this() : nullptr);
  if (!depth && storage)
    state.viewport={0,0,storage->view->width,storage->view->height,0,1};
  return true;
}
static bool bindTextureStorage(fo2metal::RenderContext* d,uint32_t slot,BackendTexture* texture) {
  if (slot>=d->state.textures.size()) return false;
  auto* storage=static_cast<fo2metal::TextureData*>(texture);
  d->target().textureSlot(slot,storage ? storage->shared_from_this() : nullptr);
  if (d->recording) d->recordMask.textures[slot]=true;
  return true;
}
static bool bindGeometry(fo2metal::RenderContext* d,BackendGeometry* resource,bool index,
                            uint32_t slot=0,uint32_t offset=0,uint32_t stride=0) {
  if (slot>=16 || (resource && bool(resource->indexBytes)!=index)) return false;
  // The FIFO keeps the guest reference alive through this command. From
  // here on the state holds its own reference to the storage only.
  std::shared_ptr<fo2metal::BufferStorage> storage;
  if (resource) storage=static_cast<fo2metal::BufferStorage*>(resource)->shared_from_this();
  if (index) {
    d->target().indexSlot(std::move(storage));
    if (d->recording) d->recordMask.indices=true;
  } else {
    d->target().streamSlot(slot,std::move(storage),offset,stride);
    if (d->recording) d->recordMask.streams[slot]=true;
  }
  return true;
}
static bool setStreamRate(fo2metal::RenderContext* d,uint32_t n,uint32_t f) {
  if (n>=16) return false;
  d->target().streamRate(n,f);
  if (d->recording) d->recordMask.frequencies[n]=true;
  return true;
}
// The lifted evaluator still computes animated values. Consume its material
// writes directly on the native context, without Device setters or recording.
void backendMaterialPass(fo2render::CommandContext* raw,fo2render::MaterialRun pass) {
  using F=fo2render::StateField;
  auto& context=*static_cast<fo2metal::RenderContext*>(raw);
  if (context.recording) throw std::logic_error("Material pass inside state recording");
  auto& state=context.state;
  for (unsigned i=0;i<pass.count;++i) {
    const auto& u=pass.fields[i];
    switch (u.field) {
    case F::VertexProgram: case F::PixelProgram: {
      auto* resource=static_cast<BackendPipelineResource*>(u.resource);
      if (resource && resource->field!=u.field) throw std::logic_error("Wrong material stage");
      auto* program=static_cast<fo2metal::ShaderStorage*>(resource);
      auto storage=program ? program->shared_from_this() : nullptr;
      if (u.field==F::VertexProgram) state.vertexSlot(std::move(storage));
      else state.pixelSlot(std::move(storage));
      break;
    }
    case F::Texture: {
      auto* texture=static_cast<fo2metal::TextureData*>(static_cast<BackendTexture*>(u.resource));
      state.textureSlot(u.slot,texture ? texture->shared_from_this() : nullptr);
      break;
    }
    case F::VertexFloat: case F::PixelFloat: {
      const bool vertex=u.field==F::VertexFloat;
      state.updateProperties(vertex,u.slot,static_cast<const float*>(u.data),u.value);
      break;
    }
    case F::Raster: state.renderValue(u.key,u.value); break;
    case F::Sampler: state.samplerValue(u.slot,u.key,u.value); break;
    default: throw std::logic_error("Invalid material field");
    }
  }
}

bool fo2metal::RenderContext::apply(const StateUpdate& u) {
  using F=StateField;
  switch (u.field) {
  case F::ColorTarget: return bindSurfaceStorage(this,false,u.slot,static_cast<BackendSurface*>(u.resource));
  case F::DepthTarget: return bindSurfaceStorage(this,true,0,static_cast<BackendSurface*>(u.resource));
  case F::Texture: return bindTextureStorage(this,u.slot,static_cast<BackendTexture*>(u.resource));
  case F::Declaration: case F::VertexProgram: case F::PixelProgram:
    return bindPipelineResource(this,u.field,static_cast<BackendPipelineResource*>(u.resource));
  case F::VertexFormat: return fvfValue(u.value);
  case F::Stream: return bindGeometry(this,static_cast<BackendGeometry*>(u.resource),false,u.slot,u.key,u.value);
  case F::StreamRate: return setStreamRate(this,u.slot,u.value);
  case F::Indices: return bindGeometry(this,static_cast<BackendGeometry*>(u.resource),true);
  case F::None: throw std::logic_error("Missing native state field");
  default: return applyValue(u);
  }
}

fo2render::RasterPass backendRasterPass(fo2render::CommandContext* context) {
  return static_cast<fo2metal::RenderContext*>(context)->state.rasterPass();
}
void backendApplyState(fo2render::CommandContext* context,const fo2render::StateUpdate& u) {
  static_cast<fo2metal::RenderContext*>(context)->apply(u);
}

std::shared_ptr<fo2render::StateSnapshot> backendAllocateSnapshot(fo2render::CommandContext* device) {
  return std::make_shared<fo2metal::RecordedState>(dynamic_cast<fo2metal::RenderContext*>(device));
}
