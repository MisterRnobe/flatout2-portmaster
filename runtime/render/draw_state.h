#pragma once
#include "pipeline_state.h"
#include "raster_pass.h"
#include "resource_bindings.h"
#include "shader_bindings.h"
#include <algorithm>

namespace fo2render {
// Render-thread state shared by scene draws and the compatibility adapter.
// Store signed edges for round trips. Convert to extents only at draw time.
struct DrawState : ResourceBindings, ShaderBindings {
  PipelineState pipeline;
  Viewport viewport;
  Scissor scissor;

  RasterPass rasterPass() const {
    return {colorTarget,depthTarget,viewport,scissor,pipeline.raster.scissorOn};
  }
  void setRasterPass(const RasterPass& pass) {
    colorTarget=pass.color;
    depthTarget=pass.depth;
    viewport=pass.viewport;
    scissor=pass.scissor;
    pipeline.raster.scissorOn=pass.scissorOn;
  }

  void bindRaster(Draw& draw) const {
    pipeline.bindRaster(draw);
    auto& r=draw.raster;
    const auto& v=viewport;
    draw.effects[16]=r.viewport[0]=v.x;
    draw.effects[17]=r.viewport[1]=v.y;
    draw.effects[18]=r.viewport[2]=v.width;
    draw.effects[19]=r.viewport[3]=v.height;
    r.viewport[4]=v.minDepth;
    r.viewport[5]=v.maxDepth;
    draw.effects[20]=1.f/std::max(1u,v.width);
    draw.effects[21]=-1.f/std::max(1u,v.height);
    const auto& s=scissor;
    r.scissor[0]=std::max(0,s.left);
    r.scissor[1]=std::max(0,s.top);
    r.scissor[2]=std::max<int64_t>(0,int64_t(s.right)-s.left);
    r.scissor[3]=std::max<int64_t>(0,int64_t(s.bottom)-s.top);
  }
};
}
