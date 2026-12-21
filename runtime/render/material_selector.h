#pragma once
#include "draw_state.h"
#include "water.h"
#include "../scene/material_batch.h"
#include "../scene/material_inputs.h"

namespace fo2render {
struct MaterialSelection {
    using Pass=fo2scene::VehiclePass;
    using O=fo2scene::Overlay;
    using Sprite=fo2scene::Sprite;
    using Lit=fo2scene::LitMaterial;
    Sprite sprite=Sprite::None;
    Lit lit=Lit::None;
    Pass pass=Pass::None;
    O screen=O::None;
    bool water=false;
    bool empty() const { return !water && sprite==Sprite::None && lit==Lit::None && pass==Pass::None && screen==O::None; }
    fo2scene::MaterialInputs inputs() const {
      return water ? fo2scene::waterInputs : screen!=O::None ? materialInputs(screen) :
             pass!=Pass::None ? materialInputs(pass) :
             lit!=Lit::None ? materialInputs(lit) : materialInputs(sprite);
    }
};

inline fo2scene::Sprite sceneSprite(const DrawState& state,const float* clip,bool sprites,
                                     fo2scene::Sprite candidate=fo2scene::Sprite::None) {
    using Sprite=fo2scene::Sprite;
    if (!sprites || state.strides[0]!=24 || state.layout.size()!=3) return Sprite::None;
    const auto& vb=state.vertices[0];
    const auto& tex=state.sampled[0];
    if (!vb.data || !tex.image || tex.image->faces!=1) return Sprite::None;
    if (!state.layout.matches(0,0,Element::Float3,VertexSemantic::Position) ||
        !state.layout.matches(1,12,Element::Color,VertexSemantic::Color) ||
        !state.layout.matches(2,16,Element::Float2,VertexSemantic::TexCoord)) return Sprite::None;
    const auto& r=state.pipeline.raster;
    if (candidate!=Sprite::None)
        return fo2scene::validateSprite(candidate,clip,state.strides[0],
            r.depthOn,r.depthWrite,r.blendOn,
            state.pipeline.alphaTest(),vb.dynamic,tex.renderTarget || tex.depthStencil);
    const auto vs=state.vertexProgram,ps=state.pixelProgram;
    return fo2scene::spriteProgram(vs.hash,vs.bytes,ps.hash,ps.bytes,
        clip,state.strides[0],r.depthOn,r.depthWrite,
        r.blendOn,state.pipeline.alphaTest(),vb.dynamic,
        tex.renderTarget || tex.depthStencil);
}

// The producer nominates a program. Validate it against the actual bindings
// in FIFO order. Bytecode identification is separate for diagnostic parity.
class MaterialSelector {
  using Pass=fo2scene::VehiclePass;
  using O=fo2scene::Overlay;
  using G=fo2scene::GroupProgram;
  using Sprite=fo2scene::Sprite;
  using Lit=fo2scene::LitMaterial;
  const DrawState& state;
  const fo2scene::MaterialBatch& batch;
  const Draw& d;
  const float* clip;
  const fo2scene::MaterialRoutes& routes;
  bool rt, bodies, race, sprites, rayOnly;

  O projectedPost(G program) const {
      const auto stride=fo2scene::postStride(program);
      if (rayOnly || !stride || state.strides[0]!=stride || batch.indexed || !batch.strip ||
          state.vertexProgram || !state.pixelProgram || !state.viewport.width || !state.viewport.height ||
          !state.layout.matches(0,0,Element::Float4,VertexSemantic::ScreenPosition)) return O::None;
      // The threshold effect declares four UVs but consumes only UV0
      // from the same compact strip as the preceding copy.
      const unsigned sets=program==G::PostThreshold || stride==48 ? 4 : 1;
      if (state.layout.size()!=sets+1) return O::None;
      for (unsigned i=0;i<sets;++i)
          if (!state.layout.matches(i+1,16+i*8,Element::Float2,VertexSemantic::TexCoord,i)) return O::None;
      switch (program) {
          case G::PostLuma: return O::PostLuma;
          case G::PostRemap: return O::PostRemap;
          case G::PostCopy: return O::PostCopy;
          case G::PostThreshold: return O::PostThreshold;
          case G::PostBox: return O::PostBox;
          case G::PostCombine: return O::PostCombine;
          case G::PostMask: return O::PostMask;
          case G::PostHighpass: return O::PostHighpass;
          default: return O::None;
      }
  }

  // Consume the current pass in order. The guest binds a different light map
  // as lights switch on, brake or break. Never cache textures per car.
  fo2scene::LitMaterial sceneLitMaterial(fo2scene::LitMaterial candidate=fo2scene::LitMaterial::None) const {
      using Kind=fo2scene::LitMaterial;
      const auto& rs=state.pipeline.raster;
      if (rt || !rs.depthOn) return Kind::None;
      Kind kind;
      if (candidate!=Kind::None) {
          kind=fo2scene::validateLighting(candidate,rs.depthWrite,
              rs.blendOn,state.pipeline.alphaTest());
      } else {
          const auto vs=state.vertexProgram,ps=state.pixelProgram;
          kind=fo2scene::litProgram(vs.hash,vs.bytes,ps.hash,ps.bytes,
              rs.depthWrite,rs.blendOn,state.pipeline.alphaTest());
      }
      if (kind==Kind::None) return kind;
      const bool driver=kind==Kind::Driver;

      if (kind==Kind::Texture)
          return state.strides[0]==20 && state.layout.size()==2 &&
                 state.layout.matches(0,0,Element::Float3,VertexSemantic::Position) &&
                 state.layout.matches(1,12,Element::Float2,VertexSemantic::TexCoord) ? kind : Kind::None;
      if (state.strides[0]!=(driver ? 36u : 32u) || state.layout.size()!=(driver ? 4u : 3u)) return Kind::None;
      if (!state.layout.matches(0,0,Element::Float3,VertexSemantic::Position) ||
          !state.layout.matches(1,12,Element::Float3,VertexSemantic::Normal) ||
          (driver && !state.layout.matches(2,24,Element::Color,VertexSemantic::Color)) ||
          !state.layout.matches(driver ? 3 : 2,driver ? 28 : 24,Element::Float2,VertexSemantic::TexCoord)) return Kind::None;
      return kind;
  }

  fo2scene::Overlay sceneOverlay(fo2scene::Overlay candidate=fo2scene::Overlay::None) const {
      using O=fo2scene::Overlay;
      const auto vs=state.vertexProgram,ps=state.pixelProgram;
      // Reflections change scene lighting, not the camera's screen pass.
      // Geometry collected only for ray tracing must never produce a HUD.
      if (!vs || !ps || rayOnly || d.raster.stencilOn) return O::None;
      const bool small=!d.depth && d.color->width==16 && d.color->height==16;
      // The host updates race visibility asynchronously. The offscreen mask
      // is identified by its own target and programs even between physics ticks.
      if (!small && !race) return O::None;
      auto kind=candidate!=O::None ?
          fo2scene::validateOverlay(candidate,state.strides[0],clip+12,small) :
          fo2scene::overlayProgram(vs.hash,vs.bytes,ps.hash,ps.bytes,
                                         state.strides[0],clip+12,small);
      if (kind==O::None || (!small && !d.depth)) return O::None;
      if (!state.layout.matches(0,0,kind==O::Filter ? Element::Float4 : Element::Float3,
                 kind==O::Filter ? VertexSemantic::ScreenPosition : VertexSemantic::Position))
          return O::None;
      if (kind==O::Visibility) return kind; // Only position is consumed.
      if (kind==O::AlphaVisibility) {
          if (!state.layout.matches(2,state.strides[0]-8,Element::Float2,VertexSemantic::TexCoord)) return O::None;
      } else if (kind==O::Filter) {
          if (!state.layout.matches(1,16,Element::Float2,VertexSemantic::TexCoord)) return O::None;
      } else if (kind==O::Masked) {
          if (!state.layout.matches(1,12,Element::Float2,VertexSemantic::TexCoord) ||
              !state.layout.matches(2,20,Element::Float2,VertexSemantic::TexCoord,1)) return O::None;
      } else {
          if (!state.layout.matches(1,12,Element::Color,VertexSemantic::Color)) return O::None;
          if (kind==O::Color) return kind;
          if (!state.layout.matches(2,16,Element::Float2,VertexSemantic::TexCoord)) return O::None;
      }
      return kind;
  }

  // Confirm the complete pass against the render-thread bindings. A target
  // change, missing input or unfamiliar pass returns to the ordinary device draw.
  Pass sceneVehiclePass(Pass pass=Pass::None) const {
      using Pass=fo2scene::VehiclePass;
      if (rt || !batch.indexed || d.raster.stencilOn) return Pass::None;
      if (pass==Pass::None) {
          const auto vs=state.vertexProgram,ps=state.pixelProgram;
          pass=fo2scene::vehicleProgram(vs.hash,vs.bytes,ps.hash,ps.bytes,state.strides[0]);
      }
      if (!fo2scene::vehicleStride(pass,state.strides[0])) return Pass::None;
      const auto& r=d.raster;
      if (!state.layout.matches(0,0,Element::Float3,VertexSemantic::Position)) return Pass::None;
      if (pass==Pass::DriverMask) {
          if (!routes.shadows || d.depth || r.depthOn || r.depthWrite || r.blendOn || d.effects[0] ||
              d.effects[3] || d.color->width!=d.color->height || state.layout.size()!=4 ||
              !state.layout.matches(2,24,Element::Color,VertexSemantic::Color)) return Pass::None;
          return pass;
      }
      if (pass==Pass::FadedPaint) {
          if (!bodies || !d.depth || !r.depthOn || r.depthWrite || !r.blendOn ||
              d.effects[0] || state.layout.size()!=4 ||
              !state.layout.matches(1,12,Element::Float3,VertexSemantic::Normal) ||
              !state.layout.matches(2,24,Element::Color,VertexSemantic::Color) ||
              !state.layout.matches(3,28,Element::Float2,VertexSemantic::TexCoord)) return Pass::None;
          return pass;
      }
      if (pass==Pass::Window) {
          const bool sourceOver=r.blend==BlendOp::Add && r.src==Blend::SrcAlpha && r.dst==Blend::InvSrcAlpha;
          if (!routes.glass || !d.depth ||
              !fo2scene::windowState(r.depthOn,r.depthWrite,r.blendOn,state.pipeline.alphaTest(),sourceOver) ||
              state.layout.size()!=4 || !state.layout.matches(1,12,Element::Float3,VertexSemantic::Normal) ||
              !state.layout.matches(2,24,Element::Color,VertexSemantic::Color) ||
              !state.layout.matches(3,28,Element::Float2,VertexSemantic::TexCoord)) return Pass::None;
          return pass;
      }
      if (d.effects[0]) return Pass::None;
      if (pass==Pass::ShadowMask) {
          if (!routes.shadows || state.layout.size()!=1 || d.depth || r.depthOn || r.depthWrite ||
              r.blendOn || d.effects[3] || d.color->width!=d.color->height) return Pass::None;
          return pass;
      }
      if (!d.depth || !r.depthOn || !r.blendOn || r.blend!=BlendOp::Add || state.layout.size()!=3)
          return Pass::None;
      if (pass==Pass::ShadowProjection) {
          if (!routes.shadows || r.depthWrite || d.effects[3] || r.src!=Blend::Zero || r.dst!=Blend::SrcColor ||
              !state.layout.matches(1,12,Element::Color,VertexSemantic::Color) ||
              !state.layout.matches(2,16,Element::Float2,VertexSemantic::TexCoord)) return Pass::None;
          return pass;
      }
      if (!routes.glass || !bodies || !race ||
          (r.depthWrite && (r.src!=Blend::One || r.dst!=Blend::SrcAlpha)) ||
          !state.layout.matches(1,12,Element::Float3,VertexSemantic::Normal) ||
          !state.layout.matches(2,24,Element::Float2,VertexSemantic::TexCoord)) return Pass::None;
      return pass;
  }

  // The pool mesh spans a frustum patch. The game supplies its four basis
  // vectors and the two independent scrolling wave layers for each pass.
  bool sceneWater() const {
      const auto& r=state.pipeline.raster;
      return state.strides[0]==16 && state.layout.size()==2 &&
          state.layout.matches(0,0,Element::Float3,VertexSemantic::Position) &&
          state.layout.matches(1,12,Element::Color,VertexSemantic::Color) &&
          r.depthOn && !r.depthWrite && !state.pipeline.alphaTest() && !r.stencilOn &&
          r.blendOn && r.src==Blend::One && r.dst==Blend::InvSrcAlpha &&
          r.blend==BlendOp::Add && r.depthCompare==Compare::LessEqual;
  }

public:
  MaterialSelector(const DrawState& current,const fo2scene::MaterialBatch& group,
                   const Draw& draw,const float* projection,const fo2scene::MaterialRoutes& enabled,
                   bool rayTracing,bool directBodies,bool raceActive,bool spriteSupport,bool raysOnly)
      : state(current),batch(group),d(draw),clip(projection),routes(enabled),
        rt(rayTracing),bodies(directBodies),race(raceActive),sprites(spriteSupport),rayOnly(raysOnly) {}

  MaterialSelection identify() const {
    MaterialSelection id;
    // Independent comparison for inventory runs only.
    if (fo2scene::postStride(batch.program) && !state.vertexProgram) switch (state.pixelProgram.hash) {
      case 0x10ded902ac423d66ull: id.screen=projectedPost(G::PostLuma); break;
      case 0x0342a50a518a255dull: id.screen=projectedPost(G::PostRemap); break;
      case 0x201e8847047ba727ull: id.screen=projectedPost(G::PostCopy); break;
      case 0x3d3117452ea5110eull: id.screen=projectedPost(G::PostThreshold); break;
      case 0xc5fb91abcfdce988ull: id.screen=projectedPost(G::PostBox); break;
      case 0x7023f99f7704039dull: id.screen=projectedPost(G::PostCombine); break;
      case 0x2b6a47d5c8c4d5d7ull: id.screen=projectedPost(G::PostMask); break;
      case 0x4391cfcde95e00c0ull: id.screen=projectedPost(G::PostHighpass); break;
    }
    if (!id.empty()) return id;
    if (state.vertexProgram.hash==0x5c031aebd2289a26ull &&
        worldWaterBytecode(state.pixelProgram.hash,state.pixelProgram.bytes) && sceneWater()) {
      id.water=true;
      return id;
    }
    if (routes.sprites) id.sprite=sceneSprite(state,clip,sprites);
    if (routes.lit) id.lit=sceneLitMaterial();
    if (id.empty()) id.pass=sceneVehiclePass();
    if (id.empty() && routes.overlays && (batch.indexed || state.strides[0]==24))
      id.screen=sceneOverlay();
    return id;
  }

  MaterialSelection select() const {
    MaterialSelection selected;
    auto overlayPass=[&](O kind) {
      if (routes.overlays && (batch.indexed || state.strides[0]==24))
        selected.screen=sceneOverlay(kind);
    };
    auto vehiclePass=[&](Pass kind) {
      selected.pass=sceneVehiclePass(kind);
    };
    switch (batch.program) {
      case G::DefaultStatic:
        overlayPass(O::Modulate);
        if (selected.empty() && routes.sprites) selected.sprite=sceneSprite(state,clip,sprites,Sprite::Modulate);
        break;
      case G::Color: overlayPass(O::Color); break;
      case G::Masked: overlayPass(O::Masked); break;
      case G::Flare: overlayPass(O::Flare); break;
      case G::Visibility: overlayPass(O::Visibility); break;
      case G::AlphaVisibility: overlayPass(O::AlphaVisibility); break;
      case G::Filter: overlayPass(O::Filter); break;
      case G::Tinted2x:
        if (routes.sprites) selected.sprite=sceneSprite(state,clip,sprites,Sprite::Tinted2x);
        break;
      case G::Static2x:
      case G::Modulate:
        if (routes.sprites) selected.sprite=sceneSprite(state,clip,sprites,
            batch.program==G::Static2x ? Sprite::Static2x : Sprite::Modulate);
        break;
      case G::Water: selected.water=sceneWater(); break;
      case G::Texture: if (routes.lit) selected.lit=sceneLitMaterial(Lit::Texture); break;
      case G::Sheared: if (routes.lit) selected.lit=sceneLitMaterial(Lit::Sheared); break;
      case G::Diffuse: if (routes.lit) selected.lit=sceneLitMaterial(Lit::Diffuse); break;
      case G::Specular: if (routes.lit) selected.lit=sceneLitMaterial(Lit::Specular); break;
      case G::Lamp: if (routes.lit) selected.lit=sceneLitMaterial(Lit::Lamp); break;
      case G::Directional: if (routes.lit) selected.lit=sceneLitMaterial(Lit::Directional); break;
      case G::FadedPaint: vehiclePass(Pass::FadedPaint); break;
      case G::Scaled: if (routes.lit) selected.lit=sceneLitMaterial(Lit::Scaled); break;
      case G::Driver: if (routes.lit) selected.lit=sceneLitMaterial(Lit::Driver); break;
      case G::Glass: vehiclePass(Pass::Glass); break;
      case G::Window: vehiclePass(Pass::Window); break;
      case G::LitWindow: if (routes.lit) selected.lit=sceneLitMaterial(Lit::Window); break;
      case G::DriverMask: vehiclePass(Pass::DriverMask); break;
      case G::ShadowMask: vehiclePass(Pass::ShadowMask); break;
      case G::ShadowProjection: vehiclePass(Pass::ShadowProjection); break;
      case G::PostLuma: case G::PostRemap: case G::PostCopy: case G::PostThreshold:
      case G::PostBox: case G::PostCombine: case G::PostMask: case G::PostHighpass:
        selected.screen=projectedPost(batch.program);
        break;
      case G::Unknown: break;
    }
    return selected;
  }
};
}
