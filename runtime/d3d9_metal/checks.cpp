#include "../render/backend_controls.h"
#include "trace_car_shader.h"
#include "../scene/opaque_order.h"
#include "../render/commands.h"
#include "../render/geometry_storage.h"
#include "../render/material_geometry.h"
#include "../scene/live.h"
#include "../scene/sprites.h"
#include "../scene/lit_material.h"
#include "../render/particle_strip.h"
#include "../render/shader_capture.h"
#include "../render/validate.h"
#include "material_shader.h"
#include "../render/material_inspection.h"
#include "../render/water.h"
#include "../render/physical_water.h"
#include "../render/water_replacement.h"
#include "water_shader.h"
#include "shader_code.h"
#include "reflection_weights.h"
#include "../render/terrain_specular.h"
#include "vehicle_pass.h"
#include "scene_program.h"
#include "../guest/material_parameters.h"
#include "../guest/driver_palette.h"
#include "material_draw.h"
#include "overlay.h"
#include "projected_post.h"
#include "debug_views.h"
#include "car_probe.h"
#include "ssr.h"
#ifndef FO2_NATIVE_ONLY
#include "shader_translation.h"
#include "trace_car_fixture.h"
#endif
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
extern int fo2CheckMetalAdapter();
extern bool fo2CheckMeshPass(fo2render::Renderer&,const fo2scene::Submission&,
                             const std::shared_ptr<fo2render::Image>&,
                             const std::shared_ptr<fo2render::Image>&);
extern void fo2BindLitFixture(fo2render::Draw&,fo2scene::LitMaterial,const float*,const float*);
extern void fo2BindSpriteFixture(fo2render::Draw&,fo2scene::Sprite);
extern int fo2CheckMetalFixedShaders(fo2render::Renderer *);
namespace fo2render {
static void require(bool ok, const char *text) {
  if (!ok)
    throw std::runtime_error(text);
}
#ifndef FO2_NATIVE_ONLY
// The water-layer GPU fixture uses the same named output interface as the
// translated normal shaders, so the optional metadata attachment can be added.
static constexpr const char* waterNormalTestSource=R"MSL(#include <metal_stdlib>
using namespace metal;
struct fo2_fragment_Output { float4 oC0 [[color(0)]]; };
fragment fo2_fragment_Output waterNormalTestPS(){
  fo2_fragment_Output output;output.oC0=float4(.5,1,.5,1);return output;
}
)MSL";
static std::shared_ptr<Shader> testWaterNormalPS(){
  auto shader=std::make_shared<Shader>();setMetalSource(*shader, waterNormalTestSource);
  shader->entry="waterNormalTestPS";return shader;
}
static Bytes bytecode(std::initializer_list<uint32_t> words) {
  Bytes b(words.size() * 4);
  std::memcpy(b.data(), words.begin(), b.size());
  return b;
}
static auto testVS() {
  return translateShader(
      bytecode({0xfffe0200, 0x0200001f, 0x80000000, 0x900f0000, 0x02000001,
                0x800f0000, 0x90e40000, 0x02000001, 0xc00f0000, 0x80e40000, 0x0000ffff}),
      true);
}
static auto testPS() {
  return translateShader(
      bytecode({0xffff0200, 0x02000001, 0x800f0000, 0xa0e40000, 0x02000001, 0x800f0800, 0x80e40000, 0x0000ffff}),
      false);
}
// A literal-only pixel shader has no original MSL arguments. This was the first
// desktop compiler failure: appending effects must not produce a leading comma.
static auto testLiteralPS(bool fog = false) {
  return translateShader(
      bytecode({0xffff0200, 0x05000051, 0xa00f0000, 0x3f800000, 0x3e000000,
                0x3f000000, 0x3f800000, 0x02000001, 0x800f0800, 0xa0e40000,
                0x0000ffff}),
      false, 0, 0, fog);
}
static auto testLegacyPS(unsigned dependent = 0, bool fog = false) {
  auto code =
      dependent ? bytecode({0xffff0101, 66, 0xb00f0000, dependent, 0xb00f0001,
                            0xb0e40000, 5, 0x800f0000, 0x90e40000, 0xb0e40001, 0x0000ffff})
                : bytecode({0xffff0101, 66, 0xb00f0000, 1, 0x800f0001,
                            0xb0e40000, 1, 0x800f0000, 0x80e40001, 0x0000ffff});
  return translateShader(code, false, 0, dependent == 82 ? 2 : 0, fog);
}
static void checkLegacyShaders(Renderer *renderer) {
  for (unsigned op : {0u, 69u, 70u, 82u})
    for (bool fog : {false, true}) {
      auto shader = testLegacyPS(op, fog);
      require(shader->samplerMask == (op ? 3u : 1u),
              "Legacy sampler reflection mismatch");
      require(shader->cubeSamplerMask == (op == 82 ? 2u : 0u),
              "Legacy cube sampler reflection mismatch");
      require(metalSource(*shader).find("t0 [[user(texcoord0)]]") !=
                  std::string::npos,
              "Legacy texture input missing");
      if (op) {
        require(metalSource(*shader).find("input.t1") == std::string::npos,
                "Dependent read uses an unwritten interpolator");
        require(metalSource(*shader).find(op == 82 ? "s1_texture.sample(s1, t1.xyz"
                                             : "s1_texture.sample(s1, t1.xy") !=
                    std::string::npos,
                "Dependent texture sampler/coordinates mismatch");
      }
      if (renderer)
        renderer->validateShader(shader);
    }
}
static auto testMatrixVS(unsigned op, bool alias) {
  unsigned rows = op == 20 || op == 22 ? 4 : op == 24 ? 2 : 3;
  return translateShader(
      bytecode({0xfffe0101, 1, 0x800f0000, 0x90e40000, 1, 0xb0010000,
                0xa0000000, op, 0x80000000u | (((1u << rows) - 1) << 16),
                alias ? 0x80e40000u : 0x90e40000u, 0xa0e42025, 1, 0xc00f0000,
                0x80e40000, 0x0000ffff}),
      true);
}
static void checkMatrixShaders(Renderer *renderer) {
  for (unsigned op : {20u, 21u, 22u, 23u, 24u})
    for (bool alias : {false, true}) {
      auto shader = testMatrixVS(op, alias);
      require(metalSource(*shader).find("r0.x = dot(") != std::string::npos,
              "Matrix was not lowered to scalar dots");
      require(metalSource(*shader).find("#define c0 uniforms.uniforms_float4[0];") ==
                  std::string::npos,
              "Uniform alias has a statement terminator");
      if (renderer)
        renderer->validateShader(shader);
    }
}
static void cpuChecks(const char* directory = nullptr) {
  {
    require(!terrainSpecularProgram(0x40e19e2958b0afb0ull,60)&&!terrainSpecularProgram(0x40e19e2958b0afb1ull,64),"Unrelated terrain program accepted");
    require(terrainSpecularPass(3,0,true,true,false,false,false),"Opaque terrain specular pass rejected");
    require(!terrainSpecularPass(3,1,true,true,false,false,false)&&!terrainSpecularPass(1,0,true,true,false,false,false)&&
      !terrainSpecularPass(3,0,false,true,false,false,false)&&!terrainSpecularPass(3,0,true,false,false,false,false)&&
      !terrainSpecularPass(3,0,true,true,true,false,false)&&!terrainSpecularPass(3,0,true,true,false,true,false)&&
      !terrainSpecularPass(3,0,true,true,false,false,true),"Unsupported terrain pass accepted");
    if (auto bytes=loadShaderFixture(0x40e19e2958b0afb1ull,60,directory); !bytes.empty()) {
      require(terrainSpecularProgram(shaderHash(bytes.data(),bytes.size()),bytes.size()),"Authored terrain program identity mismatch");
      auto shader=translateShader(bytes,false);
      require(shader->terrainSpecularMask,"Authored terrain mask not attached to translated shader");
      auto variant=materialOutputSource(metalSource(*shader),true);
      require(variant.find("clamp(t0.a*t1.a,0.0,1.0)")!=std::string::npos&&
        variant.find("discard_fragment")!=std::string::npos&&metalSource(*shader).find("fo2material")==std::string::npos,
        "Terrain mask lost authored alpha, alpha test or original shader preservation");
      require(!translateShader(bytes,false,0,1)->terrainSpecularMask,"Cube variant accepted as 2D terrain mask");
    }
    bool rejected=false;try{materialOutputSource(metalSource(*testPS()),true);}catch(...){rejected=true;}
    require(rejected,"Unknown terrain shader layout accepted");
    std::puts("[Metal check] CPU terrain: render-state and material layout guards passed");
  }
  {
    require(worldWaterProgram(0xf65220e267055268ull,164,12,true,true,false,false,false),"Verified WorldWater program rejected");
    require(!worldWaterProgram(0xf65220e267055269ull,164,12,true,true,false,false,false),"Unrelated shader classified as water");
    require(!worldWaterProgram(0xf65220e267055268ull,164,12,true,true,true,false,false),"Depth-writing shader classified as water");
    std::array<float,9> basis{};float camera[16]={2,0,0,0,0,3,0,0,0,0,1.01f,-.1f,0,0,1,0};
    require(waterViewBasis(camera,basis)&&basis[0]==1&&basis[4]==1&&basis[8]==-1,"Water world/view normal basis incorrect");
    camera[0]=std::numeric_limits<float>::quiet_NaN();require(!waterViewBasis(camera,basis),"Invalid water basis accepted");
    bool rejected=false;try{waterNormalSource("return output;");}catch(...){rejected=true;}require(rejected,"Unknown water shader layout accepted");
    std::puts("[Metal check] CPU water: verified program/state recognition, normal basis and unsupported shader rejection passed");
  }
  {
    require(classifyMaterial(0,true,true,1,1,1,32).cue==MaterialCue::Unknown,"Programmable shader incorrectly uses fixed material state");
    auto cube=classifyMaterial(1,true,false,0,0,0,0);require(cube.cue==MaterialCue::EnvironmentCube&&cube.reflectivity>0,"Sampled environment cube not classified");
    require(classifyMaterial(2,true,true,1,1,1,32,MaterialCue::Unknown).reflectivity==0,
            "Unknown cube shader received SSR");
    auto fixed=classifyMaterial(0,false,true,.5f,.3f,.2f,30);require(fixed.cue==MaterialCue::FixedSpecular&&fixed.reflectivity==.5f&&fixed.roughness==.25f,"Fixed specular material mapping failed");
    require(classifyMaterial(0,false,true,1,1,1,std::numeric_limits<float>::quiet_NaN()).cue==MaterialCue::Unknown,"Nonfinite material accepted");
    auto original=testPS();auto augmented=materialOutputSource(metalSource(*original));
    require(augmented.find("[[color(1)]]")!=std::string::npos&&augmented.find("discard_fragment")!=std::string::npos,"Material output lost alpha-test handling");
    require(metalSource(*original).find("fo2material")==std::string::npos,"Material variant mutated original shader");
    std::string fixedSource="fragment float4 fo2_fragment(constant float* fo2fx [[buffer(30)]]){float4 cur(1);return cur;}";
    require(materialOutputSource(fixedSource).find("Fo2MaterialOutput{cur,")!=std::string::npos,"Fixed material output unsupported");
    bool rejected=false;try{materialOutputSource("fragment float4 other(){return float4(0);}");}catch(...){rejected=true;}
    require(rejected,"Unrecognized material output silently accepted");
    std::puts("[Metal check] CPU materials: reflective cues, unknown/invalid state and programmable/fixed output preservation passed");
  }
  {
    const float depths[]={.8f,.5f,1,.5f,.5f},waterZ[]={.7f,.6f,1,.5f,.5f};
    Bytes opaque(sizeof depths),wet(sizeof waterZ),normals(sizeof depths),material(sizeof depths),base(sizeof depths),rt(sizeof depths);
    std::memcpy(opaque.data(),depths,sizeof depths);std::memcpy(wet.data(),waterZ,sizeof waterZ);
    material[2]=material[6]=uint8_t(MaterialCue::PoolTile);material[14]=255;material[18]=uint8_t(MaterialCue::CarPaint);
    normals[3]=normals[7]=255;rt[0]=3;rt[5]=2;rt[19]=255;
    auto counts=inspectMaterialSurfaces(material,opaque,normals,wet,base,rt);
    auto tile=counts[size_t(MaterialCue::PoolTile)],paint=counts[size_t(MaterialCue::CarPaint)];
    require(counts[waterLayerBin].significant==1 && tile.pixels==1 && tile.changed==1 && tile.significant==0 &&
      counts[backgroundBin].pixels==1 && counts[invalidCueBin].pixels==1 && paint.pixels==1 && paint.changed==0,
      "Material inspection lost dry tiles, misclassified water/sky, or counted an alpha-only change");
    std::puts("[Metal check] CPU material inspection: covered and exposed tile, background, RGB thresholds and unknown cue passed");
  }
  {
    Shader ray,composite;ray.hash=composite.hash=123;ray.entry="ssrPS";composite.entry="ssrCompositePS";
    require(pipelineShaderIdentity(ray)!=pipelineShaderIdentity(composite),"Pipeline aliases different functions from one Metal library");
    composite=ray;require(pipelineShaderIdentity(ray)==pipelineShaderIdentity(composite),"Identical shader identity cannot reuse pipeline");
    composite.vertex=true;require(pipelineShaderIdentity(ray)!=pipelineShaderIdentity(composite),"Pipeline shader identity ignores stage");
    std::puts("[Metal check] CPU pipeline identity: library hash, entry point and stage distinguished");
  }
  {
    struct Vertex {
      float x, y, z;
      uint32_t color;
      float u, v;
    };
    static_assert(sizeof(Vertex) == 24);
    Vertex v[] = {{1, 2, 3, 0xffffffff, 0, 0},
                  {1.1f, 2, 3, 0xffffffff, 0, 1},
                  {},
                  {1000, 1000, 1000, 0xffffffff, 1, 1}};
    require(repairParticleStrip(reinterpret_cast<uint8_t *>(v), 4) == 2,
            "Particle gaps/tails were not collapsed");
    require(!std::memcmp(v + 1, v + 2, 24) && !std::memcmp(v + 2, v + 3, 24),
            "Particle repair left a long triangle");
    Vertex connectors[] = {{1, 2, 3, 1, 0, 0},
                           {1, 2, 3, 1, 0, 0},
                           {100, 2, 3, 1, 0, 0},
                           {100, 2, 3, 1, 0, 0}};
    require(repairParticleStrip(reinterpret_cast<uint8_t *>(connectors), 4) ==
                0,
            "Legitimate strip connector changed");
    Vertex brokenConnector[] = {{1, 2, 3, 1, 0, 0},
                                {1.1f, 2, 3, 1, 0, 1},
                                {100, 2, 3, 1, 1, 0},
                                {100, 2, 3, 1, 1, 0}};
    require(repairParticleStrip(reinterpret_cast<uint8_t *>(brokenConnector), 4) == 2,
            "One doubled endpoint left a long particle triangle");
    require(!std::memcmp(brokenConnector + 1, brokenConnector + 2, 24) &&
                !std::memcmp(brokenConnector + 1, brokenConnector + 3, 24),
            "Incomplete connector was not made degenerate");
    Vertex partial[] = {{0, 0, 0, 0xffffffff, 0, 1},
                         {1, 2, 3, 0xffffffff, 0, 0},
                         {1.1f, 2, 3, 0xffffffff, 0, 1},
                         {0, 0, 0, 0xffffffff, 1, 1},
                         {0, 0, 0, 0xffffffff, 1, 1}};
    require(repairParticleStrip(reinterpret_cast<uint8_t *>(partial), 5) == 3,
            "Partially written positions were mistaken for strip connectors");
    require(!std::memcmp(partial, partial + 1, 24) &&
                !std::memcmp(partial + 2, partial + 3, 24) &&
                !std::memcmp(partial + 2, partial + 4, 24),
            "Partial particle slots still connect to the origin");
    const float nan = std::numeric_limits<float>::quiet_NaN();
    Vertex invalid[] = {{1, 2, 3, 0xffffffff, 0, 0},
                         {nan, 0, 0, 0xffffffff, 1, 1},
                         {nan, 0, 0, 0xffffffff, 1, 1},
                         {std::numeric_limits<float>::infinity(), 0, 0, 1, 0, 0}};
    require(repairParticleStrip(reinterpret_cast<uint8_t *>(invalid), 4) == 3,
            "Repeated nonfinite positions were preserved as connectors");
    for (unsigned i = 1; i < 4; ++i)
      require(!std::memcmp(invalid, invalid + i, 24),
              "Nonfinite particle position reached the GPU");
    Vertex entirelyInvalid[] = {{nan, 0, 0, 1, 0, 0}, {0, 0, 0, 1, 0, 1}};
    require(repairParticleStrip(reinterpret_cast<uint8_t *>(entirelyInvalid), 2) == 2,
            "Entirely invalid strip was not neutralized");
    for (auto &v : entirelyInvalid)
      require(v.x == 0 && v.y == 0 && v.z == 0 && !v.color,
              "Entirely invalid strip is not degenerate");
    Vertex zero[4]{};
    require(!repairParticleStrip(reinterpret_cast<uint8_t *>(zero), 4),
            "Empty particle strip changed");
  }

  {
    Draw d;
    d.count = 3;
    d.attributes = {{0, 0, 0, Element::Float4}};
    d.strides[0] = 16;
    d.streams[0] = std::make_shared<Buffer>();
    d.streams[0]->bytes.resize(48);
    validateDrawBuffers(d);
    d.indices = std::make_shared<Buffer>();
    uint16_t indices[] = {1, 2, 3};
    d.indices->bytes.resize(sizeof(indices));
    std::memcpy(d.indices->bytes.data(), indices, sizeof(indices));
    d.baseVertex = -1;
    validateDrawBuffers(d);
    d.baseVertex = 0;
    bool rejected = false;
    try {
      validateDrawBuffers(d);
    } catch (const std::exception &) {
      rejected = true;
    }
    require(rejected, "Out-of-bounds vertex fetch accepted");
    d.baseVertex = -2;
    rejected = false;
    try {
      validateDrawBuffers(d);
    } catch (const std::exception &) {
      rejected = true;
    }
    require(rejected, "Negative base vertex accepted");
    d.strides[0] = 0;
    d.baseVertex = 0;
    d.streams[0]->bytes.resize(16);
    validateDrawBuffers(d);
  }

  {
    Draw d;
    d.primitive = Primitive::TriangleStrip;
    d.count = 550;
    d.indexStart = 5392;
    d.indices = std::make_shared<Buffer>();
    d.indices->bytes.resize(131068);
    auto *lastIndex = d.indices->bytes.data() +
                      (d.indexStart + d.count - 1) * d.indexSize;
    uint16_t lastVertex = 489;
    std::memcpy(lastIndex, &lastVertex, sizeof(lastVertex));
    d.strides[0] = 20;
    d.attributes = {{3, 0, 16, Element::Float2}};
    d.streams[0] = std::make_shared<Buffer>();
    d.streams[0]->bytes.resize(9800);
    bool rejected = false;
    try {
      validateDrawBuffers(d);
    } catch (const VertexFetchOutOfBounds &error) {
      rejected = std::string(error.what()).find("needs 9804 bytes, buffer has 9800") != std::string::npos;
    }
    require(rejected, "Four-byte indexed vertex overrun was not classified");
    --lastVertex;
    std::memcpy(lastIndex, &lastVertex, sizeof(lastVertex));
    validateDrawBuffers(d);
  }

  checkLegacyShaders(nullptr);
  checkMatrixShaders(nullptr);
  fo2CheckMetalFixedShaders(nullptr);
  auto vs = testVS(), ps = testPS();
  for (bool fog : {false, true}) {
    auto literal = testLiteralPS(fog);
    auto entry = metalSource(*literal).find("fo2_fragment (");
    auto opening = metalSource(*literal).find('(', entry);
    auto first = metalSource(*literal).find_first_not_of(" \t\r\n", opening + 1);
    require(entry != std::string::npos && first != std::string::npos &&
                metalSource(*literal)[first] != ',',
            "Literal-only pixel shader has an invalid leading comma");
    require(literal->floats == 0 && literal->ints == 0 && literal->bools == 0,
            "Literal-only shader unexpectedly requires constants");
  }
  require(vs->inputs.size() == 1 && vs->inputs[0][0] == 0,
          "Vertex reflection failed");
  require(ps->floats == 1, "Pixel constant reflection failed");
  float f[1024]{};
  int32_t i[64]{};
  uint32_t b[16]{};
  f[0] = 0.25;
  f[1] = 0.5;
  f[2] = 0.75;
  f[3] = 1;
  auto packed = packConstants(*ps, f, i, b);
  require(packed.size() == 16 && !std::memcmp(packed.data(), f, 16),
          "Constant packing failed");
  bool invalid = false;
  try {
    translateShader(Bytes{0, 1, 2, 3}, true);
  } catch (const std::exception &) {
    invalid = true;
  }
  require(invalid, "Invalid bytecode accepted");
  auto color = translateShader(
      bytecode({0xfffe0200, 0x0200001f, 0x8000000a, 0x900f0000, 0x02000001,
                0x800f0000, 0x90e40000, 0x02000001, 0xc00f0000, 0x80e40000, 0x0000ffff}),
      true, 1);
  require(metalSource(*color).find("input.v0.zyxw") != std::string::npos,
          "BGRA vertex input swizzle missing");
  // Exercise this exact fixture transformation even without a Metal device;
  // otherwise the opaque-output mismatch is discovered only in GPU preflight.
  auto fixtureMetadata=waterLegacyZeroSource(metalSource(*testWaterNormalPS()));
  require(fixtureMetadata.find("float4 fo2legacy [[color(1)]];")!=std::string::npos&&
          fixtureMetadata.find("output.fo2legacy=float4(.5,.5,.5,0);")!=std::string::npos,
          "Water normal fixture does not support the metadata attachment");
  std::puts("[Metal check] CPU water MRT: shared GPU normal fixture accepts zero metadata replay");
  std::puts("[Metal check] CPU: shader parsing, reflection, BGRA, constants "
            "and invalid input passed");
}
int checkMetalShaders(const char *directory, bool gpu) {
  cpuChecks(directory);
  auto car=traceCarFixtureDraw(directory);
  require(parseWaterReflectionGain(nullptr)==1&&parseWaterReflectionGain("1")==1&&parseWaterReflectionGain("4")==4&&
          parseWaterReflectionGain("999")==8&&parseWaterReflectionGain("-2")==1&&parseWaterReflectionGain("nan")==1&&
          parseWaterReflectionGain("inf")==1&&parseWaterReflectionGain("4junk")==1,"Water reflection gain input bounds failed");
  if (car.vs) {
    const auto carSource=traceCarMaterialSource(*car.vs,*car.ps);
    require(carSource.find("discard_fragment")==std::string::npos&&carSource.find("bias(")==std::string::npos,"RT car source requires derivative-free samples");
    std::filesystem::create_directories("work/metal/msl");std::ofstream("work/metal/msl/trace-car-material.metal")<<carSource;
  }
  std::unique_ptr<Renderer> renderer;
  if (gpu) {
    renderer = std::make_unique<Renderer>();
    fo2CheckMetalFixedShaders(renderer.get());
    renderer->validateShader(testLiteralPS());
    renderer->validateShader(testLiteralPS(true));
    checkLegacyShaders(renderer.get());
    checkMatrixShaders(renderer.get());
  }
  unsigned count = 0, failed = 0;
  if (directory) {
    auto output = std::filesystem::path("work/metal/msl");
    std::filesystem::create_directories(output);
    for (auto &file : std::filesystem::directory_iterator(directory)) {
      if (file.path().extension() != ".bin")
        continue;
      try {
        std::ifstream stream(file.path(), std::ios::binary);
        Bytes bytes((std::istreambuf_iterator<char>(stream)), {});
        if (bytes.size() < 4)
          throw std::runtime_error("Truncated shader");
        uint32_t version;
        std::memcpy(&version, bytes.data(), 4);
        if ((version >> 16) != 0xfffe && (version >> 16) != 0xffff)
          throw std::runtime_error("Unknown shader stage");
        auto shader = translateShader(bytes, (version >> 16) == 0xfffe);
        std::ofstream(output / (file.path().stem().string() + ".metal"))
            << metalSource(*shader);
        if (renderer)
          renderer->validateShader(shader);
        if(shader->propDiffuseUV){
          require(shader->traceMatrixPosition&&traceLinearProgram(*shader,true)&&metalSource(*shader).find("oT0.xy = v3.xy;")!=std::string::npos,
                  "Pool prop requires rigid positions and unmodified diffuse coordinates");
          if(shader->propVertexColor)require(metalSource(*shader).find("oD0 = v2;")!=std::string::npos,
                                             "Static prop vertex color changed");
        }
        if(shaderHash(bytes.data(),bytes.size())==0x04cd46f44722a583ull){
          auto skin=translateShader(bytes,true,4);
          require(skin->driverSkin && skin->floats==256 && metalSource(*skin).find("#define v2 (input.v2.zyxw)")!=std::string::npos,"Driver skin shader mismatch");
        }
        if(!shader->vertex){
          struct SurfaceFixture {uint64_t hash;uint32_t cubes;MaterialCue cue;const char* mask;};
          constexpr SurfaceFixture surfaces[]={
            {0xab68ec1bcbff82bfull,10,MaterialCue::CarPaint,"r0.w"},
            {0xb20adcd636eb7f43ull,2,MaterialCue::Window,"t0.a"},
            {0x63b1785cf7f3ea6full,6,MaterialCue::Glass,nullptr},
            {0xd4b64292582e32cdull,2,MaterialCue::MaskedSpecular,"t0.a"},
            {0xa1bf771791afdcf0ull,2,MaterialCue::DiffuseLighting,nullptr},
            {0x07aeaa6f7e326bf5ull,2,MaterialCue::DiffuseLighting,nullptr}};
          for(const auto& expected:surfaces){
            if(shaderHash(bytes.data(),bytes.size())!=expected.hash)continue;
            auto cube=translateShader(bytes,false,0,expected.cubes);
            require(shader->rtSurface==MaterialCue::Unknown && cube->rtSurface==expected.cue,"RT surface program or cube layout mismatch");
            auto variant=std::make_shared<Shader>(*cube);
            setMetalSource(*variant, materialOutputSource(metalSource(*cube),false,cube->rtSurface));
            auto write=metalSource(*variant).substr(metalSource(*variant).rfind("output.fo2material="));
            if(expected.mask)require(write.find(std::string("fo2fx[24]*clamp(")+expected.mask+",")!=std::string::npos,"Authored RT gloss mask missing");
            const auto ssr=classifyMaterial(cube->samplerMask&cube->cubeSamplerMask,true,true,1,1,1,32,cube->rtSurface);
            require(ssr.cue==expected.cue && ssr.reflectivity==(expected.cue==MaterialCue::DiffuseLighting?0.f:.3f),
                    "SSR reflection mask misclassified a captured surface shader");
            if(cube->hash==8836698353132911498ull)
              require(ssr.reflectivity==0,"Skinned driver receives SSR");
            auto hint=rtSurfaceMaterial(expected.cue);
            require((hint.reflectivity==0)==(expected.cue==MaterialCue::DiffuseLighting),"RT lighting cube incorrectly contributes mirror color");
            if(renderer)renderer->validateShader(variant);
          }
          if(shaderHash(bytes.data(),bytes.size())==0xf65220e267055268ull){
            auto pool=translateShader(bytes,false,0,12);
            require(metalSource(*pool).find("t3.rgb = float3(0.0);\n\tr0 = mix(t2, t3, r1);")!=std::string::npos &&
                    metalSource(*shader).find("t3.rgb = float3(0.0);")==std::string::npos,
                    "Pool reflection switch must affect only the verified two-cube shader");
            if(renderer)renderer->validateShader(pool);
            auto water=std::make_shared<Shader>(*shader);setMetalSource(*water, waterNormalSource(metalSource(*shader)));
            if(renderer)renderer->validateShader(water);
          }
          if(shaderHash(bytes.data(),bytes.size())==0xb20adcd636eb7f43ull){
            bool rejected=false;try{waterLegacyWindowSource(metalSource(*shader));}catch(const std::exception&){rejected=true;}
            require(rejected,"Water replacement accepted a 2D environment sampler");
            auto physical=translateShader(bytes,false,0,2);require(physical->physicalWaterFamily,"Physical water program identity");
            require(metalSource(*physical).find("t1.rgb = float3(0.0);\n\tr0.xyz = mix(r0.xyz, t1.xyz, r0.www);")!=std::string::npos &&
                    metalSource(*shader).find("t1.rgb = float3(0.0);")==std::string::npos,
                    "Pool overlay switch must target only the static cube shader");
            if(renderer)renderer->validateShader(physical);
            auto priority=std::make_shared<Shader>(*physical);
            setMetalSource(*priority, waterLegacyWindowSource(metalSource(*physical),true));
            priority->samplerMask|=3u<<14;
            require(metalSource(*priority).find("fragment PoolReceiverOutput")!=std::string::npos &&
                    metalSource(*priority).find("fo2position.z>opaque+slack")!=std::string::npos,
                    "Pool receiver lost its original-depth foreground test");
            if(renderer)renderer->validateShader(priority);
            auto removal=std::make_shared<Shader>(*physical);setMetalSource(*removal, waterLegacyRemovalSource(metalSource(*physical)));
            require(metalSource(*removal).find("fragment float4 fo2_fragment (")!=std::string::npos&&metalSource(*removal).find("max(original-neutral,0.0)*sourceWeight")!=std::string::npos,"Water cube removal lost original shader/alpha evaluation");
            std::ofstream(output/"water-cube-removal.metal")<<metalSource(*removal);
            if(renderer)renderer->validateShader(removal);
            auto replacement=std::make_shared<Shader>(*physical);setMetalSource(*replacement, waterLegacyWindowSource(metalSource(*physical)));
            std::ofstream(output/"water-replacement.metal")<<metalSource(*replacement);
            require(metalSource(*replacement).find("r0.xyz *= 1.0-fo2coverage")!=std::string::npos&&
                    metalSource(*replacement).find("fo2coverage*=clamp(factor,0.0,1.0)")!=std::string::npos&&
                    metalSource(*replacement).find("clamp(a.oC0.a,0.0,1.0)")!=std::string::npos&&
                    metalSource(*replacement).find("a.fo2legacy.w*sourceWeight")!=std::string::npos,"Water replacement lost authored base/fog/source-alpha attenuation");
            rejected=false;try{waterLegacyWindowSource(metalSource(*replacement));}catch(const std::exception&){rejected=true;}
            require(rejected,"Water replacement accepted duplicate metadata attachment");
            if(renderer)renderer->validateShader(replacement);
            setMetalSource(*physical, waterLegacyZeroSource(physicalWaterNormalSource(metalSource(*physical))));
            if(renderer)renderer->validateShader(physical);
          }
          if(shader->terrainSpecularMask){
            auto physical=std::make_shared<Shader>(*shader);setMetalSource(*physical, physicalWaterNormalSource(metalSource(*shader),true));
            if(renderer)renderer->validateShader(physical);
          }
          auto variant=std::make_shared<Shader>(*shader);setMetalSource(*variant, materialOutputSource(metalSource(*shader),shader->terrainSpecularMask));
          if(renderer)renderer->validateShader(variant);
        }
        ++count;
      } catch (const std::exception &e) {
        std::fprintf(stderr, "[Metal check] %s: %s\n",
                     file.path().filename().c_str(), e.what());
        ++failed;
      }
    }
  }
  std::printf("[Metal check] corpus: %u passed, %u failed%s\n", count, failed,
              gpu ? " (GPU compilation)" : " (CPU translation)");
  return failed ? 1 : 0;
}
#endif
static std::shared_ptr<Image> image(unsigned w = 16, unsigned h = 16,
                                    bool depth = false) {
  auto p = std::make_shared<Image>();
  p->width = w;
  p->height = h;
  p->depth = depth;
  if (!depth)
    p->rgba = {Bytes(w * h * 4, 0)};
  return p;
}
static void nearPixel(const Bytes &pixels, unsigned x, unsigned y,
                      std::array<int, 4> expected, const char *text) {
  for (unsigned c = 0; c < 4; ++c)
    if (std::abs(int(pixels[(y * 16 + x) * 4 + c]) - expected[c]) > 2)
      throw std::runtime_error(std::string(text) + " channel " +
                               std::to_string(c) + " got " +
                               std::to_string(pixels[(y * 16 + x) * 4 + c]));
}
#ifndef FO2_NATIVE_ONLY
static std::shared_ptr<Shader> sourceShader(std::string source,const char* entry,bool vertex=false){
  auto s=std::make_shared<Shader>();setMetalSource(*s, std::move(source));s->entry=entry;s->vertex=vertex;
  return s;
}
static void checkTerrain(Renderer& renderer){
  auto bytes=loadShaderFixture(0x40e19e2958b0afb1ull,60);
  if(bytes.empty())return;
  Draw d;d.color=image();d.materialTarget=image();d.count=3;
  d.raster.viewport[2]=d.raster.viewport[3]=16;d.raster.depthOn=d.raster.depthWrite=false;
  d.vs=sourceShader(R"MSL(#include <metal_stdlib>
using namespace metal;
struct TerrainTestOut{float4 position [[position]];float4 t0 [[user(texcoord0)]];float4 t1 [[user(texcoord1)]];float4 v0 [[user(color0)]];};
vertex TerrainTestOut terrainTestVS(uint i [[vertex_id]]){
return {float4(i==1?3.0:-1.0,i==2?3.0:-1.0,0,1),float4(.5),float4(.5),float4(.2)};}
)MSL","terrainTestVS",true);
  auto original=translateShader(bytes,false);
  auto variant=sourceShader(materialOutputSource(metalSource(*original),true),"fo2_fragment");
  variant->samplerMask=original->samplerMask;
  d.textures[0]=image(1,1);d.textures[1]=image(1,1);
  d.effects[24]=terrainSpecularMaterial().reflectivity;d.effects[25]=terrainSpecularMaterial().roughness;
  d.effects[26]=float(unsigned(MaterialCue::TerrainSpecular))/255;
  auto mask=d.materialTarget;float zero[4]{};
  for(auto alpha: {std::array<uint8_t,2>{0,255},{255,0},{128,128},{255,255}}){
    d.textures[0]->rgba[0]={128,64,32,alpha[0]};++d.textures[0]->version;
    d.textures[1]->rgba[0]={255,128,255,alpha[1]};++d.textures[1]->version;
    d.materialTarget.reset();d.ps=original;renderer.clear(d.color,{},1,zero,1,0);renderer.draw(d);
    auto color=renderer.read(d.color);
    d.materialTarget=mask;d.ps=variant;renderer.clear(d.color,{},1,zero,1,0);renderer.clear(mask,{},1,zero,1,0);renderer.draw(d);
    require(renderer.read(d.color)==color,"Terrain MRT changed original color/alpha");
    float coverage=float(alpha[0])*alpha[1]/(255.f*255.f);
    nearPixel(renderer.read(mask),8,8,{int(std::lround(.04f*coverage*255)),
      int(std::lround((.9f+(terrainSpecularMaterial().roughness-.9f)*coverage)*255)),4,int(std::lround(coverage*255))},"Terrain authored alpha-product mask");
  }
  d.effects[0]=1;d.effects[1]=5;d.effects[2]=1;
  renderer.clear(mask,{},1,zero,1,0);renderer.draw(d);
  nearPixel(renderer.read(mask),8,8,{0,0,0,0},"Terrain alpha-discard must not write material mask");
  std::puts("[Metal check] terrain: dry/partial/wet alpha product, roughness, original color and alpha-discard preservation passed");
}
static void checkRoughReflections(Renderer& renderer,const Draw& fixture){
  Draw d=fixture;d.color=image();d.depth.reset();d.debugProjection={};d.raster.depthOn=false;
  d.ps=sourceShader(std::string(debugViewSource)+ssrSource+R"MSL(
fragment float4 roughFilterTestPS(float4 p [[position]],texture2d<float> scene [[texture(0)]],
 depth2d<float,access::read> depth [[texture(1)]],constant float4* c [[buffer(0)]]){
return float4(ssrRoughRadiance(scene,depth,p.xy/16.0,c[1].x,c),1);}
)MSL","roughFilterTestPS");d.ps->samplerMask=3;
  auto scene=image(),depth=image(16,16,true);d.textures[0]=scene;d.textures[1]=depth;
  for(unsigned i=0;i<256;++i)scene->rgba[0][i*4+3]=255;
  for(unsigned i=0;i<3;++i)scene->rgba[0][(8*16+8)*4+i]=255;
  float c[8]={1,1,1.01f,-.1f,0,0,0,0};float zero[4]{};
  auto render=[&](float rough){c[4]=rough;d.psConstants.resize(sizeof c);std::memcpy(d.psConstants.data(),c,sizeof c);
    renderer.clear(d.color,{},1,zero,1,0);renderer.draw(d);return renderer.read(d.color);};
  renderer.clear({},depth,2,zero,.5f,0);
  nearPixel(render(0),8,8,{255,255,255,255},"Smooth SSR radiance changed");
  nearPixel(render(.5f),8,8,{85,85,85,255},"Rough SSR radiance not filtered");
  renderer.clear({},depth,2,zero,.8f,0);
  uint32_t center[4]={8,8,1,1};renderer.clear(d.color,depth,2,zero,.5f,0,center);
  nearPixel(render(.5f),8,8,{255,255,255,255},"Rough SSR filter crossed a depth discontinuity");
  std::puts("[Metal check] rough SSR: sharp/rough radiance and depth-edge rejection passed");
}
static void checkPhysicalPuddleMask(Renderer& renderer){
  for(bool terrain:{false,true}){
  auto program=terrain ? loadShaderFixture(0x40e19e2958b0afb1ull,60) : loadShaderFixture(0xb20adcd636eb7f43ull,128);
  if(program.empty())continue;
  auto original=translateShader(program,false,0,terrain?0:2);require(original->physicalWaterFamily==(terrain?2:1),"Physical puddle pixel program identity");
  auto normal=std::make_shared<Shader>(*original);setMetalSource(*normal, physicalWaterNormalSource(metalSource(*original),terrain));
  Draw d;d.color=image();d.count=3;d.raster.depthOn=d.raster.depthWrite=false;d.raster.viewport[2]=d.raster.viewport[3]=16;
  d.vs=sourceShader(R"MSL(#include <metal_stdlib>
using namespace metal;
struct PuddleOut{float4 position [[position]];float4 uv [[user(texcoord0)]];float4 reflection [[user(texcoord1)]];float4 diffuse [[user(color0)]];float4 specular [[user(color1)]];};
vertex PuddleOut puddleVS(uint i [[vertex_id]]){return {float4(i==1?3.0:-1.0,i==2?3.0:-1.0,0,1),float4(.5),float4(1,0,0,1),float4(1),float4(.1)};}
)MSL","puddleVS",true);
  d.textures[0]=image(1,1);d.textures[1]=image(1,1);d.textures[1]->faces=terrain?1:6;d.textures[1]->rgba.assign(terrain?1:6,Bytes{128,128,128,255});
  d.effects[48]=0;d.effects[49]=1;d.effects[50]=0;float zero[4]{};
  for(uint8_t alpha:{uint8_t(0),uint8_t(128),uint8_t(255)}){
    d.textures[0]->rgba[0]={128,128,128,alpha};++d.textures[0]->version;
    d.ps=original;renderer.clear(d.color,{},1,zero,1,0);renderer.draw(d);auto colorBefore=renderer.read(d.color);
    d.ps=normal;renderer.clear(d.color,{},1,zero,1,0);renderer.draw(d);
    nearPixel(renderer.read(d.color),8,8,alpha?std::array<int,4>{128,255,128,int(alpha)}:std::array<int,4>{0,0,0,0},"Physical puddle normal/authored-alpha mask");
    if(!terrain){
      auto replacement=std::make_shared<Shader>(*original);setMetalSource(*replacement, waterLegacyWindowSource(metalSource(*original)));
      d.ps=replacement;d.materialTarget=image();renderer.clear(d.materialTarget,{},1,zero,1,0);
      renderer.clear(d.color,{},1,zero,1,0);renderer.draw(d);
      // Base is 1.0; the old cube is 128/255. Removing just the cube
      // retains base*(1-alpha), not the unattenuated base.
      int encoded=int(std::lround((128.0/255*alpha/255*.5+.5)*255));
      nearPixel(renderer.read(d.materialTarget),8,8,alpha?std::array<int,4>{encoded,encoded,encoded,int(alpha)}:std::array<int,4>{0,0,0,0},"Water authored environment delta/coverage");
      if(alpha==128){
        // Independent oracle: original shader blended over a colored background
        // versus the SAME shader with a black cube (identical cube alpha).
        // This removes only the authored environment RGB, retaining destination,
        // diffuse/direct light, output alpha and the original alpha test.
        auto savedRaster=d.raster;auto savedEffects=d.effects;auto metadata=d.materialTarget;
        d.textures[0]->rgba[0][3]=64;++d.textures[0]->version;
        d.effects[0]=1;d.effects[1]=5;d.effects[2]=64.f/255;
        d.ps=original;d.materialTarget.reset();d.raster.blendOn=true;d.raster.src=Blend::SrcAlpha;d.raster.dst=Blend::InvSrcAlpha;
        require(waterLegacyBlend(d.raster,false)==WaterLegacyBlend::StraightAlpha,"Real puddle blend was rejected");
        float background[]={.25f,.5f,.75f,1};renderer.clear(d.color,{},1,background,1,0);renderer.draw(d);auto blended=renderer.read(d.color);
        d.textures[1]->rgba.assign(6,Bytes{0,0,0,255});++d.textures[1]->version;
        renderer.clear(d.color,{},1,background,1,0);renderer.draw(d);auto neutral=renderer.read(d.color);
        d.textures[1]->rgba.assign(6,Bytes{128,128,128,255});++d.textures[1]->version;
        auto removal=std::make_shared<Shader>(*original);setMetalSource(*removal, waterLegacyRemovalSource(metalSource(*original)));
        d.ps=original;renderer.clear(d.color,{},1,background,1,0);renderer.draw(d);
        d.ps=removal;d.effects[59]=1;d.raster.src=d.raster.dst=Blend::One;d.raster.blend=BlendOp::ReverseSubtract;d.raster.colorMask=7;
        renderer.draw(d);auto removed=renderer.read(d.color);
        for(size_t i=0;i<removed.size();++i)require(std::abs(int(removed[i])-int(neutral[i]))<=2,"Native water cube removal disagrees with black-cube oracle/changed alpha");
        d.raster=savedRaster;d.raster.blendOn=false;d.ps=replacement;d.materialTarget=metadata;d.effects[59]=1;
        renderer.clear(d.materialTarget,{},1,zero,1,0);renderer.clear(d.color,{},1,zero,1,0);renderer.draw(d);auto packed=renderer.read(metadata);
        size_t pixel=(8*16+8)*4;
        for(unsigned channel=0;channel<3;++channel)
          require(std::abs((int(packed[pixel+channel])*2-255)-(int(blended[pixel+channel])-int(neutral[pixel+channel])))<=3,"Straight-alpha water delta disagrees with original blended shader/black-cube oracle");
        require(std::abs(int(packed[pixel+3])-32)<=2,"Straight-alpha replacement coefficient missed original output alpha");
        d.effects[2]=192.f/255;renderer.clear(metadata,{},1,zero,1,0);renderer.clear(d.color,{},1,zero,1,0);renderer.draw(d);
        nearPixel(renderer.read(metadata),8,8,{0,0,0,0},"Water metadata ignored failing original alpha test");
        nearPixel(renderer.read(d.color),8,8,{0,0,0,0},"Rejected water fragment wrote a private normal");
        d.effects=savedEffects;d.raster=savedRaster;d.textures[0]->rgba[0][3]=128;++d.textures[0]->version;
      }
      if(alpha==255){
        Draw pool=d;pool.ps=std::make_shared<Shader>(*original);
        setMetalSource(*pool.ps, waterLegacyWindowSource(metalSource(*original),true));
        pool.ps->samplerMask|=3u<<14;
        pool.depth=image(16,16,true);pool.textures[15]=image(16,16,true);
        const float poolProjection[]={1,1,1.0005f,-.5f};
        pool.psConstants.resize(sizeof poolProjection);
        std::memcpy(pool.psConstants.data(),poolProjection,sizeof poolProjection);
        pool.raster.depthOn=pool.raster.depthWrite=true;pool.raster.depthCompare=Compare::LessEqual;
        pool.raster.viewport[4]=.75f;
        Draw wave=pool;wave.ps=std::make_shared<Shader>(*normal);
        setMetalSource(*wave.ps, waterLegacyZeroSource(metalSource(*normal)));
        wave.raster.viewport[4]-=3*0x1p-24f;
        renderer.clear({},pool.textures[15],2,zero,1,0);
        for(bool poolFirst:{false,true}){
          renderer.clear(pool.materialTarget,pool.depth,3,zero,1,0);
          renderer.draw(poolFirst?pool:wave);renderer.draw(poolFirst?wave:pool);
          nearPixel(renderer.read(pool.materialTarget),8,8,{encoded,encoded,encoded,255},
                    "Pool reflection metadata flickered with coplanar draw order");
        }
        renderer.clear(pool.materialTarget,pool.depth,3,zero,1,0);
        renderer.clear({},pool.textures[15],2,zero,.75f-2*0x1p-24f,0);
        renderer.draw(pool);
        nearPixel(renderer.read(pool.materialTarget),8,8,{0,0,0,0},"Pool priority crossed a foreground surface");
        pool.textures[14]=image();float windowCue[]={0,0,float(MaterialCue::Window)/255.f,1};
        renderer.clear(pool.textures[14],{},1,windowCue,1,0);
        renderer.clear(pool.materialTarget,pool.depth,3,zero,1,0);
        renderer.clear({},pool.textures[15],2,zero,.75f-8e-6f,0);renderer.draw(pool);
        nearPixel(renderer.read(pool.materialTarget),8,8,{encoded,encoded,encoded,255},"Nearly coplanar pool overlay split into bands");
        renderer.clear(pool.materialTarget,pool.depth,3,zero,1,0);
        renderer.clear({},pool.textures[15],2,zero,.74f,0);renderer.draw(pool);
        nearPixel(renderer.read(pool.materialTarget),8,8,{0,0,0,0},"Pool depth tolerance crossed a separate surface");
        d.effects[3]=1;d.effects[4]=3;d.effects[5]=0;d.effects[6]=2;d.effects[8]=d.effects[9]=d.effects[10]=.2f;
        renderer.draw(d);nearPixel(renderer.read(d.materialTarget),8,8,{160,160,160,128},"Water replacement lost fog attenuation/direct light");d.effects[3]=0;
      }
      auto reset=std::make_shared<Shader>(*normal);setMetalSource(*reset, waterLegacyZeroSource(metalSource(*normal)));
      if(alpha){d.ps=reset;renderer.draw(d);nearPixel(renderer.read(d.materialTarget),8,8,{128,128,128,0},"Unsupported water did not invalidate old metadata");}
      d.materialTarget.reset();
    }
    d.ps=original;renderer.clear(d.color,{},1,zero,1,0);renderer.draw(d);
    require(renderer.read(d.color)==colorBefore,"Private puddle mask changed original shader output");
  }
  }
  std::puts("[Metal check] physical puddle: verified static window/terrain programs, dry/partial/wet authored alpha, view normal and original-color preservation passed");
}
static void checkHybridWaterComposite(Renderer& renderer,const Draw& fixture){
  Draw d=fixture;d.color=image();d.depth.reset();d.debugProjection={};d.raster.depthOn=d.raster.depthWrite=false;
  d.ps=sourceShader(std::string(debugViewSource)+ssrSource,"ssrCompositePS");d.ps->samplerMask=32767;
  auto base=image(),scene=image(),materials=image(),normals=image(),ssr=image(8,8),rt=image(4,4);
  auto opaque=image(16,16,true),water=image(16,16,true),legacy=image(),authored=image();
  auto solid=[](const std::shared_ptr<Image>& image,std::array<uint8_t,4> rgba){
    for(size_t i=0;i<image->rgba[0].size();i+=4)std::copy(rgba.begin(),rgba.end(),image->rgba[0].begin()+i);++image->version;};
  solid(base,{0,0,255,255});solid(scene,{0,0,255,255});solid(normals,{128,128,255,255});
  solid(ssr,{0,255,0,128});solid(rt,{255,0,0,128});
  d.textures[0]=base;d.textures[1]=scene;d.textures[2]=ssr;d.textures[3]=materials;d.textures[4]=normals;
  d.textures[5]=scene;d.textures[6]=opaque;d.textures[7]=water;d.textures[8]=rt;d.textures[9]=legacy;d.textures[10]=authored;
  float c[16]={1,1,1.01f,-.1f,0,0,0,0,8,8,0,1,1,.04f,.1f,3};float zero[4]{};
  renderer.clear({},opaque,2,zero,.8f,0);renderer.clear({},water,2,zero,.5f,0);
  auto render=[&]{d.psConstants.resize(sizeof c);std::memcpy(d.psConstants.data(),c,sizeof c);renderer.draw(d);return renderer.read(d.color);};
  auto primary=image(4,4),surface=image(4,4);
  d.textures[11]=primary;d.textures[12]=surface;
  solid(primary,{0,255,0,255});solid(surface,{128,128,255,121});
  c[12]=0;c[4]=4;
  // The triangle's unlit material is green while a later game draw has
  // covered it entirely in blue (e.g. a decal or opaque particle).
  nearPixel(render(),8,8,{0,0,255,255},"Dry RT overwrote a camera-visible decal");
  solid(scene,{255,255,224,255});solid(base,{255,255,224,255});
  nearPixel(render(),8,8,{255,255,224,255},"Dry RT covered turbine glow");
  solid(scene,{0,255,0,255});solid(base,{0,255,0,255});
  nearPixel(render(),8,8,{128,127,0,255},"Visible dry surface lost its ray-traced reflection");
  solid(materials,{14,60,uint8_t(MaterialCue::CarPaint),255});
  auto px=materials->rgba[0].begin()+(8*16+8)*4;
  px[0]=0;px[3]=0;++materials->version;
  nearPixel(render(),8,8,{0,255,0,255},"Neighboring paint reflection leaked across zero gloss mask");
  px[0]=7;px[3]=128;++materials->version;
  nearPixel(render(),8,8,{64,191,0,255},"Half-covered gloss mask lost its per-pixel strength");
  px[2]=uint8_t(MaterialCue::Window);++materials->version;
  nearPixel(render(),8,8,{0,255,0,255},"Different receiver borrowed neighboring paint reflection");
  solid(materials,{0,0,0,0});
  solid(scene,{0,128,128,255});solid(base,{0,128,128,255});
  nearPixel(render(),8,8,{64,64,128,255},"Dry RT lost partial particle coverage");
  solid(scene,{0,0,255,255});solid(base,{0,0,255,255});
  solid(surface,{128,128,255,60});
  nearPixel(render(),8,8,{128,127,0,255},"Nearer ray-only surface incorrectly used background shading");
  solid(surface,{128,128,255,121});
  solid(base,{255,255,255,255});
  nearPixel(render(),8,8,{255,255,255,255},"Dry RT composite overwrote HUD");
  solid(base,{0,0,255,255});solid(surface,{128,128,255,0});
  nearPixel(render(),8,8,{0,0,255,255},"Dry RT camera miss overwrote the native scene");
  c[4]=0;c[12]=1;
  nearPixel(render(),8,8,{0,128,127,255},"Disabled water RT changed SSR");
  c[4]=1;nearPixel(render(),8,8,{128,0,127,255},"Water RT did not replace valid water radiance");
  c[5]=4;solid(rt,{255,0,0,16});nearPixel(render(),8,8,{64,0,191,255},"Water diagnostic gain did not reveal a weak RT reflection");
  c[5]=1;nearPixel(render(),8,8,{16,0,239,255},"Unit water gain changed original reflection strength");
  c[5]=4;solid(rt,{255,0,0,128});nearPixel(render(),8,8,{255,0,0,255},"Water reflection gain did not clamp safely");
  c[5]=0;
  solid(rt,{255,0,0,0});nearPixel(render(),8,8,{0,128,127,255},"Water RT miss lost SSR fallback");
  c[5]=4;solid(rt,{255,0,0,128});solid(base,{255,255,0,255});nearPixel(render(),8,8,{255,255,0,255},"Water RT overwrote HUD");
  solid(base,{0,0,255,255});solid(normals,{128,128,255,0});nearPixel(render(),8,8,{0,0,255,255},"Water RT leaked onto nonwater");
  // Original authored color = retained base/direct light + old environment.
  // Replace only the environment contribution, without a second Fresnel blend.
  c[5]=1;solid(normals,{128,128,255,255});solid(base,{128,128,128,255});solid(scene,{128,128,128,255});
  solid(authored,{128,128,128,255});solid(legacy,{160,160,160,128});solid(rt,{255,0,0,128});
  nearPixel(render(),8,8,{191,63,63,255},"Authored water environment was not replaced exactly once");
  solid(rt,{255,0,0,0});solid(ssr,{0,255,0,0});nearPixel(render(),8,8,{128,128,128,255},"Replacement removed original environment on an RT miss");
  solid(rt,{255,0,0,128});solid(base,{255,255,0,255});nearPixel(render(),8,8,{255,255,0,255},"Replacement overwrote a HUD overlay");
  solid(base,{128,128,128,255});solid(authored,{0,0,0,255});
  nearPixel(render(),8,8,{128,128,128,255},"Rejected replacement retained a dark Fresnel overlay");
  c[4]=2;
  nearPixel(render(),8,8,{255,128,128,255},"Clean water lost its lit base or attenuated authored reflection twice");
  solid(base,{255,255,0,255});
  nearPixel(render(),8,8,{255,255,0,255},"Clean puddle reflection leaked onto HUD");
  solid(base,{128,128,128,255});c[4]=1;
  // A partially accepted replacement must retain original water for the
  // rejected fraction, independent of the diagnostic Fresnel overlay gain.
  // One dry white neighbor on the wet edge; RT and SSR both miss here.
  c[4]=3;solid(rt,{0,0,0,0});solid(ssr,{0,0,0,0});
  size_t dry=(8*16+9)*4;normals->rgba[0][dry+3]=0;++normals->version;
  std::fill_n(scene->rgba[0].begin()+dry,3,255);++scene->version;
  nearPixel(render(),8,8,{144,144,144,255},"Pool shoreline lost wet-side filtering on RT miss");
  nearPixel(render(),9,8,{128,128,128,255},"Pool shoreline filtered dry pixel");
  // Same dark blue as the landing-camera F6. Exercise slot 13 through
  // the actual RGBA8 compositor, including its wet and HUD gates.
  {
    c[4]=6;solid(normals,{128,128,255,255});
    solid(base,{19,103,148,255});solid(scene,{19,103,148,255});
    auto withoutTile=render();auto tile=image(4,4);
    solid(tile,{8,28,44,24});d.textures[13]=tile;
    auto withTile=render();
    nearPixel(withTile,8,8,{18,96,139,255},"Pool tile reflection lost in final 8-bit frame");
    require(int(withoutTile[(8*16+8)*4+2])-int(withTile[(8*16+8)*4+2])>=7,"Pool tile driver contrast lost");
    solid(base,{255,255,0,255});nearPixel(render(),8,8,{255,255,0,255},"Pool tile reflection overwrote HUD");
    solid(base,{19,103,148,255});solid(tile,{8,28,44,0});
    require(render()==withoutTile,"Tile ray miss changed the pool");
    d.textures[13].reset();
    auto shift=image(4,4);solid(shift,{32,0,0,255});d.textures[14]=shift;
    auto stripe=scene->rgba[0].begin()+(8*16+10)*4;
    stripe[0]=200;stripe[1]=30;stripe[2]=15;++scene->version;
    // +32/255 UV requests two texels; bounded reconstruction moves 1.57.
    nearPixel(render(),8,8,{117,63,76,255},"Pool refraction did not sample displaced pre-HUD scene");
    solid(base,{255,255,0,255});nearPixel(render(),8,8,{255,255,0,255},"Refraction moved HUD");
    solid(base,{19,103,148,255});normals->rgba[0][(8*16+10)*4+3]=0;++normals->version;
    nearPixel(render(),8,8,{19,103,148,255},"Pool refraction pulled in dry foreground");
    d.textures[14].reset();solid(normals,{128,128,255,255});c[4]=0;
    solid(materials,{10,16,uint8_t(MaterialCue::Window),255});
    d.effects[48]=-.7071f;d.effects[49]=0;d.effects[50]=.7071f;d.effects[58]=1;
    auto neighbor=scene->rgba[0].begin()+(8*16+9)*4;
    neighbor[0]=200;neighbor[1]=30;neighbor[2]=15;++scene->version;
    auto waiting=render();require(waiting[(8*16+8)*4]>60,"Pool lost current-camera refraction while RT was waiting");
    solid(materials,{10,16,uint8_t(MaterialCue::DiffuseLighting),255});
    nearPixel(render(),8,8,{19,103,148,255},"Missing RT ray displaced foreground material");
    d.effects[58]=0;solid(materials,{0,0,0,0});solid(base,{128,128,128,255});
  }
  solid(normals,{128,128,255,255});solid(scene,{128,128,128,255});solid(rt,{255,0,0,128});c[4]=1;
  solid(authored,{96,96,96,255});
  auto partial=render();c[5]=8;auto amplified=render();
  require(partial==amplified,"Partial authored replacement retained Fresnel overlay gain");
  nearPixel(partial,8,8,{180,74,74,255},"Partial replacement darkened untouched water twice");
  c[5]=1;
  solid(authored,{128,128,128,255});solid(normals,{128,128,255,0});
  nearPixel(render(),8,8,{128,128,128,255},"Replacement leaked onto nonwater");
  solid(ssr,{0,255,0,0});solid(rt,{255,0,0,0});
  solid(base,{128,128,128,83});solid(normals,{128,128,255,0});
  nearPixel(render(),8,8,{128,128,128,83},"Empty reflections changed the base color or alpha");
  d.ps=sourceShader(reflectionWeightSource(std::string(debugViewSource)+ssrSource,1),"ssrCompositeWeightsPS");
  d.ps->samplerMask=32767;
  nearPixel(render(),8,8,{255,0,0,0},"Empty reflections hid the overlay inspection mask");
  solid(normals,{128,128,255,255});
  nearPixel(render(),8,8,{255,0,0,255},"Empty reflections hid the water inspection mask");
  solid(ssr,{0,255,0,128});solid(rt,{255,0,0,128});
  for(unsigned mode=0;mode<2;++mode){
    d.ps=sourceShader(reflectionWeightSource(std::string(debugViewSource)+ssrSource,mode),"ssrCompositeWeightsPS");d.ps->samplerMask=32767;
    solid(authored,{128,128,128,255});solid(base,{128,128,128,255});
    nearPixel(render(),8,8,mode?std::array<int,4>{255,255,0,255}:std::array<int,4>{128,255,128,255},"Reflection inspection weights disagree with compositor");
    solid(authored,{0,0,0,255});
    nearPixel(render(),8,8,mode?std::array<int,4>{255,0,0,255}:std::array<int,4>{128,255,128,0},"Reflection inspection lost color agreement gate");
    if(mode){solid(base,{255,255,0,255});nearPixel(render(),8,8,{0,0,0,255},"Reflection inspection lost HUD gate");}
  }
  d.color=image(4,4);d.raster.viewport[2]=d.raster.viewport[3]=4;
  d.ps=sourceShader(std::string(debugViewSource)+ssrSource,"reflectionCopyPS");d.ps->samplerMask=1;d.textures[0]=rt;
  renderer.draw(d);auto copied=renderer.read(d.color);
  for(size_t i=0;i<copied.size();i+=4)require(copied[i]==255&&copied[i+1]==0&&copied[i+2]==0&&copied[i+3]==128,"RT reflection inspection conversion changed radiance/confidence");
  std::puts("[Metal check] hybrid water composite: on/off, SSR fallback, HUD and nonwater preservation passed");
}
static void checkReflectionResolve(Renderer& renderer,const Draw& fixture){
  Draw d=fixture;d.color=image();d.depth.reset();d.debugProjection={};d.raster.depthOn=d.raster.depthWrite=false;
  d.ps=sourceShader(std::string(debugViewSource)+ssrSource+R"MSL(
fragment float4 resolveTestPS(float4 p [[position]],texture2d<float> hits [[texture(0)]],
 texture2d<float> materials [[texture(1)]],texture2d<float> normals [[texture(2)]],
 depth2d<float,access::read> depth [[texture(3)]],depth2d<float,access::read> water [[texture(4)]],
 constant float4* c [[buffer(0)]]){
 if(c[1].x>.5)return float4(float3(water.read(uint2(p.xy))),1);
 return ssrResolve(uint2(p.xy),hits,materials,normals,depth,water,c,c[1].y>.5);}
)MSL","resolveTestPS");d.ps->samplerMask=31;
  auto hits=image(8,8),materials=image(),normals=image(),depth=image(16,16,true),water=image(16,16,true);
  d.textures[0]=hits;d.textures[1]=materials;d.textures[2]=normals;d.textures[3]=depth;d.textures[4]=water;
  float c[16]={1,1,1.01f,-.1f,0,0,0,0,8,8,0,0,1,.02f,.1f,3};
  d.psConstants.resize(sizeof c);std::memcpy(d.psConstants.data(),c,sizeof c);
  float zero[4]{};renderer.clear({},depth,2,zero,.8f,0);renderer.clear({},water,2,zero,.5f,0);
  for(unsigned i=0;i<256;++i){auto& n=normals->rgba[0];n[i*4]=n[i*4+1]=128;n[i*4+2]=n[i*4+3]=255;}
  auto fillHits=[&](bool sparse){std::fill(hits->rgba[0].begin(),hits->rgba[0].end(),0);
    for(unsigned i=0;i<64;++i)if(!sparse||i==4*8+4){hits->rgba[0][i*4]=255;hits->rgba[0][i*4+3]=128;}++hits->version;};
  auto render=[&](){renderer.clear(d.color,{},1,zero,1,0);renderer.draw(d);return renderer.read(d.color);};
  fillHits(false);nearPixel(render(),8,8,{255,0,0,128},"SSR resolve changed uniform radiance/confidence");
  fillHits(true);nearPixel(render(),8,8,{255,0,0,72},"SSR hit/miss boundary darkened radiance");
  fillHits(false);auto index=(4*8+4)*4;hits->rgba[0][index]=0;hits->rgba[0][index+2]=255;++hits->version;
  normals->rgba[0][(9*16+9)*4+3]=0;++normals->version;
  nearPixel(render(),8,8,{255,0,0,128},"SSR resolve leaked a nonwater neighbor onto water");
  c[5]=1;std::memcpy(d.psConstants.data(),c,sizeof c);
  nearPixel(render(),8,8,{255,0,0,56},"RT shoreline must fade a partial footprint without losing hit color");
  c[5]=0;std::memcpy(d.psConstants.data(),c,sizeof c);
  normals->rgba[0][(9*16+9)*4+3]=255;++normals->version;
  // Rectangular clears use a draw and require a color attachment, even when
  // its write mask is zero. Verify the setup before testing depth rejection.
  uint32_t rect[4]={9,9,1,1};renderer.clear(d.color,water,2,zero,.2f,0,rect);
  c[4]=1;std::memcpy(d.psConstants.data(),c,sizeof c);
  auto depthProbe=render();
  nearPixel(depthProbe,9,9,{51,51,51,255},"SSR resolve fixture did not create the depth step");
  nearPixel(depthProbe,8,8,{128,128,128,255},"SSR resolve fixture changed depth outside its rectangle");
  c[4]=0;std::memcpy(d.psConstants.data(),c,sizeof c);
  nearPixel(render(),8,8,{255,0,0,128},"SSR resolve crossed a receiver depth step");
  renderer.clear({},water,2,zero,.5f,0);
  normals->rgba[0][(9*16+9)*4]=255;normals->rgba[0][(9*16+9)*4+2]=128;++normals->version;
  nearPixel(render(),8,8,{255,0,0,128},"SSR resolve crossed a water-normal discontinuity");
  std::fill(hits->rgba[0].begin(),hits->rgba[0].end(),0);++hits->version;
  nearPixel(render(),8,8,{0,0,0,0},"SSR resolve invented a hit in an empty neighborhood");
  c[12]=0;c[11]=1;std::memcpy(d.psConstants.data(),c,sizeof c);
  for(unsigned i=0;i<256;++i){materials->rgba[0][i*4]=128;materials->rgba[0][i*4+2]=1;materials->rgba[0][i*4+3]=255;}
  materials->rgba[0][(9*16+9)*4+2]=2;++materials->version;
  fillHits(false);hits->rgba[0][index]=0;hits->rgba[0][index+2]=255;++hits->version;
  nearPixel(render(),8,8,{255,0,0,128},"SSR resolve leaked across opaque material classes");
  materials->rgba[0][(8*16+8)*4]=0;++materials->version;
  nearPixel(render(),8,8,{0,0,0,0},"SSR resolve applied reflection to an unclassified receiver");
  std::puts("[Metal check] SSR resolve: confidence-weighted radiance, water/depth/normal/material boundaries and empty neighborhoods passed");
}
static void checkSSR(Renderer& renderer,const Draw& fixture,bool materials=false,bool water=false,bool lateScene=false){
  Draw d=fixture;d.color=image();d.depth=image(16,16,true);d.count=6;
  d.captureMaterial=true;d.streams[0]=std::make_shared<Buffer>();d.debugProjection={{1,1,1.01f,-.1f},true};
  d.raster.depthOn=d.raster.depthWrite=true;d.raster.cull=CullMode::None;
  renderer.setDebugCapture(false);renderer.setDebugCapture(true,true,materials);
  float black[4]={0,0,0,1};renderer.clear(d.color,d.depth,3,black,1,0);
  auto quad=[&](const std::array<std::array<float,3>,6>& points,std::array<float,4> color,MaterialHint material=MaterialHint{}){
    d.material=material;
    float vertices[24];
    for(unsigned i=0;i<6;++i){float distance=-points[i][2];vertices[i*4]=points[i][0];
      vertices[i*4+1]=points[i][1];vertices[i*4+2]=1.01f*distance-.1f;vertices[i*4+3]=distance;}
    d.streams[0]->bytes.resize(sizeof vertices);std::memcpy(d.streams[0]->bytes.data(),vertices,sizeof vertices);++d.streams[0]->version;
    float f[1024]{};std::copy(color.begin(),color.end(),f);int32_t ints[64]{};uint32_t bools[16]{};
    d.psConstants=packConstants(*d.ps,f,ints,bools);renderer.draw(d);
  };
  quad({{{-8,-1,-1.1f},{8,-1,-1.1f},{-8,-1,-8},{8,-1,-1.1f},{8,-1,-8},{-8,-1,-8}}},{.1f,.2f,.3f,1},water?MaterialHint{}:classifyMaterial(0,false,true,.5f,.5f,.5f,30));
  quad({{{-8,-1,-5},{8,-1,-5},{-8,4,-5},{8,-1,-5},{8,4,-5},{-8,4,-5}}},{1,0,0,1});
  if(materials){
    quad({{{-8,-.9f,-1.1f},{0,-.9f,-1.1f},{-8,-.9f,-8},{0,-.9f,-1.1f},{0,-.9f,-8},{-8,-.9f,-8}}},{.1f,.2f,.3f,1});
    d.effects[0]=1;d.effects[1]=5;d.effects[2]=.5f;
    quad({{{0,-.9f,-1.1f},{8,-.9f,-1.1f},{0,-.9f,-8},{8,-.9f,-1.1f},{8,-.9f,-8},{0,-.9f,-8}}},{.1f,.2f,.3f,0});
  }
  if(water){
    auto colorPS=std::make_shared<Shader>(*d.ps);colorPS->waterVariant=testWaterNormalPS();d.ps=colorPS;
    d.effects[0]=0;d.waterBasisValid=true;d.waterBasis={1,0,0,0,1,0,0,0,1};
    d.raster.depthWrite=false;d.raster.blendOn=true;d.raster.src=Blend::One;d.raster.dst=Blend::InvSrcAlpha;
    quad({{{-8,-.95f,-1.1f},{8,-.95f,-1.1f},{-8,-.95f,-8},{8,-.95f,-1.1f},{8,-.95f,-8},{-8,-.95f,-8}}},{0,.1f,.2f,.5f},worldWaterMaterial());
  }
  if(lateScene){
    // Simulate lighting/color work after the early water pass. It changes the
    // background substantially but does not belong to the HUD.
    auto processed=image();processed->rgba[0]=renderer.read(d.color);
    for(size_t i=0;i<processed->rgba[0].size();i+=4)for(unsigned k=0;k<3;++k)
      processed->rgba[0][i+k]=uint8_t(102+processed->rgba[0][i+k]*.6f);
    renderer.copy(processed,d.color);
    Draw hud=d;hud.hudBoundary=true;hud.captureMaterial=false;hud.waterBasisValid=false;hud.material={};hud.debugProjection={};
    hud.raster.depthOn=hud.raster.depthWrite=false;hud.raster.blendOn=true;hud.raster.src=Blend::SrcAlpha;hud.raster.dst=Blend::InvSrcAlpha;
    float transparent[1024]{};int32_t ints[64]{};uint32_t bools[16]{};
    hud.psConstants=packConstants(*hud.ps,transparent,ints,bools);renderer.draw(hud);
  }
  auto original=renderer.read(d.color);
  require(renderer.screenReflections(d.color,false,false)==d.color,"Disabled SSR changed the output image");
  auto reflected=renderer.screenReflections(d.color);
  require(bool(reflected),"SSR scene capture unavailable");
  auto pixels=renderer.read(reflected);unsigned hits=0;
  static unsigned inspectionFixture=0;
  const char* inspectionSession=std::getenv("FO2_METAL_SESSION_DIR");
  auto inspectionFolder=(inspectionSession?std::filesystem::path(inspectionSession):std::filesystem::path("work/metal/ssr-check"))/("inspection-"+std::to_string(inspectionFixture++));
  require(renderer.captureReflectionDiagnostics(inspectionFolder.string(),d.color),"SSR diagnostic capture failed");
  require(renderer.read(d.color)==original&&renderer.read(reflected)==pixels,"SSR diagnostic mutated game/reflection output");
  bool depthChecked=false;
  for(const auto& slot:std::filesystem::directory_iterator(inspectionFolder)){
    auto path=slot.path()/"opaque-depth.f32";if(!std::filesystem::exists(path))continue;
    std::ifstream file(path,std::ios::binary);Bytes raw((std::istreambuf_iterator<char>(file)),{});
    require(raw.size()==16*16*4,"SSR inspection raw depth size mismatch");
    for(size_t offset=0;offset<raw.size();offset+=4){float z;std::memcpy(&z,raw.data()+offset,4);
      require(std::isfinite(z)&&z>=0&&z<=1,"SSR inspection raw depth invalid");}
    float sky;std::memcpy(&sky,raw.data(),4);require(sky==1,"SSR inspection raw depth byte order/precision mismatch");depthChecked=true;
  }
  require(depthChecked,"SSR inspection raw depth file missing");

  for(unsigned y=10;y<15;++y)for(unsigned x=2;x<14;++x){unsigned i=(y*16+x)*4;
    if(pixels[i]>original[i]+3 && pixels[i+2]<original[i+2])++hits;}
  auto mask=renderer.screenReflections(d.color,true);require(bool(mask),"SSR receiver mask unavailable");
  auto maskPixels=renderer.read(mask);
  const char* session=std::getenv("FO2_METAL_SESSION_DIR");
  auto folder=session?std::filesystem::path(session)/"gpu-check":std::filesystem::path("work/metal/ssr-check");
  std::filesystem::create_directories(folder);
  auto save=[&](const char* name,const Bytes& bytes){std::ofstream file(folder/name,std::ios::binary);file<<"P6\n16 16\n255\n";
    for(size_t i=0;i<bytes.size();i+=4)file.write(reinterpret_cast<const char*>(bytes.data()+i),3);};
  save(water?"water-scene.ppm":materials?"material-scene.ppm":"scene.ppm",original);save(water?"water-ssr.ppm":materials?"material-ssr.ppm":"ssr.ppm",pixels);save(water?"water-mask.ppm":materials?"material-mask.ppm":"mask.ppm",maskPixels);
  std::printf("[Metal check] SSR diagnostic images: %s; floor hits=%u\n",folder.string().c_str(),hits);
  require(hits>0,"SSR did not reflect the red wall onto the blue floor");
  nearPixel(maskPixels,12,12,water?std::array<int,4>{0,153,204,255}:materials?std::array<int,4>{128,128,128,255}:std::array<int,4>{255,255,255,255},"SSR floor receiver mask / alpha-discard preservation");
  if(materials)nearPixel(maskPixels,4,12,{0,0,0,255},"Unknown opaque material occludes reflective surface");
  // A later UI overlay differs from the captured scene and must stay intact.
  float hud[4]={1,0,1,1};renderer.clear(d.color,d.depth,1,hud,1,0);
  nearPixel(renderer.read(renderer.screenReflections(d.color)),8,12,{255,0,255,255},"SSR HUD preservation");
  bool captured=false;
  renderer.present(d.color,DebugView::SSR,true,{},[&](const auto& shown,const Bytes& bytes){
    require(shown==reflected,"SSR graph selected the wrong target");
    nearPixel(bytes,8,12,{255,0,255,255},"SSR graph HUD preservation");
    captured=true;
  });
  require(captured,"SSR graph omitted screenshot");
  renderer.setDebugCapture(false);renderer.setDebugCapture(true,true,materials);
  renderer.clear(d.color,d.depth,3,black,1,0);
  auto noScene=renderer.screenReflections(d.color);
  require(!noScene,"SSR accepted a cleared frame without scene geometry");
  renderer.present(d.color,DebugView::SSR,true,[&](const auto& shown,bool ready){
    require(!ready && shown==d.color,"Missing SSR inputs must preserve the backbuffer");
  });
  renderer.setDebugCapture(false);
  std::printf("[Metal check] SSR: %u floor hits, receiver mask, HUD preservation and missing-scene rejection passed%s\n",hits,lateScene?" (late pre-HUD lighting reference)":"");
}
static void checkWater(Renderer& renderer,const Draw& fixture,bool stencil=false){
  Draw d=fixture;d.color=image();d.depth=image(16,16,true);d.depth->stencil=stencil;d.captureMaterial=true;
  d.streams[0]=std::make_shared<Buffer>();d.debugProjection={{1,1,1.01f,-.1f},true};
  d.material={};d.raster.depthOn=d.raster.depthWrite=true;d.raster.blendOn=false;
  renderer.setDebugCapture(false);renderer.setDebugCapture(true,true,true);
  float black[4]={0,0,0,1};renderer.clear(d.color,d.depth,stencil?7:3,black,1,0);
  auto geometry=[&](std::initializer_list<std::array<float,4>> points,std::array<float,4> color){
    d.count=points.size();d.streams[0]->bytes.resize(points.size()*16);unsigned n=0;
    for(const auto& point:points){std::memcpy(d.streams[0]->bytes.data()+n*16,point.data(),16);++n;}++d.streams[0]->version;
    float f[1024]{};std::copy(color.begin(),color.end(),f);int32_t ints[64]{};uint32_t bools[16]{};
    d.psConstants=packConstants(*d.ps,f,ints,bools);renderer.draw(d);
  };
  geometry({{-1,-1,.9f,1},{3,-1,.9f,1},{-1,3,.9f,1}},{.1f,.2f,.3f,1});
  geometry({{-.75f,.25f,.4f,1},{-.25f,.25f,.4f,1},{-.75f,.75f,.4f,1},
            {-.25f,.25f,.4f,1},{-.25f,.75f,.4f,1},{-.75f,.75f,.4f,1}},{0,1,0,1});
  auto waterPS=std::make_shared<Shader>(*d.ps);waterPS->waterVariant=testWaterNormalPS();
  d.ps=waterPS;d.material=worldWaterMaterial();d.waterBasisValid=true;d.waterBasis={1,0,0,0,1,0,0,0,1};
  d.raster.depthWrite=false;d.raster.blendOn=true;d.raster.src=Blend::One;d.raster.dst=Blend::InvSrcAlpha;
  geometry({{-1,-1,.6f,1},{0,-1,.6f,1},{-1,1,.6f,1},{0,-1,.6f,1},{0,1,.6f,1},{-1,1,.6f,1}},{0,.1f,.2f,.5f});
  d.ps=fixture.ps;d.material={};d.waterBasisValid=false;d.raster.depthWrite=true;d.raster.blendOn=false;
  geometry({{-.75f,-.75f,.3f,1},{-.25f,-.75f,.3f,1},{-.75f,-.25f,.3f,1},
            {-.25f,-.75f,.3f,1},{-.25f,-.25f,.3f,1},{-.75f,-.25f,.3f,1}},{0,1,0,1});
  auto mask=renderer.screenReflections(d.color,true);require(bool(mask),"Water receiver capture unavailable");
  auto pixels=renderer.read(mask);
  nearPixel(pixels,7,12,{0,153,204,255},"Water surface included without a game depth write");
  nearPixel(pixels,4,4,{0,0,0,255},"Opaque foreground occludes water");
  nearPixel(pixels,4,12,{0,0,0,255},"Opaque geometry drawn after water still occludes its SSR layer");
  nearPixel(pixels,12,12,{0,0,0,255},"Water capture escaped its geometry");
  float hud[4]={1,0,1,1};renderer.clear(d.color,d.depth,1,hud,1,0);
  nearPixel(renderer.read(renderer.screenReflections(d.color)),7,12,{255,0,255,255},"HUD above water preserved");
  renderer.setDebugCapture(false);d.material={};d.waterBasisValid=false;d.captureMaterial=false;d.raster.blendOn=false;
  geometry({{-1,-1,.75f,1},{3,-1,.75f,1},{-1,3,.75f,1}},{1,0,0,1});
  nearPixel(renderer.read(d.color),7,12,{255,0,0,255},"Water capture must not modify original game depth");
  std::puts("[Metal check] water: separate receiver depth/normal, opaque occlusion, bounded coverage, HUD and untouched game depth passed");
}
#endif
static Draw passGeometry(const void* data,size_t bytes,unsigned stride) {
    Draw d;
    d.color=image();
    d.streams[0]=std::make_shared<Buffer>();
    d.streams[0]->bytes.resize(bytes);
    std::memcpy(d.streams[0]->bytes.data(),data,bytes);
    d.strides[0]=stride;
    d.count=3;
    d.raster.depthOn=d.raster.depthWrite=false;
    d.raster.viewport[2]=d.raster.viewport[3]=16;
    return d;
}

static void checkOverlays(Renderer& renderer) {
    using O=fo2scene::Overlay;
    float vs[16]{},ps[32]{};
    for (unsigned i=0;i<4;i++) vs[5*i]=1;
    ps[3]=.25f;
    std::fill_n(ps+28,4,.5f);
    auto sample=[](Draw& d) {
        d.textures[0]=image(1,1);
        d.textures[0]->rgba[0]={200,100,60,160};
        d.textures[1]=image(1,1);
        d.textures[1]->rgba[0]={128,255,0,64};
    };
    struct Vertex { float x,y,z; uint32_t color=0x80c86432; float u=0,v=0; };
    Vertex v[]={{-1,-1,0},{3,-1,0},{-1,3,0}};
    auto draw=passGeometry(v,sizeof v,sizeof(Vertex));
    overlay::bind<O::Color>(draw,fo2guest::MaterialReader{vs,ps}.overlay(O::Color));
    renderer.draw(draw);
    nearPixel(renderer.read(draw.color),8,8,{200,100,50,128},"Overlay vertex BGRA");
    sample(draw);
    overlay::bind<O::Flare>(draw,fo2guest::MaterialReader{vs,ps}.overlay(O::Flare));
    renderer.draw(draw);
    nearPixel(renderer.read(draw.color),8,8,{100,100,0,80},"Overlay flare RGB and vertex alpha");
    const float uv[][7]={{-1,-1,0,0,0,0,0},{3,-1,0,0,0,0,0},{-1,3,0,0,0,0,0}};
    draw=passGeometry(uv,sizeof uv,28);
    sample(draw);
    overlay::bind<O::Masked>(draw,fo2guest::MaterialReader{vs,ps}.overlay(O::Masked));
    renderer.draw(draw);
    nearPixel(renderer.read(draw.color),8,8,{200,100,60,40},"Overlay second texture alpha");
    draw=passGeometry(uv,sizeof uv,28);
    overlay::bind<O::Visibility>(draw,fo2guest::MaterialReader{vs,ps}.overlay(O::Visibility));
    renderer.draw(draw);
    nearPixel(renderer.read(draw.color),8,8,{64,64,64,64},"Overlay visibility constant");
    draw=passGeometry(v,sizeof v,sizeof(Vertex));
    sample(draw);
    overlay::bind<O::AlphaVisibility>(draw,fo2guest::MaterialReader{vs,ps}.overlay(O::AlphaVisibility));
    renderer.draw(draw);
    nearPixel(renderer.read(draw.color),8,8,{64,64,64,160},"Visibility from texture alpha");
    draw.effects[0]=1;draw.effects[1]=5;draw.effects[2]=.8f;
    float zero[4]={};
    renderer.clear(draw.color,{},1,zero,1,0);
    renderer.draw(draw);
    nearPixel(renderer.read(draw.color),8,8,{0,0,0,0},"Visibility alpha rejection");
    const float clip[][6]={{-1,-1,0,1,0,0},{3,-1,0,1,0,0},{-1,3,0,1,0,0}};
    draw=passGeometry(clip,sizeof clip,24);
    sample(draw);
    overlay::bind<O::Filter>(draw,fo2guest::MaterialReader{vs,ps}.overlay(O::Filter));
    renderer.draw(draw);
    nearPixel(renderer.read(draw.color),8,8,{100,50,30,80},"Overlay filter weight");
    std::puts("[Metal check] Overlay color, flare, alpha mask, visibility and filter passed");

    // Transformed pixel coordinates, with the original half-pixel origin.
    const float compact[][6]={{-.5f,-.5f,0,1},{31.5f,-.5f,0,1},{-.5f,31.5f,0,1}};
    float wide[3][12]{};
    for (unsigned i=0;i<3;++i) std::copy_n(compact[i],6,wide[i]);
    MaterialState::PostParameters post{};
    post.scaleOrCutoff.fill(.5f);
    post.gain.fill(.25f);
    post.luminance={.25f,.5f,.25f,0};
    auto projected=[&](auto bind,bool fourUV,std::array<int,4> expected,const char* name) {
        auto d=fourUV ? passGeometry(wide,sizeof wide,48) : passGeometry(compact,sizeof compact,24);
        d.effects[18]=d.effects[19]=16;
        sample(d);
        d.textures[2]=d.textures[3]=d.textures[0];
        bind(d,post);
        renderer.draw(d);
        nearPixel(renderer.read(d.color),8,8,expected,name);
    };
    projected(bindProjectedPost<O::PostLuma>,false,{200,100,60,115},"Luminance in alpha");
    projected(bindProjectedPost<O::PostRemap>,false,{201,228,0,160},"Signed color remap");
    projected(bindProjectedPost<O::PostCopy>,false,{100,50,30,80},"Weighted copy");
    projected(bindProjectedPost<O::PostThreshold>,false,{33,33,33,33},"Alpha threshold");
    projected(bindProjectedPost<O::PostBox>,true,{182,139,45,136},"Box average");
    projected(bindProjectedPost<O::PostHighpass>,true,{55,11,0,9},"Box threshold");
    projected(bindProjectedPost<O::PostCombine>,true,{132,114,30,96},"Weighted combine");
    projected(bindProjectedPost<O::PostMask>,true,{200,100,60,32},"Projected mask");
    std::puts("[Metal check] Eight projected post passes passed RGBA readback");
}

static void checkBlendedVehicles(Renderer& renderer) {
    struct Vertex { float x,y,z,nx=0,ny=0,nz=1; uint32_t color=0x4001bf00; float u=0,v=0; };
    static_assert(sizeof(Vertex)==36);
    Vertex v[]={{-1,-1,.5f},{3,-1,.5f},{-1,3,.5f}};
    float vs[256*4]{},ps[12]{};
    for (unsigned i=0;i<4;i++) {
        for (unsigned row:{0u,4u,33u,37u,41u}) vs[row*4+5*i]=1;
        ps[4+i]=1;
    }
    vs[37*4+3]=2;
    vs[32*4]=vs[32*4+2]=1021.8f;
    vs[32*4+1]=vs[32*4+3]=1;
    vs[15*4+2]=1;
    for (int i=17;i<=19;i++) vs[i*4+3]=1;
    vs[95*4]=.5f;
    vs[95*4+3]=1;
    auto d=passGeometry(v,sizeof v,36);
    float zero[4]{};
    auto render=[&] {
        renderer.clear(d.color,{},1,zero,1,0);
        renderer.draw(d);
        return renderer.read(d.color);
    };
    vehiclePass::driverMask(d,fo2guest::driverParameters(vs),fo2guest::driverShadowIntensity(vs));
    auto mask=render();
    nearPixel(mask,8,8,{0,0,0,0},"Driver mask weighted translation");
    nearPixel(mask,13,8,{128,0,0,255},"Driver mask intensity");
    // Retire the scratch palette before either native consumer runs.
    fo2guest::DriverPalette source;
    source.count=5+4*2;
    std::copy_n(vs+32*4,4*source.count,source.rows.begin());
    const auto pose=source.snapshot();
    source={};
    MaterialState native{};
    native.lightingScale[2]=1;
    for (unsigned i=0;i<3;++i) native.ambient[4*i+3]=1;
    native.intensity={.5f,0,0,1};
    native.light=fo2guest::litPixelParameters(ps);
    pose.apply(native);
    d=passGeometry(v,sizeof v,36);
    vehiclePass::driverMask(d,native.driver(),native.driverIntensity());
    require(render()==mask,"Captured driver mask differs from register fixture");
    d=passGeometry(v,sizeof v,36);
    d.textures[0]=image(1,1);
    d.textures[0]->rgba[0]={100,60,20,128};
    d.textures[1]=image(1,1);
    d.textures[1]->faces=6;
    d.textures[1]->rgba.assign(6,Bytes{0,0,0,0});
    fo2BindLitFixture(d,fo2scene::LitMaterial::Driver,vs,ps);
    auto driver=render();
    nearPixel(driver,8,8,{0,0,0,0},"Driver follows mask pose");
    nearPixel(driver,13,8,{100,60,20,128},"Lit driver with two bone weights");
    auto textures=d.textures;
    d=passGeometry(v,sizeof v,36);
    d.textures=textures;
    fo2metal::bindDriver(d,native.driver(),native.modulation());
    require(render()==driver,"Captured lit driver differs from register fixture");
    d.textures[2]=image(1,1);
    d.textures[2]->rgba[0]={20,100,60,64};
    d.textures[3]=d.textures[1];
    vs[8*4+2]=10;
    vs[32*4]=vs[32*4+1]=0;
    vehiclePass::fadedPaint(d,fo2guest::vehicleParameters(vs,fo2guest::VehicleSurface::FadedPaint),fo2guest::litPixelParameters(ps));
    nearPixel(render(),8,8,{80,70,30,112},"Paint damage and fade alpha");
    std::puts("[Metal check] Driver pose, mask and blended paint passed");
}

static void checkVehiclePasses(Renderer& renderer) {
    float vs[36*4]{},ps[8*4]{};
    for (unsigned i=0;i<4;i++) {
        vs[5*i]=vs[16+5*i]=1;
        vs[32*4+i]=.75f;
        ps[7*4+i]=.25f;
    }
    const float hull[][3]={{-1,-1,.5f},{3,-1,.5f},{-1,3,.5f}};
    auto mask=passGeometry(hull,sizeof hull,12);
    vehiclePass::mask(mask,fo2guest::shadowMaskParameters(vs));
    renderer.draw(mask);
    nearPixel(renderer.read(mask.color),8,8,{191,191,191,191},"Car mask intensity without depth");

    const float surface[][6]={{-1,-1,.5f,0,0,0},{3,-1,.5f,0,2,0},{-1,3,.5f,0,0,2}};
    auto ground=passGeometry(surface,sizeof surface,24);
    std::fill_n(vs+32*4,4,0.f);
    vehiclePass::projection(ground,fo2guest::shadowProjectionParameters(vs),fo2guest::shadowWeight(ps));
    ground.textures[0]=mask.color;
    // Distinct texels catch an omitted or duplicated sampler.
    for (unsigned i=1;i<4;i++) {
        ground.textures[i]=image(1,1);
        ground.textures[i]->rgba[0]=Bytes(4,i==1 ? 64 : i==2 ? 128 : 255);
    }
    ground.raster.blendOn=true;
    ground.raster.src=Blend::Zero;
    ground.raster.dst=Blend::SrcColor;
    float road[]={1,.5f,.25f,1};
    renderer.clear(ground.color,{},1,road,1,0);
    renderer.draw(ground);
    nearPixel(renderer.read(ground.color),8,8,{160,80,40,160},"Four projected shadow taps multiply the road");

    const float windows[][8]={{-1,-1,.5f,0,0,1,0,0},{3,-1,.5f,0,0,1,0,0},{-1,3,.5f,0,0,1,0,0}};
    auto glass=passGeometry(windows,sizeof windows,32);
    vs[8*4+2]=10;
    vs[15*4+2]=1;
    vs[32*4+3]=vs[33*4]=.5f;
    vehiclePass::glass(glass,fo2guest::vehicleParameters(vs,fo2guest::VehicleSurface::Glass));
    glass.textures[1]=image(1,1);
    glass.textures[1]->faces=6;
    glass.textures[1]->rgba.assign(6,Bytes{255,0,0,0});
    glass.raster.blendOn=true;
    glass.raster.src=Blend::One;
    glass.raster.dst=Blend::SrcAlpha;
    float blue[]={0,0,1,1};
    renderer.clear(glass.color,{},1,blue,1,0);
    renderer.draw(glass);
    nearPixel(renderer.read(glass.color),8,8,{131,0,64,64},"Glass reflection and destination transmission");
    struct Pane { float x,y,z,nx=0,ny=0,nz=1; uint32_t color=0x0080ff00; float u=0,v=0; };
    Pane panes[]={{-1,-1,.5f},{3,-1,.5f},{-1,3,.5f}};
    auto window=passGeometry(panes,sizeof panes,sizeof(Pane));
    vs[32*4]=.5f;
    vs[22*4+2]=1;
    vehiclePass::window(window,fo2guest::vehicleParameters(vs,fo2guest::VehicleSurface::Window));
    window.textures[0]=image(1,1);
    window.textures[0]->rgba[0]={100,50,20,128};
    window.textures[1]=image(1,1);
    window.textures[1]->faces=6;
    window.textures[1]->rgba.assign(6,Bytes{20,60,100,128});
    renderer.draw(window);
    nearPixel(renderer.read(window.color),8,8,{80,90,89,128},"Window tint, reflection and highlight");
    window.textures[0].reset();
    renderer.draw(window);
    nearPixel(renderer.read(window.color),8,8,{10,30,178,255},"Unbound window base with reflection and highlight");
    std::puts("[Metal check] Vehicle glass, textured window, mask and projected shadow passed");
}
static void checkLitMaterials(Renderer& renderer) {
    using Kind=fo2scene::LitMaterial;
    float vertices[][8]={{-1,-1,.5f,0,0,1,0,0},{3,-1,.5f,0,0,1,0,0},{-1,3,.5f,0,0,1,0,0}};
    Draw d;
    d.color=image();
    d.textures[0]=image(1,1);
    d.textures[0]->rgba[0]={96,64,32,128};
    auto cube=image(1,1);
    cube->faces=6;
    cube->rgba.assign(6,Bytes{0,0,0,255});
    d.textures[1]=cube;
    d.streams[0]=std::make_shared<Buffer>();
    d.streams[0]->bytes.resize(sizeof vertices);
    std::memcpy(d.streams[0]->bytes.data(),vertices,sizeof vertices);
    d.strides[0]=32;
    d.attributes={{0,0,0,Element::Float3},{1,0,12,Element::Float3},{3,0,24,Element::Float2}};
    d.count=3;
    auto& r=d.raster;
    r.depthOn=r.depthWrite=false;
    r.viewport[2]=r.viewport[3]=16;
    float vs[33][4]{},ps[3][4]{};
    for (unsigned i=0;i<4;i++) vs[i][i]=vs[i+4][i]=ps[1][i]=1;
    for (unsigned i=0;i<3;i++) {
        vs[17+i][3]=.25f;
        ps[2][i]=.5f;
    }
    vs[15][2]=vs[20][2]=vs[22][2]=1;
    vs[8][2]=10000;
    auto run=[&](Kind kind) {
        fo2BindLitFixture(d,kind,vs[0],ps[0]);
        float blue[]={0,0,.25f,1};
        renderer.clear(d.color,{},1,blue,1,0);
        renderer.draw(d);
        return renderer.read(d.color);
    };
    nearPixel(run(Kind::Window),8,8,{96,64,160,128},"Vertex-lit window with cube alpha");
    const float plain[][5]={{-1,-1,.5f,0,0},{3,-1,.5f,1,0},{-1,3,.5f,0,1}};
    auto textured=passGeometry(plain,sizeof plain,20);
    textured.textures[0]=d.textures[0];
    fo2BindLitFixture(textured,Kind::Texture,vs[0],ps[0]);
    renderer.draw(textured);
    nearPixel(renderer.read(textured.color),8,8,{96,64,32,128},"Position and UV texture sample");
    d.effects[0]=1;d.effects[1]=5;d.effects[2]=192.f/255;
    nearPixel(run(Kind::Diffuse),8,8,{0,0,64,255},"Reject translucent depth fragment");
    d.effects[2]=8.f/255;
    nearPixel(run(Kind::Diffuse),8,8,{96,64,32,128},"Lit diffuse edge");
    vs[32][3]=1;
    auto sheared=run(Kind::Sheared);
    nearPixel(sheared,14,13,{0,0,64,255},"Sheared vertex position");
    nearPixel(sheared,8,8,{96,64,32,128},"Sheared material lighting");
    vs[32][3]=0;
    vs[21][0]=.5f;
    nearPixel(run(Kind::Directional),8,8,{96,32,16,128},"Directional vertex lighting");
    nearPixel(run(Kind::Specular),8,8,{96,64,160,128},"Alpha-masked specular highlight");
    d.effects[0]=0;
    r.blendOn=true;r.src=Blend::One;r.dst=Blend::InvSrcAlpha;
    d.textures[2]=image(1,1);
    nearPixel(run(Kind::Lamp),8,8,{48,32,48,128},"Unlit lens");
    d.textures[2]=image(1,1);
    d.textures[2]->rgba[0]={128,0,0,0};
    nearPixel(run(Kind::Lamp),8,8,{176,32,48,128},"Brake emission after texture change");
    std::puts("[Metal check] Lit alpha, specular and lamp emission passed");
}
static void checkGeometryVersions(Renderer& renderer) {
    struct Vertex { float x,y,z; uint32_t color; float u,v; };
    Vertex v[]={{-1,-1,.5f,0xffff0000,0,0},{3,-1,.5f,0xffff0000,0,0},{-1,3,.5f,0xffff0000,0,0}};
    uint16_t indices[]={0,1,2};
    GeometryStorage vb(sizeof v+2*sizeof(Vertex),0,true),ib(sizeof indices+4,2,true);
    auto draw=[&](bool indexed=true) {
        Draw d;
        d.color=image();
        d.raster.depthOn=d.raster.depthWrite=false;
        d.raster.viewport[2]=d.raster.viewport[3]=16;
        d.textures[0]=image(1,1);
        d.textures[0]->rgba[0]={255,255,255,255};
        d.attributes={{0,0,0,Element::Float3},{2,0,12,Element::Color},{3,0,16,Element::Float2}};
        fo2BindSpriteFixture(d,fo2scene::Sprite::Modulate);
        d.origin=Draw::Origin::Scene;
        MaterialGeometry geometry{vb.data,ib.data,sizeof(Vertex),sizeof(Vertex),ib.indexBytes};
        if (!geometry.bind(d,{unsigned(indexed),0,indexed ? 2u : 1u,1,1,0,3}))
            throw std::runtime_error("Geometry binding failed");
        float clear[]={0,0,1,1};
        renderer.clear(d.color,{},1,clear,1,0);
        renderer.draw(d);
        return d.color;
    };
    vb.upload(2*sizeof(Vertex),v,sizeof v,true);
    ib.upload(4,indices,sizeof indices,true);
    auto first=draw();
    for (auto& vertex:v) vertex.color=0xff00ff00;
    vb.upload(2*sizeof(Vertex),v,sizeof v,true);
    auto second=draw();
    ib.upload(8,indices,2,false); // Degenerate triangle, leaving the blue clear.
    auto third=draw();
    // Only synchronize after encoding all three draws.
    nearPixel(renderer.read(first),8,8,{255,0,0,255},"Original GPU vertex version");
    nearPixel(renderer.read(second),8,8,{0,255,0,255},"Replacement vertices, original indices");
    nearPixel(renderer.read(third),8,8,{0,0,255,255},"Updated index range");
    // Alternate versions after completion, including an unchanged draw in
    // each new command buffer. No cached offset may survive a submission.
    for (unsigned i=0;i<4;++i) {
        ib.upload(8,indices+2,2,false);
        auto green=draw();
        ib.upload(8,indices,2,false);
        auto blue=draw();
        auto direct=draw(false);
        nearPixel(renderer.read(green),8,8,{0,255,0,255},"Recycled page vertex data");
        nearPixel(renderer.read(blue),8,8,{0,0,255,255},"Recycled page index data");
        nearPixel(renderer.read(direct),8,8,{0,255,0,255},"Non-indexed vertex start");
    }
    std::puts("[Metal check] Ordered vertex and index uploads passed");
}

static void checkSprites(Renderer& renderer) {
    using fo2scene::Sprite;
    struct Vertex {float x,y,z;uint32_t color;float u,v;};
    constexpr uint32_t color=0x80602010;
    Vertex vertices[]={{-1,-1,.5f,color,0,0},{3,-1,.5f,color,0,0},{-1,3,.5f,color,0,0}};
    Draw d;
    d.color=image();
    d.textures[0]=image(1,1);
    d.textures[0]->rgba[0]={255,255,255,255};
    d.streams[0]=std::make_shared<Buffer>();
    d.streams[0]->bytes.resize(sizeof vertices);
    std::memcpy(d.streams[0]->bytes.data(),vertices,sizeof vertices);
    d.strides[0]=sizeof(Vertex);
    d.attributes={{0,0,0,Element::Float3},{2,0,12,Element::Color},{3,0,16,Element::Float2}};
    d.count=3;
    auto& r=d.raster;
    r.depthOn=r.depthWrite=false;
    r.viewport[2]=r.viewport[3]=16;
    auto run=[&](Sprite kind) {
        fo2BindSpriteFixture(d,kind);
        float blue[]={0,0,.25f,1};
        renderer.clear(d.color,{},1,blue,1,0);
        renderer.draw(d);
        return renderer.read(d.color);
    };
    nearPixel(run(Sprite::Tinted2x),8,8,{96,32,16,64},"Static2x vertex tint and alpha");
    nearPixel(run(Sprite::Static2x),8,8,{192,64,32,128},"Static2x leaves alpha unchanged");
    d.effects[0]=1;d.effects[1]=5;d.effects[2]=128.f/255;
    nearPixel(run(Sprite::Static2x),8,8,{0,0,64,255},"Alpha threshold");
    d.effects[0]=0;
    r.blendOn=true;r.src=r.dst=Blend::One;
    nearPixel(run(Sprite::Modulate),8,8,{96,32,80,128},"Additive sprites");
    r.blendOn=false;
    d.textures[0].reset();
    nearPixel(run(Sprite::Modulate),8,8,{0,0,0,128},"Unbound overlay preserves vertex alpha");
    std::puts("[Metal check] Static2x, additive sprites and unbound overlay passed");

    // Exercise nonzero base, all four UV corners and the last packed quad.
    d.origin=Draw::Origin::Scene;
    d.streamKind=Draw::StreamKind::Sprites;
    d.textures[0]=image(2,2);
    d.textures[0]->rgba[0]={255,0,0,255,0,255,0,255,0,0,255,255,255,255,255,255};
    d.baseVertex=1;
    d.indices=std::make_shared<Buffer>();
    std::vector<Vertex> quads(1);
    for (uint16_t i=0;i<64;i++) {
        const float x=i==63 ? -1.f : 3.f;
        quads.insert(quads.end(),{{x,-1,.5f,color,0,0},{x+2,-1,.5f,color,1,0},
                                  {x+2,1,.5f,color,1,1},{x,1,.5f,color,0,1}});
        for (auto corner:{0,1,2,2,3,0}) {
            d.indices->bytes.push_back(uint8_t(i*4+corner));
            d.indices->bytes.push_back(0);
        }
    }
    d.count=64*6;
    d.streams[0]=std::make_shared<Buffer>();
    auto& data=d.streams[0]->bytes;
    data.resize(sizeof(Vertex)*quads.size());
    std::memcpy(data.data(),quads.data(),data.size());
    auto original=run(Sprite::Static2x);
    d.streams[0]->streamed=true;
    require(run(Sprite::Static2x)==original,"Compact sprite corners changed pixels");
    quads.back().color=0;
    std::memcpy(data.data(),quads.data(),data.size());
    ++d.streams[0]->version;
    auto gradient=run(Sprite::Static2x);
    d.streams[0]->streamed=false;
    require(gradient!=original && run(Sprite::Static2x)==gradient,"Sprite gradient fallback changed pixels");
    std::puts("[Metal check] Indexed sprite corners and gradient fallback passed");
}
static void checkOpaqueOrder(Renderer& renderer) {
    auto color=image(),depth=image(16,16,true),red=image(1,1),green=image(1,1);
    red->rgba[0]={255,0,0,255};
    green->rgba[0]={0,255,0,255};
    std::array<fo2scene::Submission,4> packets{};
    for (unsigned i=0;i<packets.size();++i) {
        auto& p=packets[i];
        p.images.base=i%2 ? green : red;
        p.lighting.valid=true;
        p.lighting.ambient={1,1,1};
        p.lighting.toSun={0,1,0};
        p.projection=fo2scene::identity;
        p.projection[11]=1;
        p.projection[14]=-1;
        p.projection[15]=0;
        auto& item=p.items.emplace_back();
        auto& mesh=item.mesh;
        mesh.world=fo2scene::identity;
        mesh.vertices=3;mesh.triangles=1;mesh.stride=20;mesh.uvOffset=12;
        float x=float(i)-1.5f;
        float vertices[][5]={{x-.45f,-1,2,.5f,.5f},{x,1,2,.5f,.5f},{x+.45f,-1,2,.5f,.5f}};
        mesh.updatedVertices.resize(sizeof vertices);
        std::memcpy(mesh.updatedVertices.data(),vertices,sizeof vertices);
        mesh.updatedIndices={0,0,1,0,2,0};
        item.staticBox=fo2scene::bounds(item);
        item.bounded=true;
    }
    fo2scene::OpaqueOrder order;
    fo2scene::OpaqueStats stats;
    order.build(4,[&](unsigned i){return &packets[i];},stats);
    require(stats.moves==1 && stats.textures==2,"Opaque texture grouping");
    auto render=[&](bool sorted) {
        float black[4]{};
        renderer.clear(color,depth,3,black,1,0);
        for (unsigned i=0;i<4;++i)
            require(renderer.drawScene(packets[sorted ? order[i] : i],color,depth),"Opaque test draw");
        return renderer.read(color);
    };
    auto reference=render(false);
    require(reference==render(true),"Opaque order changed pixels");
    for (unsigned i=0;i<4;++i) {
        auto at=(8*16+2+4*i)*4;
        require(reference[at+i%2]>reference[at+1-i%2],"Missing opaque triangle");
    }
    std::puts("[Metal check] Opaque ABAB to AABB, two texture changes saved with identical pixels");
}

static void checkUnlitScene(Renderer& renderer) {
    fo2scene::Packet packet{};
    packet.projection=fo2scene::identity;
    packet.projection[11]=1;
    packet.projection[14]=-1;
    packet.projection[15]=0;
    packet.material.baseColor=1;
    packet.material.unlit=true;
    float vertices[][5]={{-1,-1,2,.75f,.5f},{0,1,2,.75f,.5f},{1,-1,2,.75f,.5f}};
    fo2scene::Mesh mesh{};
    mesh.world=fo2scene::identity;
    mesh.vertices=3;mesh.triangles=1;mesh.stride=20;mesh.uvOffset=12;
    mesh.updatedVertices.resize(sizeof vertices);
    std::memcpy(mesh.updatedVertices.data(),vertices,sizeof vertices);
    mesh.updatedIndices={0,0,1,0,2,0};
    require(packet.add(std::move(mesh)),"Unlit geometry");
    auto color=image(),depth=image(16,16,true),map=image(2,1);
    map->rgba[0]={255,0,0,255,36,128,210,255};
    fo2scene::Resources registry;
    registry.publishImage(1,map,false);
    auto submission=fo2scene::Submission::resolve(std::move(packet),registry);
    float black[4]{};
    renderer.clear(color,depth,3,black,1,0);
    require(submission && fo2CheckMeshPass(renderer,*submission,color,depth),"Captured MeshScene pass");
    nearPixel(renderer.read(color),8,8,{36,128,210,255},"Unlit XYZ+UV texture sampling");
    // Identical resident slices, two transforms. Reading instance zero
    // twice would leave the right hand triangle black.
    auto& left=submission->items.front();
    left.vertex=registry.upload(10,false,sizeof vertices,0,vertices,sizeof vertices,false,false);
    left.index=registry.upload(11,true,6,0,left.mesh.updatedIndices.data(),6,false,false);
    require(left.vertex && left.index,"Instance fixture buffers");
    left.mesh.world[12]=-1;
    auto right=left;
    right.mesh.world[12]=1;
    submission->items.push_back(std::move(right));
    renderer.clear(color,depth,3,black,1,0);
    require(renderer.drawScene(*submission,color,depth),"Instanced scene pipeline");
    auto pixels=renderer.read(color);
    nearPixel(pixels,4,8,{36,128,210,255},"First instance");
    nearPixel(pixels,12,8,{36,128,210,255},"Second instance");
    nearPixel(pixels,8,8,{0,0,0,0},"Between instances");
    // A culled middle instance can be skipped inside the same batch.
    // In particular, never bind its empty slot or lose either neighbor.
    auto hidden=submission->items.front();
    hidden.mesh.world[12]=12;
    submission->items.insert(submission->items.begin()+1,std::move(hidden));
    renderer.clear(color,depth,3,black,1,0);
    require(renderer.drawScene(*submission,color,depth),"Interrupted instance batch");
    require(renderer.read(color)==pixels,"Culled instance changed visible neighbors");
    // Two packets share the encoder, pipeline and texture. Only the
    // lighting block changes between prelit foliage and plain texture.
    auto single=*submission;
    single.items.resize(1);
    single.material.unlit=false;
    single.material.tree=true;
    renderer.clear(color,depth,3,black,1,0);
    require(renderer.drawScene(single,color,depth),"Prelit material");
    require(renderer.drawScene(single,color,depth),"Repeated material");
    single.items[0].mesh.world[12]=1;
    single.material.tree=false;
    require(renderer.drawScene(single,color,depth),"Changed material");
    auto changed=renderer.read(color);
    nearPixel(changed,4,8,{72,255,255,255},"Reused foliage lighting");
    nearPixel(changed,12,8,{36,128,210,255},"Changed lighting on same encoder");
    std::puts("[Metal check] Unlit scene texture, independent instance transforms, culling and material reuse passed");
}

static void checkVehicleParts(Renderer& renderer) {
    using Part=fo2scene::VehiclePart;
    fo2scene::Packet packet{};
    packet.projection=fo2scene::identity;
    packet.projection[11]=1;
    packet.projection[14]=-1;
    packet.projection[15]=0;
    // Leave the track light invalid to exercise the LDR path even with FO2_SCENE_HDR set.
    packet.lighting.ambient={1,1,1};
    float vertices[][8]={{-1,-1,2,0,0,-1,0,0},{0,1,2,0,0,-1,0,0},{1,-1,2,0,0,-1,0,0}};
    fo2scene::Mesh mesh{};
    mesh.world=fo2scene::identity;
    mesh.vertices=3;mesh.triangles=1;mesh.stride=32;mesh.uvOffset=24;
    mesh.updatedVertices.resize(sizeof vertices);
    std::memcpy(mesh.updatedVertices.data(),vertices,sizeof vertices);
    mesh.updatedIndices={0,0,1,0,2,0};
    require(packet.add(std::move(mesh)),"Vehicle fixture geometry");
    auto color=image(),depth=image(16,16,true),cube=image(1,1);
    cube->faces=6;
    cube->rgba.assign(6,Bytes(4,0));
    fo2scene::Resources registry;
    registry.publishImage(2,cube,true);
    packet.material.baseColor=1;
    packet.material.cubes[0]=2;
    packet.items.front().motionKey=1;
    auto draw=[&](Part part,uint8_t alpha) {
        packet.material.part=part;
        auto map=image(1,1);
        map->rgba[0]={255,0,0,alpha};
        float blue[]={0,0,1,1};
        renderer.clear(color,depth,3,blue,1,0);
        registry.publishImage(1,map,false);
        auto submission=fo2scene::Submission::resolve(fo2scene::Packet(packet),registry);
        require(submission && renderer.drawScene(*submission,color,depth),"Vehicle part pipeline");
        return renderer.read(color);
    };
    nearPixel(draw(Part::Tire,8),8,8,{0,0,255,255},"Tire alpha cutout");
    auto rubber=draw(Part::Tire,128);
    nearPixel(rubber,8,8,{117,0,127,255},"Tire blending");
    nearPixel(draw(Part::Windshield,0),8,8,{0,0,143,255},"Windshield transmission");
    nearPixel(draw(Part::Driver,0),8,8,{234,0,0,255},"Driver opaque shading");
    for (auto part:{Part::ShearSpring,Part::ScaleSpring})
        nearPixel(draw(part,128),8,8,{117,0,127,255},"Spring blending");
    std::puts("[Metal check] Native tires, windshield, driver and springs passed");
}
static void checkSceneAA(Renderer& renderer) {
  for (unsigned mode=0;mode<7;mode++) {
    // At small sizes heap rounding can erase all savings and select standalone textures.
    unsigned w=mode==0 ? 1 : mode==6 ? 960 : 41,h=mode==0 ? 1 : mode==6 ? 540 : 27;
    auto src=image(w,h),dst=image(w,h);
    auto& pixels=src->rgba[0];
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
      size_t i=(y*w+x)*4;
      bool bright=mode==1 ? y>=12 : mode==2 ? x==20 : mode==3 ? y>=5+x/3 :
                  mode==4 ? x>=y+4 : mode==5 ? x==y+3 : mode==6 ? x>y : true;
      pixels[i]=pixels[i+1]=pixels[i+2]=bright ? 255 : 0;
      pixels[i+3]=uint8_t(x*7+y);
    }
    renderer.checkSceneAA(src,dst);
    auto out=renderer.read(dst);
    unsigned changed=0;
    for (size_t i=0;i<out.size();i+=4) {
      require(out[i+3]==pixels[i+3],"SMAA changed alpha");
      if (out[i]!=pixels[i]) {
        ++changed;
        require(std::abs(int(out[i])-int(pixels[i]))<=128,"SMAA erased a thin feature");
        require(out[i]==out[i+1] && out[i]==out[i+2],"SMAA introduced a color cast");
      }
    }
    require(mode<3 ? !changed : changed>12,"SMAA straight or diagonal edge response");
  }
  std::puts("[Metal check] SMAA: resize, straight edges, stairs, wires and alpha passed");
}
int checkMetalRenderer() {
#ifndef FO2_NATIVE_ONLY
  cpuChecks();
#endif
  Renderer renderer;
  const auto& caps=renderer.capabilities();
  require(caps.fitsBuffer(1),"Missing GPU buffer limit");
  require(caps.limits.fitsTexture(2048,2048) && caps.limits.textureBudgetBytes &&
          caps.limits.depth.select(false)==DepthFormat::D32F &&
          caps.limits.depth.select(true)==DepthFormat::D32FS8 &&
          caps.limits.batchSize(208)>1,"Missing Metal profile limits");
  if (caps.astcLdr4x4) {
    auto source=image(4,4);
    source->levels=3;
    source->blockFormat=Image::Blocks::ASTC4x4;
    // LDR void-extent block with constant UNORM16 color, including alpha.
    Bytes block={0xfc,0xfd,0xff,0xff,0xff,0xff,0xff,0xff,
                 0xff,0xff,0x33,0x33,0,0,0x88,0x88};
    source->blocks=std::make_shared<std::vector<Bytes>>(3,block);
    auto pixels=renderer.read(source);
    nearPixel(pixels,0,0,{255,51,0,136},"ASTC sampling");
    std::puts("[Metal check] ASTC 4x4 LDR sampling and alpha passed");
  }
  if (renderer.texturePolicy().bc123) {
    for (auto type:{Image::Blocks::BC1,Image::Blocks::BC2,Image::Blocks::BC3}) {
      auto source=image(4,4);
      source->levels=3;
      source->blockFormat=type;
      Bytes block(type==Image::Blocks::BC1 ? 8 : 16,0);
      block[block.size()-7]=0xf8; // RGB565 red, all indices zero
      if (type==Image::Blocks::BC2) std::fill_n(block.begin(),8,0x88);
      if (type==Image::Blocks::BC3) block[0]=85;
      source->blocks=std::make_shared<std::vector<Bytes>>(3,block);
      auto pixels=renderer.read(source);
      const int alpha=type==Image::Blocks::BC1 ? 255 : type==Image::Blocks::BC2 ? 136 : 85;
      nearPixel(pixels,0,0,{255,0,0,alpha},"BC sampling");
    }
    std::puts("[Metal check] BC1/2/3 sampling and alpha passed");
  }
  checkBlendedVehicles(renderer);
  checkVehiclePasses(renderer);
  checkOverlays(renderer);
  checkLitMaterials(renderer);
  checkGeometryVersions(renderer);
  checkSprites(renderer);
  checkUnlitScene(renderer);
  checkSceneAA(renderer); // Bloom uses the scene library initialized by drawScene.
  checkOpaqueOrder(renderer);
  checkVehicleParts(renderer);
  Renderer().checkSceneMotion();
  Renderer().checkTransfers();
  // SSR appends the material attachment to the same pool fragment used in Stunt.
  const std::string poolSource=
#include "scene_pool_msl.inc"
  ;
  renderer.validateShader(sceneProgram::program(false,"poolFS",poolSource,15));
  renderer.validateShader(sceneProgram::program(false,"poolFS",materialOutputSource(poolSource),15));
  auto normals=std::string("#define FO2_POOL_NORMAL 1\n")+poolSource;
  renderer.validateShader(sceneProgram::program(false,"poolFS",normals,3));
  renderer.validateShader(sceneProgram::program(false,"poolFS",waterLegacyZeroSource(normals),3));
  std::puts("[Metal check] Pool color, material and SSR normal variants passed");
#ifndef FO2_NATIVE_ONLY
  fo2CheckMetalFixedShaders(&renderer);
  renderer.validateShader(testLiteralPS());
  renderer.validateShader(testLiteralPS(true));
  checkLegacyShaders(&renderer);
  checkMatrixShaders(&renderer);
  Draw d;
  d.color = image();
  d.depth = image(16, 16, true);
  d.vs = testVS();
  d.ps = testPS();
  d.attributes = {{0, 0, 0, Element::Float4}};
  d.strides[0] = 16;
  d.streams[0] = std::make_shared<Buffer>();
  float vertices[] = {-1, -1, 0.5, 1, 3, -1, 0.5, 1, -1, 3, 0.5, 1};
  d.streams[0]->bytes.resize(sizeof(vertices));
  std::memcpy(d.streams[0]->bytes.data(), vertices, sizeof(vertices));
  d.count = 3;
  d.raster.viewport[2] = d.raster.viewport[3] = 16;
  d.raster.cull = CullMode::None;
  float constants[1024]{};
  int32_t ints[64]{};
  uint32_t bools[16]{};
  constants[0] = 0.25;
  constants[1] = 0.5;
  constants[2] = 0.75;
  constants[3] = 1;
  d.psConstants = packConstants(*d.ps, constants, ints, bools);
  float black[] = {0, 0, 0, 0};
  renderer.clear(d.color, d.depth, 3, black, 1, 0);
  renderer.draw(d);
  nearPixel(renderer.read(d.color), 8, 8, {64, 128, 191, 255}, "Triangle draw");
  {
    auto before=renderer.read(d.color);Draw hidden=d;hidden.rayOnly=true;
    hidden.streams[0]=std::make_shared<Buffer>(*d.streams[0]);
    float z=.25f;for(unsigned i=0;i<3;++i)std::memcpy(hidden.streams[0]->bytes.data()+i*16+8,&z,4);
    float red[1024]={1,0,0,1};hidden.psConstants=packConstants(*hidden.ps,red,ints,bools);
    renderer.draw(hidden);require(renderer.read(d.color)==before,"Ray-only draw changed ordinary color");
    // A .4-depth ordinary draw must still pass the original .5 depth. If the
    // hidden .25 draw wrote depth, this visible green probe would fail.
    Draw probe=hidden;probe.rayOnly=false;probe.streams[0]=std::make_shared<Buffer>(*hidden.streams[0]);
    z=.4f;for(unsigned i=0;i<3;++i)std::memcpy(probe.streams[0]->bytes.data()+i*16+8,&z,4);
    float green[1024]={0,1,0,1};probe.psConstants=packConstants(*probe.ps,green,ints,bools);renderer.draw(probe);
    nearPixel(renderer.read(d.color),8,8,{0,255,0,255},"Ray-only depth isolation and following visible draw");
    std::puts("[Metal check] ray-only draw: ordinary color/depth preserved; subsequent visible draw passed");
  }
  // Capture before the game clears its scene depth for HUD/postprocessing.
  renderer.resize(16,16);
  for(bool stencil : {false,true}){
    renderer.setDebugCapture(false);renderer.setDebugCapture(true);
    d.depth=image(16,16,true);d.depth->stencil=stencil;
    d.debugProjection={{1,1,1.1f,-.1f},true};
    renderer.clear(d.color,d.depth,3,black,1,0);renderer.draw(d);
    renderer.clear(d.color,d.depth,2,black,1,0);
    auto linear=renderer.debugView(DebugView::Depth,1);
    require(bool(linear),"Depth debug capture unavailable");
    nearPixel(renderer.read(linear),8,8,{213,213,213,255},"Linear depth snapshot");
    auto normal=renderer.debugView(DebugView::Normals);
    require(bool(normal),"Normal debug capture unavailable");
    nearPixel(renderer.read(normal),8,8,{128,128,255,255},"Depth reconstructed normal");
    unsigned stage=0;
    renderer.present(d.color,stencil ? DebugView::Normals : DebugView::Depth,false,
      [&](const auto& shown,bool ready){
        require(ready && shown==normal && stage++==0,"Debug graph target or overlay order");
        float overlay[4]={1,0,1,1};
        renderer.clear(shown,{},1,overlay,1,0);
      },[&](const auto& shown,const Bytes& pixels){
        require(shown==normal && stage++==1,"Capture must follow the debug overlay");
        nearPixel(pixels,8,8,{255,0,255,255},"Graph capture after overlay");
      });
    require(stage==2,"Debug graph omitted overlay or capture");
  }
  renderer.setDebugCapture(false);
  const auto mode=parseDebugView(std::getenv("FO2_DEBUG_VIEW"));
  if(mode==DebugView::SSR||mode==DebugView::SSRMask){checkSSR(renderer,d);checkSSR(renderer,d,true);checkSSR(renderer,d,true,true);checkSSR(renderer,d,true,true,true);checkWater(renderer,d);checkWater(renderer,d,true);checkTerrain(renderer);checkRoughReflections(renderer,d);checkReflectionResolve(renderer,d);checkHybridWaterComposite(renderer,d);checkPhysicalPuddleMask(renderer);}
  d.debugProjection={};d.depth=image(16,16,true);
  renderer.clear(d.color,d.depth,3,black,1,0);renderer.draw(d);
  // Relative constant matrices must render identically with an aliased vector.
  auto originalVS = d.vs;
  for (unsigned op : {20u, 21u, 22u, 23u, 24u})
    for (bool alias : {false, true}) {
      d.vs = testMatrixVS(op, alias);
      float vf[1024]{};
      vf[37 * 4] = vf[38 * 4 + 1] = vf[39 * 4 + 2] = 1;
      vf[40 * 4 + 2] = op == 22 ? 2 : 0;
      vf[40 * 4 + 3] = op == 22 ? 0 : 1;
      d.vsConstants = packConstants(*d.vs, vf, ints, bools);
      renderer.clear(d.color, d.depth, 3, black, 1, 0);
      renderer.draw(d);
      nearPixel(renderer.read(d.color), 8, 8, {64, 128, 191, 255},
                "Relative/aliased vertex matrix");
    }
  d.vs = originalVS;
  d.vsConstants.clear();
  // Depth must reject a second fragment behind the stored 0.5 depth.
  for (unsigned v = 0; v < 3; ++v)
    vertices[v * 4 + 2] = 0.8;
  std::memcpy(d.streams[0]->bytes.data(), vertices, sizeof(vertices));
  ++d.streams[0]->version;
  constants[0] = 1;
  constants[1] = constants[2] = 0;
  d.psConstants = packConstants(*d.ps, constants, ints, bools);
  renderer.draw(d);
  nearPixel(renderer.read(d.color), 8, 8, {64, 128, 191, 255},
            "Depth rejection");
  d.raster.depthOn = false;
  d.raster.colorMask = 1;
  renderer.draw(d);
  nearPixel(renderer.read(d.color), 8, 8, {255, 128, 191, 255},
            "RGBA write mask");
  d.raster.colorMask = 15;
  d.raster.scissorOn = true;
  d.raster.scissor[0] = d.raster.scissor[1] = 0;
  d.raster.scissor[2] = d.raster.scissor[3] = 4;
  renderer.draw(d);
  auto pixels = renderer.read(d.color);
  nearPixel(pixels, 1, 1, {255, 0, 0, 255}, "Scissor inside");
  nearPixel(pixels, 8, 8, {255, 128, 191, 255}, "Scissor outside");
  auto copy = image();
  renderer.copy(d.color, copy);
  nearPixel(renderer.read(copy), 8, 8, {255, 128, 191, 255},
            "Texture copy orientation");
  uint32_t rect[] = {8, 0, 8, 8};
  float green[] = {0, 1, 0, 1};
  renderer.clear(copy, {}, 1, green, 1, 0, rect);
  pixels = renderer.read(copy);
  nearPixel(pixels, 12, 4, {0, 255, 0, 255}, "Partial clear inside");
  nearPixel(pixels, 4, 4, {255, 128, 191, 255}, "Partial clear outside");
  // Alpha blend and programmable alpha test must share D3D semantics.
  d.color = copy;
  d.raster.scissorOn = false;
  d.raster.blendOn = true;
  d.raster.src = Blend::SrcAlpha;
  d.raster.dst = Blend::InvSrcAlpha;
  d.raster.srcAlpha = Blend::One;
  d.raster.dstAlpha = Blend::Zero;
  constants[0] = 0;
  constants[1] = 0;
  constants[2] = 1;
  constants[3] = 0.5;
  d.psConstants = packConstants(*d.ps, constants, ints, bools);
  renderer.draw(d);
  nearPixel(renderer.read(copy), 12, 4, {0, 128, 128, 128}, "Alpha blending");
  d.effects[0] = 1;
  d.effects[1] = 5;
  d.effects[2] = 0.75;
  constants[0] = 1;
  d.psConstants = packConstants(*d.ps, constants, ints, bools);
  renderer.draw(d);
  nearPixel(renderer.read(copy), 12, 4, {0, 128, 128, 128}, "Alpha rejection");
  auto view = std::make_shared<Image>();
  view->parent = copy;
  view->width = copy->width;
  view->height = copy->height;
  nearPixel(renderer.read(view), 12, 4, {0, 128, 128, 128},
            "Texture view readback");
  // Cross uniform-page boundaries and recycle pages with two frames in flight.
  // Every frame targets a separate image, so premature reuse changes its
  // pixels.
  Draw stress = d;
  stress.vs = testVS();
  stress.vsConstants.clear();
  stress.effects = {};
  stress.raster.depthOn = false;
  stress.raster.depthWrite = false;
  stress.raster.blendOn = false;
  stress.raster.scissorOn = true;
  stress.raster.colorMask = 15;
  stress.depth.reset();
  stress.indices = std::make_shared<Buffer>();
  uint16_t indices[] = {0, 1, 2};
  stress.indices->bytes.resize(sizeof(indices));
  std::memcpy(stress.indices->bytes.data(), indices, sizeof(indices));
  stress.indexSize = 2;
  std::array<std::shared_ptr<Image>, 4> targets;
  const std::array<int, 4> colors[] = {{255, 0, 0, 255},
                                       {0, 255, 0, 255},
                                       {0, 0, 255, 255},
                                       {255, 255, 255, 255}};
  for (unsigned frame = 0; frame < targets.size(); ++frame) {
    targets[frame] = image();
    stress.color = targets[frame];
    for (unsigned draw = 0; draw < 544; ++draw) {
      unsigned q = draw % 4;
      stress.raster.scissor[0] = (q % 2) * 8;
      stress.raster.scissor[1] = (q / 2) * 8;
      stress.raster.scissor[2] = stress.raster.scissor[3] = 8;
      float value[1024]{};
      for (unsigned c = 0; c < 4; ++c)
        value[c] = colors[(q + frame) % 4][c] / 255.0f;
      stress.psConstants = packConstants(*stress.ps, value, ints, bools);
      renderer.draw(stress);
    }
    renderer.present(targets[frame]);
  }
  renderer.wait();
  for (unsigned frame = 0; frame < targets.size(); ++frame) {
    auto pixels = renderer.read(targets[frame]);
    for (unsigned q = 0; q < 4; ++q)
      nearPixel(pixels, (q % 2) * 8 + 4, (q / 2) * 8 + 4,
                colors[(q + frame) % 4], "Uniform page rollover/reuse");
  }
  std::puts("[Metal check] indexed draw stress: 2176 draws, uniform page "
            "rollover/reuse and in-flight pixel isolation passed");
  {
    Draw scissor = stress;
    scissor.indices.reset();
    scissor.color = image();
    scissor.raster.scissorOn = true;
    scissor.raster.scissor[0] = scissor.raster.scissor[1] = 0;
    scissor.raster.scissor[2] = scissor.raster.scissor[3] = 4;
    float color[1024] = {1, 0, 0, 1};
    scissor.psConstants = packConstants(*scissor.ps, color, ints, bools);
    renderer.draw(scissor);
    scissor.raster.scissorOn = false;
    color[0] = 0;
    color[1] = 1;
    scissor.psConstants = packConstants(*scissor.ps, color, ints, bools);
    renderer.draw(scissor);
    auto pixels = renderer.read(scissor.color);
    nearPixel(pixels, 1, 1, {0, 255, 0, 255},
              "Reused pass scissor reset inside");
    nearPixel(pixels, 12, 12, {0, 255, 0, 255},
              "Reused pass scissor reset outside");
  }
  Draw nullCube = d;
  nullCube.color = image();
  nullCube.depth.reset();
  nullCube.vs = testVS();
  nullCube.vsConstants.clear();
  nullCube.ps = std::make_shared<Shader>();
  nullCube.ps->entry = "nullCubePS";
  nullCube.ps->samplerMask = nullCube.ps->cubeSamplerMask = 1;
  setMetalSource(*nullCube.ps, R"MSL(#include <metal_stdlib>
using namespace metal;
fragment float4 nullCubePS(texturecube<float> image [[texture(0)]],sampler smp [[sampler(0)]]){return image.sample(smp,float3(1,0,0));}
)MSL");
  nullCube.psConstants.clear();
  nullCube.raster.depthOn = nullCube.raster.depthWrite =
      nullCube.raster.blendOn = nullCube.raster.scissorOn = false;
  nullCube.raster.colorMask = 15;
  nullCube.effects = {};
  renderer.draw(nullCube);
  nearPixel(renderer.read(nullCube.color), 8, 8, {0, 0, 0, 255},
            "Null cube sampler");
  renderer.present(copy);
  renderer.wait();
  std::puts("[Metal check] GPU: triangle, constants, depth, color mask, "
            "scissor, copy, partial clear, blend, alpha test, views, readback "
            "and submit passed");
#endif
  return fo2CheckMetalAdapter();
}
} // namespace fo2render

extern int fo2CheckMetalMemoryCPU();
namespace fo2render {
#ifndef FO2_NATIVE_ONLY
int checkMetalWaterTrace();
int checkMetalRayTracing(bool gpu=true);
int checkMetalRayTracingScene(const char* directory,bool gpu=true);
int replayTraceMismatch(const char* directory);
#endif

int runBackendFixtures(int argc, char** argv) {
#if !defined(FO2_PRODUCTION) && !defined(FO2_IOS)
    if(argc>1 && std::strcmp(argv[1],"--metal-check-raytracing-water")==0)return fo2render::checkMetalWaterTrace();
    if(argc>1 && std::strcmp(argv[1],"--metal-check-raytracing")==0)return fo2render::checkMetalRayTracing();
    if(argc>1 && std::strcmp(argv[1],"--metal-check-raytracing-cpu")==0)return fo2render::checkMetalRayTracing(false);
    if(argc>1 && std::strcmp(argv[1],"--metal-check-raytracing-scene")==0)return fo2render::checkMetalRayTracingScene(argc>2?argv[2]:nullptr);
    if(argc>1 && std::strcmp(argv[1],"--metal-check-raytracing-scene-cpu")==0)return fo2render::checkMetalRayTracingScene(argc>2?argv[2]:nullptr,false);
    if(argc>1 && std::strcmp(argv[1],"--metal-replay-raytracing")==0)return fo2render::replayTraceMismatch(argc>2?argv[2]:nullptr);
#endif
    if(argc>1 && std::strcmp(argv[1],"--metal-check-memory")==0)return fo2CheckMetalMemoryCPU();
    if(argc>1 && std::strcmp(argv[1],"--metal-check")==0)return fo2render::checkMetalRenderer();
#ifndef FO2_NATIVE_ONLY
    if(argc>1 && std::strcmp(argv[1],"--metal-check-shaders")==0)return fo2render::checkMetalShaders(argc>2?argv[2]:nullptr,false);
    if(argc>1 && std::strcmp(argv[1],"--metal-compile-shaders")==0)return fo2render::checkMetalShaders(argc>2?argv[2]:nullptr,true);
#endif
    return -1;
}
}
