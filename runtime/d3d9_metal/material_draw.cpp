#include "material_draw.h"
#include "../render/host_window.h"
#include "../render/material_selector.h"
#include "../render/effect_graph.h"
#include "../render/geometry_metrics.h"
#include "../render/hud_boundary.h"
#include "../render/sprite_draw.h"
#include <optional>
#include "../render/water_draw.h"
#include "../render/water_replacement.h"
#include "../scene/coverage.h"
#include "../scene/strict.h"
#include "../scene/submission.h"
#include "../scene/frontend.h"
#include "../scene/diagnostics.h"
#include "overlay.h"
#include "projected_post.h"
#include <set>
#include <cmath>

extern bool fo2MetalRaceActive();
namespace fo2metal {
ParticleCounters particleCounters;
thread_local FrontendStats frontendStats;

bool strictRace() {
  return fo2scene::strict::requested() &&
      fo2scene::strict::applies(fo2scene::live(),fo2MetalRaceActive(),fo2render::reflectionRTEnabled());
}
DebugView debugMode(){static const auto mode=parseDebugView(std::getenv("FO2_DEBUG_VIEW"));return mode;}
bool debugMaterials(){static const bool enabled=!(std::getenv("FO2_SSR_MATERIALS")&&std::string(std::getenv("FO2_SSR_MATERIALS"))=="0");return enabled;}
bool spriteSupport() {
  static const bool enabled=[] {
    auto flag=std::getenv("FO2_SCENE_SPRITES");
    return (!flag || std::strcmp(flag,"0"));
  }();
  return enabled && fo2scene::live();
}
#include "scene_sprites.inc"
#include "scene_lit_material.inc"
#include "scene_overlay.inc"

void identifyHud(const DrawState& state,Draw& d,const float* clip,bool orthographicModulate) {
  const auto& r=d.raster;
  const auto& vp=state.viewport;
  const auto vs=state.vertexProgram,ps=state.pixelProgram;
  if (orthographicModulate || (vs && ps && knownHudVertex(vs.hash,vs.bytes))) {
    const auto& slot=state.sampled[0];
    const auto& texture=slot.image;
    const unsigned usage=unsigned(slot.renderTarget) | (unsigned(slot.depthStencil)<<1);
    const bool ordinary=texture&&texture->faces==1&&
      !(texture->width==vp.width&&texture->height==vp.height);
    const bool alpha=r.blendOn&&r.src==Blend::SrcAlpha&&r.dst==Blend::InvSrcAlpha&&r.blend==BlendOp::Add;
    d.hudBoundary=orthographicModulate ? hudTextureBoundary(alpha,usage!=0,ordinary) :
        knownHudBoundary(vs.hash,vs.bytes,ps.hash,ps.bytes,clip+12,r.depthOn,alpha,usage!=0,ordinary);
    if(debugMode()!=DebugView::Off&&fo2MetalRaceActive()){
      const auto w=clip+12;
      const bool ortho=std::abs(w[0])+std::abs(w[1])+std::abs(w[2])<1e-6f&&std::abs(w[3]-1)<1e-6f;
      if(ortho){
        static std::set<uint64_t> logged;
        uint64_t key=(uint64_t(r.src)<<32)|(uint64_t(r.dst)<<24)|(uint64_t(r.depthOn)<<16)|(uint64_t(r.blendOn)<<15)|
          (uint64_t(usage)<<1)|uint64_t(d.hudBoundary);
        if(logged.size()<16&&logged.insert(key).second)
          std::printf("[FO2 HUD BOUNDARY] accepted=%d vs=%016llx ps=%016llx depth=%d blend=%d/%u/%u texture=%ux%u usage=%08x ordinary=%d\n",
            int(d.hudBoundary),(unsigned long long)vs.hash,(unsigned long long)ps.hash,int(r.depthOn),int(r.blendOn),unsigned(r.src),unsigned(r.dst),
            texture?texture->width:0,texture?texture->height:0,usage,int(ordinary));
      }
    }
  }
}

static std::shared_ptr<Buffer> prepareSprite(const SpriteDraw& input,const DrawTrace* diagnostic) {
  if (!input.candidate()) return {};
  ++particleCounters.candidates;
  if (input.indexed) ++particleCounters.indexed;
  if (input.perspective()<1e-6f) ++particleCounters.flat;
  static const bool repair=[] {
    auto e=std::getenv("FO2_PARTICLE_FIX");
    return !(e && e[0]=='0');
  }();
  if (!repair) return {};
  static const float jump=[] {
    auto e=std::getenv("FO2_PARTICLE_JUMP");
    return e ? std::atof(e) : 4.0;
  }();
  static const bool capture=std::getenv("FO2_PARTICLE_CAPTURE")!=nullptr;
  return input.repair(jump,capture && diagnostic,[&](const uint8_t* source,size_t bytes,
                                                   const Buffer* copy,size_t changed) {
    ++particleCounters.strips;
    if (changed) { ++particleCounters.corrected; particleCounters.vertices+=changed; }
    if (capture && diagnostic) diagnostic->particles(source,copy->bytes,changed);
    if (auto* stats=geometryMetrics()) {
      stats->strip+=bytes;
      if (copy) stats->repair+=bytes;
    }
  });
}

// Raw developer draws have no typed scene program.
std::shared_ptr<Buffer> particleStream(const DrawState& state,const MaterialState& params,
                                      const DrawTrace* diagnostic,bool strip,
                                      uint32_t start,uint32_t count,bool indexed) {
  return prepareSprite({fo2scene::Sprite::None,state,params,strip,start,count,indexed},diagnostic);
}

void logRejectedDraw(const DrawState& state,const char* reason,unsigned group,bool indexed) {
  const auto& r=state.pipeline.raster;
  unsigned flags=r.depthOn | (r.depthWrite<<1) | (r.blendOn<<2) |
      (state.pipeline.alphaTest()<<3) | (r.stencilOn<<4) | (indexed<<5);
  fo2scene::strict::window.reject(fo2render::presentedFrames(),reason,group,state.strides[0],
      state.vertexProgram.hash,state.pixelProgram.hash,flags);
}

#include "scene_water.inc"

static void bindSelectedProgram(Draw& d,const MaterialSelection& selected,const MaterialState& params) {
  using Pass=fo2scene::VehiclePass;
  using O=fo2scene::Overlay;
  using Sprite=fo2scene::Sprite;
  const auto lit=selected.lit;
  const auto pass=selected.pass;
  const auto screen=selected.screen;
  if (screen!=O::None) {
    switch (screen) {
      case O::Modulate:
        d.attributes={{0,0,0,Element::Float3},{2,0,12,Element::Color},{3,0,16,Element::Float2}};
        bindSprite(d,Sprite::Modulate,params.sprite(Sprite::Modulate));
        break;
      case O::Color: bindOverlay<O::Color>(d,params.overlay(screen)); break;
      case O::Masked: bindOverlay<O::Masked>(d,params.overlay(screen)); break;
      case O::Flare: bindOverlay<O::Flare>(d,params.overlay(screen)); break;
      case O::AlphaVisibility: bindOverlay<O::AlphaVisibility>(d,params.overlay(screen)); break;
      case O::Visibility: bindOverlay<O::Visibility>(d,params.overlay(screen)); break;
      case O::Filter: bindOverlay<O::Filter>(d,params.overlay(screen)); break;
      case O::PostLuma: bindProjectedPost<O::PostLuma>(d,params.post); break;
      case O::PostRemap: bindProjectedPost<O::PostRemap>(d,params.post); break;
      case O::PostCopy: bindProjectedPost<O::PostCopy>(d,params.post); break;
      case O::PostThreshold: bindProjectedPost<O::PostThreshold>(d,params.post); break;
      case O::PostBox: bindProjectedPost<O::PostBox>(d,params.post); break;
      case O::PostCombine: bindProjectedPost<O::PostCombine>(d,params.post); break;
      case O::PostMask: bindProjectedPost<O::PostMask>(d,params.post); break;
      case O::PostHighpass: bindProjectedPost<O::PostHighpass>(d,params.post); break;
      case O::None: break;
    }
  } else if (pass==Pass::Glass) vehiclePass::glass(d,params.vehicle(fo2render::VehicleSurface::Glass));
  else if (pass==Pass::Window) vehiclePass::window(d,params.vehicle(fo2render::VehicleSurface::Window));
  else if (pass==Pass::DriverMask) vehiclePass::driverMask(d,params.driver(),params.driverIntensity());
  else if (pass==Pass::FadedPaint) vehiclePass::fadedPaint(d,params.vehicle(fo2render::VehicleSurface::FadedPaint),params.modulation());
  else if (pass==Pass::ShadowMask) vehiclePass::mask(d,params.mask());
  else if (pass==Pass::ShadowProjection) vehiclePass::projection(d,params.projection(),params.weight());
  else if (lit!=fo2scene::LitMaterial::None) {
    d.attributes={{0,0,0,Element::Float3},{1,0,12,Element::Float3},{3,0,24,Element::Float2}};
    bindLighting(d,lit,params);
  } else throw std::logic_error("Missing native material program");
}

static EffectGraph::Depth effectDepth(bool attached,const Raster& r) {
  if (!attached || (!r.depthOn && !r.stencilOn)) return EffectGraph::Depth::Off;
  return (r.depthOn && r.depthWrite) || r.stencilOn ? EffectGraph::Depth::Write : EffectGraph::Depth::Test;
}

MaterialRoute drawMaterialBatch(Renderer& renderer,const ResolvedObject& object,const DrawTrace* diagnostic,bool rayOnly) {
  const auto& state=object.bindings;
  const auto& params=object.properties;
  const auto& batch=object.range;
  const bool strict=strictRace();
  auto reject=[&](const char* reason) {
    if (strict) logRejectedDraw(state,reason,unsigned(batch.program),batch.indexed);
    // Consumed even when omitted. Returning false would replay the device draw.
    return strict ? MaterialRoute::Consumed : MaterialRoute::Unhandled;
  };
  if (state.rates[0].nonDefault) return reject("instanced");
  using Pass=fo2scene::VehiclePass;
  const auto& routes=fo2scene::materialRoutes();
  Draw d;
  state.bindTargets(d);
  if (!d.color) return reject("color-target");
  state.bindRaster(d);
  using O=fo2scene::Overlay;
  using G=fo2scene::GroupProgram;
  using Sprite=fo2scene::Sprite;
  using Lit=fo2scene::LitMaterial;
  const MaterialSelector selector(state,batch,d,params.clip(),routes,reflectionRTEnabled(),
                                  fo2scene::directBodies(),fo2MetalRaceActive(),spriteSupport(),rayOnly);
  auto selected=selector.select();
  const bool fromGroup=!selected.empty();
  if (!fromGroup && strict)
    return reject(batch.program==G::Unknown ? "unknown-program" : "program-state");
  if (!fromGroup) selected=selector.identify();
  if (selected.empty()) return reject("unidentified");
  const auto sprite=selected.sprite;
  const auto lit=selected.lit;
  const auto pass=selected.pass;
  const auto screen=selected.screen;
  const bool water=selected.water;
  if (fromGroup && fo2scene::coverage::inventory()) {
    // Comparison mode is diagnostic only. Normal grouped draws use no bytecode IDs.
    const auto reference=selector.identify();
    if (reference.sprite!=sprite || reference.lit!=lit || reference.pass!=pass || reference.screen!=screen || reference.water!=water)
      ++particleCounters.programMismatches;
  }
  const bool mask=pass==Pass::ShadowMask || pass==Pass::DriverMask;
  if (!d.depth && !mask && screen==O::None) return reject("depth-target");
  if (fo2scene::skip()==fo2scene::Skip::Adapter && fo2MetalRaceActive()) return MaterialRoute::Consumed;
  const auto inputs=selected.inputs();
  std::optional<WaterDraw> pool;
  if (water) pool.emplace();
  if (water ? !pool->prepare(object,d,debugMode(),debugMaterials()) : !bindMaterialInputs(state,d,inputs)) {
    if (strict && fo2scene::coverage::inventory()) {
      static unsigned reports=0;
      if (reports++<16) for (unsigned i=0;i<4;++i) if (inputs.sampled&(1u<<i)) {
        const auto& t=state.sampled[i];
        const auto& image=t.image;
        std::fprintf(stderr,"[FO2 INPUT] frame=%u group=%u slot=%u size=%ux%u faces=%u cube=%d rt=%d depth=%d alias=%d unresolved=%d\n",
            fo2render::presentedFrames(),unsigned(batch.program),i,image ? unsigned(image->width) : 0,
            image ? unsigned(image->height) : 0,image ? unsigned(image->faces) : 0,int(bool(inputs.cubes&(1u<<i))),
            int(t.renderTarget),int(t.depthStencil || (image && image->depth)),int(t.aliases(d.color)),int(t.unresolved));
      }
    }
    return reject("texture-input");
  }
  fo2scene::coverage::Timer timer(fo2scene::coverage::window.native);
  d.captureMaterial=!mask && screen==O::None;
  d.nativeTraceClip=d.captureMaterial && !water && pass!=Pass::ShadowProjection &&
                    lit!=fo2scene::LitMaterial::Sheared && lit!=fo2scene::LitMaterial::Scaled;
  d.origin=Draw::Origin::Scene;
  d.streamKind=screen!=O::None ? Draw::StreamKind::Overlay :
      sprite!=fo2scene::Sprite::None ? Draw::StreamKind::Sprites : Draw::StreamKind::Other;
  std::optional<SpriteDraw> spriteDraw;
  if (sprite!=Sprite::None) spriteDraw.emplace(sprite,object);
  auto geometry=pool ? pool->geometry : spriteDraw ? spriteDraw->geometry : state.materialGeometry(batch.indexed);
  if (!geometry.vertices || (batch.indexed && !geometry.indices)) return reject("missing-geometry");
  bool rebased=false;
  using Graph=EffectGraph;
  using Step=Graph::Step;
  const char* failure=nullptr;
  auto execute=[&](Step step) {
    switch (step) {
    case Step::PrepareSprite:
      if (auto repaired=prepareSprite(*spriteDraw,diagnostic)) {
        geometry.vertices=std::move(repaired);
        geometry.offset=0;
        rebased=true;
      }
      break;
    case Step::Geometry:
      if (!geometry.bind(d,pool ? pool->range : batch,rebased)) failure="geometry-range";
      break;
    case Step::Program:
      if (pool) bindWater(d,pool->parameters);
      else if (spriteDraw) {
        d.attributes={{0,0,0,Element::Float3},{2,0,12,Element::Color},{3,0,16,Element::Float2}};
        bindSprite(d,spriteDraw->kind,spriteDraw->parameters);
      } else bindSelectedProgram(d,selected,params);
      if (screen==O::Modulate) identifyHud(state,d,params.clip(),true);
      if (d.ps->samplerMask!=inputs.sampled || d.ps->cubeSamplerMask!=inputs.cubes) failure="sampler-mask";
      if (!pool && debugMode()!=DebugView::Off) d.debugProjection=extractDebugProjection(params.clip(d.vs->driverSkin));
      break;
    case Step::Raster: {
      bool ssr=debugMode()==DebugView::SSR || debugMode()==DebugView::SSRMask;
      renderer.setDebugCapture(debugMode()!=DebugView::Off && fo2MetalRaceActive(),ssr,ssr && debugMaterials());
      if (diagnostic && screen!=O::None) diagnostic->hud(d);
      renderer.draw(d);
      break;
    }
    }
    return !failure;
  };
  if (screen!=O::None || sprite!=Sprite::None || water || d.raster.blendOn) {
    const auto kind=screen!=O::None ? Graph::Kind::Screen : water ? Graph::Kind::Water :
                    sprite!=Sprite::None ? Graph::Kind::Sprite : Graph::Kind::Transparent;
    const auto depth=effectDepth(bool(d.depth),d.raster);
    d.scheduledEffect=true;
    if (!Graph::get(kind,depth).run([&](Step step,const auto&){return execute(step);})) return reject(failure);
  } else if (!execute(Step::Geometry) || !execute(Step::Program) || !execute(Step::Raster)) return reject(failure);
  if (pass==Pass::FadedPaint && !particleCounters.fadedPaint && fo2scene::coverage::inventory()) {
    std::fprintf(stderr,"[FO2 FADE] frame=%u grouped=%d\n",fo2render::presentedFrames(),int(fromGroup));
    if (const auto* capture=std::getenv("FO2_SCENE_RESET_CAPTURE"); capture && !std::strcmp(capture,"1"))
      fo2render::requestScreenshot();
  }
  if (fromGroup) {
    if (fo2scene::postStride(batch.program) && fo2scene::coverage::inventory()) {
      static thread_local std::set<G> reported;
      if (reported.insert(batch.program).second)
        std::fprintf(stderr,"[FO2 PROJECTED POST] program=%u stride=%u samples=%u\n",
                     unsigned(batch.program),state.strides[0],inputs.sampled);
    }
    ++particleCounters.groupDraws;
    if (lit==Lit::Texture) ++particleCounters.textureDraws;
    if (screen!=O::None) ++particleCounters.groupScreen;
    if (lit==Lit::Diffuse) ++particleCounters.groupDiffuse;
    if (lit==Lit::Specular) ++particleCounters.groupSpecular;
    if (lit==Lit::Lamp) ++particleCounters.groupLamp;
    if (lit==Lit::Directional) ++particleCounters.groupDirectional;
    if (mask) ++particleCounters.groupMasks;
    if (pass==Pass::ShadowProjection) ++particleCounters.groupProjections;
    if (pass==Pass::Glass || pass==Pass::Window) ++particleCounters.groupGlass;
  } else {
    if (sprite!=Sprite::None) ++particleCounters.fallbackSprites;
    if (lit!=Lit::None) {
      if (!particleCounters.fallbackLit && fo2scene::coverage::inventory())
        std::fprintf(stderr,"[FO2 LIT FALLBACK] frame=%u kind=%u stride=%u group=%u\n",
            fo2render::presentedFrames(),unsigned(lit),unsigned(state.strides[0]),unsigned(batch.program));
      ++particleCounters.fallbackLit;
    }
    if (pass!=Pass::None) ++particleCounters.fallbackVehicle;
  }
  if (screen==O::Modulate && !d.textures[0]) ++particleCounters.unboundOverlays;
  if (water) ++particleCounters.waterDraws;
  else if (d.hudBoundary) ++particleCounters.hud;
  else if (screen==O::Visibility || screen==O::AlphaVisibility || screen==O::Filter) ++particleCounters.visibility;
  else if (screen!=O::None) ++particleCounters.overlays;
  else if (pass==Pass::Glass || pass==Pass::Window || lit==fo2scene::LitMaterial::Window) ++particleCounters.glass;
  else if (mask) ++particleCounters.shadowMasks;
  else if (pass==Pass::FadedPaint) ++particleCounters.fadedPaint;
  else if (lit==fo2scene::LitMaterial::Driver && state.pipeline.raster.blendOn) ++particleCounters.fadedDriver;
  else if (pass==Pass::ShadowProjection) ++particleCounters.projections;
  else if (lit==fo2scene::LitMaterial::Texture || lit==fo2scene::LitMaterial::Diffuse || lit==fo2scene::LitMaterial::Sheared || lit==fo2scene::LitMaterial::Scaled ||
           lit==fo2scene::LitMaterial::Directional) ++particleCounters.diffuse;
  else if (lit==fo2scene::LitMaterial::Specular) ++particleCounters.specular;
  else if (lit==fo2scene::LitMaterial::Lamp) ++particleCounters.lamps;
  else if (sprite==fo2scene::Sprite::Static2x || sprite==fo2scene::Sprite::Tinted2x) ++particleCounters.directStatic;
  else ++particleCounters.directSprites;
  if (pool) return d.waterBasisValid ? MaterialRoute::PoolBasis : MaterialRoute::Pool;
  if (spriteDraw) return MaterialRoute::Sprite;
  if (d.hudBoundary) return MaterialRoute::Hud;
  if (screen==O::Visibility || screen==O::AlphaVisibility || screen==O::Filter) return MaterialRoute::Visibility;
  return screen!=O::None ? MaterialRoute::Overlay : MaterialRoute::Consumed;
}

// The front end has no race depth, temporal history or HUD boundary.
bool drawFrontend(Renderer& renderer,const DrawState& state,const MaterialState& params,
                  const DrawRange& range,const DrawTrace* diagnostic) {
  using P=fo2scene::FrontendPass;
  if (!fo2scene::live() || !fo2scene::materialRoutes().overlays || fo2MetalRaceActive()) return false;
  Draw d;
  using G=EffectGraph;
  const auto depth=effectDepth(bool(state.depthTarget),state.pipeline.raster);
  P pass=P::None;
  const bool drawn=G::get(G::Kind::Frontend,depth).run([&](G::Step step,const auto&) {
    switch (step) {
    case G::Step::Geometry:
      pass=fo2scene::prepareFrontend(state,params.clip(),range,d);
      return pass!=P::None;
    case G::Step::Program:
      bindSelectedProgram(d,fo2scene::frontendMaterial(pass),params);
      return true;
    case G::Step::Raster:
      if (diagnostic && (pass==P::Color || pass==P::Modulate)) diagnostic->hud(d);
      d.scheduledFrontend=true;
      renderer.setDebugCapture(false,false,false);
      renderer.draw(d);
      return true;
    case G::Step::PrepareSprite: return false;
    }
    return false;
  });
  const bool inventory=fo2scene::coverage::inventory();
  if (inventory) {
    switch (pass) {
    case P::None: ++frontendStats.other; break;
    case P::Color: ++frontendStats.color; break;
    case P::Modulate: case P::Flare: case P::Masked: ++frontendStats.textured; break;
    case P::Glass: ++frontendStats.glass; break;
    case P::Paint: ++frontendStats.paint; break;
    case P::Diffuse: ++frontendStats.diffuse; break;
    }
  }
  return drawn;
}

}
