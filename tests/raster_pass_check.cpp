#include "../runtime/render/raster_pass.h"
#include "../runtime/render/draw_state.h"
#include <cassert>

int main() {
    using namespace fo2render;
    RasterPassCache cache;
    DrawState live;
    assert(!cache.capture(live.rasterPass(),0));
    auto root=std::make_shared<Image>();
    auto sibling=std::make_shared<Image>();
    sibling->parent=root;
    sibling->baseFace=2;
    live.colorTarget=std::make_shared<Image>();
    live.colorTarget->parent=root;
    live.colorTarget->baseLevel=1;
    live.depthTarget=std::make_shared<Image>();
    live.depthTarget->depth=true;
    live.viewport={1,2,64,32,.25f,.75f};
    live.scissor={-3,4,50,24};
    live.pipeline.raster.scissorOn=true;
    auto first=cache.capture(live.rasterPass(),7);
    assert(first && first==cache.capture(live.rasterPass(),7));
    assert(first->inputs.aliases(root) && first->inputs.aliases(sibling));
    assert(first->inputs.aliases(live.depthTarget) && !first->inputs.aliases({}));
    assert(!first->inputs.aliases(std::make_shared<Image>()));
    std::weak_ptr<Image> color=live.colorTarget,depth=live.depthTarget;

    // Same view, new contents. Reads must execute on their side of the write.
    RasterPassRef arena[2]={first,cache.capture(live.rasterPass(),8)};
    assert(first!=arena[1] && first->uploadSequence==7 && arena[1]->uploadSequence==8);
    auto read=[](const RasterPassRef& packet) {return packet->inputs.color->version;};
    assert(read(first)==1);
    ++live.colorTarget->version;
    assert(read(arena[1])==2);
    auto previous=arena[1];
    auto changed=[&] {
        auto next=cache.capture(live.rasterPass(),8);
        assert(next && next!=previous);
        previous=next;
    };
    cache.invalidate(); // Ordering barrier with no new upload.
    changed();
    live.viewport.minDepth=0;
    changed();
    live.scissor.right=49;
    changed();
    live.pipeline.raster.scissorOn=false;
    changed();
    live.depthTarget.reset();
    changed();
    assert(!previous->inputs.depth);
    live.colorTarget=sibling;
    changed();
    live.depthTarget=root;
    assert(!cache.capture(live.rasterPass(),8));
    live.depthTarget.reset();
    changed(); // A rejected capture cannot leave a reusable entry.
    live={};
    previous.reset();
    cache.invalidate(); // Present drops only producer ownership.

    DrawState out;
    out.pipeline.raster.depthWrite=false;
    out.colorTarget=sibling;
    out.setRasterPass(first->inputs);
    assert(out.rasterPass().sameInputs(first->inputs) && !out.pipeline.raster.depthWrite);
    Draw draw;
    out.bindTargets(draw);
    out.bindRaster(draw);
    assert(draw.color==color.lock() && draw.depth==depth.lock());
    assert(draw.raster.viewport[4]==.25f && draw.raster.scissorOn && draw.raster.scissor[2]==53);
    out={};
    draw={};
    first.reset();
    arena[0]=cache.capture({sibling},9); // Recycle only after the arena fence.
    assert(!color.expired() && !depth.expired());
    arena[1].reset();
    assert(color.expired() && depth.expired());
}
