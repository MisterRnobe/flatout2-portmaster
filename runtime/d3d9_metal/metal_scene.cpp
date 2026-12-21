#include "../platform/files.h"
#include "../render/ray_only_scope.h"
#ifndef FO2_NATIVE_ONLY
#include "texture_input.h"
#include "../render/validate.h"
#include "../guest/program_input.h"
#endif
#include "metal_context.h"
#include "material_draw.h"
#include "../render/car_probe.h"
#include "../render/host_window.h"
#include "../render/group_execution.h"
#include "../scene/coverage.h"
#include "../scene/strict.h"
#include "../scene/submission.h"
#include "../scene/frontend.h"
#include "../scene/diagnostics.h"
#include "../render/material_geometry.h"
#include "../render/particle_strip.h"
#include "../render/hud_boundary.h"
#include <set>
#include <fstream>
#include <sstream>
#include <iomanip>
#ifndef FO2_NATIVE_ONLY
#include "../guest/material_parameters.h"
#include "effects.h"
#include "vehicle_pass.h"
#include "overlay.h"
#include "shader_fixture.h"
#include "../compat/fixed_functions.h"
#include "material_shader.h"
#include "../render/water.h"
#include "../render/water_replacement.h"
#include "water_shader.h"
#include "shader_code.h"
#include "../render/terrain_specular.h"
#endif

#ifndef FO2_NATIVE_ONLY
using namespace fo2guest::gfx;
#endif
extern bool fo2MetalRaceActive();
extern "C" uint32_t fo2WaterPhysicalAsset();
extern "C" int fo2OffcameraRayOnlyDraw();
extern const char* fo2MetalWaterTraceLabel();

namespace fo2metal {
#ifndef FO2_NATIVE_ONLY
static void captureMaterial(const Draw& d){
  if(!fo2MetalRaceActive()||!debugMaterials()||(debugMode()!=DebugView::SSR&&debugMode()!=DebugView::SSRMask))return;
  const uint32_t cueBit=1u<<unsigned(d.material.cue);
  if(d.ps->capturedMaterialCues&cueBit)return;
  d.ps->capturedMaterialCues|=cueBit;
  static std::set<std::string> seen;
  auto key=pipelineShaderIdentity(*d.ps)+":"+std::to_string(unsigned(d.material.cue));
  if(seen.size()>=256||!seen.insert(key).second)return;
  const char* session=std::getenv("FO2_METAL_SESSION_DIR");if(!session)return;
  auto folder=fo2fs::path(session);auto csv=folder/"materials.csv";
  const bool header=!fo2fs::exists(csv);std::ofstream file(csv,std::ios::app);
  if(header)file<<"shader_hash,entry,cue,reflectivity,roughness,samplers,cube_samplers\n";
  file<<d.ps->hash<<','<<d.ps->entry<<','<<unsigned(d.material.cue)<<','<<d.material.reflectivity<<','<<d.material.roughness<<','<<d.ps->samplerMask<<','<<d.ps->cubeSamplerMask<<'\n';
  fo2fs::create_directories(folder/"material-shaders");
  std::ofstream(folder/"material-shaders"/(std::to_string(d.ps->hash)+".metal"))<<metalSource(*d.ps);
}
#endif
#ifndef FO2_NATIVE_ONLY
static std::shared_ptr<Shader>
fixedVertex(const State &state, const std::vector<D3DVERTEXELEMENT9> &elements,
            bool transformed) {
  std::string s =
      "#include <metal_stdlib>\nusing namespace metal;\nstruct Input {\n";
  unsigned pos = 0;
  int colors[2] = {-1, -1}, uv[8];
  std::fill_n(uv, 8, -1);
  for (unsigned i = 0; i < elements.size(); ++i) {
    s += "float4 v" + std::to_string(i) + " [[attribute(" + std::to_string(i) +
         ")]];\n";
    if (elements[i].Usage == D3DDECLUSAGE_POSITION ||
        elements[i].Usage == D3DDECLUSAGE_POSITIONT)
      pos = i;
    if (elements[i].Usage == D3DDECLUSAGE_COLOR && elements[i].UsageIndex < 2)
      colors[elements[i].UsageIndex] = i;
    if (elements[i].Usage == D3DDECLUSAGE_TEXCOORD &&
        elements[i].UsageIndex < 8)
      uv[elements[i].UsageIndex] = i;
  }
  s += "};struct Output {float4 position [[position]];float4 color0 "
       "[[user(color0)]];float4 color1 [[user(color1)]];float4 fog "
       "[[user(fog)]];";
  for (unsigned i = 0; i < 8; ++i)
    s += "float4 tc" + std::to_string(i) + " [[user(texcoord" +
         std::to_string(i) + ")]];";
  s += "};\nvertex Output fo2_vertex(Input input [[stage_in]],constant float4* "
       "c [[buffer(0)]],constant float* fx [[buffer(30)]]) { Output "
       "output;float4 p=input.v" +
       std::to_string(pos) + ";";
  if (transformed)
    s += "float "
         "w=p.w!=0?1.0/p.w:1.0;output.position=float4(((p.x-fx[16]+0.5)*2.0/"
         "fx[18]-1.0)*w,(1.0-(p.y-fx[17]+0.5)*2.0/fx[19])*w,p.z*w,w);";
  else
    s +=
        "p.w=1;output.position=float4(dot(p,c[0]),dot(p,c[1]),dot(p,c[2]),dot("
        "p,c[3]));output.position.xy+=float2(fx[20],fx[21])*output.position.w;";
  for (unsigned i = 0; i < 2; ++i) {
    int a = colors[i];
    std::string value =
        a < 0 ? (i ? "float4(0)" : "float4(1)")
              : "input.v" + std::to_string(a) +
                    (elements[a].Type == D3DDECLTYPE_D3DCOLOR ? ".zyxw" : "");
    s += "output.color" + std::to_string(i) + "=" + value + ";";
  }
  s += transformed ? "output.fog=float4(output.color1.a);"
                   : "output.fog=float4(1);";
  for (unsigned i = 0; i < 8; ++i) {
    auto index = state.tss[i][D3DTSS_TEXCOORDINDEX];
    if (index >= 8) {
      if (state.tss[i][D3DTSS_COLOROP] != D3DTOP_DISABLE)
        throw std::runtime_error(
            "Generated texture coordinates are unsupported");
      index = 0;
    }
    auto a = uv[index];
    std::string value = a < 0 ? "float4(0)" : "input.v" + std::to_string(a);
    if (state.tss[i][D3DTSS_TEXTURETRANSFORMFLAGS] & 0xff) {
      s += "{float4 t=" + value + ";output.tc" + std::to_string(i) + "=float4(";
      for (unsigned j = 0; j < 4; ++j)
        s += (j ? "," : "") + std::string("dot(t,c[") +
             std::to_string(4 + i * 4 + j) + "])";
      s += ");}";
    } else
      s += "output.tc" + std::to_string(i) + "=" + value + ";";
  }
  s += "return output;}";
  auto shader = std::make_shared<Shader>();
  setMetalSource(*shader, std::move(s));
  shader->entry = "fo2_vertex";
  shader->vertex = true;
  for (unsigned i = 0; i < elements.size(); ++i)
    shader->inputs.push_back({i, elements[i].Usage, elements[i].UsageIndex});
  return shader;
}
static std::shared_ptr<Shader> fixedPixel(const State &state,
                                          const Shader &vs) {
  std::string fields, aliases, arguments, body;
  uint32_t samplerMask = 0, cubeMask = 0;
  std::map<std::string, std::string> inputFields;
  auto input = [&](std::string field, std::string semantic,
                   std::string fallback) {
    auto found = inputFields.find(semantic);
    if (found != inputFields.end())
      return found->second;
    if (metalSource(vs).find("[[user(" + semantic + ")]]") != std::string::npos) {
      fields += "float4 " + field + " [[user(" + semantic + ")]];";
      return inputFields[semantic] = std::string("input.") + field;
    }
    return fallback;
  };
  auto diffuse = input("diffuse", "color0", "float4(1)"),
       specular = input("specular", "color1", "float4(0)"),
       fog = input("fog", "fog", "float4(1)");
  for (unsigned i = 0; i < 8; ++i) {
    auto &t = state.tss[i];
    if (t[D3DTSS_COLOROP] == D3DTOP_DISABLE)
      break;
    const auto& texture=state.sampled[i].image;
    FFPStage st{t[D3DTSS_COLOROP],
                t[D3DTSS_COLORARG0],
                t[D3DTSS_COLORARG1],
                t[D3DTSS_COLORARG2],
                t[D3DTSS_ALPHAOP],
                t[D3DTSS_ALPHAARG0],
                t[D3DTSS_ALPHAARG1],
                t[D3DTSS_ALPHAARG2],
                t[D3DTSS_RESULTARG],
                t[D3DTSS_TEXCOORDINDEX],
                t[D3DTSS_TEXTURETRANSFORMFLAGS],
                texture ? (texture->faces == 6 ? 2 : 1) : 0};
    unsigned tc = state.vs ? st.texCoordIndex : i;
    if (tc >= 8)
      throw std::runtime_error("Invalid fixed-function texture coordinate");
    auto coord = input("tc" + std::to_string(i),
                       "texcoord" + std::to_string(tc), "float4(0)");
    std::string number = std::to_string(i);
    if (st.texType) {
      samplerMask |= 1u << i;
      if (st.texType == 2)
        cubeMask |= 1u << i;
      arguments += ",texture" + std::string(st.texType == 2 ? "cube" : "2d") +
                   "<float> image" + number + " [[texture(" + number +
                   ")]],sampler sample" + number + " [[sampler(" + number +
                   ")]]";
      std::string uv = coord + (st.texType == 2 ? ".xyz" : ".xy");
      if (st.transformFlags & D3DTTFF_PROJECTED) {
        unsigned n = st.transformFlags & 255;
        uv = "(" + uv + "/" + coord +
             (n == 2   ? ".y"
              : n == 3 ? ".z"
                       : ".w") +
             ")";
      }
      body += "tex=image" + number + ".sample(sample" + number + "," + uv +
              ",bias(fo2fx[" + std::to_string(32 + i) + "]));";
    } else
      body += "tex=float4(1);";
    std::string target = st.resultArg == D3DTA_TEMP ? "tmp" : "cur";
    body +=
        "{float4 stage_constant=c[" + std::to_string(i + 1) +
        "];float3 rgb=" + ffpOp(st.colorOp, st, false) + ";float a=" +
        (st.alphaOp == D3DTOP_DISABLE ? "cur.a" : ffpOp(st.alphaOp, st, true)) +
        ";" + target + "=clamp(float4(rgb,a),0.0,1.0);}";
  }
  std::string source = "#include <metal_stdlib>\nusing namespace metal;\n";
  if (!fields.empty())
    source += "struct Input{" + fields + "};";
  source += "fragment float4 fo2_fragment(";
  if (!fields.empty())
    source += "Input input [[stage_in]],";
  source += "float4 position [[position]],constant float* fo2fx "
            "[[buffer(30)]],constant float4* c [[buffer(0)]]" +
            arguments + "){float4 v_diffuse=" + diffuse +
            ",v_specular=" + specular +
            ",u_tfactor=c[0],cur=v_diffuse,tmp=float4(0),tex=float4(1);" + body;
  if (state.rs[D3DRS_SPECULARENABLE])
    source += "cur.rgb=clamp(cur.rgb+v_specular.rgb,0.0,1.0);";
  source += pixelEffects("cur", "position", fog + ".x") + "return cur;}";
  auto shader = std::make_shared<Shader>();
  setMetalSource(*shader, std::move(source));
  shader->samplerMask = samplerMask;
  shader->cubeSamplerMask = cubeMask;
  shader->entry = "fo2_fragment";
  return shader;
}
#endif
#ifndef FO2_NATIVE_ONLY
static std::vector<D3DVERTEXELEMENT9> vertexElements(const State& state) {
  std::vector<D3DVERTEXELEMENT9> elements;
  if (auto dec = state.declaration.get()) {
    uint32_t count=0;
    if (FAILED(fo2guest::program::queryProgram(dec,nullptr,&count)) || !count)
      throw std::runtime_error("Invalid declaration source");
    elements.resize(count);
    if (FAILED(fo2guest::program::queryProgram(dec,elements.data(),&count)))
      throw std::runtime_error("Declaration query failed");
    elements.pop_back(); // End marker.
  } else
    elements = fo2guest::program::fvfElements(state.fvf);
  return elements;
}
#endif
// Preserve raw guest values for Get* and partial state blocks. Translate
// changed fields here so both draw paths consume the same native state.
#ifndef FO2_NATIVE_ONLY
Draw RenderContext::prepare() {
  Draw d;
  d.captureMaterial=true;
  state.bindTargets(d);
  if (!d.color)
    throw std::runtime_error("No color render target");
  auto elements=vertexElements(state);
  uint32_t colors = 0, cubes = 0;
  std::array<MaterialCue,2> trackMaterials{};
  for (unsigned i = 0; i < 16; ++i) {
    const auto& tex=state.sampled[i].image;
    if (tex) {
      d.textures[i] = tex;
      if(i<trackMaterials.size())trackMaterials[i]=tex->trackMaterial;
      if (tex->faces == 6)
        cubes |= 1u << i;
    }
    state.pipeline.bindSampler(d,i);
  }
  state.bindGeometry(d);
  const auto sprite=sceneSprite(state,state.materials().clip(),spriteSupport());
  if (sprite!=fo2scene::Sprite::None) {
    bindSprite(d,sprite,state.materials().sprite(sprite));
    if (sprite==fo2scene::Sprite::Static2x || sprite==fo2scene::Sprite::Tinted2x) ++particleCounters.static2x;
    else ++particleCounters.modulate;
  } else if (auto vs = state.vs.get()) {
    auto plain = vs->translated(0, 0);
    for (auto a : plain->inputs)
      for (auto e : elements)
        if (e.Usage == a[1] && e.UsageIndex == a[2] &&
            e.Type == D3DDECLTYPE_D3DCOLOR)
          colors |= 1u << a[0];
    d.vs = vs->translated(colors, 0);
    d.vsConstants = packConstants(*d.vs, state.floatRows<256>(true).data(), state.vsI.data(),
                                  state.vsB.data());
  } else {
    bool transformed =
        std::any_of(elements.begin(), elements.end(),
                    [](auto e) { return e.Usage == D3DDECLUSAGE_POSITIONT; });
    d.vs = fixedVertex(state, elements, transformed);
    TransformMatrix w = state.transforms[D3DTS_WORLD],
              v = state.transforms[D3DTS_VIEW],
              p = state.transforms[D3DTS_PROJECTION], wv{}, wvp{};
    for (unsigned i = 0; i < 4; ++i)
      for (unsigned j = 0; j < 4; ++j)
        for (unsigned k = 0; k < 4; ++k)
          wv.m[i][j] += w.m[i][k] * v.m[k][j];
    for (unsigned i = 0; i < 4; ++i)
      for (unsigned j = 0; j < 4; ++j)
        for (unsigned k = 0; k < 4; ++k)
          wvp.m[i][j] += wv.m[i][k] * p.m[k][j];
    float c[144]{};
    for (unsigned i = 0; i < 4; ++i)
      for (unsigned j = 0; j < 4; ++j)
        c[i * 4 + j] = wvp.m[j][i];
    for (unsigned n = 0; n < 8; ++n) {
      auto m = state.transforms[D3DTRANSFORMSTATETYPE(D3DTS_TEXTURE0 + n)];
      for (unsigned i = 0; i < 4; ++i)
        for (unsigned j = 0; j < 4; ++j)
          c[16 + n * 16 + i * 4 + j] = m.m[j][i];
    }
    d.vsConstants.resize(sizeof(c));
    std::memcpy(d.vsConstants.data(), c, sizeof(c));
  }
  if (sprite==fo2scene::Sprite::None) {
    if (auto ps = state.ps.get()) {
      d.ps = ps->translated(
          0, cubes, metalSource(*d.vs).find("[[user(fog)]]") != std::string::npos);
      d.psConstants = packConstants(*d.ps, state.floatRows<256>(false).data(), state.psI.data(),
                                    state.psB.data());
    } else {
      d.ps = fixedPixel(state, *d.vs);
      float c[36]{};
      auto color = [&](DWORD value, float *dest) {
        dest[0] = float((value >> 16) & 255) / 255;
        dest[1] = float((value >> 8) & 255) / 255;
        dest[2] = float(value & 255) / 255;
        dest[3] = float(value >> 24) / 255;
      };
      color(state.rs[D3DRS_TEXTUREFACTOR], c);
      for (unsigned i = 0; i < 8; ++i)
        color(state.tss[i][D3DTSS_CONSTANT], c + 4 + i * 4);
      d.psConstants.resize(sizeof(c));
      std::memcpy(d.psConstants.data(), c, sizeof(c));
    }
  }
  for (auto a : d.vs->inputs) {
    auto found = std::find_if(elements.begin(), elements.end(), [&](auto e) {
      return (e.Usage == a[1] || (a[1] == D3DDECLUSAGE_POSITION &&
                                  e.Usage == D3DDECLUSAGE_POSITIONT)) &&
             e.UsageIndex == a[2];
    });
    if (found == elements.end())
      throw std::runtime_error("Missing vertex declaration semantic " +
                               std::to_string(a[1]) + ":" +
                               std::to_string(a[2]));
    auto e = *found;
    if (e.Type == D3DDECLTYPE_UDEC3 || e.Type == D3DDECLTYPE_DEC3N ||
        e.Type > D3DDECLTYPE_FLOAT16_4)
      throw std::runtime_error("Unsupported vertex element type");
    d.attributes.push_back(
        {a[0], e.Stream, e.Offset,
         static_cast<Element>(e.Type >= D3DDECLTYPE_FLOAT16_2 ? e.Type - 2
                                                              : e.Type)});
  }
  state.bindRaster(d);
  auto &r=d.raster;
  auto &rs=state.rs;
  auto &vp=state.viewport;
  identifyHud(state,d,state.materials().clip());
  static const auto reflectionProfile=reflectionMode();
  const auto cubeProgram=reflectionProfile==ReflectionMode::SSR ? d.ps->rtSurface : MaterialCue::EnvironmentCube;
  d.material=classifyMaterial(d.ps->samplerMask & d.ps->cubeSamplerMask & cubes,
      bool(state.ps),bool(rs[D3DRS_SPECULARENABLE]),state.material.specular.r,state.material.specular.g,
      state.material.specular.b,state.material.power,cubeProgram);
  const bool rtSurfaces=reflectionProfile==ReflectionMode::RT;
  if(rtSurfaces && state.ps && d.material.cue==MaterialCue::EnvironmentCube)
    d.material=rtSurfaceMaterial(d.ps->rtSurface);
  static const bool carProbe=carProbeRequested();
  // This is the shared body-paint shader, with both environment stages bound.
  if(carProbe&&d.ps->hash==17901388520841627836ull&&(cubes&10)==10&&!r.blendOn&&r.depthWrite)
    d.material.cue=MaterialCue::CarBody;
  if(d.ps->terrainSpecularMask){
    d.material={};
    if(terrainSpecularPass(d.ps->samplerMask,cubes,r.depthOn,r.depthWrite,r.blendOn,
                           state.pipeline.alphaTest(),r.stencilOn))
      d.material=terrainSpecularMaterial();
  }
  // pro_lightmapped_spec binds Colormap in s0 and the tiled surface in s1.
  unsigned surfaceSlot=d.ps->terrainSpecularMask?1:0;
  auto trackMaterial=trackMaterials[surfaceSlot];
  if(rtSurfaces && trackMaterial!=MaterialCue::Unknown && (d.ps->samplerMask&(1u<<surfaceSlot)) && !(cubes&(1u<<surfaceSlot)) &&
     r.depthOn && r.depthWrite && !r.blendOn && !r.stencilOn && !state.pipeline.alphaTest() &&
     (d.material.cue==MaterialCue::Unknown || d.material.cue==MaterialCue::DiffuseLighting || d.material.cue==MaterialCue::TerrainSpecular))
    d.material=rtSurfaceMaterial(trackMaterial);
  if(state.vs && debugMode()!=DebugView::Off)d.debugProjection=extractDebugProjection(state.materials().clip(d.vs->driverSkin));
  if(auto ps=state.ps.get();ps&&worldWaterBytecode(ps->codeHash,ps->bytecode.size())){
    // A known water program in an unsupported pass must not fall back to the
    // generic cube hint and reconstruct the underwater terrain as its surface.
    d.material={};
    const bool accepted=worldWaterProgram(ps->codeHash,ps->bytecode.size(),d.ps->samplerMask&d.ps->cubeSamplerMask&cubes,
      r.blendOn&&r.src==Blend::One&&r.dst==Blend::InvSrcAlpha&&r.blend==BlendOp::Add&&r.depthCompare==Compare::LessEqual,
      r.depthOn,r.depthWrite,state.pipeline.alphaTest(),r.stencilOn);
    if(accepted){
      d.material=worldWaterMaterial();
      d.waterBasisValid=d.debugProjection.valid&&waterViewBasis(state.materials().clip(),d.waterBasis);
      if(d.waterBasisValid && fo2MetalRaceActive() && debugMaterials() && waterLegacyCubeDisabled() &&
         (debugMode()==DebugView::SSR || debugMode()==DebugView::SSRMask)){
        d.effects[worldWaterDisableReflectionSlot]=1;
        static bool reported=false;
        if(!reported){
          std::puts("[FO2 WATER CUBE] WorldWater flat reflection RGB disabled (s3); underwater cube (s2) and blend alpha retained");
          reported=true;
        }
      }
      if(!d.ps->waterVariant){auto shader=std::make_shared<Shader>(*d.ps);shader->materialVariant.reset();shader->waterVariant.reset();
        setMetalSource(*shader, waterNormalSource(metalSource(*d.ps)));d.ps->waterVariant=shader;}
    }
    static unsigned logged=0;
    if(logged<8&&fo2MetalRaceActive()&&(debugMode()==DebugView::SSR||debugMode()==DebugView::SSRMask)&&vp.width>512&&d.color->width==vp.width){
      ++logged;std::printf("[FO2 WATER STATE] accepted=%d basis=%d viewport=%ux%u depth=%d/write=%d blend=%d/%d/%d alpha=%u stencil=%d\n",
        int(accepted),int(d.waterBasisValid),vp.width,vp.height,int(r.depthOn),int(r.depthWrite),int(r.blendOn),int(r.src),int(r.dst),unsigned(state.pipeline.alphaTest()),int(r.stencilOn));
    }
  }
  if(d.captureMaterial)d.physicalWaterAsset=fo2WaterPhysicalAsset();
  int rayOnly=fo2render::RayOnlyScope::active()?fo2render::RayOnlyScope::active():fo2OffcameraRayOnlyDraw();
  d.rayOnly=rayOnly!=0;d.rayOnlyDetached=rayOnly==2;
  return d;
}
#endif
// Opt-in trace of lower-left HUD vertices: diagnose the original fade state
// without imposing a replacement timeout or changing game logic.
static void traceHudDraw(const State &state, const Draw &draw) {
  static const char *path = std::getenv("FO2_HUD_TRACE");
  if (!path || !*path)
    return;
  auto frame = fo2render::presentedFrames();
  if (frame % 30)
    return;
  static FILE *file = std::fopen(path, "w");
  if (!file)
    return;
  static uint32_t last = UINT32_MAX, records = 0;
  if (last != frame) {
    last = frame;
    records = 0;
  }
  if (records >= 64)
    return;
  bool rhw = false;
  int position = -1, color = -1;
  for (auto input : draw.vs->inputs) {
    if ((input[1] == unsigned(VertexSemantic::Position) ||
         input[1] == unsigned(VertexSemantic::ScreenPosition)) &&
        !input[2]) {
      position = input[0];
      rhw = input[1] == unsigned(VertexSemantic::ScreenPosition);
    }
    if (input[1] == unsigned(VertexSemantic::Color) && !input[2])
      color = input[0];
  }
  if (position < 0)
    return;
  if (!rhw) {
    auto w = state.materials().clip() + 12;
    if (!state.vs ||
        std::fabs(w[0]) + std::fabs(w[1]) + std::fabs(w[2]) > 1e-6f)
      return;
  }
  const Attribute *pa = nullptr, *ca = nullptr;
  for (auto &a : draw.attributes) {
    if (a.slot == unsigned(position))
      pa = &a;
    if (a.slot == unsigned(color))
      ca = &a;
  }
  if (!pa || (ca && pa->stream != ca->stream) || !draw.streams[pa->stream] ||
      (pa->type != Element::Float3 && pa->type != Element::Float4) ||
      (ca && ca->type != Element::Color && ca->type != Element::Float4))
    return;
  auto &bytes = draw.streams[pa->stream]->bytes;
  unsigned samples = 0;
  float lo = 1e9f, hi = -1e9f, px0 = 1e9f, px1 = -1e9f, py0 = 1e9f, py1 = -1e9f;
  auto &vp = state.viewport;
  for (unsigned i = 0; i < std::min(draw.count, 4096u); ++i) {
    int64_t vertex = int64_t(draw.vertexStart) + i;
    if (draw.indices) {
      uint32_t n = 0;
      auto offset = (uint64_t(draw.indexStart) + i) * draw.indexSize;
      if (offset + draw.indexSize > draw.indices->bytes.size())
        break;
      std::memcpy(&n, draw.indices->bytes.data() + offset, draw.indexSize);
      vertex = int64_t(n) + draw.baseVertex;
    }
    if (vertex < 0)
      continue;
    auto offset = uint64_t(draw.offsets[pa->stream]) +
                  uint64_t(vertex) * draw.strides[pa->stream];
    unsigned size = pa->type == Element::Float4 ? 16 : 12,
             colorSize = ca ? (ca->type == Element::Color ? 4 : 16) : 0;
    if (offset + pa->offset + size > bytes.size() ||
        (ca && offset + ca->offset + colorSize > bytes.size()))
      continue;
    float p[4] = {0, 0, 0, 1};
    std::memcpy(p, bytes.data() + offset + pa->offset, size);
    float x = p[0], y = p[1];
    if (!rhw) {
      float clip[4]{};
      for (unsigned row = 0; row < 4; ++row)
        for (unsigned col = 0; col < 4; ++col)
          clip[row] += state.materials().clip()[row * 4 + col] * p[col];
      if (std::fabs(clip[3]) < 1e-10f)
        continue;
      x = vp.x + (clip[0] / clip[3] + 1) * 0.5f * vp.width;
      y = vp.y + (1 - clip[1] / clip[3]) * 0.5f * vp.height;
    }
    if (x < vp.x || x > vp.x + vp.width * 0.45f ||
        y < vp.y + vp.height * 0.7f || y > vp.y + vp.height + 2)
      continue;
    float alpha = 1;
    if (ca && ca->type == Element::Color)
      alpha = bytes[offset + ca->offset + 3] / 255.0f;
    else if (ca)
      std::memcpy(&alpha, bytes.data() + offset + ca->offset + 12, 4);
    lo = std::min(lo, alpha);
    hi = std::max(hi, alpha);
    px0 = std::min(px0, x);
    px1 = std::max(px1, x);
    py0 = std::min(py0, y);
    py1 = std::max(py1, y);
    ++samples;
  }
  if (!samples)
    return;
  ++records;
  auto texture = draw.textures[0];
  std::fprintf(file,
               "frame=%u vs=%llu ps=%llu roi=[%.1f %.1f %.1f %.1f] vertices=%u "
               "alpha=[%.6g %.6g] blend=%u src=%u dst=%u texture=%p/%ux%u "
               "alphaOp=%u vconst=[",
               frame, (unsigned long long)draw.vs->hash,
               (unsigned long long)draw.ps->hash, px0, py0, px1, py1, samples,
               lo, hi, unsigned(draw.raster.blendOn), unsigned(draw.raster.src),
               unsigned(draw.raster.dst), texture.get(),
               texture ? texture->width : 0, texture ? texture->height : 0,
               state.stageAlphaOperation(0));
  const auto constants=state.floatRows<8>(true);
  for (unsigned i = 0; i < constants.size(); ++i)
    std::fprintf(file, "%s%.6g", i ? " " : "", constants[i]);
  std::fprintf(file, "] pconst=[");
  for (size_t i = 0; i < std::min<size_t>(32, draw.psConstants.size() / 4);
       ++i) {
    float value;
    std::memcpy(&value, draw.psConstants.data() + i * 4, 4);
    std::fprintf(file, "%s%.6g", i ? " " : "", value);
  }
  std::fprintf(file, "]\n");
  std::fflush(file);
  static std::set<uint64_t> saved;
  fo2fs::path folder =
      fo2fs::path(path).parent_path() / "hud-shaders";
  for (auto shader : {draw.vs, draw.ps})
    if (saved.insert(shader->hash).second) {
      fo2fs::create_directories(folder);
      std::ofstream(folder / (std::to_string(shader->hash) + ".metal"))
          << metalSource(*shader);
    }
}

static void captureParticleStrip(const State &state, const uint8_t *before,
                                 const Bytes &after, size_t changed) {
  static const char *directory = std::getenv("FO2_PARTICLE_CAPTURE");
  static unsigned saved = 0;
  if (!directory || !*directory || (!changed && saved >= 4) || saved >= 16 ||
      after.size() > (256u << 10)) return;
  fo2fs::create_directories(directory);
  auto prefix = fo2fs::path(directory) /
      ("strip-" + std::to_string(fo2render::presentedFrames()) + "-" + std::to_string(saved++));
  for (bool repaired : {false, true}) {
    std::ofstream file(prefix.string() + (repaired ? "-after.bin" : "-before.bin"),
                       std::ios::binary);
    file.write(reinterpret_cast<const char *>(repaired ? after.data() : before),
               after.size());
  }
  std::ofstream metadata(prefix.string() + ".txt");
  metadata.precision(9);
  // Guest lock flags are needed only for a requested diagnostic dump.
  const auto& buffer=*state.streams[0];
  metadata << "buffer_size=" << buffer.data->bytes.size()
           << "\ndiscards=" << buffer.discards << '\n';
  metadata << "stride=24\nvertices=" << after.size() / 24
           << "\nchanged=" << changed << "\nvs_f0_3=";
  for (unsigned i = 0; i < 16; ++i) metadata << ' ' << state.materials().clip()[i];
  metadata << '\n';
  if (auto vs = state.vs.get()) {
    std::ofstream shader(prefix.string() + "-vs.bin", std::ios::binary);
    shader.write(reinterpret_cast<const char *>(vs->bytecode.data()), vs->bytecode.size());
  }
}
struct AdapterTrace final : DrawTrace {
    const State& source;
    explicit AdapterTrace(const State& state):source(state) {}
    void hud(const Draw& d) const override { traceHudDraw(source,d); }
    void particles(const uint8_t* before,const Bytes& after,size_t changed) const override {
        captureParticleStrip(source,before,after,changed);
    }
};

static bool drawFrontend(RenderContext& device,const DrawRange& range) {
    if (fo2render::RayOnlyScope::active() || fo2OffcameraRayOnlyDraw()) return false;
    AdapterTrace trace(device.state);
    return drawFrontend(*device.renderer,device.state,device.state.materials(),range,&trace);
}

#ifdef FO2_NATIVE_ONLY
static bool submitRange(RenderContext& context,const DrawRange& range) {
  constexpr bool success=true;
  const auto& state=context.state;
#else
HRESULT RenderContext::draw(const DrawRange& range,bool tryFrontend) try {
  constexpr auto success=D3D_OK;
#endif
  const bool indexed=range.indexed;
  if (fo2scene::skip() == fo2scene::Skip::Adapter && fo2MetalRaceActive()) return success;
  if (!range.count)
    return success;
  if (strictRace()) {
    logRejectedDraw(state,"device-draw",0,indexed);
    return success;
  }
#ifdef FO2_NATIVE_ONLY
  if (drawFrontend(context,range)) return success;
  // No translator is linked. Keep unknown non-race draws visible in diagnostics.
  logRejectedDraw(state,"frontend-draw",0,indexed);
  return success;
#else
  if (tryFrontend && drawFrontend(*this,range)) return D3D_OK;
  fo2scene::coverage::Timer coverageTimer(fo2scene::coverage::window.legacy);
  const auto start=range.start;
  AdapterTrace trace(state);
  auto particleSnapshot=particleStream(state,state.materials(),&trace,range.primitive==Primitive::TriangleStrip,start,range.count,indexed);
  auto d = prepare();
  d.count = range.count;
  d.baseVertex = range.base;
  if (indexed) {
    if (!d.indices)
      return D3DERR_INVALIDCALL;
    d.indexStart = start;
    if ((uint64_t(start) + d.count) * d.indexSize > d.indices->bytes.size())
      return D3DERR_INVALIDCALL;
  } else {
    d.indices.reset();
    d.vertexStart = particleSnapshot ? 0 : start;
    if (particleSnapshot) {
      d.streams[0] = particleSnapshot;
      d.offsets[0] = 0;
    }
  }
  d.primitive=range.primitive;
  if (range.fan) {
    const auto n=range.count-2;
    auto indices = std::make_shared<Buffer>();
    indices->bytes.resize(size_t(n) * 3 * 4);
    for (unsigned i = 0; i < n; ++i) {
      for (unsigned j = 0; j < 3; ++j) {
        uint32_t k = j == 0 ? 0 : i + j;
        uint32_t v = start + k;
        if (indexed) {
          if (d.indexSize == 2) {
            uint16_t z;
            std::memcpy(&z, d.indices->bytes.data() + (size_t(start) + k) * 2, 2);
            v = z;
          } else
            std::memcpy(&v, d.indices->bytes.data() + (size_t(start) + k) * 4, 4);
        }
        std::memcpy(indices->bytes.data() + (size_t(i) * 3 + j) * 4, &v, 4);
      }
    }
    d.indices = indices;
    d.indexSize = 4;
    d.indexStart = 0;
    d.count = n * 3;
    d.primitive = Primitive::Triangles;
  }
  // D3D9 ignores CCW stencil states for points and lines.
  if (d.primitive == Primitive::Points || d.primitive == Primitive::Lines ||
      d.primitive == Primitive::LineStrip)
    d.raster.twoSidedStencil = false;
  traceHudDraw(state, d);
  captureMaterial(d);
  renderer->setDebugCapture(debugMode()!=DebugView::Off && fo2MetalRaceActive(),debugMode()==DebugView::SSR||debugMode()==DebugView::SSRMask,
      (debugMode()==DebugView::SSR||debugMode()==DebugView::SSRMask)&&debugMaterials());
  renderer->draw(d);
  return D3D_OK;
} catch (const fo2render::VertexFetchOutOfBounds&) {
  return D3DERR_INVALIDCALL;
#endif
}
#ifdef FO2_NATIVE_ONLY
static bool submitInline(RenderContext& context,const DrawRange& range,const void* vertices,const void* indices) {
  auto& state=context.state;
#else
HRESULT RenderContext::drawInline(const DrawRange& range,const void* vertices,const void* indices) {
#endif
  if (!vertices || (range.indexed && !indices)) {
#ifdef FO2_NATIVE_ONLY
    return false;
#else
    return D3DERR_INVALIDCALL;
#endif
  }
  auto snapshot=[](const void* source,uint32_t bytes) {
    auto buffer=std::make_shared<Buffer>();
    buffer->transient=true;
    buffer->bytes.resize(bytes);
    if (bytes) std::memcpy(buffer->bytes.data(),source,bytes);
    return buffer;
  };
  // Inline draws consume the bindings. Keep the owned native snapshots
  // alive in the Draw, and leave the corresponding guest slots unbound.
  auto vb=snapshot(vertices,range.vertexBytes);
  auto ib=range.indexed ? snapshot(indices,range.indexBytes) : nullptr;
  state.streamSlot(0,{},0,range.stride);
  state.vertices[0]={std::move(vb),false};
  if (range.indexed) {
    state.indexSlot({});
    state.indexBuffer=std::move(ib);
    state.indexBytes=range.indexBytes/range.count;
  }
  struct Unbind {
    State& state;
    bool indexed;
    ~Unbind() {
      state.streamSlot(0,{},0,0);
      if (indexed) state.indexSlot({});
    }
  } unbind{state,range.indexed};
#ifdef FO2_NATIVE_ONLY
  return submitRange(context,range);
#else
  return draw(range);
#endif
}
}

void backendSubmit(fo2render::CommandContext* raw,const fo2render::DrawPacket& packet,
                   const void* vertices,const void* indices,const fo2render::MaterialSampling* sampling) {
  using Route=fo2render::DrawPacket::Route;
  auto& context=*static_cast<fo2metal::RenderContext*>(raw);
  const auto range=packet.geometry();
  // Only legacy raw geometry needs a temporary view. Preserve inline
  // geometry unbinding even when the draw uses local material inputs.
  if (sampling) {
    struct Restore {
      fo2metal::State& live;
      fo2metal::State saved;
      bool unbindStream,unbindIndices;
      ~Restore() {
        live=std::move(saved);
        if (unbindStream) live.streamSlot(0,{},0,0);
        if (unbindIndices) live.indexSlot({});
      }
    } restore{context.state,context.state,packet.route==Route::Inline,
              packet.route==Route::Inline && range.indexed};
    sampling->apply(context.state,fo2metal::ObjectResources{});
    backendSubmit(raw,packet,vertices,indices,nullptr);
    return;
  }
#ifdef FO2_NATIVE_ONLY
  if (packet.route==Route::Inline) fo2metal::submitInline(context,range,vertices,indices);
  else fo2metal::submitRange(context,range);
#else
  auto* device=static_cast<fo2metal::RenderContext*>(raw);
  if (packet.route==Route::Inline) device->drawInline(range,vertices,indices);
  else device->draw(range);
#endif
}

static bool drawMeshes(fo2metal::RenderContext& device,const fo2render::MeshPacket& mesh,const char* error) {
    if (!mesh.submission) return false;
    const auto& packet=*mesh.submission;
    // A rejected packet normally disables native submission for future
    // groups. Strict mode drops just this packet and keeps testing the rest.
    auto reject=[&](const char* reason) {
        if (!fo2metal::strictRace()) {
            std::fprintf(stderr,"[FO2 SCENE REJECT] reason=%s items=%zu\n",reason,packet.items.size());
            return false;
        }
        fo2metal::logRejectedDraw(device.state,reason,0,false);
        return true;
    };
    if (device.recording) return reject("scene-recording");
    if (error) return reject(error);
    return device.renderer->drawScene(packet,mesh.pass.color,mesh.pass.depth,mesh.prepared)
        || reject("scene-packet");
}

namespace fo2metal {
// Material and geometry references were resolved before publication. Keep the
// live device untouched until the packet's final compatibility state is known.
static void objectMaterial(State& state,const ObjectMaterial& material) {
    for (unsigned i=0;i<material.textures.size();++i) if (material.textures[i]) {
        auto* t=static_cast<TextureData*>(*material.textures[i]);
        state.textureSlot(i,t ? t->shared_from_this() : nullptr);
    }
    if (material.layout) {
        auto* decl=static_cast<DeclarationStorage*>(*material.layout);
        state.layout=decl ? decl->layout : VertexLayout{};
        state.declaration=decl ? decl->shared_from_this() : nullptr;
        state.fvf=0;
    }
    if (material.vertex) {
        auto* shader=static_cast<ShaderStorage*>(*material.vertex);
        state.vertexSlot(shader ? shader->shared_from_this() : nullptr);
    }
    if (material.pixel) {
        auto* shader=static_cast<ShaderStorage*>(*material.pixel);
        state.pixelSlot(shader ? shader->shared_from_this() : nullptr);
    }
}

static void objectGeometry(State& state,const ObjectGeometry& geometry) {
    if (geometry.vertices) {
        auto& stream=*geometry.vertices;
        auto* buffer=static_cast<BufferStorage*>(stream.buffer);
        state.streamSlot(0,buffer ? buffer->shared_from_this() : nullptr,stream.offset,stream.stride);
    }
    if (geometry.indices) {
        auto* buffer=static_cast<BufferStorage*>(*geometry.indices);
        state.indexSlot(buffer ? buffer->shared_from_this() : nullptr);
    }
}

template<class Packet>
static void drawObject(RenderContext& context,const Packet& packet,const SceneObject& item,
                       const ResolvedObject& object) {
    constexpr bool single=std::is_same_v<Packet,SinglePacket>;
    const auto& group=packet.group;
    static const bool trace=std::getenv("FO2_HUD_TRACE") || std::getenv("FO2_PARTICLE_CAPTURE");
    std::unique_ptr<State> diagnostic;
    auto snapshot=[&]() -> State& {
        if (!diagnostic) {
            diagnostic=std::make_unique<State>(context.state);
            objectMaterial(*diagnostic,group.materials[item.material]);
            objectGeometry(*diagnostic,item.geometry);
            fo2render::applyGroupValues(*diagnostic,group,item);
            if (item.sampling) item.sampling->apply(*diagnostic,ObjectResources{});
        }
        return *diagnostic;
    };
    if (packet.checks) {
        using T=fo2scene::MaterialTraversal;
        if (group.traversal==T::Reverse) ++packet.checks->reverse;
        if (group.traversal==T::Forward) ++packet.checks->forward;
        using P=fo2scene::GroupProgram;
        if (item.range.program==P::Driver) ++packet.checks->drivers;
        if (item.range.program==P::DriverMask) ++packet.checks->masks;
        if (item.pose) {
            ++packet.checks->poses;
            packet.checks->bones+=unsigned(group.poses.at(item.pose-1).bones.size()/16);
        }
        packet.checks->water+=item.range.program==P::Water;
        packet.checks->candidates+=fo2scene::spriteCandidate(item.range.program);
        if constexpr (single) ++packet.checks->singles;
        else {
            ++packet.checks->grouped;
            if (item.range.program==P::ShadowProjection) ++packet.checks->shadow;
            if (item.range.program==P::Modulate) ++packet.checks->modulate;
        }
    }
    std::optional<AdapterTrace> capture;
    if (trace) capture.emplace(snapshot());
    const bool rayOnly=fo2render::RayOnlyScope::active() || fo2OffcameraRayOnlyDraw();
    const auto* diagnosticTrace=capture ? &*capture : nullptr;
    const auto route=drawMaterialBatch(*context.renderer,object,diagnosticTrace,rayOnly);
    if (packet.checks && (route==MaterialRoute::Pool || route==MaterialRoute::PoolBasis)) {
        ++packet.checks->pools;
        packet.checks->bases+=route==MaterialRoute::PoolBasis;
    }
    if (packet.checks && route==MaterialRoute::Sprite) {
        ++packet.checks->sprites;
        const auto& r=object.bindings.pipeline.raster;
        packet.checks->additive+=r.blendOn && r.blend==BlendOp::Add && r.dst==Blend::One;
        packet.checks->alpha+=r.blendOn && r.blend==BlendOp::Add && r.dst==Blend::InvSrcAlpha;
        packet.checks->strips+=object.range.strip && !object.range.indexed;
    }
    if (single && packet.checks) {
        packet.checks->hud+=route==MaterialRoute::Hud;
        packet.checks->overlays+=route==MaterialRoute::Overlay;
        packet.checks->visibility+=route==MaterialRoute::Visibility;
    }
    if (route==MaterialRoute::Unhandled) {
        const auto range=materialRange(object.range);
        // Keep scene selection first (including the small visibility target).
        // Frontend geometry uses the same resolved inputs without a state swap.
        if (!rayOnly && drawFrontend(*context.renderer,object.bindings,object.properties,range,diagnosticTrace)) {
            if (single && packet.checks) ++packet.checks->frontend;
        } else {
            if (packet.checks) {
                if constexpr (single) ++packet.checks->singleFallbacks;
                else ++packet.checks->groupFallbacks;
            }
#ifdef FO2_NATIVE_ONLY
            logRejectedDraw(object.bindings,"frontend-draw",0,range.indexed);
#else
            auto& staged=snapshot();
            std::swap(context.state,staged);
            try { context.draw(range,false); }
            catch (...) { std::swap(context.state,staged); throw; }
            std::swap(context.state,staged);
#endif
        }
    }
}
}

fo2render::GroupState fo2render::bindGroupResources(fo2render::CommandContext* raw,
                                                 const fo2render::ObjectMaterial& material,
                                                 const fo2render::ObjectGeometry& geometry) {
    auto& context=*static_cast<fo2metal::RenderContext*>(raw);
    fo2metal::objectMaterial(context.state,material);
    fo2metal::objectGeometry(context.state,geometry);
    return {context.state,context.auditObjects ? &context.objectStats.published : nullptr};
}

fo2render::ResolvedObject backendResolveSingle(fo2render::CommandContext* raw,const fo2render::GroupPacket& group) {
    const auto& state=static_cast<fo2metal::RenderContext*>(raw)->state;
    return fo2render::resolveSingle(state,state.properties,group,fo2metal::ObjectResources{});
}

fo2render::MaterialDefaults backendMaterialDefaults(fo2render::CommandContext* raw) {
    const auto& state=static_cast<fo2metal::RenderContext*>(raw)->state;
    return {state,state.properties};
}

bool fo2DrawScene(fo2render::CommandContext* raw,const fo2render::ScenePacket& packet) {
    if (!raw) return false;
    auto& context=*static_cast<fo2metal::RenderContext*>(raw);
    return context.consumer.submit(packet,fo2metal::ObjectResources{},
        [&](const fo2render::MeshPacket& mesh,const char* error) { return drawMeshes(context,mesh,error); },
        [&](const auto& source,const auto& item,const auto& object) {
            fo2metal::drawObject(context,source,item,object);
        },context.auditObjects ? &context.objectStats : nullptr);
}

#ifndef FO2_NATIVE_ONLY
int fo2CheckMetalFixedShaders(fo2render::Renderer *renderer) {
  using namespace fo2metal;
  State state;
  state.fvf = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;
  for (unsigned i = 0; i < 8; ++i) {
    auto &s = state.tss[i];
    s[D3DTSS_COLOROP] = D3DTOP_DISABLE;
    s[D3DTSS_TEXCOORDINDEX] = i;
    s[D3DTSS_COLORARG0] = s[D3DTSS_ALPHAARG0] = D3DTA_TFACTOR;
    s[D3DTSS_COLORARG1] = s[D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
    s[D3DTSS_COLORARG2] = s[D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
    s[D3DTSS_ALPHAOP] = D3DTOP_SELECTARG1;
    s[D3DTSS_RESULTARG] = D3DTA_CURRENT;
  }
  state.tss[0][D3DTSS_COLOROP] = D3DTOP_MODULATE;
  state.textureSlot(0,makeTexture(
      2, 2, 1, 1, D3DFMT_A8R8G8B8, 0, D3DPOOL_MANAGED, nullptr));
  fo2fs::create_directories("work/metal/msl");
  unsigned count = 0;
  auto verify = [&](const std::shared_ptr<Shader> &shader) {
    std::string stack;
    for (char c : metalSource(*shader)) {
      if (c == '(' || c == '[' || c == '{')
        stack += c;
      else if (c == ')' || c == ']' || c == '}') {
        char expected = c == ')' ? '(' : c == ']' ? '[' : '{';
        if (stack.empty() || stack.back() != expected)
          throw std::runtime_error(
              "Generated fixed MSL has unbalanced delimiters");
        stack.pop_back();
      }
    }
    if (!stack.empty())
      throw std::runtime_error("Incomplete generated MSL");
    std::ofstream("work/metal/msl/fixed-" + std::to_string(count++) + ".metal")
        << metalSource(*shader);
    if (renderer)
      renderer->validateShader(shader);
    if(!shader->vertex){
      auto variant=std::make_shared<Shader>(*shader);setMetalSource(*variant, materialOutputSource(metalSource(*shader),shader->terrainSpecularMask));
      if(renderer)renderer->validateShader(variant);
    }
  };
  for (bool transformed : {false, true}) {
    auto elements = fo2guest::program::fvfElements(state.fvf);
    auto vs = fixedVertex(state, elements, transformed);
    verify(vs);
    for (auto op : {D3DTOP_MODULATE, D3DTOP_ADD, D3DTOP_LERP}) {
      state.tss[0][D3DTSS_COLOROP] = op;
      verify(fixedPixel(state, *vs));
    }
  }
  std::printf("[Metal check] %u generated fixed-function shaders passed%s\n",
              count, renderer ? " (GPU compilation)" : " (CPU structure)");
  return 0;
}

#endif
