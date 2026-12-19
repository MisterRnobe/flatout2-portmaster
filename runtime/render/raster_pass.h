#pragma once
#include "image.h"
#include "view.h"

namespace fo2render {
// Own the exact attachment views. A null depth explicitly disables the
// attachment. A missing color is not a valid input for this raster path.
struct RasterPass {
  std::shared_ptr<Image> color,depth;
  Viewport viewport;
  Scissor scissor;
  bool scissorOn=false;

  bool sameInputs(const RasterPass& b) const {
    const auto& v=b.viewport;
    const auto& s=b.scissor;
    return color==b.color && depth==b.depth &&
        viewport.x==v.x && viewport.y==v.y && viewport.width==v.width &&
        viewport.height==v.height && viewport.minDepth==v.minDepth &&
        viewport.maxDepth==v.maxDepth && scissorOn==b.scissorOn &&
        scissor.left==s.left && scissor.top==s.top &&
        scissor.right==s.right && scissor.bottom==s.bottom;
  }

  bool aliases(const std::shared_ptr<Image>& sampled) const {
    return aliasesImage(sampled,color) || aliasesImage(sampled,depth);
  }
};

// Producer only. Never read a consumer-owned image version here. The FIFO
// orders writes to the same image. The stamp prevents sharing across them.
struct OrderedRasterPass {
  RasterPass inputs;
  uint64_t uploadSequence;
};
using RasterPassRef=std::shared_ptr<const OrderedRasterPass>;

class RasterPassCache {
  RasterPassRef current;
public:
  RasterPassRef capture(const RasterPass& inputs,uint64_t uploadSequence) {
    if (!inputs.color || aliasesImage(inputs.color,inputs.depth)) {
      invalidate();
      return {};
    }
    if (!current || current->uploadSequence!=uploadSequence ||
        !current->inputs.sameInputs(inputs))
      current=std::make_shared<const OrderedRasterPass>(OrderedRasterPass{inputs,uploadSequence});
    return current;
  }
  // Also invalidate on barriers, untracked state changes and Present.
  // Already published commands retain their snapshot until arena retirement.
  void invalidate() { current.reset(); }
};
}
