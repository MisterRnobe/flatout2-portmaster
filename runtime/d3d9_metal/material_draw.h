#pragma once
#include "../render/resolved_object.h"
#include "../render/frame_commands.h"
#include "vehicle_pass.h"
#include <atomic>

namespace fo2metal {
using namespace fo2render;
struct ParticleCounters {
  uint64_t waterDraws=0, textureDraws=0, groupDraws=0, programMismatches=0, groupDiffuse=0, groupSpecular=0, groupLamp=0, groupDirectional=0, groupScreen=0;
  uint64_t groupMasks=0, groupProjections=0, groupGlass=0, fallbackSprites=0, fallbackLit=0, fallbackVehicle=0;
  uint64_t candidates = 0, flat = 0, indexed = 0, strips = 0,
           corrected = 0, vertices = 0, static2x = 0, modulate = 0,
           directStatic = 0, directSprites = 0, diffuse = 0, specular = 0, lamps = 0,
           fadedDriver = 0, fadedPaint = 0, glass = 0, shadowMasks = 0, projections = 0, hud = 0, overlays = 0, visibility = 0, unboundOverlays = 0;
};
struct FrontendStats { unsigned textured=0,color=0,paint=0,diffuse=0,glass=0,other=0; };

extern ParticleCounters particleCounters;
extern thread_local FrontendStats frontendStats;
extern std::atomic<uint32_t> presentCount;
extern std::atomic<bool> screenshot;
DebugView debugMode();
bool debugMaterials();
bool strictRace();
bool spriteSupport();

// Optional capture hooks. The native draw path never needs the storage
// owners, raw shader constants or lock history behind a trace.
struct DrawTrace {
    virtual void hud(const Draw&) const=0;
    virtual void particles(const uint8_t*,const Bytes&,size_t) const=0;
protected:
    ~DrawTrace()=default;
};

void bindSprite(Draw&,fo2scene::Sprite,const SpriteParameters&);
void bindLitTexture(Draw&,const SpriteParameters&);
void bindLitMaterial(Draw&,fo2scene::LitMaterial,const LitVertexParameters&,const LitPixelParameters&);
void bindDriver(Draw&,const DriverParameters&,const LitPixelParameters&);
template<class Parameters> static void bindLighting(Draw& d,fo2scene::LitMaterial kind,const Parameters& params) {
  using Kind=fo2scene::LitMaterial;
  if (kind==Kind::Window)
    vehiclePass::window(d,params.vehicle(fo2render::VehicleSurface::LitWindow),true);
  else if (kind==Kind::Texture)
    bindLitTexture(d,params.sprite(fo2scene::Sprite::Modulate));
  else if (kind==Kind::Driver)
    bindDriver(d,params.driver(),params.modulation());
  else
    bindLitMaterial(d,kind,params.lighting(kind),kind==Kind::Directional ? LitPixelParameters{} : params.modulation());
}

void identifyHud(const DrawState&,Draw&,const float*,bool orthographicModulate=false);
void logRejectedDraw(const DrawState&,const char*,unsigned,bool);
std::shared_ptr<Buffer> particleStream(const DrawState&,const MaterialState&,const DrawTrace*,
                                       bool,uint32_t,uint32_t,bool);
enum class MaterialRoute { Unhandled, Consumed, Hud, Overlay, Visibility, Sprite, Pool, PoolBasis };
MaterialRoute drawMaterialBatch(Renderer&,const ResolvedObject&,const DrawTrace*,bool rayOnly);
bool drawFrontend(Renderer&,const DrawState&,const MaterialState&,const DrawRange&,const DrawTrace*);
}
