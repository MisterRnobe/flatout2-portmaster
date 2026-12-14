#pragma once
#include "material_geometry.h"
#include "vertex_layout.h"

namespace fo2render {
// A queued scene owns its images independently of the guest handles.
// Pixel uploads still execute in FIFO order. Only identity is captured here.
struct SceneImages {
  std::shared_ptr<Image> base, detail;
  std::array<std::shared_ptr<Image>,2> leaves{};
  // Damage map, environment cube, reflection cube.
  std::array<std::shared_ptr<Image>,3> body{};
};

// Resolved on the render thread at bind time. Draws retain their resources
// even after a later command replaces the slot or drops the guest handle.
struct ResourceBindings {
  struct Texture {
    std::shared_ptr<Image> image;
    bool renderTarget=false, depthStencil=false;
    // An unresolved binding must not silently use the default texture.
    bool unresolved=false;
    bool aliases(const std::shared_ptr<Image>& target) const {
      if (!image || !target) return false;
      return image==target || image->parent==target || target->parent==image ||
             (image->parent && image->parent==target->parent);
    }
  };
  struct Stream {
    std::shared_ptr<Buffer> data;
    bool dynamic=false;
  };
  struct Rate {
    uint32_t instances=0, step=0;
    bool nonDefault=false;
  };
  VertexLayout layout;
  std::array<Texture,16> sampled{};
  std::array<Stream,16> vertices{};
  std::array<Rate,16> rates{};
  std::array<uint32_t,16> offsets{}, strides{};
  std::shared_ptr<Buffer> indexBuffer;
  uint32_t indexBytes=0;
  std::shared_ptr<Image> colorTarget, depthTarget;

  void bindTargets(Draw& draw) const {
    draw.color=colorTarget;
    draw.depth=depthTarget;
  }
  void bindGeometry(Draw& draw) const {
    for (unsigned i=0;i<vertices.size();++i) {
      if (!vertices[i].data) continue;
      draw.streams[i]=vertices[i].data;
      draw.strides[i]=strides[i];
      draw.offsets[i]=offsets[i];
      if (rates[i].instances) draw.instanceCount=rates[i].instances;
      if (rates[i].step) {
        draw.perInstanceMask|=1u<<i;
        draw.stepRates[i]=rates[i].step;
      }
    }
    if (indexBuffer) {
      draw.indices=indexBuffer;
      draw.indexSize=indexBytes;
    }
  }
  MaterialGeometry materialGeometry(bool indexed) const {
    return {vertices[0].data,indexed ? indexBuffer : nullptr,offsets[0],strides[0],
            indexed ? indexBytes : 0};
  }
};
}
