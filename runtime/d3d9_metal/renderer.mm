#include "legacy_indices.h"
#include "../render/host_window.h"
#include "../scene/visibility.h"
#include "../render/instance_batch.h"
#include "../scene/prepared_geometry.h"
#include "../scene/coverage.h"
#include "../scene/diagnostics.h"
#include "../scene/live.h"
#include "../scene/static_batch.h"
#include "../scene/motion.h"
#include "../scene/sky.h"
#include "../scene/exposure.h"
#include "../render/scene_post.h"
#include "../render/post_graph.h"
#include "../render/effect_graph.h"
#include "../render/presentation_graph.h"
#include "../render/shadow_graph.h"
#include "../render/geometry_graph.h"
#include "../render/live_frame_graph.h"
#include "../render/frame_uploads.h"
#include "../render/pass_declarations.h"
#include "../render/frame_schedule.h"
#include "../render/upload_page_ranges.h"
#include "../scene/post_gate.h"
#include "../scene/reflection_capture.h"
#include "../render/vkbd.h"
#include "../render/vkbd_font.h"
#include "../render/commands.h"
#include "../render/diagnostic_ppm.h"
#include "../render/state_keys.h"
#include "../render/material_metrics.h"
#include "trace_capture.h"
#include "../render/shader_capture.h"
#include "../render/validate.h"
#include "../render/upload_ranges.h"
#include "../render/resident_streams.h"
#include "../render/sprite_quad.h"
#include "debug_views.h"
#include "car_probe.h"
#include "vehicle_finish.h"
#include "../render/vehicle_surface.h"
#include "ssr.h"
#include "../render/reflection_mode.h"
#include "material_shader.h"
#include "../render/material_inspection.h"
#include "../render/water.h"
#include "../render/water_replacement.h"
#include "water_shader.h"
#include "shader_code.h"
#include "reflection_weights.h"
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include "hdr_masks.h"
#import <TargetConditionals.h>
#if !TARGET_OS_SIMULATOR && __has_include(<MetalFX/MetalFX.h>) && (!defined(FO2_IOS) || __ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__ >= 160000)
#define FO2_HAS_METALFX 1
#import <MetalFX/MetalFX.h>
#endif
#import <QuartzCore/CAMetalLayer.h>
#if !__has_feature(objc_arc)
#error "The native Metal renderer requires Objective-C ARC"
#endif
#include <SDL2/SDL.h>
#include <SDL2/SDL_metal.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <numeric>
#include "../render/backend_controls.h"
#include "app_activity.h"
#include "device_profile.h"
#include "../render/activity_gate.h"
#include "../render/presentation_fit.h"
#include <chrono>
#include <time.h>
#include <cstring>
#include <dispatch/dispatch.h>
#include <fstream>
#include <mutex>
#include <set>
#include <stdexcept>
#include <unordered_map>

#include "../render/live_trace_scene.h"
#if defined(FO2_IOS) && __ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__ < 170000
#define FO2_ADVANCED_METAL 0
#else
#define FO2_ADVANCED_METAL 1
#endif
#if FO2_ADVANCED_METAL
#include "raytracing_check.h"
#include "trace_scene_check.h"
#include "live_trace_check.h"
#include "trace_updates.h"
#include "water_trace.h"
#else
namespace fo2render {
constexpr bool waterTraceEnabled() { return false; }
constexpr bool liveTraceEnabled() { return false; }
}
#endif
#include "physical_water_bridge.h"
#if FO2_ADVANCED_METAL
static constexpr auto playerLanguage=MTLLanguageVersion3_0;
#else
static constexpr auto playerLanguage=MTLLanguageVersion2_1;
#endif

static std::atomic<bool> debugRaceActive{false},debugViewReady{false},waterViewReady{false};
void fo2MetalSetRaceActive(bool active){debugRaceActive.store(active);if(!active){debugViewReady=false;waterViewReady=false;}}
bool fo2MetalRaceActive(){return debugRaceActive.load();}
bool fo2MetalDebugReady(){return debugViewReady.load();}
bool fo2MetalWaterReady(){return waterViewReady.load();}
void fo2MetalSetDebugReady(bool ready){debugViewReady=ready;}
static std::atomic<bool> waterTraceRequested{true};
static std::atomic<int> waterTraceState{1};
#ifndef FO2_PRODUCTION
static std::atomic<bool> ssrEnabled{true};
void fo2MetalToggleWaterTrace(){if(!fo2render::waterTraceEnabled())return;waterTraceRequested=!waterTraceRequested.load();std::printf("[FO2 RT WATER] F7: %s\n",waterTraceRequested.load()?"on":(fo2render::reflectionSSRPassEnabled()?"off (SSR only)":"off (native base)"));}
const char* fo2MetalWaterTraceLabel(){if(!fo2render::waterTraceEnabled())return "";
  if(fo2render::reflectionMode()==fo2render::ReflectionMode::RT){
    if(waterTraceState.load()==3)return " | RT SCENE FAILED";
    if(!waterTraceRequested.load())return " | RT SCENE OFF [F7]";
    if(!debugRaceActive.load())return " | RT SCENE IDLE";
    return waterTraceState.load()==2?" | RT SCENE ACTIVE [F7]":" | RT SCENE WAITING [F7]";
  }
  if(waterTraceState.load()==3)return fo2render::reflectionSSRPassEnabled()?" | RT WATER FAILED (SSR)":" | RT WATER FAILED (NO SSR)";
  if(!waterTraceRequested.load())return " | RT WATER OFF [F7]";
  if(!debugRaceActive.load())return " | RT WATER IDLE";
  return waterTraceState.load()==2?" | RT WATER ACTIVE [F7]":" | RT WATER WAITING [F7]";}

void fo2MetalToggleSSR(){ssrEnabled=!ssrEnabled.load();std::printf("[FO2 REFLECTIONS] F8: %s (mode=%s)\n",ssrEnabled.load()?"on":"off",fo2render::reflectionModeName());}
bool fo2MetalSSREnabled(){return ssrEnabled.load();}
#else
bool fo2MetalSSREnabled(){return fo2render::reflectionSSRPassEnabled();}
#endif
static SDL_MetalView metalView = nullptr;
void fo2render::prepareWindowView(void *window) {
  if (metalView)
    SDL_Metal_DestroyView(metalView);
  metalView = SDL_Metal_CreateView(static_cast<SDL_Window *>(window));
  if (!metalView)
    throw std::runtime_error(std::string("SDL Metal view: ") + SDL_GetError());
}
void fo2render::destroyWindowView() {
  if (metalView) {
    SDL_Metal_DestroyView(metalView);
    metalView = nullptr;
  }
}
extern bool fo2TestSceneCurtain();
namespace {
#ifdef FO2_IOS
fo2render::ActivityGate appActivity;
std::atomic<bool> benchmarkRequested{false};
constexpr auto benchmarkDuration = std::chrono::seconds(20);
std::set<fo2render::Renderer*> appRenderers;
#endif
}
#ifdef FO2_IOS
void fo2MetalBeginRaceBenchmark() { benchmarkRequested.store(true); }
#endif
void fo2MetalSetAppActive(bool active) {
#ifdef FO2_IOS
  appActivity.setActive(active,[]{for(auto renderer:appRenderers)renderer->wait();});
#else
  (void)active;
#endif
}
#ifdef FO2_IOS
#define FO2_GPU_ACTIVITY auto appActivityLease=appActivity.enter()
#else
#define FO2_GPU_ACTIVITY ((void)0)
#endif
namespace fo2render {
#ifdef FO2_IOS
static thread_local CarProbeCamera pendingProbeCamera;
void setCarProbeCamera(const CarProbeCamera& camera) { pendingProbeCamera=camera; }
#endif
struct GPUBuffer {
  id<MTLBuffer> value;
  uint64_t version = 0;
};
struct GPUImage {
  id<MTLTexture> value, srgb;
  uint64_t version = 0;
};
struct GPUShader {
  id<MTLLibrary> library;
  id<MTLFunction> function;
};
namespace {
fo2fs::path traceCaptureDirectory(){
  const char* enabled=std::getenv("FO2_RT_GEOMETRY_CAPTURE");
  if(!enabled||std::strcmp(enabled,"1"))return {};
  const char* session=std::getenv("FO2_METAL_SESSION_DIR");
  return (session&&*session?fo2fs::path(session):fo2fs::path("work/metal"))/"rt-geometry";
}
static std::runtime_error error(const char *what, NSError *e = nil) {
  return std::runtime_error(
      std::string(what) +
      (e ? ": " + std::string(e.localizedDescription.UTF8String) : ""));
}
MTLCompareFunction compare(Compare c) {
  return static_cast<MTLCompareFunction>(static_cast<unsigned>(c));
}
MTLBlendFactor blend(Blend b) {
  switch (b) {
  case Blend::Zero:
    return MTLBlendFactorZero;
  case Blend::One:
    return MTLBlendFactorOne;
  case Blend::SrcColor:
    return MTLBlendFactorSourceColor;
  case Blend::InvSrcColor:
    return MTLBlendFactorOneMinusSourceColor;
  case Blend::SrcAlpha:
    return MTLBlendFactorSourceAlpha;
  case Blend::InvSrcAlpha:
    return MTLBlendFactorOneMinusSourceAlpha;
  case Blend::DstAlpha:
    return MTLBlendFactorDestinationAlpha;
  case Blend::InvDstAlpha:
    return MTLBlendFactorOneMinusDestinationAlpha;
  case Blend::DstColor:
    return MTLBlendFactorDestinationColor;
  case Blend::InvDstColor:
    return MTLBlendFactorOneMinusDestinationColor;
  case Blend::SrcAlphaSat:
    return MTLBlendFactorSourceAlphaSaturated;
  case Blend::Constant:
    return MTLBlendFactorBlendColor;
  case Blend::InvConstant:
    return MTLBlendFactorOneMinusBlendColor;
  }
  return MTLBlendFactorOne;
}
MTLVertexFormat format(Element t) {
  switch (t) {
  case Element::Float1:
    return MTLVertexFormatFloat;
  case Element::Float2:
    return MTLVertexFormatFloat2;
  case Element::Float3:
    return MTLVertexFormatFloat3;
  case Element::Float4:
    return MTLVertexFormatFloat4;
  case Element::Color:
  case Element::Byte4N:
    return MTLVertexFormatUChar4Normalized;
  case Element::Byte4:
    return MTLVertexFormatUChar4;
  case Element::Short2:
    return MTLVertexFormatShort2;
  case Element::Short4:
    return MTLVertexFormatShort4;
  case Element::Short2N:
    return MTLVertexFormatShort2Normalized;
  case Element::Short4N:
    return MTLVertexFormatShort4Normalized;
  case Element::UShort2N:
    return MTLVertexFormatUShort2Normalized;
  case Element::UShort4N:
    return MTLVertexFormatUShort4Normalized;
  case Element::Half2:
    return MTLVertexFormatHalf2;
  case Element::Half4:
    return MTLVertexFormatHalf4;
  }
  return MTLVertexFormatInvalid;
}
MTLSamplerAddressMode address(AddressMode mode) {
  switch (mode) {
  case AddressMode::Repeat:
    return MTLSamplerAddressModeRepeat;
  case AddressMode::MirrorRepeat:
    return MTLSamplerAddressModeMirrorRepeat;
  case AddressMode::ClampToEdge:
    return MTLSamplerAddressModeClampToEdge;
#if FO2_ADVANCED_METAL
  case AddressMode::ClampToBorder:
    return MTLSamplerAddressModeClampToBorderColor;
  case AddressMode::MirrorClamp:
    return MTLSamplerAddressModeMirrorClampToEdge;
#endif
  default:
    return MTLSamplerAddressModeClampToEdge;
  }
}
const char *blitSource = R"MSL(
#include <metal_stdlib>
using namespace metal;
struct Out {float4 position [[position]];float2 uv;};
vertex Out blitVS(uint id [[vertex_id]]){float2 p=float2((id==1)?3.0:-1.0,(id==2)?3.0:-1.0);return {float4(p,0,1),float2((p.x+1)*0.5,1-(p.y+1)*0.5)};}
fragment float4 blitPS(Out p [[stage_in]],texture2d<float> image [[texture(0)]],constant float4& rect [[buffer(0)]],sampler smp [[sampler(0)]]){return image.sample(smp,rect.xy+p.uv*rect.zw);}
)MSL";
} // namespace
// Keep the scene and the edge-aware resolve at the selected resolution. Only
// limit the ray grid in SSR mode, preserving the existing RT inspection grid.
static constexpr std::pair<uint32_t,uint32_t> reflectionGrid(uint32_t width, uint32_t height, bool ssr) {
  const uint32_t w = (width+1)/2, h = (height+1)/2;
  const uint32_t longest = std::max(w,h);
  constexpr uint32_t limit = 1280;
  if (!ssr || longest <= limit) return {w,h};
  return {std::max(1u,(w*limit + longest/2)/longest),
          std::max(1u,(h*limit + longest/2)/longest)};
}
static_assert(reflectionGrid(5120,2880,true) == std::pair{1280u,720u});
static_assert(reflectionGrid(1921,1081,true) == std::pair{961u,541u});
static_assert(reflectionGrid(2880,5120,true) == std::pair{720u,1280u});
static_assert(reflectionGrid(5120,2880,false) == std::pair{2560u,1440u});

#include "pass_inventory.inc"
struct Renderer::Impl {
  PassInventory inventory;
  struct NativeBuffer {
    std::weak_ptr<const fo2scene::Resource> owner;
    uint64_t revision=0;
    id<MTLBuffer> data=nil;
  };
  std::unordered_map<const fo2scene::Resource*,NativeBuffer> nativeBuffers;
  std::unordered_map<uint64_t,id<MTLRenderPipelineState>> nativePipelines;
  id<MTLLibrary> nativeLibrary=nil;
  id<MTLRenderPipelineState> sunPipeline=nil,leafPipeline=nil;
  id<MTLTexture> sunMap=nil;
  std::weak_ptr<const fo2scene::ShadowView> sunView;
  const bool cullEnabled=std::getenv("FO2_CULL_BASELINE")==nullptr;
  fo2scene::Visibility visibility,sunVisibility;
  struct CullStats {
    uint64_t objects=0,hidden=0,triangles=0,casters=0,unused=0,tiles=0,shadowTriangles=0;
  } culling;
  bool sunFailed=false;
  id<MTLDepthStencilState> nativeDepth=nil;
  std::array<unsigned long long,unsigned(fo2scene::Environment::Bark)+1> environmentDraws{};
  uint64_t puddleDraws=0,directBodyDraws=0,directGlassDraws=0,directTireDraws=0,driverDraws=0,springDraws=0,nativeGroups=0,nativeDraws=0,nativeCreates=0,nativeBytes=0;
  bool nativeFailed=false;
  struct Metrics {
    std::atomic<uint64_t> gpuNs{0}, completed{0}, failed{0};
#ifdef FO2_IOS
    std::atomic<uint64_t> benchmarkGpuNs{0}, benchmarkGpuSamples{0};
#endif
  };
  std::shared_ptr<Metrics> metrics = std::make_shared<Metrics>();
  std::shared_ptr<Image> font;
#ifdef FO2_IOS
  std::vector<double> benchmarkFrames, benchmarkDrawableWaits;
  std::chrono::nanoseconds benchmarkSlotWait{};
  NSInteger benchmarkThermalStart = 0;
  std::chrono::steady_clock::time_point benchmarkStart, benchmarkLast;
  bool benchmarking = false;
  bool reportBenchmark = false;

  void sampleBenchmark(double drawableWaitMs) {
    const auto now = std::chrono::steady_clock::now();
    if (benchmarkRequested.exchange(false)) {
      benchmarkFrames.reserve(1400);
      benchmarkDrawableWaits.reserve(1400);
      benchmarkThermalStart = NSProcessInfo.processInfo.thermalState;
      benchmarking = true;
      benchmarkStart = benchmarkLast = now;
      return;
    }
    if (!benchmarking) return;
    benchmarkFrames.push_back(std::chrono::duration<double, std::milli>(now - benchmarkLast).count());
    benchmarkDrawableWaits.push_back(drawableWaitMs);
    benchmarkLast = now;
    reportBenchmark = now - benchmarkStart >= benchmarkDuration;
  }

  void finishBenchmark() {
    benchmarking = reportBenchmark = false;
    std::sort(benchmarkFrames.begin(), benchmarkFrames.end());
    std::sort(benchmarkDrawableWaits.begin(), benchmarkDrawableWaits.end());
    const auto n = benchmarkFrames.size();
    const auto p95 = static_cast<size_t>(std::ceil(n * .95)) - 1;
    const double elapsedMs = std::accumulate(benchmarkFrames.begin(), benchmarkFrames.end(), 0.0);
    const auto samples = metrics->benchmarkGpuSamples.load();
    const double gpuMs = samples ? metrics->benchmarkGpuNs.load() / (samples * 1e6) : 0;
    NSDictionary* report = @{
      @"frames": @(n), @"duration_s": @(elapsedMs / 1000), @"fps": @(n * 1000 / elapsedMs),
      @"p95_frame_ms": @(benchmarkFrames[p95]), @"gpu_samples": @(samples),
      @"gpu_ms_per_submission": @(gpuMs),
      @"drawable_count": @(layer.maximumDrawableCount),
      @"drawable_wait_ms": @(std::accumulate(benchmarkDrawableWaits.begin(), benchmarkDrawableWaits.end(), 0.0) / n),
      @"p95_drawable_wait_ms": @(benchmarkDrawableWaits[p95]),
      @"gpu_slot_wait_ms_per_frame": @(std::chrono::duration<double, std::milli>(benchmarkSlotWait).count() / n),
      @"thermal_state_start": @(benchmarkThermalStart),
      @"thermal_state_end": @(NSProcessInfo.processInfo.thermalState),
      @"low_power_mode": @(NSProcessInfo.processInfo.lowPowerModeEnabled),
    };
    NSData* json = [NSJSONSerialization dataWithJSONObject:report options:NSJSONWritingPrettyPrinted error:nil];
    if (![json writeToFile:@"benchmark.json" options:NSDataWritingAtomic error:nil])
      std::fprintf(stderr, "[FO2 BENCHMARK] Cannot write benchmark.json\n");
    std::printf("[FO2 BENCHMARK] frames=%zu FPS=%.2f p95=%.2f ms GPU=%.3f ms/submission\n",
                n, n * 1000 / elapsedMs, benchmarkFrames[p95], gpuMs);
  }
#endif
  uint64_t draws = 0, encodeNs = 0;
  const bool profileFrames=std::getenv("FO2_FRAME_PROFILE")!=nullptr;
  uint64_t profileCpu=0,profileDrawable=0,profileSlot=0,profileSubmissions=0;
  uint64_t cpuReportNs=0,cpuReportFrame=0,drawableWaitNs=0,slotWaitNs=0;
  std::chrono::steady_clock::time_point lastReport =
      std::chrono::steady_clock::now();
  id<MTLDevice> device;
  DeviceCapabilities caps;
  TexturePolicy textures;
  id<MTLCommandQueue> queue;
  id<MTLCommandBuffer> command;
  id<MTLRenderCommandEncoder> encoder;
  id<MTLTexture> passColor, passDepth, passMaterial, passVehicle;
  GeometryGraphCache geometryGraphs;
  bool passStencil = false, passSamplesDepth=false;
  std::shared_ptr<Image> null2D, nullCube;
  uint64_t passes = 0;
  CAMetalLayer *layer = nil;
  const bool reuseMaterials=materialReuseEnabled();
  MaterialStats materialStats;
  StateTable<id<MTLRenderPipelineState>> pipelines;
  std::unordered_map<uint32_t, id<MTLRenderPipelineState>> blitPipelines;
  StateTable<id<MTLDepthStencilState>> depths;
  StateTable<id<MTLSamplerState>> samplers;
  id<MTLLibrary> blitLibrary;
  dispatch_semaphore_t slots = dispatch_semaphore_create(2);
  uint64_t frames = 0;
  unsigned reflectionInspections=0;
  std::shared_ptr<Shader> inspectionDepthPS;
  const bool physicalPuddlesEnabled=waterTraceEnabled();
  PhysicalWaterBridge physicalWater{physicalPuddlesEnabled||reflectionMode()==ReflectionMode::SSR};
  TraceCapture traceCapture{traceCaptureDirectory()};
  LiveTraceScene liveTrace{liveTraceEnabled()&&!waterTraceEnabled(),5,0,{},120,true};
  bool rtWaterOn=FO2_ADVANCED_METAL && waterTraceEnabled();
  LiveTraceScene waterTraceScene{waterTraceEnabled(),1,0,{},1,true,true,reflectionMode()==ReflectionMode::RT};
#if FO2_ADVANCED_METAL
  std::unique_ptr<WaterTrace> waterTrace;
#endif
  std::optional<LiveTraceSnapshot> selectedWaterTrace;
  std::shared_ptr<Image> currentWaterTrace,primaryColor,primarySurface,submergedTiles,refractionUV;
  uint64_t currentWaterTraceFrame=0,rtInspectionFrame=0;
  unsigned rtAutoInspections=0;
  bool rayOnlyInspected=false;
  bool detachedInspected=false;
  std::shared_ptr<Shader> inspectionReflectionPS;
  std::array<std::shared_ptr<Shader>,2> inspectionWeightPS;
  // Do not create native threads during guest startup/video initialization.
  // The first fully collected racing scene creates the worker lazily.
#if FO2_ADVANCED_METAL
  std::unique_ptr<TraceUpdates> traceUpdates;
#endif
  bool traceWasRacing=false;
  uint32_t width = 1280, height = 800;
  bool debugEnabled=false,debugValid=false,debugCaptureColor=false,debugCaptureMaterials=false;
  std::shared_ptr<Image> debugSource,debugDepth,debugOutput,debugColorSource,debugScene,ssrHalf,materialLive,materialSaved;
  std::shared_ptr<Image> vehicleLive,vehicleSaved;
  bool vehicleWritten=false,vehicleSelected=false;
  std::shared_ptr<Shader> debugVS,debugPS,ssrPS,ssrCompositePS;
#ifdef FO2_IOS
  std::unique_ptr<CarReflectionProbe> carProbe;
  bool carProbeFailed=false;
#endif
  std::shared_ptr<Image> carProbeAtlas;
  std::array<float,16> activeProbeConstants{};
  std::shared_ptr<Image> lateScene,lateSceneColorSource,lateSceneDepthSource;
  bool lateSceneReady=false;
  std::unordered_map<std::string,std::shared_ptr<Shader>> materialShaders;
  std::array<uint64_t,size_t(MaterialCue::Count)> materialDraws{};
  std::shared_ptr<Image> sceneCurtain;
  static bool cleanRTWater(){
    return waterLegacyCubeDisabled() && reflectionMode()==ReflectionMode::RT;
  }
  struct WaterReplacementAudit {uint64_t physical=0,window=0,blend=0,alphaTest=0,fill=0,srgb=0,eligible=0,straightAlpha=0;unsigned lastSrc=0,lastDst=0,lastBlend=0;};
  struct WaterLayer {bool active=false,pool=false;std::shared_ptr<Image> sourceColor,sourceDepth,normals,depth,color,legacy;std::array<float,3> poolNormal{};WaterReplacementAudit replacement;};
  static bool enablePoolRefraction(Draw& draw,const WaterLayer* water){
    if(!water||water->poolNormal==std::array<float,3>{}||!waterTraceRequested.load()||reflectionMode()!=ReflectionMode::RT)return false;
    std::copy(water->poolNormal.begin(),water->poolNormal.end(),draw.effects.begin()+48);
    draw.effects[58]=1;return true;
  }
  std::array<WaterLayer,4> waterLayers;
  WaterLayer* selectedWater() {
    for (auto& layer:waterLayers)
      if (layer.active && layer.sourceColor==selectedColorSource && layer.sourceDepth==selectedDepthSource)
        return &layer;
    return nullptr;
  }
  std::unordered_map<std::string,std::shared_ptr<Shader>> legacyWaterShaders;
  std::shared_ptr<Shader> legacyWaterShader(const std::shared_ptr<Shader>& original,bool replacement,bool poolDepthPriority=false){
    auto key=pipelineShaderIdentity(*original)+(poolDepthPriority?":pool-depth-priority":replacement?":replace-water":":zero-water");
    auto found=legacyWaterShaders.find(key);if(found!=legacyWaterShaders.end())return found->second;
    if(legacyWaterShaders.size()>=32)throw std::runtime_error("Water replacement shader budget exceeded");
    auto shader=std::make_shared<Shader>(*original);shader->materialVariant.reset();shader->waterVariant.reset();
    if(poolDepthPriority)shader->samplerMask|=3u<<14;
    setMetalSource(*shader, replacement?waterLegacyWindowSource(metalSource(*original),poolDepthPriority):waterLegacyZeroSource(metalSource(*original)));
    return legacyWaterShaders.emplace(key,shader).first->second;
  }
  std::shared_ptr<Shader> waterRemovalShader(const std::shared_ptr<Shader>& original){
    auto key=pipelineShaderIdentity(*original)+":remove-water-cube";
    auto found=legacyWaterShaders.find(key);if(found!=legacyWaterShaders.end())return found->second;
    if(legacyWaterShaders.size()>=32)throw std::runtime_error("Water removal shader budget exceeded");
    auto shader=std::make_shared<Shader>(*original);shader->materialVariant.reset();shader->waterVariant.reset();
    setMetalSource(*shader, waterLegacyRemovalSource(metalSource(*original)));
    return legacyWaterShaders.emplace(key,shader).first->second;
  }
  bool poolOverlayReported=false;
  uint64_t waterCubeRemovedDraws=0,waterCubeRemovalErrors=0;
  std::shared_ptr<Image> selectedColorSource,selectedDepthSource;
  uint64_t waterDraws=0,waterDropped=0,liveSSRDraws=0;
  std::shared_ptr<Shader> materialShader(const std::shared_ptr<Shader>& original){
    if(original->materialVariant)return original->materialVariant;
    auto key=pipelineShaderIdentity(*original);key+=original->terrainSpecularMask?":terrain":":uniform";auto found=materialShaders.find(key);
    if(found!=materialShaders.end()){original->materialVariant=found->second;return found->second;}
    auto shader=std::make_shared<Shader>(*original);
    auto surface=(original==bodyPS || reflectionMode()==ReflectionMode::RT)?original->rtSurface:MaterialCue::Unknown;
    setMetalSource(*shader, materialOutputSource(metalSource(*original),original->terrainSpecularMask,surface));
    original->materialVariant=materialShaders.emplace(key,shader).first->second;return original->materialVariant;
  }
  bool sceneDraw(const Draw& d)const{
    return debugEnabled&&d.debugProjection.valid&&d.depth&&d.raster.depthOn&&d.raster.depthWrite&&
       d.color->width==width&&d.color->height==height&&d.depth->width==width&&d.depth->height==height&&
       d.raster.viewport[0]==0&&d.raster.viewport[1]==0&&d.raster.viewport[2]==width&&d.raster.viewport[3]==height;
  }
  bool materialSceneDraw(const Draw& d)const{
    const bool same=debugSource==d.depth&&debugColorSource==d.color;
    return d.captureMaterial&&debugCaptureMaterials&&debugEnabled&&d.depth&&d.raster.depthOn&&
      d.color->width==width&&d.color->height==height&&d.depth->width==width&&d.depth->height==height&&
      d.raster.viewport[0]==0&&d.raster.viewport[1]==0&&d.raster.viewport[2]==width&&d.raster.viewport[3]==height&&
      ((d.raster.depthWrite&&(d.debugProjection.valid||same))||(!d.raster.depthWrite&&same&&d.material.cue!=MaterialCue::Unknown));
  }
  std::shared_ptr<Image> colorImage(){auto out=std::make_shared<Image>();out->width=width;out->height=height;out->rgba={Bytes(size_t(width)*height*4)};return out;}
  DebugProjection pendingProjection,selectedProjection;
  std::array<float,2> pendingShift{},selectedShift{};
  uint64_t pendingWeight=0,bestWeight=0,projectionWeight=0;
  void resetDebugFrame(){vehicleWritten=vehicleSelected=false;refractionUV.reset();submergedTiles.reset();primaryColor.reset();primarySurface.reset();currentWaterTrace.reset();selectedWaterTrace.reset();lateSceneReady=false;lateSceneColorSource.reset();lateSceneDepthSource.reset();for(auto& layer:waterLayers){layer.active=false;layer.sourceColor.reset();layer.sourceDepth.reset();}selectedColorSource.reset();selectedDepthSource.reset();debugSource.reset();debugColorSource.reset();pendingWeight=bestWeight=projectionWeight=0;debugValid=false;}
  void saveDebugDepth(){
    if(debugSource&&pendingWeight>bestWeight){
      if(!debugDepth||debugDepth->width!=debugSource->width||debugDepth->height!=debugSource->height||
         debugDepth->stencil!=debugSource->stencil){
        debugDepth=std::make_shared<Image>();debugDepth->width=debugSource->width;
        debugDepth->height=debugSource->height;debugDepth->depth=true;debugDepth->stencil=debugSource->stencil;
      }
      endPass();begin();
      std::vector<TexturePair> images{{image(debugSource),image(debugDepth)}};
      if (debugCaptureColor && debugColorSource) {
        if (!debugScene || debugScene->width!=width || debugScene->height!=height) debugScene=colorImage();
        images.emplace_back(image(debugColorSource),image(debugScene));
      }
      vehicleSelected=vehicleWritten;
      if (vehicleWritten) {
        if (!vehicleSaved || vehicleSaved->width!=width || vehicleSaved->height!=height) vehicleSaved=colorImage();
        images.emplace_back(image(vehicleLive),image(vehicleSaved));
      }
      if (debugCaptureMaterials && materialLive) {
        if (!materialSaved || materialSaved->width!=width || materialSaved->height!=height) materialSaved=colorImage();
        images.emplace_back(image(materialLive),image(materialSaved));
      }
      copyImages("snapshot",images,"graph-snapshot",FramePlan::Lifetime::Imported);
      bestWeight=pendingWeight;selectedColorSource=debugColorSource;selectedDepthSource=debugSource;selectedProjection=pendingProjection;selectedShift=pendingShift;debugValid=true;
      selectedWaterTrace=rtWaterOn&&waterTraceRequested.load()?waterTraceScene.copyDisplayFrame(frames,selectedColorSource,selectedDepthSource,selectedProjection.values):std::nullopt;
    }
    vehicleWritten=false;
    debugSource.reset();debugColorSource.reset();pendingWeight=projectionWeight=0;
  }
  void noteDebugDraw(const Draw& d){
    if(!sceneDraw(d))return;
    if(debugSource!=d.depth || (debugCaptureColor&&debugColorSource!=d.color)){saveDebugDepth();debugSource=d.depth;debugColorSource=d.color;}
    pendingWeight+=uint64_t(d.count)*d.instanceCount;
    if(d.count>projectionWeight){projectionWeight=d.count;pendingProjection=d.debugProjection;
      pendingShift={d.effects[20],d.effects[21]};}
  }

  // Constants and streamed geometry share command-scoped upload pages.
  struct UniformPage {
    id<MTLBuffer> buffer;
    size_t used = 0;
  };
  struct UniformPool {
    std::mutex mutex;
    std::vector<std::shared_ptr<UniformPage>> free;
    size_t cachedBytes=0;
  };
  struct UniformSlice {
    id<MTLBuffer> buffer;
    NSUInteger offset;
  };
  const bool streamGeometry=std::getenv("FO2_BUFFER_BASELINE")==nullptr;
  const bool measureBuffers=std::getenv("FO2_BUFFER_STATS")!=nullptr;
  struct BufferStats {
    uint64_t creates=0,bytes=0,pages=0,reused=0,hits=0,saved=0;
  } uploads;
  UploadRanges<UniformSlice> ranges;
  const bool keepStreams=streamGeometry && !std::getenv("FO2_STREAM_BASELINE");
  ResidentStreams<id<MTLBuffer>> residentStreams;
  struct StreamStats {
    uint64_t scene=0,other=0,served=0,uploaded=0,creates=0,hits=0;
  } streams;
  const bool compactSprites=streamGeometry && !std::getenv("FO2_QUAD_BASELINE");
  struct QuadStats {
    uint64_t sprites=0,overlay=0,other=0,indices=0,packed=0,saved=0,reused=0;
  } quads;
  struct LastQuad {
    std::weak_ptr<Buffer> owner;
    uint64_t version=0;
    size_t start=0,end=0;
    UniformSlice slice{};
  } lastQuad;

  UniformSlice compactQuad(const Draw& d,size_t end) {
    size_t start;
    if (!compactSprites || !spriteQuadRange(d,end,start)) return {};
    const auto& source=d.streams[0];
    const size_t size=end-start;
    if (lastQuad.start==start && lastQuad.end==end && lastQuad.version==source->version &&
        lastQuad.owner.lock()==source) {
        if (measureBuffers) {
            ++uploads.hits;
            uploads.saved+=size;
            ++quads.reused;
        }
        return lastQuad.slice;
    }
    const auto* src=source->bytes.data()+start;
    if (!SpriteQuad::compatible(src,size)) return {};
    const size_t bytes=size/SpriteQuad::inputBytes*sizeof(SpriteQuad);
    auto slice=allocateUniforms(bytes);
    SpriteQuad::pack(static_cast<uint8_t*>(slice.buffer.contents)+slice.offset,src,size);
    copiedSlice(slice.buffer,slice.offset,bytes);
    lastQuad={source,source->version,start,end,slice};
    if (measureBuffers) {
        uploads.bytes+=bytes;
        streams.other+=bytes;
        quads.sprites+=bytes;
        ++quads.packed;
        quads.saved+=size-bytes;
    }
    return slice;
  }

  template<class T>
  UniformSlice stream(const std::shared_ptr<T>& owner,uint64_t version,const Bytes& bytes,
                      size_t offset,size_t size,bool scene=false,Draw::StreamKind kind=Draw::StreamKind::Other,bool index=false) {
    if (offset>bytes.size() || size>bytes.size()-offset || !size)
      throw error("Invalid geometry upload range");
    auto copy=[&] {
      if (measureBuffers) (scene ? streams.scene : streams.other)+=size;
      if (measureBuffers && !scene) {
          if (index) quads.indices+=size;
          else if (kind==Draw::StreamKind::Sprites) quads.sprites+=size;
          else if (kind==Draw::StreamKind::Overlay) quads.overlay+=size;
          else quads.other+=size;
      }
      if (scene && keepStreams && owner && version) {
        // Only versioned scene snapshots are eligible. Never overwrite a
        // buffer already referenced by motion replay or a pending command.
        auto resident=residentStreams.bind(owner,version,frames,bytes.size(),offset,size,
            [&](size_t shift,size_t length) {
                auto buffer=[device newBufferWithBytes:bytes.data()+shift length:length
                                               options:MTLResourceStorageModeShared];
                if (buffer) {
                    ++nativeCreates;
                    copiedBuffer(buffer);
                    nativeBytes+=length;
                    if (measureBuffers) {
                        ++uploads.creates;
                        uploads.bytes+=length;
                        ++streams.creates;
                        streams.uploaded+=length;
                    }
                }
                return buffer;
            });
        if (resident) {
            if (measureBuffers) { ++streams.hits; streams.served+=size; }
            return UniformSlice{resident,offset-(offset&2)};
        }
      }
      if (scene) nativeBytes+=size;
      if (measureBuffers) uploads.bytes+=size;
      return uniforms(bytes.data()+offset,size);
    };
    if (!streamGeometry || !owner) return copy();
    bool copied=false;
    auto slice=ranges.bind(owner,version,offset,size,[&] { copied=true;return copy(); });
    if (measureBuffers && !copied) { ++uploads.hits;uploads.saved+=size; }
    return slice;
  }
  std::shared_ptr<UniformPool> uniformPool = std::make_shared<UniformPool>();
  std::vector<std::shared_ptr<UniformPage>> uniformPages;
  UniformSlice uniforms(const void *bytes, size_t size) {
    auto slice=allocateUniforms(size);
    std::memcpy(static_cast<uint8_t*>(slice.buffer.contents)+slice.offset,bytes,size);
    copiedSlice(slice.buffer,slice.offset,size);
    return slice;
  }
  UniformSlice allocateUniforms(size_t size) {
    begin();
    if (size>SIZE_MAX-255) throw error("Uniform alignment overflow");
    const size_t aligned = (size + 255) & ~size_t(255);
    if (!caps.fitsBuffer(std::max<size_t>(256 * 1024, aligned)))
      throw error("Uniform page exceeds device limit");
    if (uniformPages.empty() || aligned > uniformPages.back()->buffer.length - uniformPages.back()->used) {
      std::shared_ptr<UniformPage> page;
      {
        std::lock_guard<std::mutex> lock(uniformPool->mutex);
        auto &free = uniformPool->free;
        auto found = std::find_if(free.begin(), free.end(), [&](const auto &p) {
          return p->buffer.length >= aligned;
        });
        if (found != free.end()) {
          page = *found;
          uniformPool->cachedBytes-=page->buffer.length;
          if (measureBuffers) ++uploads.reused;
          free.erase(found);
        }
      }
      if (!page) {
        page = std::make_shared<UniformPage>();
        page->buffer =
            [device newBufferWithLength:std::max<size_t>(256 * 1024, aligned)
                                options:MTLResourceStorageModeShared];
        if (!page->buffer)
          throw error("Metal uniform page allocation");
        page->buffer.label = @"FlatOut 2 frame uploads";
        if (measureBuffers) ++uploads.pages;
      }
      if (!liveFrame.inPresentation()) frameUploads.checkout(bufferKey(page->buffer));
      if (inventory.enabled) inventory.checkout(page->buffer);
      page->used = 0;
      uniformPages.push_back(page);
    }
    auto &page = uniformPages.back();
    auto offset = page->used;
    page->used += aligned;
    return {page->buffer, offset};
  }
  Impl() {
    device = MTLCreateSystemDefaultDevice();
    if (!device)
      throw error("Metal device unavailable");
    caps.limits=fo2metal::limits;
#if FO2_ADVANCED_METAL
    caps.bc123=device.supportsBCTextureCompression;
    caps.astcLdr4x4=[device supportsFamily:MTLGPUFamilyApple2];
    caps.rayTracing=device.supportsRaytracing;
    caps.unifiedMemory=device.hasUnifiedMemory;
#else
    caps.astcLdr4x4=[device supportsFeatureSet:MTLFeatureSet_iOS_GPUFamily2_v1];
    caps.unifiedMemory=true;
#endif
    caps.maxBufferBytes=device.maxBufferLength;
    textures=fo2render::texturePolicy(caps,std::getenv("FO2_DISABLE_BC")!=nullptr,reflectionRTEnabled());
    std::fprintf(stderr,"[FO2 GPU] bc123=%d astc4x4=%d rt_api=%d unified=%d max_buffer=%llu use_bc=%d allow_astc=%d\n",
                 caps.bc123,caps.astcLdr4x4,caps.rayTracing,caps.unifiedMemory,
                 (unsigned long long)caps.maxBufferBytes,textures.bc123,textures.astcLdr4x4);
    queue = [device newCommandQueue];
    if (!queue)
      throw error("Metal command queue unavailable");
    NSError *e = nil;
    MTLCompileOptions *options = [MTLCompileOptions new];
    options.fastMathEnabled = NO;
    options.languageVersion = playerLanguage;
    blitLibrary =
        [device newLibraryWithSource:[NSString stringWithUTF8String:blitSource]
                             options:options
                               error:&e];
    if (!blitLibrary)
      throw error("Metal blit shader", e);
    std::printf("[Metal] device: %s\n", device.name.UTF8String);
    const char *api = std::getenv("MTL_DEBUG_LAYER"),
               *gpu = std::getenv("MTL_SHADER_VALIDATION");
    std::printf("[Metal] validation environment: API=%s GPU=%s\n",
                api ? api : "unset", gpu ? gpu : "unset");
  }
  void begin() {
    if (metrics->failed.load())
      throw error(
          "A previous Metal GPU submission failed; see GPU validation log");
    if (!command) {
      const auto slotRequested=std::chrono::steady_clock::now();
      dispatch_semaphore_wait(slots, DISPATCH_TIME_FOREVER);
      const auto slotWait=std::chrono::steady_clock::now()-slotRequested;
      slotWaitNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(slotWait).count();
#ifdef FO2_IOS
      if (benchmarking) benchmarkSlotWait += slotWait;
#endif
      command = [queue commandBuffer];
      command.label = @"FlatOut 2 frame";
    }
  }
#include "scene_pass_profile.inc"
#include "frame_storage.inc"
#include "live_frame.inc"
#include "scene_batches.inc"
#include "scene_post.inc"
#include "scene_smaa.inc"
#include "scene_taa.inc"
#include "scene_transient.inc"
#include "scene_resolve.inc"
#include "scene_unified.inc"
#include "scene_atmosphere.inc"
#include "scene_cube.inc"
#include "scene_motion.inc"
#include "scene_metalfx.inc"
#include "vehicle_body.inc"
  void endPass(bool resumeLayer=false) {
    if (encoder) {
      finishGeometry();
      bindings={};
      if (hdrOutput && !resumeLayer) {resolveLayer();unifiedActive=false;}
      encoder = nil;
      passColor = nil;
      passDepth = nil;
      passVehicle = nil;
      passMaterial = nil;
    }
  }
  std::shared_ptr<Image> nullImage(bool cube) {
    auto &image = cube ? nullCube : null2D;
    if (!image) {
      image = std::make_shared<Image>();
      image->faces = cube ? 6 : 1;
      image->rgba.resize(image->faces, Bytes{0, 0, 0, 255});
    }
    return image;
  }
  void submit(bool wait) {
    liveFrame.flushUploads();
    if (!command)
      return;
    endPass();
    if (liveFrame.inPresentation()) commitCommands(wait);
    else liveFrame.issue({wait ? "wait" : "submit",
        wait ? FramePlan::Operation::Wait : FramePlan::Operation::Submit,true},[&]{commitCommands(wait);});
  }
  void commitCommands(bool wait) {
    id<MTLCommandBuffer> submitted = command;
    if (inventory.enabled) inventory.declare(wait ? "wait" : "submit",{},{},{},
        wait ? FramePlan::Operation::Wait : FramePlan::Operation::Submit);
    if (inventory.enabled) inventory.start(wait ? "wait" : "submit",
        wait ? FramePlan::Operation::Wait : FramePlan::Operation::Submit);
    auto sem = slots;
    auto stats = metrics;
    ranges.clear();
    lastQuad={};
    auto pages = std::move(uniformPages);
    uniformPages.clear();
    // A readback can split a frame before motion replay. Never recycle
    // these pages: retained slices and Metal keep the buffers alive instead.
    if (!moving.empty()) pages.clear();
    auto pool = uniformPool;
#ifdef FO2_IOS
    const bool measureGpu = benchmarking;
    dispatch_semaphore_t benchmarkSubmitted = reportBenchmark ? dispatch_semaphore_create(0) : nullptr;
#endif
    const uint64_t profileFrame=profileFrames ? frames+1 : 0;
    const uint64_t submission=profileFrames ? ++profileSubmissions : 0;
#ifndef FO2_IOS
    auto samples=std::move(passSamples);
#endif
    [submitted addCompletedHandler:^(id<MTLCommandBuffer> b) {
#ifndef FO2_IOS
      if (samples && b.status==MTLCommandBufferStatusCompleted) samples->report(profileFrame,submission);
#endif
      if (b.status == MTLCommandBufferStatusError) {
        stats->failed.fetch_add(1);
        fprintf(stderr, "[Metal] GPU error: %s\n",
                b.error.localizedDescription.UTF8String);
      }
      if (b.GPUEndTime > b.GPUStartTime) {
        const auto ns = uint64_t((b.GPUEndTime - b.GPUStartTime) * 1e9);
        stats->gpuNs.fetch_add(ns);
        if (profileFrame)
            std::fprintf(stderr,"[FO2 GPU TIME] frame=%llu submission=%llu ns=%llu\n",
                         profileFrame,submission,ns);
#ifdef FO2_IOS
        if (measureGpu && b.status == MTLCommandBufferStatusCompleted) {
          stats->benchmarkGpuNs.fetch_add(ns);
          stats->benchmarkGpuSamples.fetch_add(1);
        }
#endif
      }
      stats->completed.fetch_add(1);
      {
        std::lock_guard<std::mutex> lock(pool->mutex);
        for (auto &page : pages) {
          if (page->buffer.length>(16u<<20)-pool->cachedBytes) continue;
          pool->cachedBytes+=page->buffer.length;
          pool->free.push_back(page);
        }
      }
      dispatch_semaphore_signal(sem);
#ifdef FO2_IOS
      if (benchmarkSubmitted) dispatch_semaphore_signal(benchmarkSubmitted);
#endif
    }];
    [submitted commit];
    command = nil;
#ifdef FO2_IOS
    if (benchmarkSubmitted) {
      dispatch_semaphore_wait(benchmarkSubmitted, DISPATCH_TIME_FOREVER);
      finishBenchmark();
    }
#endif
    if (wait) {
      [submitted waitUntilCompleted];
      if (submitted.status == MTLCommandBufferStatusError)
        throw error("Metal command failed", submitted.error);
    }
  }
  id<MTLBuffer> buffer(const std::shared_ptr<Buffer> &b) {
    if (!b)
      return nil;
    auto p = b->allocation.get();
    if (!p) {
      p = std::make_shared<GPUBuffer>();
      b->allocation.set(p);
    }
    if (p->version != b->version) {
      const auto bytes=b->bytes.size();
      if (!caps.fitsBuffer(bytes ? bytes : 1)) throw error("Buffer exceeds device limit");
      p->value = bytes ? [device newBufferWithBytes:b->bytes.data() length:bytes options:MTLResourceStorageModeShared]
                       : [device newBufferWithLength:1 options:MTLResourceStorageModeShared];
      if (!p->value)
        throw error("Metal buffer allocation");
      if (measureBuffers) { ++uploads.creates;uploads.bytes+=b->bytes.size(); }
      copiedBuffer(p->value);
      p->version = b->version;
    }
    return p->value;
  }
  static MTLPixelFormat blockPixelFormat(Image::Blocks type,bool srgb) {
    switch (type) {
#if FO2_ADVANCED_METAL
      case Image::Blocks::BC1: return srgb ? MTLPixelFormatBC1_RGBA_sRGB : MTLPixelFormatBC1_RGBA;
      case Image::Blocks::BC2: return srgb ? MTLPixelFormatBC2_RGBA_sRGB : MTLPixelFormatBC2_RGBA;
      case Image::Blocks::BC3: return srgb ? MTLPixelFormatBC3_RGBA_sRGB : MTLPixelFormatBC3_RGBA;
#endif
      case Image::Blocks::ASTC4x4: return srgb ? MTLPixelFormatASTC_4x4_sRGB : MTLPixelFormatASTC_4x4_LDR;
    }
    throw error("Invalid compressed texture format");
  }
  id<MTLTexture> image(const std::shared_ptr<Image> &image) {
    if (!image)
      return nil;
    auto p = image->allocation.get();
    if (!p) {
      p = std::make_shared<GPUImage>();
      image->allocation.set(p);
    }
    if (image->parent) {
      auto parent = this->image(image->parent);
      if (p->version != image->parent->version) {
        p->value = [parent
            newTextureViewWithPixelFormat:parent.pixelFormat
                              textureType:MTLTextureType2D
                                   levels:NSMakeRange(image->baseLevel, 1)
                                   slices:NSMakeRange(image->baseFace, 1)];
        if (!p->value)
          throw error("Metal texture view allocation");
        p->srgb = nil;
        p->version = image->parent->version;
      }
      return p->value;
    }
    if (p->version != image->version) {
      MTLTextureDescriptor *d = [MTLTextureDescriptor new];
      d.textureType = image->faces == 6 ? MTLTextureTypeCube : MTLTextureType2D;
      d.width = image->width;
      d.height = image->height;
      d.mipmapLevelCount = image->levels;
      if (!caps.limits.fitsTexture(image->width,image->height))
        throw error("Texture dimensions outside profile");
      d.pixelFormat=MTLPixelFormatRGBA8Unorm;
      if (image->depth) {
        switch (caps.limits.depth.select(image->stencil)) {
          case DepthFormat::D32F: d.pixelFormat=MTLPixelFormatDepth32Float; break;
          case DepthFormat::D32FS8: d.pixelFormat=MTLPixelFormatDepth32Float_Stencil8; break;
          default: throw error("Unsupported depth attachment");
        }
      }
      d.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget |
                MTLTextureUsagePixelFormatView;
      if (image->blocks) {
        if (image->faces!=1 || image->depth || !caps.supports(image->blockFormat))
          throw error("Unsupported compressed texture");
        d.pixelFormat=blockPixelFormat(image->blockFormat,false);
        d.usage=MTLTextureUsageShaderRead | MTLTextureUsagePixelFormatView;
      }
      d.storageMode =
          image->depth ? MTLStorageModePrivate : MTLStorageModeShared;
      p->value = [device newTextureWithDescriptor:d];
      if (!p->value)
        throw error("Metal texture allocation");
      if (image->blocks) {
        // Compressed mip chains own immutable bytes. Keep the new texture
        // and chain alive independently of subsequent guest handle reuse.
        auto target=p->value;
        const auto& chain=image->blocks;
        const auto format=image->blockFormat;
        const unsigned blockBytes=format==Image::Blocks::BC1 ? 8 : 16;
        for (unsigned mip=0;mip<image->levels;++mip) {
          size_t w=std::max(1u,image->width>>mip),h=std::max(1u,image->height>>mip);
          if (chain->at(mip).size()!=((w+3)/4)*blockBytes*((h+3)/4))
            throw error("Bad compressed mip size");
        }
        auto upload=[target,chain,format,blockBytes] {
          for (unsigned mip=0;mip<target.mipmapLevelCount;++mip) {
            auto w=std::max<NSUInteger>(1,target.width>>mip),h=std::max<NSUInteger>(1,target.height>>mip);
            const auto& blocks=chain->at(mip);
            [target replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:mip
                        withBytes:blocks.data() bytesPerRow:((w+3)/4)*blockBytes];
            if (std::getenv("FO2_CONTENT_TRACE"))
              std::fprintf(stderr,"[FO2 METAL %s] format=%u mip=%u bytes=%zu\n",
                  format==Image::Blocks::ASTC4x4 ? "ASTC" : "BC",unsigned(target.pixelFormat),mip,blocks.size());
          }
        };
        if (liveFrame.inPresentation()) upload();
        else liveFrame.deferTexture(frameImage(target,FramePlan::Lifetime::Transient),std::move(upload));
      } else if (!image->depth) {
        auto upload=[&] {
          for (uint32_t face=0;face<image->faces;++face)
            for (uint32_t mip=0;mip<image->levels;++mip) {
              size_t i=face*image->levels+mip;
              uint32_t w=std::max(1u,image->width>>mip),h=std::max(1u,image->height>>mip);
              if (i>=image->rgba.size() || image->rgba[i].size()<size_t(w)*h*4) continue;
              [p->value replaceRegion:MTLRegionMake2D(0,0,w,h) mipmapLevel:mip slice:face
                            withBytes:image->rgba[i].data() bytesPerRow:w*4 bytesPerImage:w*h*4];
            }
        };
        bool populated=false;
        for (size_t i=0;i<image->rgba.size() && i<size_t(image->faces)*image->levels;++i) {
          auto mip=i%image->levels;
          if (image->rgba[i].size()>=size_t(std::max(1u,image->width>>mip))*std::max(1u,image->height>>mip)*4) {
            populated=true;
            break;
          }
        }
        if (populated) {
          if (liveFrame.inPresentation()) upload();
          else liveFrame.issue({"texture-upload",FramePlan::Operation::Upload,false,{},{},
                                {frameImage(p->value,FramePlan::Lifetime::Transient)}},upload);
        }
      }
      p->srgb = nil;
      p->version = image->version;
    }
    return p->value;
  }
  id<MTLTexture> formatImage(const std::shared_ptr<Image> &value, bool srgb) {
    auto base = image(value);
    if (!base || !srgb || value->depth)
      return base;
    auto p = value->allocation.get();
    if (!p->srgb) {
      const auto& source=value->parent ? value->parent : value;
      const auto format=source->blocks ? blockPixelFormat(source->blockFormat,true)
                                       : MTLPixelFormatRGBA8Unorm_sRGB;
      p->srgb=[base newTextureViewWithPixelFormat:format];
    }
    if (!p->srgb)
      throw error("Metal sRGB view creation");
    return p->srgb;
  }
  id<MTLFunction> shader(const std::shared_ptr<Shader> &s) {
    if (!s)
      throw error("Missing Metal shader");
    auto p = s->allocation.get();
    if (!p) {
      p = std::make_shared<GPUShader>();
      NSError *e = nil;
      MTLCompileOptions *options = [MTLCompileOptions new];
      options.fastMathEnabled = NO;
      options.languageVersion = playerLanguage;
      p->library = [device
          newLibraryWithSource:[NSString stringWithUTF8String:metalSource(*s).c_str()]
                       options:options
                         error:&e];
      if (!p->library) {
        std::error_code ec;
        fo2fs::create_directories("work/metal/failures", ec);
        std::ofstream("work/metal/failures/" + std::to_string(s->hash) +
                      ".metal")
            << metalSource(*s);
        throw error("MSL compile failed", e);
      }
      p->function = [p->library
          newFunctionWithName:[NSString stringWithUTF8String:s->entry.c_str()]];
      if (!p->function)
        throw error("Metal entry point missing");
      s->allocation.set(p);
    }
    return p->function;
  }
  id<MTLSamplerState> sampler(const Sampler &s) {
    if (measureBuffers) ++materialStats.sampler;
    unsigned hint=unsigned(s.address[0])+5*unsigned(s.address[1])+13*unsigned(s.address[2])+17*s.minLinear+
                  19*s.magLinear+23*s.mipLinear+29*s.mipEnabled;
    return samplers.resolve(hint,36,reuseMaterials,measureBuffers ? &materialStats.samplerHits : nullptr,
        [&](auto& key){ samplerFields(key,s); },
        [&](const std::string&){ return createSampler(s); });
  }
  id<MTLSamplerState> createSampler(const Sampler& s) {
    MTLSamplerDescriptor *d = [MTLSamplerDescriptor new];
    d.sAddressMode = address(s.address[0]);
    d.tAddressMode = address(s.address[1]);
    d.rAddressMode = address(s.address[2]);
    d.minFilter = s.minLinear ? MTLSamplerMinMagFilterLinear
                              : MTLSamplerMinMagFilterNearest;
    d.magFilter = s.magLinear ? MTLSamplerMinMagFilterLinear
                              : MTLSamplerMinMagFilterNearest;
    d.mipFilter =
        s.mipLinear ? MTLSamplerMipFilterLinear : MTLSamplerMipFilterNearest;
    d.lodMinClamp = s.minLod;
    d.lodMaxClamp = s.mipEnabled ? 1000.0f : s.minLod;
    d.maxAnisotropy = std::max(1u, std::min(16u, uint32_t(s.maxAnisotropy)));
    return [device newSamplerStateWithDescriptor:d];
  }
  id<MTLDepthStencilState> depth(const Raster &r) {
    if (measureBuffers) ++materialStats.depth;
    unsigned hint=unsigned(r.depthCompare)*8+r.depthOn+2*r.depthWrite+4*r.stencilOn;
    return depths.resolve(hint,60,reuseMaterials,measureBuffers ? &materialStats.depthHits : nullptr,
        [&](auto& key){ depthFields(key,r); },
        [&](const std::string&){ return createDepth(r); });
  }
  id<MTLDepthStencilState> createDepth(const Raster& r) {
    MTLDepthStencilDescriptor *d = [MTLDepthStencilDescriptor new];
    d.depthCompareFunction =
        r.depthOn ? compare(r.depthCompare) : MTLCompareFunctionAlways;
    d.depthWriteEnabled = r.depthOn && r.depthWrite;
    if (r.stencilOn) {
      MTLStencilDescriptor *s = [MTLStencilDescriptor new];
      s.stencilCompareFunction = compare(r.stencilCompare);
      s.stencilFailureOperation =
          static_cast<MTLStencilOperation>(r.stencilFail);
      s.depthFailureOperation =
          static_cast<MTLStencilOperation>(r.stencilDepthFail);
      s.depthStencilPassOperation =
          static_cast<MTLStencilOperation>(r.stencilPass);
      s.readMask = r.stencilRead;
      s.writeMask = r.stencilWrite;
      d.frontFaceStencil = s;
      if (r.twoSidedStencil) {
        MTLStencilDescriptor *back = [s copy];
        back.stencilCompareFunction = compare(r.backStencilCompare);
        back.stencilFailureOperation =
            static_cast<MTLStencilOperation>(r.backStencilFail);
        back.depthFailureOperation =
            static_cast<MTLStencilOperation>(r.backStencilDepthFail);
        back.depthStencilPassOperation =
            static_cast<MTLStencilOperation>(r.backStencilPass);
        d.backFaceStencil = back;
      } else
        d.backFaceStencil = s;
    }
    return [device newDepthStencilStateWithDescriptor:d];
  }
  id<MTLRenderPipelineState> pipeline(const Draw &draw,const std::shared_ptr<Shader>& pixelShader,const std::shared_ptr<Image>& materialTarget,PreservedMasks preserved,bool body,bool linear,bool compact) {
    auto color = linear ? hdrLayer : formatImage(draw.color, draw.colorSrgb),
         depth = image(draw.depth);
    const auto& vs=body ? bodyVS : compact ? draw.vs->quadVariant : draw.vs;
    const auto& ps=*pixelShader;
    const uint32_t colorFormat=color.pixelFormat,depthFormat=depth ? depth.pixelFormat : 0;
    const uint32_t materialFormat=materialTarget ? image(materialTarget).pixelFormat : 0;
    const bool stencil=depth && draw.depth->stencil;
    if (measureBuffers) ++materialStats.pipeline;
    auto hint=vs->hash ^ (ps.hash>>8) ^ (unsigned(draw.raster.src)<<3) ^ unsigned(draw.raster.dst);
    return pipelines.resolve(hint,88+vs->entry.size()+ps.entry.size()+28*draw.attributes.size(),
        reuseMaterials,measureBuffers ? &materialStats.pipelineHits : nullptr,
        [&](auto& key) {
          pipelineFields(key,draw,*vs,ps,colorFormat,depthFormat,materialFormat);
          preserved.append(key);
          key.value(linear);
          key.value(stencil);
        },
        [&](const std::string& key) {
          return createPipeline(draw,pixelShader,materialTarget,preserved,body,linear,color,depth,key,vs,compact);
        });
  }
  id<MTLRenderPipelineState> createPipeline(const Draw& draw,const std::shared_ptr<Shader>& pixelShader,
      const std::shared_ptr<Image>& materialTarget,PreservedMasks preserved,bool body,bool linear,id<MTLTexture> color,
      id<MTLTexture> depth,const std::string& key,const std::shared_ptr<Shader>& vs,bool compact) {
    MTLRenderPipelineDescriptor *p = [MTLRenderPipelineDescriptor new];
    auto pipelineStart=std::chrono::steady_clock::now();
    p.vertexFunction = shader(vs);
    p.fragmentFunction = shader(pixelShader);
    auto a = p.colorAttachments[0];
    a.pixelFormat = color.pixelFormat;
    a.blendingEnabled = draw.raster.blendOn;
    a.sourceRGBBlendFactor = blend(draw.raster.src);
    a.destinationRGBBlendFactor = blend(draw.raster.dst);
    a.sourceAlphaBlendFactor = blend(draw.raster.srcAlpha);
    a.destinationAlphaBlendFactor = blend(draw.raster.dstAlpha);
    a.rgbBlendOperation = static_cast<MTLBlendOperation>(draw.raster.blend);
    a.alphaBlendOperation =
        static_cast<MTLBlendOperation>(draw.raster.blendAlpha);
    a.writeMask = static_cast<MTLColorWriteMask>(
        ((draw.raster.colorMask & 1) ? MTLColorWriteMaskRed : 0) |
        ((draw.raster.colorMask & 2) ? MTLColorWriteMaskGreen : 0) |
        ((draw.raster.colorMask & 4) ? MTLColorWriteMaskBlue : 0) |
        ((!linear && (draw.raster.colorMask & 8)) ? MTLColorWriteMaskAlpha : 0));
    if (depth) {
      p.depthAttachmentPixelFormat = depth.pixelFormat;
      if (draw.depth->stencil)
        p.stencilAttachmentPixelFormat = depth.pixelFormat;
    }
    const auto& resources=caps.limits.shader;
    if (resources.fragmentSamplers<32 && (pixelShader->samplerMask >> resources.fragmentSamplers))
      throw error("Fragment sampler exceeds profile");
    MTLVertexDescriptor *v = [MTLVertexDescriptor vertexDescriptor];
    for (auto x : draw.attributes) {
      if (x.slot>=resources.attributes || x.stream>=draw.strides.size())
        throw error("Vertex input exceeds profile");
      auto at = v.attributes[x.slot];
      at.format = format(x.type);
      at.offset = x.offset;
      at.bufferIndex = x.stream + 1;
      v.layouts[x.stream + 1].stride = draw.strides[x.stream];
      v.layouts[x.stream + 1].stepFunction =
          (draw.perInstanceMask & (1u << x.stream))
              ? MTLVertexStepFunctionPerInstance
              : MTLVertexStepFunctionPerVertex;
      v.layouts[x.stream + 1].stepRate = std::max(1u, draw.stepRates[x.stream]);
      if (!draw.strides[x.stream]) {
        v.layouts[x.stream + 1].stepFunction = MTLVertexStepFunctionConstant;
        v.layouts[x.stream + 1].stepRate = 0;
      }
    }
    if (!compact) p.vertexDescriptor = v;
    preserved.configure(p);
    if(materialTarget){p.colorAttachments[1].pixelFormat=image(materialTarget).pixelFormat;
      p.colorAttachments[1].blendingEnabled=NO;p.colorAttachments[1].writeMask=MTLColorWriteMaskAll;}
    NSError *e = nil;
    auto state = [device newRenderPipelineStateWithDescriptor:p error:&e];
    if (!state) {
      std::error_code ec;
      fo2fs::create_directories("work/metal/failures", ec);
      auto name =
          std::to_string(draw.vs->hash) + "-" + std::to_string(pixelShader->hash);
      std::ofstream("work/metal/failures/" + name + "-vs.metal")
          << metalSource(*draw.vs);
      std::ofstream("work/metal/failures/" + name + "-ps.metal")
          << metalSource(*pixelShader);
      std::ofstream("work/metal/failures/" + name + ".txt")
          << "binary state key (hex): " << stateKeyHex(key) << "\n"
          << e.localizedDescription.UTF8String;
      throw error("Metal pipeline", e);
    }
    double pipelineMs=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-pipelineStart).count();
    if(pipelineMs>5)std::printf("[FO2 PIPELINE] frame=%llu new state %.2fms vs=%llu ps=%llu total=%zu\n",(unsigned long long)frames,pipelineMs,(unsigned long long)draw.vs->hash,(unsigned long long)pixelShader->hash,pipelines.size()+1);
    return state;
  }
  id<MTLRenderCommandEncoder> pass(id<MTLTexture> color, id<MTLTexture> depth,
                                   bool stencil, id<MTLTexture> material=nil, bool clearColor=false,id<MTLTexture> vehicle=nil,bool sampleDepth=false,bool copying=false,const char* profileLabel=nullptr) {
    begin();
    using Targets=GeometryGraph::Targets<id<MTLTexture>>;
    using Transition=GeometryGraph::Transition;
    const Targets current{passColor,passDepth,passMaterial,passVehicle,passStencil,passSamplesDepth};
    const Targets next{color,depth,material,vehicle,stencil,sampleDepth};
    const auto transition=encoder ? current.transition(next,clearColor,unifiedActive && hdrOutput && color==hdrLayer)
                                  : Transition::Restart;
    if (transition==Transition::Continue) return encoder;
    endPass(transition==Transition::Resume);
    if (inventory.enabled) {
      auto z=sampleDepth ? nil : depth;
      bool loadVehicle=vehicleWritten && !(fxActive && vehicle==fxVehicle && !fxMasksWritten);
      bool loadMaterial=!(fxActive && material==fxMaterial && !fxMasksWritten);
      inventory.declare(sampleDepth ? "water-depth" : color==hdrLayer ? "hdr" : "draw",
          {},{color,material,vehicle,z},{clearColor ? nil : color,loadMaterial ? material : nil,
          loadVehicle ? vehicle : nil,z},FramePlan::Operation::Render,true);
    }
    MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor];
    p.colorAttachments[0].texture = color;
    p.colorAttachments[0].loadAction = clearColor?MTLLoadActionClear:MTLLoadActionLoad;
    if(clearColor)p.colorAttachments[0].clearColor=MTLClearColorMake(0,0,0,color==hdrLayer ? 0 : 1);
    p.colorAttachments[0].storeAction = MTLStoreActionStore;
    if(vehicle){
      auto a=p.colorAttachments[2];
      a.texture=vehicle;
      const bool clearFX=fxActive && vehicle==fxVehicle && !fxMasksWritten;
      a.loadAction=vehicleWritten && !clearFX?MTLLoadActionLoad:MTLLoadActionClear;
      a.clearColor=MTLClearColorMake(0,0,0,0);
      a.storeAction=MTLStoreActionStore;
      vehicleWritten=true;
    }
    if(material){
      auto a=p.colorAttachments[1];
      a.texture=material;
      a.loadAction=MTLLoadActionLoad;
      if (fxActive && material==fxMaterial && !fxMasksWritten) {
        a.loadAction=MTLLoadActionClear;
        a.clearColor=MTLClearColorMake(0,0,0,0);
        fxMasksWritten=true;
      }
      p.colorAttachments[1].storeAction=MTLStoreActionStore;}
    // Shallow water reads the road depth for contact fading. Keep the
    // logical depth for HDR resolve but unbind it as a render attachment.
    if (depth && !sampleDepth) {
      p.depthAttachment.texture = depth;
      p.depthAttachment.loadAction = MTLLoadActionLoad;
      p.depthAttachment.storeAction = MTLStoreActionStore;
      if (stencil) {
        p.stencilAttachment.texture = depth;
        p.stencilAttachment.loadAction = fxActive && depth==fxDepth && !fxStencilWritten ?
            MTLLoadActionClear : MTLLoadActionLoad;
        if (fxActive && depth==fxDepth) fxStencilWritten=true;
        p.stencilAttachment.storeAction = MTLStoreActionStore;
      }
    }
    const char* name=sampleDepth ? "water-depth" : color==hdrLayer ? "hdr" : "draw";
    auto open=[&] {
      encoder=renderEncoder(p,profileLabel ? profileLabel : copying ? "surface-copy" : name);
      return encoder!=nil;
    };
    if (!(liveFrame.inPresentation() ? open() : liveFrame.beginRender(attachments(copying ? "surface-copy" : name,p),open)))
      throw error("Failed to open render encoder");
    inventory.render(name,p);
    if (!liveFrame.inPresentation()) inventory.tag("graph-stream");
    passColor = color;
    passMaterial = material;
    passVehicle = vehicle;
    passDepth = depth;
    passStencil = stencil;
    passSamplesDepth=sampleDepth;
    ++passes;
    return encoder;
  }
  void blit(id<MTLTexture> source, id<MTLTexture> target,
            const uint32_t *sr = nullptr, const uint32_t *dr = nullptr,
            bool linear = true, bool clearOutside = false) {
    endPass();
    begin();
    uint32_t key = uint32_t(target.pixelFormat);
    auto found = blitPipelines.find(key);
    id<MTLRenderPipelineState> pipeline = nil;
    if (found != blitPipelines.end())
      pipeline = found->second;
    else {
      MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
      d.vertexFunction = [blitLibrary newFunctionWithName:@"blitVS"];
      d.fragmentFunction = [blitLibrary newFunctionWithName:@"blitPS"];
      d.colorAttachments[0].pixelFormat = target.pixelFormat;
      NSError *e = nil;
      pipeline = [device newRenderPipelineStateWithDescriptor:d error:&e];
      if (!pipeline)
        throw error("Blit pipeline", e);
      blitPipelines[key] = pipeline;
    }
    auto encoder = pass(target,nil,false,nil,clearOutside,nil,false,true);
    if (!liveFrame.inPresentation()) {
      // A filtered or partial rectangle is a render pass and preserves the target.
      sampleGeometry(source);
      inventory.tag("graph-copy");
    }
    inventory.tag("blit");
    inventory.input(source);
    inventory.sample(source);
    bindings={};
    [encoder setRenderPipelineState:pipeline];
    [encoder setFragmentTexture:source atIndex:0];
    float uv[4] = {0, 0, 1, 1};
    if (sr) {
      uv[0] = float(sr[0]) / source.width;
      uv[1] = float(sr[1]) / source.height;
      uv[2] = float(sr[2]) / source.width;
      uv[3] = float(sr[3]) / source.height;
    }
    auto uvSlice = uniforms(uv, sizeof(uv));
    bindBuffer(uvSlice.buffer,uvSlice.offset,"constant");
    [encoder setFragmentBuffer:uvSlice.buffer offset:uvSlice.offset atIndex:0];
    Sampler sm;
    sm.address[0] = sm.address[1] = AddressMode::ClampToEdge;
    sm.minLinear = sm.magLinear = linear;
    [encoder setFragmentSamplerState:sampler(sm) atIndex:0];
    if (dr)
      [encoder setViewport:MTLViewport{double(dr[0]), double(dr[1]),
                                       double(dr[2]), double(dr[3]), 0, 1}];
    [encoder drawPrimitives:MTLPrimitiveTypeTriangle
                vertexStart:0
                vertexCount:3];
    endPass();
  }
};
std::shared_ptr<Renderer> Renderer::open(void *window) {
  auto renderer = std::make_shared<Renderer>();
  renderer->attach(window);
  return renderer;
}

const DeviceCapabilities& Renderer::capabilities() const { return impl->caps; }
TexturePolicy Renderer::texturePolicy() const { return impl->textures; }

Renderer::Renderer() {
  FO2_GPU_ACTIVITY;
  impl=std::make_unique<Impl>();
#ifdef FO2_IOS
  appRenderers.insert(this);
#endif
}
Renderer::~Renderer() {
  FO2_GPU_ACTIVITY;
#ifdef FO2_IOS
  appRenderers.erase(this);
#endif
  try {
    wait();
  } catch (...) {
  }
}
void Renderer::attach(void *window) {
  FO2_GPU_ACTIVITY;
  if (window) {
    if (!metalView)
      throw error("Metal view not prepared on main thread");
    impl->layer = (__bridge CAMetalLayer *)SDL_Metal_GetLayer(metalView);
    impl->layer.device = impl->device;
    impl->layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
    impl->layer.framebufferOnly = YES;
#ifdef FO2_IOS
    const char* drawables = std::getenv("FO2_IOS_DRAWABLE_COUNT");
    impl->layer.maximumDrawableCount = drawables && std::strcmp(drawables, "3") == 0 ? 3 : 2;
#else
    // With two command slots, leave a third drawable available while the
    // display compositor still owns the previous frame.
    impl->layer.maximumDrawableCount = reflectionMode()==ReflectionMode::SSR ? 3 : 2;
    if (impl->profileFrames && std::getenv("FO2_PROFILE_NO_VSYNC"))
        impl->layer.displaySyncEnabled=NO;
#endif
  }
}
void Renderer::resize(uint32_t w, uint32_t h) {
  FO2_GPU_ACTIVITY;
  impl->waterTraceScene.reset();
#if FO2_ADVANCED_METAL
  impl->waterTrace.reset();
#endif
  impl->liveTrace.reset();
#if FO2_ADVANCED_METAL
  if(impl->traceUpdates)impl->traceUpdates->invalidate();
#endif
  impl->fxValid=false;
  impl->temporalValid=false;
  impl->width = w;
  impl->height = h;
  impl->resetDebugFrame();impl->debugDepth.reset();impl->debugOutput.reset();
}
std::string Renderer::deviceName() const {
  return impl->device.name.UTF8String;
}
uint64_t Renderer::frames() const { return impl->frames; }
void Renderer::clear(const std::shared_ptr<Image> &color,
                     const std::shared_ptr<Image> &depth, uint32_t flags,
                     const float *rgba, float z, uint32_t stencil,
                     const uint32_t *rect) {
  FO2_GPU_ACTIVITY;
  if(impl->debugEnabled&&(((flags&2)&&impl->debugSource==depth)||((flags&1)&&impl->debugCaptureColor&&impl->debugColorSource==color)))impl->saveDebugDepth();
  // Preserve geometry together with the selected depth/color snapshot before
  // discarding the live target's old segment, including partial clears.
  impl->waterTraceScene.discardDisplayTarget((flags&1)?color:nullptr,(flags&2)?depth:nullptr);
  if (rect) {
    Draw d;
    d.color = color;
    d.depth = depth;
    d.count = 3;
    d.raster.depthOn = bool(flags & 2);
    d.raster.depthWrite = bool(flags & 2);
    d.raster.depthCompare = Compare::Always;
    d.raster.colorMask = (flags & 1) ? 15 : 0;
    d.raster.stencilOn = depth && depth->stencil && (flags & 4);
    d.raster.stencilPass = StencilOp::Replace;
    d.raster.stencilRef = stencil;
    d.raster.scissorOn = true;
    std::copy_n(rect, 4, d.raster.scissor);
    d.raster.viewport[2] = color ? color->width : depth->width;
    d.raster.viewport[3] = color ? color->height : depth->height;
    d.vs = std::make_shared<Shader>();
    d.vs->vertex = true;
    d.vs->entry = "clearVS";
    setMetalSource(*d.vs, R"MSL(#include <metal_stdlib>
using namespace metal;
struct O{float4 p [[position]];};vertex O clearVS(uint i [[vertex_id]]){O o;o.p=float4(i==1?3.0:-1.0,i==2?3.0:-1.0,0,1);return o;}
)MSL");
    d.ps = std::make_shared<Shader>();
    d.ps->entry = "clearPS";
    std::string clearSource = "#include <metal_stdlib>\nusing namespace metal;\nstruct "
                   "O{float4 c [[color(0)]];";
    if (depth)
      clearSource += "float z [[depth(any)]];";
    clearSource +=
        "};fragment O clearPS(constant float4* c [[buffer(0)]]){O o;o.c=c[0];";
    if (depth)
      clearSource += "o.z=c[1].x;";
    clearSource += "return o;}";
    setMetalSource(*d.ps, std::move(clearSource));
    d.psConstants.resize(32);
    std::memcpy(d.psConstants.data(), rgba, 16);
    std::memcpy(d.psConstants.data() + 16, &z, 4);
    draw(d);
    return;
  }
  @autoreleasepool {
    impl->endPass();
    impl->begin();
    MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor];
    if (color) {
      auto a = p.colorAttachments[0];
      a.texture = impl->image(color);
      a.loadAction = flags & 1 ? MTLLoadActionClear : MTLLoadActionLoad;
      a.storeAction = MTLStoreActionStore;
      a.clearColor = MTLClearColorMake(rgba[0], rgba[1], rgba[2], rgba[3]);
    }
    if (depth) {
      p.depthAttachment.texture = impl->image(depth);
      p.depthAttachment.loadAction =
          flags & 2 ? MTLLoadActionClear : MTLLoadActionLoad;
      p.depthAttachment.storeAction = MTLStoreActionStore;
      // Some frontend clears supply 2.0, including passes that load depth.
      p.depthAttachment.clearDepth = std::isfinite(z) ? std::clamp(double(z),0.0,1.0) : 1.0;
      if (depth->stencil) {
        p.stencilAttachment.texture = impl->image(depth);
        p.stencilAttachment.loadAction =
            flags & 4 ? MTLLoadActionClear : MTLLoadActionLoad;
        p.stencilAttachment.storeAction = MTLStoreActionStore;
        p.stencilAttachment.clearStencil = stencil;
      }
    }
    if (impl->inventory.enabled) {
      auto c=p.colorAttachments[0].texture,zTarget=p.depthAttachment.texture;
      bool loadDepth=!(flags & 2) || (depth && depth->stencil && !(flags & 4));
      impl->inventory.declare("clear",{},{c,zTarget},{flags & 1 ? nil : c,loadDepth ? zTarget : nil});
    }
    auto clearTarget=[&] {
      auto e=impl->renderEncoder(p,"clear");
      impl->inventory.render("clear",p);
      [e endEncoding];
    };
    if (impl->liveFrame.inPresentation()) clearTarget();
    else impl->liveFrame.issue(impl->attachments("clear",p),clearTarget);
  }
}
void Renderer::validateShader(const std::shared_ptr<Shader> &s) {
  FO2_GPU_ACTIVITY;
  @autoreleasepool {
    impl->shader(s);
  }
}
#include "scene_live.inc"
#include "scene_motion_check.inc"
void Renderer::draw(const Draw &input) {
  FO2_GPU_ACTIVITY;
  if (fo2scene::skip() == fo2scene::Skip::Encoder && fo2MetalRaceActive()) return;
  if(input.rayOnly){
    try{
      if(impl->waterTraceScene.collecting()&&fo2MetalRaceActive()&&input.captureMaterial&&impl->sceneDraw(input)&&
         !input.raster.blendOn&&!input.effects[0]&&!input.raster.fill){validateDrawBuffers(input);impl->waterTraceScene.record(input);}
    }catch(const std::exception& e){static unsigned logged=0;if(logged++<8)std::fprintf(stderr,"[FO2 RT POPULATION] Extra draw rejected: %s; ordinary rendering retained\n",e.what());}
    return; // No color/depth/material attachment, water replay or normal draw.
  }
  if (!input.color || !input.count) return;
  const auto started = std::chrono::steady_clock::now();
  // Reject invalid fetches before HUD snapshots, attachment changes or uploads.
  size_t streamEnd;
  try {
    streamEnd=validateDrawBuffers(input);
  } catch (const VertexFetchOutOfBounds& error) {
    static std::atomic<unsigned> reports{0};
    if (reports.load(std::memory_order_relaxed)<16 &&
        reports.fetch_add(1,std::memory_order_relaxed)<16)
      std::fprintf(stderr,"[FO2 METAL] rejected draw frame=%llu count=%u indexed=%d "
                   "index_start=%u base_vertex=%d vertex_start=%u: %s\n",
                   (unsigned long long)impl->frames,input.count,int(bool(input.indices)),
                   input.indexStart,input.baseVertex,input.vertexStart,error.what());
#ifdef FO2_NATIVE_ONLY
    return; // The native queue has no synchronous caller to report an error to.
#else
    throw;
#endif
  }
  std::array<float,3> physicalNormal{};std::shared_ptr<Buffer> physicalIndices;bool physical=false;
  bool cleanPoolOverlay=false;
  @autoreleasepool {
    physical=(input.physicalWaterAsset==stuntPoolCollision||impl->physicalPuddlesEnabled)&&fo2MetalRaceActive()&&impl->debugEnabled&&impl->debugCaptureMaterials&&input.color&&input.depth&&
      input.color->width==impl->width&&input.color->height==impl->height&&input.depth->width==impl->width&&input.depth->height==impl->height&&
      input.raster.viewport[0]==0&&input.raster.viewport[1]==0&&input.raster.viewport[2]==impl->width&&input.raster.viewport[3]==impl->height&&impl->physicalWater.match(input,physicalNormal,physicalIndices);
    const Draw& d=input;
    if (impl->scenePost.replace(d)) {
        ++impl->replacedPost;
        return;
    }
    auto pixelShader=d.ps;auto materialTarget=d.materialTarget;
    const bool finish=fo2scene::live() && fo2scene::vehicleFinishEnabled() && fo2MetalRaceActive();
    const bool body=finish && vehicleBodyDraw(d);
    if (finish && d.ps->rtSurface==MaterialCue::CarPaint) ++impl->paintDraws;
    if (body) {
        impl->prepareBody();
        pixelShader=impl->bodyPS;
        ++impl->bodyDraws;
    } else if (finish && vehicleGlassDraw(d)) {
        impl->prepareGlass();
        pixelShader=impl->glassPS;
        ++impl->glassDraws;
    }
    std::array<float,64> materialEffects;
    const float* effectValues=d.effects.data();
    if (d.hudBoundary) impl->prepareHud(d);
    // Preserve the previous segment before replacing any material attachment.
    if(impl->materialSceneDraw(input)){
      ++impl->materialDraws[unsigned(input.material.cue)];
      if(impl->debugSource&&(impl->debugSource!=input.depth||impl->debugColorSource!=input.color))impl->saveDebugDepth();
      if(!impl->materialLive||impl->materialLive->width!=impl->width||impl->materialLive->height!=impl->height)impl->materialLive=impl->colorImage();
      if(!impl->debugSource){float zero[4]{};clear(impl->materialLive,{},1,zero,1,0);}
      materialTarget=impl->materialLive;pixelShader=impl->materialShader(pixelShader);
      materialEffects=input.effects;materialEffects[24]=input.material.reflectivity;
      materialEffects[25]=input.material.roughness;materialEffects[26]=float(unsigned(input.material.cue))/255;
      effectValues=materialEffects.data();
    }
    cleanPoolOverlay=physical&&d.physicalWaterAsset==stuntPoolCollision&&waterLegacyCubeDisabled();
    if(cleanPoolOverlay){
      if(effectValues!=materialEffects.data())materialEffects=d.effects;
      materialEffects[worldWaterDisableReflectionSlot]=1;
      effectValues=materialEffects.data();
      if(!impl->poolOverlayReported){
        std::printf("[FO2 WATER CUBE] matched Stunt1 water_reflection geometry; disabled overlay cube RGB, blend=%u/%u\n",
                    unsigned(d.raster.src),unsigned(d.raster.dst));
        impl->poolOverlayReported=true;
      }
    }
    if(impl->traceCapture.enabled()&&fo2MetalRaceActive()&&d.captureMaterial&&impl->sceneDraw(d)&&
       !d.raster.blendOn&&!d.effects[0]&&!d.raster.fill)
      impl->traceCapture.record(d);
    if(impl->liveTrace.collecting()&&fo2MetalRaceActive()&&d.captureMaterial&&impl->sceneDraw(d)&&
       !d.raster.blendOn&&!d.effects[0]&&!d.raster.fill)
      impl->liveTrace.record(d);
    if(impl->waterTraceScene.collecting()&&fo2MetalRaceActive()&&d.captureMaterial&&impl->sceneDraw(d)&&
       !d.raster.blendOn&&!d.effects[0]&&!d.raster.fill)
    {
      bool bakedTile=false;
      if(d.material.cue==MaterialCue::PoolTile&&d.physicalWaterAsset==stuntPoolCollision&&
         d.vs->physicalWaterFamily==2&&d.ps->terrainSpecularMask){
        try{physicalWaterBakedWorld(d);bakedTile=true;}catch(const std::runtime_error&){}
      }
      impl->waterTraceScene.record(d,bakedTile);
    }
    auto linear=impl->canJoinScene(d) ? impl->linearVariant(pixelShader) : nullptr;
    if(!linear&&impl->debugEnabled&&impl->debugSource&&
       ((d.debugProjection.valid&&(impl->debugSource!=d.depth || (impl->debugCaptureColor&&impl->debugColorSource!=d.color))) ||
        (impl->debugCaptureColor&&impl->debugColorSource==d.color&&!d.debugProjection.valid&&(!d.raster.depthOn||!d.raster.depthWrite)&&!(d.captureMaterial&&d.raster.depthOn&&d.material.cue!=MaterialCue::Unknown))))
      impl->saveDebugDepth();
    if (linear) {
      // The HDR resolve handles fog for depth-writing scene geometry.
      if (d.raster.depthWrite && effectValues[3] && impl->atmosphereDepth==impl->passDepth &&
          impl->atmosphereView.air[2]>0) {
        if (effectValues!=materialEffects.data()) materialEffects=d.effects;
        materialEffects[3]=0;
        effectValues=materialEffects.data();
      }
      pixelShader=linear;
      ++impl->linearDraws;
    }
    auto quad=body ? Impl::UniformSlice{} : impl->compactQuad(d,streamEnd);
    const auto& shaderLimit=impl->caps.limits.shader;
    if (d.vsConstants.size()>shaderLimit.vertexConstantBytes ||
        d.psConstants.size()>shaderLimit.fragmentConstantBytes)
      throw error("Shader constants exceed profile");
    auto material=impl->image(materialTarget);
    id<MTLTexture> vehicle=nil;
    PreservedMasks preserved;
    // canJoinScene checked the mapped depth. Keep only the active scene's
    // masks, never the full-resolution restore targets during upscaling.
    // A material-producing linear draw names the logical full-size mask.
    // Write its reduced counterpart so the final restore includes this draw.
    if (linear && impl->fxActive && material && material==impl->fxFullMaterial &&
        impl->fxMaterial && material.pixelFormat==impl->fxMaterial.pixelFormat)
      material=impl->fxMaterial;
    const bool matchingMasks=!impl->fxActive ||
        (impl->fxMasksWritten && impl->passMaterial==impl->fxMaterial &&
         impl->passVehicle==impl->fxVehicle && impl->passDepth==impl->fxDepth);
    if (linear && matchingMasks && impl->encoder && impl->passColor==impl->hdrLayer &&
        !impl->passSamplesDepth && impl->passStencil==bool(d.depth->stencil) &&
        impl->passMaterial && (!material || material==impl->passMaterial)) {
      if (!material) {
        material=impl->passMaterial;
        preserved.material=material.pixelFormat;
      }
      vehicle=impl->passVehicle;
      if (vehicle) preserved.vehicle=vehicle.pixelFormat;
    }
    auto pipeline = impl->pipeline(d,pixelShader,materialTarget,preserved,body,bool(linear),quad.buffer!=nil);
    auto e = impl->pass(linear ? impl->hdrLayer : impl->formatImage(d.color, d.colorSrgb),
                        linear ? impl->sceneDepth(impl->image(d.depth)) : impl->image(d.depth), d.depth && d.depth->stencil,material,
                        d.color==impl->ssrHalf && impl->sharedFrameImage(impl->image(d.color)),vehicle,false,false,
                        d.ps && d.ps==impl->ssrPS ? "ssr" : d.ps && d.ps==impl->ssrCompositePS ? "ssr-composite" : nullptr);
    if (impl->inventory.enabled) {
      auto& trace=impl->inventory;
      trace.tag(d.origin==Draw::Origin::Renderer ? "renderer" : "material");
      if (d.scheduledFrontend) trace.tag("graph-frontend");
      if (d.scheduledEffect) {
          if (d.streamKind==Draw::StreamKind::Overlay) {
              trace.tag("graph-screen");
              if (d.hudBoundary) trace.tag("graph-hud");
          } else if (d.streamKind==Draw::StreamKind::Sprites) {
              trace.tag("graph-sprite");
              if (d.raster.blendOn && d.raster.dst==Blend::One && d.raster.blend==BlendOp::Add)
                  trace.tag("graph-additive");
          } else if (d.material.cue==MaterialCue::WorldWater) trace.tag("graph-pool");
          else trace.tag("graph-transparent");
      }
      if (d.hudBoundary) trace.tag("hud");
      if (d.streamKind==Draw::StreamKind::Sprites) trace.tag("sprites");
      if (d.raster.blendOn) trace.tag("blend");
      if (d.ps==impl->ssrPS) trace.tag("ssr");
      if (d.ps==impl->ssrCompositePS) trace.tag("composite");
      if (d.ps && d.ps->entry=="overlayPS") trace.tag("overlay");
      if (d.material.cue==MaterialCue::WorldWater) trace.tag("water");
    }
    impl->setPipeline(pipeline);
    impl->setDepth(impl->depth(d.raster));
    [e setStencilReferenceValue:d.raster.stencilRef];
    auto &r = d.raster;
    double sx=linear ? double(impl->hdrLayer.width)/d.color->width : 1;
    double sy=linear ? double(impl->hdrLayer.height)/d.color->height : 1;
    [e setViewport:MTLViewport{sx*r.viewport[0]+(linear ? impl->jitterX : 0), sy*r.viewport[1]+(linear ? impl->jitterY : 0), sx*r.viewport[2],
                               sy*r.viewport[3], r.viewport[4], r.viewport[5]}];
    if (linear && impl->fxActive) {
      auto w=impl->hdrLayer.width,h=impl->hdrLayer.height;
      NSUInteger x=r.scissorOn ? std::min<NSUInteger>(w,sx*r.scissor[0]) : 0;
      NSUInteger y=r.scissorOn ? std::min<NSUInteger>(h,sy*r.scissor[1]) : 0;
      NSUInteger right=r.scissorOn ? std::min<NSUInteger>(w,ceil(sx*(double(r.scissor[0])+r.scissor[2]))) : w;
      NSUInteger bottom=r.scissorOn ? std::min<NSUInteger>(h,ceil(sy*(double(r.scissor[1])+r.scissor[3]))) : h;
      [e setScissorRect:MTLScissorRect{x,y,right-x,bottom-y}];
    } else if (r.scissorOn) {
      NSUInteger x = std::min<uint32_t>(r.scissor[0], d.color->width),
                 y = std::min<uint32_t>(r.scissor[1], d.color->height);
      [e setScissorRect:MTLScissorRect{x, y,
                                       std::min<NSUInteger>(r.scissor[2],
                                                            d.color->width - x),
                                       std::min<NSUInteger>(
                                           r.scissor[3], d.color->height - y)}];
    } else
      [e setScissorRect:MTLScissorRect{0, 0, d.color->width, d.color->height}];
    [e setFrontFacingWinding:MTLWindingClockwise];
    [e setCullMode:r.cull == CullMode::Front   ? MTLCullModeFront
                   : r.cull == CullMode::Back ? MTLCullModeBack
                                 : MTLCullModeNone];
    [e setTriangleFillMode:r.fill ? MTLTriangleFillModeLines
                                  : MTLTriangleFillModeFill];
    [e setBlendColorRed:r.blendColor[0]
                  green:r.blendColor[1]
                   blue:r.blendColor[2]
                  alpha:r.blendColor[3]];
    [e setDepthBias:r.depthBias slopeScale:r.slopeBias clamp:0];
    auto bindConstants = [&](const Bytes &bytes, bool vertex) {
      if (bytes.empty())
        return;
      auto slice = impl->uniforms(bytes.data(), bytes.size());
      impl->bindBuffer(slice.buffer,slice.offset,"constant");
      if (vertex) {
        [e setVertexBuffer:slice.buffer offset:slice.offset atIndex:0];
        if (body) [e setFragmentBuffer:slice.buffer offset:slice.offset atIndex:29];
      }
      else {
        impl->bindings.lighting.invalidate();
        [e setFragmentBuffer:slice.buffer offset:slice.offset atIndex:0];
      }
    };
    bindConstants(d.vsConstants, true);
    bindConstants(d.psConstants, false);
    auto effects = impl->uniforms(effectValues, sizeof(d.effects));
    impl->bindBuffer(effects.buffer,effects.offset,"constant");
    [e setVertexBuffer:effects.buffer offset:effects.offset atIndex:30];
    [e setFragmentBuffer:effects.buffer offset:effects.offset atIndex:30];
    uint32_t streams = 0;
    for (auto &a : d.attributes)
      streams |= 1u << a.stream;
    auto vertexStart=d.vertexStart;
    auto baseVertex=d.baseVertex;
    for (unsigned i = 0; i < 16; ++i) {
      if (streams & (1u << i)) {
        const auto& source=d.streams[i];
        if (quad.buffer) {
          impl->bindBuffer(quad.buffer,quad.offset,"vertex");
          [e setVertexBuffer:quad.buffer offset:quad.offset atIndex:1];
          baseVertex=0;
        } else if (source->transient || (impl->streamGeometry && source->streamed)) {
          size_t start=0,end=source->bytes.size(),binding=d.offsets[i];
          // Single-stream scene materials use stage-in attributes. Rebase
          // only these draws; preserve IDs and rates for arbitrary programs.
          if (impl->streamGeometry && streams==1 && !d.perInstanceMask &&
              d.origin==Draw::Origin::Scene && streamEnd && d.strides[0]) {
            const size_t first=d.indices ? std::max(0,d.baseVertex) : d.vertexStart;
            start=binding+first*d.strides[0];
            binding=0;
            end=streamEnd;
            if (d.indices) baseVertex=std::min(0,d.baseVertex);
            else vertexStart=0;
          }
          auto slice=impl->stream(source,source->version,source->bytes,start,end-start,false,d.streamKind);
          impl->bindBuffer(slice.buffer,slice.offset+binding,"vertex");
          [e setVertexBuffer:slice.buffer offset:slice.offset+binding atIndex:i+1];
        } else {
          auto buffer=impl->buffer(d.streams[i]);
          impl->bindBuffer(buffer,d.offsets[i],"vertex");
          [e setVertexBuffer:buffer offset:d.offsets[i] atIndex:i + 1];
        }
      }
      if (pixelShader->samplerMask & (1u << i)) {
        auto texture =
            d.textures[i]
                ? d.textures[i]
                : impl->nullImage(bool(pixelShader->cubeSamplerMask & (1u << i)));
        if (body && d.vehicleMaps && (i==0 || i==2)) {
            auto hd=i==0 ? d.vehicleMaps->paint : d.vehicleMaps->damage;
            if (hd) texture=hd;
        }
        auto bound=impl->formatImage(texture,bool(d.textureSrgbMask & (1u << i)));
        impl->setTexture(i,bound);
        impl->setSampler(i,impl->sampler(d.samplers[i]));
      }
    }
    if (body) {
        auto maps=d.vehicleMaps.get();
        uint32_t mask=(maps && maps->normal ? 1u : 0u)|(maps && maps->parameters ? 2u : 0u);
        impl->inventory.constants();
        [e setFragmentBytes:&mask length:sizeof(mask) atIndex:28];
        impl->setTexture(4,impl->image(mask&1 ? maps->normal : d.textures[0]));
        impl->setTexture(5,impl->image(mask&2 ? maps->parameters : d.textures[0]));
    }
    MTLPrimitiveType primitive =
        d.primitive == Primitive::Points      ? MTLPrimitiveTypePoint
        : d.primitive == Primitive::Lines     ? MTLPrimitiveTypeLine
        : d.primitive == Primitive::LineStrip ? MTLPrimitiveTypeLineStrip
        : d.primitive == Primitive::Triangles ? MTLPrimitiveTypeTriangle
                                              : MTLPrimitiveTypeTriangleStrip;
    if (d.indices) {
      const auto& source=d.indices;
      const size_t offset=size_t(d.indexStart)*d.indexSize;
      auto type=d.indexSize == 4 ? MTLIndexTypeUInt32 : MTLIndexTypeUInt16;
      size_t bytes=size_t(d.count)*d.indexSize;
      Impl::UniformSlice slice;
#if !FO2_ADVANCED_METAL
      // Use the effective base after stream slicing. A8 rejects the extended
      // draw selector even when baseVertex and baseInstance are both zero.
      if (baseVertex) {
        if (offset>source->bytes.size() || bytes>source->bytes.size()-offset)
          throw error("Metal index range outside source");
        bytes=size_t(d.count)*sizeof(uint32_t);
        slice=impl->allocateUniforms(bytes);
        auto dst=static_cast<uint8_t*>(slice.buffer.contents)+slice.offset;
        const bool strip=d.primitive==Primitive::TriangleStrip || d.primitive==Primitive::LineStrip;
        if (!fo2metal::rebaseIndices(reinterpret_cast<uint32_t*>(dst),source->bytes.data()+offset,
                                     d.count,d.indexSize,baseVertex,strip))
          throw error("Rebased Metal index out of range");
        impl->copiedSlice(slice.buffer,slice.offset,bytes);
        type=MTLIndexTypeUInt32;
      } else
#endif
      {
        slice=impl->streamGeometry && (source->streamed || source->transient)
            ? impl->stream(source,source->version,source->bytes,offset,bytes,false,d.streamKind,true)
            : Impl::UniformSlice{impl->buffer(source),offset};
      }
      impl->bindBuffer(slice.buffer,slice.offset,"index",bytes);
#if FO2_ADVANCED_METAL
      [e drawIndexedPrimitives:primitive indexCount:d.count indexType:type indexBuffer:slice.buffer
             indexBufferOffset:slice.offset instanceCount:d.instanceCount baseVertex:baseVertex baseInstance:0];
#else
      [e drawIndexedPrimitives:primitive indexCount:d.count indexType:type indexBuffer:slice.buffer
             indexBufferOffset:slice.offset instanceCount:d.instanceCount];
#endif
    } else
      [e drawPrimitives:primitive
            vertexStart:vertexStart
            vertexCount:d.count
          instanceCount:d.instanceCount];
    if (d.origin==Draw::Origin::Renderer) {
      if (fo2scene::coverage::enabled())
        fo2scene::coverage::window.renderer.record(fo2scene::coverage::triangles(
            d.primitive==Primitive::Triangles,d.primitive==Primitive::TriangleStrip,d.count,d.instanceCount));
    } else if (d.origin==Draw::Origin::Scene) {
      if (fo2scene::coverage::enabled())
        fo2scene::coverage::window.recordNative(fo2scene::coverage::triangles(
            d.primitive==Primitive::Triangles,d.primitive==Primitive::TriangleStrip,d.count,d.instanceCount),false);
    } else {
      if (fo2scene::coverage::inventory()) {
        unsigned flags=r.depthOn | (r.depthWrite<<1) | (r.blendOn<<2) | (bool(d.effects[0])<<3) |
                       (r.stencilOn<<4) | (d.hudBoundary<<5) | (bool(linear)<<6);
        auto kind=d.ps->entry=="sceneStatic2xFS" ? "static2x" :
            d.ps->entry=="sceneModulateFS" ? "sprites" : d.vs->driverSkin ? "driver" : vehicleGlassDraw(d) ? "glass" :
            body ? "body" : d.hudBoundary ? "hud" : !r.depthOn ? "no-depth" :
            r.blendOn ? "blend" : d.effects[0] ? "cutout" : "opaque";
        fo2scene::coverage::window.recordProgram(
            fo2scene::coverage::triangles(d.primitive==Primitive::Triangles,d.primitive==Primitive::TriangleStrip,d.count,d.instanceCount),
            d.vs->hash,d.ps->hash,d.strides[0],flags,kind);
      }
      if (fo2scene::coverage::enabled())
        fo2scene::coverage::window.recordLegacy(
            fo2scene::coverage::triangles(d.primitive == Primitive::Triangles,
                d.primitive == Primitive::TriangleStrip, d.count, d.instanceCount),
            d.vs && d.vs->driverSkin, d.raster.depthOn, d.raster.blendOn, d.effects[0]);
    }
  }
  bool removedNativeCube=cleanPoolOverlay;
  if(!cleanPoolOverlay&&waterLegacyCubeDisabled()&&physical&&input.ps->physicalWaterFamily==1&&
      waterLegacyBlend(input.raster,input.colorSrgb)!=WaterLegacyBlend::Unsupported){
    try{
      Draw remove=input;remove.ps=impl->waterRemovalShader(input.ps);
      remove.indices=physicalIndices;remove.indexSize=4;remove.indexStart=0;remove.baseVertex=0;remove.vertexStart=0;
      remove.primitive=Primitive::Triangles;remove.count=uint32_t(physicalIndices->bytes.size()/4);
      remove.scheduledEffect=false;remove.captureMaterial=false;remove.waterBasisValid=false;remove.debugProjection={};remove.materialTarget.reset();
      remove.raster.depthWrite=false;remove.raster.depthCompare=Compare::LessEqual;
      remove.raster.blendOn=true;remove.raster.src=remove.raster.dst=Blend::One;remove.raster.blend=BlendOp::ReverseSubtract;remove.raster.colorMask=7;
      remove.effects[59]=waterLegacyBlend(input.raster,input.colorSrgb)==WaterLegacyBlend::StraightAlpha?1:0;
      draw(remove);removedNativeCube=true;++impl->waterCubeRemovedDraws;
      if(impl->waterCubeRemovedDraws==1)std::printf("[FO2 WATER CUBE] verified puddle environment RGB removed before late lighting; alpha retained\n");
    }catch(const std::exception& error){
      if(impl->waterCubeRemovalErrors++<8)std::fprintf(stderr,"[FO2 WATER CUBE] removal failed: %s\n",error.what());
    }
  }
  impl->noteDebugDraw(input);
  // Replay verified pool surfaces and physics-backed static wet triangles
  // into private depth/normal images; original game draws remain untouched.
  try{if(impl->debugEnabled&&impl->debugCaptureMaterials&&input.captureMaterial&&
      ((input.waterBasisValid&&input.material.cue==MaterialCue::WorldWater&&input.ps->waterVariant)||physical)&&input.depth&&
      input.color->width==impl->width&&input.color->height==impl->height&&
      input.depth->width==impl->width&&input.depth->height==impl->height&&
      input.raster.viewport[0]==0&&input.raster.viewport[1]==0&&input.raster.viewport[2]==impl->width&&input.raster.viewport[3]==impl->height){
    Impl::WaterLayer* selected=nullptr;
    for(auto& layer:impl->waterLayers)if(layer.active&&layer.sourceColor==input.color&&layer.sourceDepth==input.depth){selected=&layer;break;}
    if(!selected)for(auto& layer:impl->waterLayers)if(!layer.active){selected=&layer;break;}
    if(selected){auto& layer=*selected;
      if(!layer.active){
        layer.replacement={};layer.pool=false;layer.poolNormal={};
        if(!layer.normals||layer.normals->width!=impl->width||layer.normals->height!=impl->height){layer.normals=impl->colorImage();layer.color=impl->colorImage();layer.depth.reset();}
        if(!layer.depth||layer.depth->stencil!=input.depth->stencil){layer.depth=std::make_shared<Image>();layer.depth->width=impl->width;layer.depth->height=impl->height;layer.depth->depth=true;layer.depth->stencil=input.depth->stencil;}
      }
      const bool legacy=waterReplacementEnabled() || Impl::cleanRTWater();
      auto copyWater=[&](const char* name,const auto& source,const auto& destination) {
        impl->endPass();
        impl->begin();
        impl->copyImages(name,{{impl->image(source),impl->image(destination)}},"graph-water-copy");
      };
      auto replay=[&] {
        Draw surface=input;surface.scheduledEffect=false;surface.color=layer.normals;surface.depth=layer.depth;
        if(physical){
          surface.indices=physicalIndices;surface.indexSize=4;surface.indexStart=0;surface.baseVertex=0;surface.vertexStart=0;
          surface.primitive=Primitive::Triangles;surface.count=uint32_t(physicalIndices->bytes.size()/4);
          if(!input.ps->waterVariant){auto shader=std::make_shared<Shader>(*input.ps);shader->materialVariant.reset();shader->waterVariant.reset();
            setMetalSource(*shader, physicalWaterNormalSource(metalSource(*input.ps),input.ps->terrainSpecularMask));input.ps->waterVariant=shader;}
          surface.ps=input.ps->waterVariant;
        }else surface.ps=input.ps->waterVariant;
        surface.colorSrgb=false;surface.materialTarget.reset();surface.captureMaterial=false;surface.waterBasisValid=false;surface.debugProjection={};surface.material={};
        if((waterReplacementEnabled()||Impl::cleanRTWater())&&layer.legacy){
          const auto blendMode=waterLegacyBlend(input.raster,input.colorSrgb);
          bool replace=physical&&input.ps->physicalWaterFamily==1&&blendMode!=WaterLegacyBlend::Unsupported&&
                       (!Impl::cleanRTWater()||removedNativeCube);
          surface.effects[59]=replace&&blendMode==WaterLegacyBlend::StraightAlpha?1:0;
          auto& audit=layer.replacement;if(physical){++audit.physical;if(input.ps->physicalWaterFamily==1){++audit.window;
            audit.blend+=bool(input.raster.blendOn)&&blendMode==WaterLegacyBlend::Unsupported;audit.alphaTest+=bool(input.effects[0]);audit.fill+=bool(input.raster.fill);audit.srgb+=bool(input.colorSrgb);audit.eligible+=replace;audit.straightAlpha+=replace&&blendMode==WaterLegacyBlend::StraightAlpha;
            audit.lastSrc=unsigned(input.raster.src);audit.lastDst=unsigned(input.raster.dst);audit.lastBlend=unsigned(input.raster.blend);}}
          bool poolDepthPriority=replace&&cleanPoolOverlay&&Impl::cleanRTWater();
          surface.ps=impl->legacyWaterShader(replace?input.ps:surface.ps,replace,poolDepthPriority);
          if(poolDepthPriority){
            surface.textures[15]=input.depth;
            surface.textures[14]=impl->materialSceneDraw(input)?impl->materialLive:nullptr;
            surface.textureSrgbMask&=~(3u<<14);
            const auto& projection=input.debugProjection.values;
            surface.psConstants.resize(sizeof projection);
            std::memcpy(surface.psConstants.data(),projection.data(),sizeof projection);
            layer.poolNormal=physicalNormal;
          }
          surface.materialTarget=layer.legacy;
        }
        surface.raster.depthWrite=true;if(physical)surface.raster.depthCompare=Compare::LessEqual;surface.raster.blendOn=false;surface.raster.colorMask=15;surface.raster.stencilOn=false;
        if(input.physicalWaterAsset==stuntPoolCollision)layer.pool=true;
        if(physical)std::copy(physicalNormal.begin(),physicalNormal.end(),surface.effects.begin()+48);
        else std::copy(input.waterBasis.begin(),input.waterBasis.end(),surface.effects.begin()+48);
        draw(surface);
        impl->inventory.tag("graph-water-surface");
      };
      using W=WaterCaptureGraph;
      W::get(!layer.active,legacy,!physical).run([&](W::Step step,const FramePlan::Pass& pass) {
        switch (step) {
        case W::Step::Clear: {
          float zero[4]{};
          clear(layer.normals,{},1,zero,1,0);
          if (legacy) {
            if (!layer.legacy || layer.legacy->width!=impl->width || layer.legacy->height!=impl->height)
              layer.legacy=impl->colorImage();
            clear(layer.legacy,{},1,zero,1,0);
          }
          break;
        }
        case W::Step::CopyDepth:
          copyWater(pass.name.c_str(),input.depth,layer.depth);
          layer.active=true;layer.sourceColor=input.color;layer.sourceDepth=input.depth;
          break;
        case W::Step::Surface: replay(); break;
        case W::Step::CopyColor: copyWater(pass.name.c_str(),input.color,layer.color); break;
        }
      });
      ++impl->waterDraws;
    }else ++impl->waterDropped;
  }
  }catch(const std::exception& e){
    if(!physical)throw;
    impl->physicalWater.disable();
    for(auto& layer:impl->waterLayers)if(layer.sourceColor==input.color&&layer.sourceDepth==input.depth)layer.active=false;
    std::fprintf(stderr,"[FO2 PHYSICAL WATER] capture disabled: %s; original rendering/SSR retained\n",e.what());
  }
  ++impl->draws;
  impl->encodeNs += std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now() - started)
                        .count();
}
namespace {
struct MetalNotice {
  std::string text;
  uint32_t color;
  int seconds;
};
std::mutex noticeMutex;
std::vector<MetalNotice> notices;
std::atomic<bool> noticesActive{false};
}
extern "C" void fo2AddNotice(const char *text, uint32_t color, int seconds) {
  std::lock_guard<std::mutex> lock(noticeMutex);
  notices.push_back({text, color, seconds});
  noticesActive = true;
  std::printf("[NFSU2] Notice on screen: %s\n", text);
}

void Renderer::overlay(const std::shared_ptr<Image> &target,
                       const char *label) {
  FO2_GPU_ACTIVITY;
  if ((!label || !*label) && !vkbd::state().visible.load() && !noticesActive.load())
    return;
  if (!impl->font) {
    impl->font = std::make_shared<Image>();
    impl->font->width = kVkbdFontW;
    impl->font->height = kVkbdFontH;
    impl->font->rgba = {Bytes(kVkbdFontW * kVkbdFontH * 4, 255)};
    for (size_t i = 0; i < sizeof(kVkbdFont); ++i)
      impl->font->rgba[0][i * 4 + 3] = kVkbdFont[i];
    impl->font->rgba[0][3] = 255;
  }
  struct Vertex {
    float x, y, u, v, r, g, b, a;
  };
  std::vector<Vertex> vertices;
  float scale = std::max(1.0f, float(target->height) / 600);
  auto quad = [&](float x, float y, float w, float h, float u, float v,
                  float uw, float vh, std::array<float, 4> color) {
    float px[4] = {x, x + w, x + w, x}, py[4] = {y, y, y + h, y + h};
    unsigned indices[] = {0, 1, 2, 0, 2, 3};
    for (unsigned n : indices)
      vertices.push_back(
          {px[n] * 2 / target->width - 1, 1 - py[n] * 2 / target->height,
           u + (n == 1 || n == 2 ? uw : 0), v + (n >= 2 ? vh : 0), color[0],
           color[1], color[2], color[3]});
  };
  auto rect = [&](float x, float y, float w, float h,
                  std::array<float, 4> color) {
    quad(x, y, w, h, 0.5f / kVkbdFontW, 0.5f / kVkbdFontH, 0, 0, color);
  };
  auto text = [&](float x, float y, const std::string &value, std::array<float, 4> color = {1,1,1,1}) {
    for (unsigned char ch : value) {
      if (ch >= 32 && ch < 128) {
        unsigned i = ch - 32;
        quad(x, y, 16 * scale, 16 * scale, float((i % 16) * 16) / kVkbdFontW,
             float((i / 16) * 16) / kVkbdFontH, 16.0f / kVkbdFontW,
             16.0f / kVkbdFontH, color);
      }
      x += 9 * scale;
    }
  };
  if (label && *label) {
    rect(10 * scale, 8 * scale, (std::strlen(label) * 9 + 12) * scale,
         22 * scale, {0, 0, 0, 0.7});
    text(16 * scale, 11 * scale, label);
  }
  if (noticesActive.load()) {
    static const auto firstFrame = std::chrono::steady_clock::now();
    static const char *duration = std::getenv("FO2_NOTICE_SEC");
    static const int forced = duration ? std::atoi(duration) : 0;
    const auto age = std::chrono::duration<double>(std::chrono::steady_clock::now() - firstFrame).count();
    std::lock_guard<std::mutex> lock(noticeMutex);
    notices.erase(std::remove_if(notices.begin(), notices.end(), [&](const MetalNotice &n) {
      return age > (forced ? forced : n.seconds);
    }), notices.end());
    noticesActive = !notices.empty();
    float y = 33 * scale;
    const size_t columns = std::max(1, int((target->width / scale - 32) / 9));
    for (const auto &n : notices) {
      std::array<float,4> color{};
      for (int k=0;k<4;++k) color[k]=((n.color >> (24-8*k)) & 255) / 255.f;
      std::istringstream lines(n.text);
      std::string line;
      while (std::getline(lines, line)) {
        for (size_t pos=0; pos<line.size(); pos+=columns) {
          auto part=line.substr(pos,columns);
          rect(10*scale,y,(part.size()*9+12)*scale,18*scale,{0,0,0,.75f});
          text(16*scale,y,part,color);
          y+=18*scale;
        }
      }
    }
  }
  if (vkbd::state().visible.load()) {
    auto &rows = vkbd::layout();
    float unit = 30 * scale, originX = (target->width - unit * 12) / 2,
          originY = target->height - (rows.size() + 1) * unit;
    rect(originX - 6 * scale, originY - 6 * scale, unit * 12 + 12 * scale,
         unit * rows.size() + 12 * scale, {0, 0, 0, 0.85});
    for (unsigned row = 0; row < rows.size(); ++row) {
      float x = originX;
      for (unsigned col = 0; col < rows[row].size(); ++col) {
        auto key = rows[row][col];
        float w = key.width * unit;
        bool selected = int(row) == vkbd::state().row.load() &&
                        int(col) == vkbd::state().col.load();
        rect(x, originY + row * unit, w - 3 * scale, unit - 3 * scale,
             selected ? std::array<float, 4>{0.1, 0.4, 0.7, 1}
                      : std::array<float, 4>{0.15, 0.15, 0.15, 1});
        char c = vkbd::state().shift.load() ? key.upper : key.lower;
        std::string name = key.special == vkbd::kEnter    ? "Enter"
                           : key.special == vkbd::kSpace  ? "Space"
                           : key.special == vkbd::kShift  ? "Shift"
                           : key.special == vkbd::kDelete ? "Del"
                                                          : std::string(1, c);
        text(x + 3 * scale, originY + row * unit + 5 * scale, name);
        x += w;
      }
    }
  }
  if (vertices.empty())
    return;
  Draw d;
  d.origin=Draw::Origin::Renderer;
  d.color = target;
  d.raster.depthOn = false;
  d.raster.depthWrite = false;
  d.raster.blendOn = true;
  d.raster.src = Blend::SrcAlpha;
  d.raster.dst = Blend::InvSrcAlpha;
  d.raster.srcAlpha = Blend::One;
  d.raster.dstAlpha = Blend::InvSrcAlpha;
  d.raster.viewport[2] = target->width;
  d.raster.viewport[3] = target->height;
  d.vs = std::make_shared<Shader>();
  d.vs->vertex = true;
  d.vs->entry = "overlayVS";
  setMetalSource(*d.vs, R"MSL(#include <metal_stdlib>
using namespace metal;
struct I{float2 p [[attribute(0)]];float2 uv [[attribute(1)]];float4 c [[attribute(2)]];};struct O{float4 p [[position]];float2 uv;float4 c;};vertex O overlayVS(I i [[stage_in]]){return {float4(i.p,0,1),i.uv,i.c};}
)MSL");
  d.ps = std::make_shared<Shader>();
  d.ps->entry = "overlayPS";
  d.ps->samplerMask = 1;
  setMetalSource(*d.ps, R"MSL(#include <metal_stdlib>
using namespace metal;
struct O{float4 p [[position]];float2 uv;float4 c;};fragment float4 overlayPS(O i [[stage_in]],texture2d<float> image [[texture(0)]],sampler smp [[sampler(0)]]){return i.c*image.sample(smp,i.uv);}
)MSL");
  d.attributes = {{0, 0, 0, Element::Float2},
                  {1, 0, 8, Element::Float2},
                  {2, 0, 16, Element::Float4}};
  d.strides[0] = sizeof(Vertex);
  d.streams[0] = std::make_shared<Buffer>();
  d.streams[0]->streamed=true;
  d.streams[0]->bytes.resize(vertices.size() * sizeof(Vertex));
  std::memcpy(d.streams[0]->bytes.data(), vertices.data(),
              d.streams[0]->bytes.size());
  d.count = vertices.size();
  d.textures[0] = impl->font;
  d.samplers[0].address[0] = d.samplers[0].address[1] = AddressMode::ClampToEdge;
  draw(d);
  if (impl->inventory.enabled) impl->inventory.composition("graph-overlay",{},impl->image(target));
}

void Renderer::copy(const std::shared_ptr<Image> &from,
                    const std::shared_ptr<Image> &to, const uint32_t *sr,
                    const uint32_t *dr, bool linear) {
  FO2_GPU_ACTIVITY;
  @autoreleasepool {
    if (from == to)
      throw error("Overlapping Metal copy");
    impl->scenePost.copied(from,to);
    impl->blit(impl->image(from), impl->image(to), sr, dr, linear);
  }
}
void Renderer::checkTransfers() {
  auto src=std::make_shared<Image>(),dst=std::make_shared<Image>();
  src->width=src->height=dst->width=dst->height=4;
  src->rgba={Bytes(64,0)};
  dst->rgba={Bytes(64,37)};
  std::fill_n(src->rgba[0].begin()+4,4,211);
  uint32_t from[]={1,0,1,1},to[]={1,1,2,2};
  copy(src,dst,from,to,false);
  auto pixels=read(dst);
  for (unsigned y=0;y<4;++y) for (unsigned x=0;x<4;++x) {
      auto expected=(x==1 || x==2) && (y==1 || y==2) ? 211 : 37;
      for (unsigned c=0;c<4;++c)
          if (pixels[4*(y*4+x)+c]!=expected) throw error("Partial surface copy");
  }
  impl->liveFrame.verify();
  const auto& plan=impl->liveFrame.description();
  unsigned images=0,buffers=0,result=0;
  for (const auto& edge:plan.edges()) {
      if (edge.hazard!=FramePlan::Hazard::RAW || edge.source==FramePlan::external) continue;
      const auto& producer=plan.passes()[edge.source];
      const auto& consumer=plan.passes()[edge.destination];
      if (consumer.name=="surface-copy") {
          images+=producer.name=="texture-upload";
          buffers+=producer.name=="cpu-upload";
      }
      if (producer.name=="surface-copy" && consumer.operation==FramePlan::Operation::Readback) ++result;
  }
  const auto& passes=plan.passes();
  if (images!=2 || buffers!=1 || result!=1 || passes.size()<2 ||
      passes[passes.size()-2].operation!=FramePlan::Operation::Wait)
      throw error("Missing partial copy dependencies");
  std::puts("[Metal check] Partial surface copy, preserved target and synchronized readback passed");
}
void Renderer::checkSceneAA(const std::shared_ptr<Image>& src,const std::shared_ptr<Image>& dst) {
  @autoreleasepool {
    auto input=impl->image(src),output=impl->image(dst);
    if (input==output || input.width!=output.width || input.height!=output.height || !impl->prepareAA(output))
        throw error("Invalid SMAA fixture or pipeline");
    impl->endPass();
    if (!impl->prepareBloom()) throw error("Bloom test pipeline");
    auto& graph=impl->postGraphs.get(false,true,PostGraph::Route::Spatial,false);
    std::vector<uint8_t> reference,glow;
    for (bool reuse:{false,true}) {
        impl->preparePostImages(graph,input,output,reuse);
        auto first=impl->highlights,second=impl->blurTemp;
        if (!first || !second || !impl->aaEdges) throw error("Post test textures");
        // Exercise the same physical range as HDR, SMAA weights and a
        // subsequent lighting copy. Compare with independent allocations.
        auto w=input.width,h=input.height;
        bool full=w==960 && h==540 && !impl->frameHeap;
        auto original=impl->aaWeights;
        id<MTLTexture> hdr=nil,scratch=nil;
        if (full) {
            if (reuse) hdr=impl->frameTexture(impl->postDescriptor(w,h,MTLPixelFormatRGBA16Float),"hdr",true);
            if (hdr) {
                auto desc=impl->postDescriptor(w,h,MTLPixelFormatRGBA8Unorm);
                impl->aaWeights=impl->frameTexture(desc,"weights");
                scratch=impl->frameTexture(desc,"atmosphere");
                if (!impl->aaWeights || !scratch) throw error("Frame heap fixture");
            } else hdr=impl->postImage(w,h,MTLPixelFormatRGBA16Float);
        }
        impl->begin();
        if (hdr) impl->postDraw(@"Test linear scene",impl->extractState,hdr,input,w,h);
        impl->postDraw(@"HDR highlights",impl->extractState,first,hdr ? hdr : input,first.width,first.height);
        impl->postDraw(@"HDR bloom X",impl->blurState,second,first,1,0);
        impl->postDraw(@"HDR bloom Y",impl->blurState,first,second,0,1);
        // Stand in for the final resolve read before the edge pass reuses storage.
        size_t bytes=first.width*8,row=(bytes+255)&~size_t(255);
        auto copy=[impl->device newBufferWithLength:row*first.height options:MTLResourceStorageModeShared];
        if (!copy) throw error("Post test readback buffer");
        auto blit=[impl->command blitCommandEncoder];
        [blit copyFromTexture:first sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
            sourceSize:MTLSizeMake(first.width,first.height,1) toBuffer:copy destinationOffset:0
            destinationBytesPerRow:row destinationBytesPerImage:row*first.height];
        [blit endEncoding];
        impl->detectEdges(input);
        impl->computeWeights();
        impl->blendAA(input,output);
        if (scratch) {
            auto transfer=[impl->command blitCommandEncoder];
            auto origin=MTLOriginMake(0,0,0);
            auto size=MTLSizeMake(w,h,1);
            [transfer copyFromTexture:output sourceSlice:0 sourceLevel:0 sourceOrigin:origin sourceSize:size
                toTexture:scratch destinationSlice:0 destinationLevel:0 destinationOrigin:origin];
            [transfer copyFromTexture:scratch sourceSlice:0 sourceLevel:0 sourceOrigin:origin sourceSize:size
                toTexture:output destinationSlice:0 destinationLevel:0 destinationOrigin:origin];
            [transfer endEncoding];
        }
        impl->submit(true);
        if (scratch) {
            impl->discardFrameStorage();
            impl->aaWeights=original;
        }
        auto pixels=read(dst);
        auto data=static_cast<const uint8_t*>(copy.contents);
        if (!reuse) {
            reference=pixels;
            glow.assign(data,data+row*first.height);
        } else {
            if (reference!=pixels) throw error("Transient SMAA mismatch");
            for (size_t y=0;y<first.height;++y)
                if (std::memcmp(data+y*row,glow.data()+y*row,bytes)) throw error("Transient bloom mismatch");
            if (scratch) std::puts("[Metal check] Shared HDR, SMAA weights and lighting copy identical");
            if (impl->postHeap)
                std::printf("[Metal check] Post heap %zu of %zu bytes, bloom and SMAA identical\n",
                            size_t(impl->postHeap.size),impl->postSeparateBytes);
        }
    }
  }
}
Bytes Renderer::read(const std::shared_ptr<Image> &image) {
  FO2_GPU_ACTIVITY;
  @autoreleasepool {
    auto texture = impl->image(image);
    const auto& source=image->parent ? image->parent : image;
    if (source->blocks) {
      auto target=std::make_shared<Image>();
      target->width=image->width;
      target->height=image->height;
      texture=impl->image(target);
      impl->blit(impl->image(image),texture,nullptr,nullptr,false);
    }
    wait();
    if (image->depth)
      throw error("Depth CPU readback unavailable");
    Bytes data(size_t(image->width) * image->height * 4);
    if (impl->inventory.enabled) impl->inventory.declare("readback",{texture},{},{},FramePlan::Operation::Readback);
    impl->inventory.transfer("readback",texture,nil,FramePlan::Operation::Readback);
    auto readPixels=[&] {
      [texture getBytes:data.data() bytesPerRow:image->width * 4
              fromRegion:MTLRegionMake2D(0,0,image->width,image->height) mipmapLevel:0];
    };
    if (impl->liveFrame.inPresentation()) readPixels();
    else {
      impl->liveFrame.issue({"readback",FramePlan::Operation::Readback,true,{impl->frameImage(texture)}},readPixels);
      impl->inventory.tag("graph-readback");
    }
    return data;
  }
}
void Renderer::setDebugCapture(bool enabled,bool color,bool materials){
  FO2_GPU_ACTIVITY;
  if(impl->debugEnabled!=enabled||impl->debugCaptureColor!=color||impl->debugCaptureMaterials!=materials){
    impl->resetDebugFrame();impl->debugEnabled=enabled;impl->debugCaptureColor=color;impl->debugCaptureMaterials=materials;
#ifdef FO2_IOS
    impl->carProbe.reset();
#endif
  }
}
std::shared_ptr<Image> Renderer::debugView(DebugView mode,float range){
  FO2_GPU_ACTIVITY;
  if(mode==DebugView::Off||!impl->debugEnabled)return {};
  impl->saveDebugDepth();
  if(!impl->debugValid)return {};
  if(!impl->debugOutput||impl->debugOutput->width!=impl->width||impl->debugOutput->height!=impl->height){
    impl->debugOutput=std::make_shared<Image>();impl->debugOutput->width=impl->width;
    impl->debugOutput->height=impl->height;impl->debugOutput->rgba={Bytes(size_t(impl->width)*impl->height*4)};
  }
  if(!impl->debugPS){
    impl->debugVS=std::make_shared<Shader>();impl->debugPS=std::make_shared<Shader>();
    for(auto shader:{impl->debugVS,impl->debugPS}){
      setMetalSource(*shader, debugViewSource);
    }
    impl->debugVS->vertex=true;impl->debugVS->entry="debugVS";
    impl->debugPS->entry="debugPS";impl->debugPS->samplerMask=1;
  }
  Draw d;d.origin=Draw::Origin::Renderer;d.color=impl->debugOutput;d.vs=impl->debugVS;d.ps=impl->debugPS;d.count=3;
  d.raster.depthOn=d.raster.depthWrite=false;d.raster.viewport[2]=impl->width;d.raster.viewport[3]=impl->height;
  d.textures[0]=impl->debugDepth;
  float c[8];std::copy(impl->selectedProjection.values.begin(),impl->selectedProjection.values.end(),c);
  c[4]=std::isfinite(range)&&range>0?range:200;c[5]=mode==DebugView::Normals?1:0;
  c[6]=impl->selectedShift[0];c[7]=impl->selectedShift[1];
  d.psConstants.resize(sizeof c);std::memcpy(d.psConstants.data(),c,sizeof c);draw(d);
  if (impl->inventory.enabled) impl->inventory.composition("graph-debug",{impl->image(d.textures[0])},impl->image(d.color));
  if(impl->frames%300==0)std::printf("[FO2 DEBUG VIEW] %s %ux%u vertices=%llu projection=%.6g %.6g %.6g %.6g\n",
      mode==DebugView::Depth?"depth":"normals",impl->width,impl->height,(unsigned long long)impl->bestWeight,c[0],c[1],c[2],c[3]);
  return impl->debugOutput;
}
std::shared_ptr<Image> Renderer::screenReflections(const std::shared_ptr<Image>& base,bool mask,bool enabled){
  FO2_GPU_ACTIVITY;
  if (!prepareReflections(enabled)) return {};
  if (!enabled) return base;
  Draw composite;
  traceReflections(base,mask,composite);
  return compositeReflections(composite,mask);
}
bool Renderer::prepareReflections(bool enabled) {
  impl->activeProbeConstants={};
  waterViewReady=false;
  if(impl->rtWaterOn)waterTraceState=1;
  if (impl->debugEnabled && impl->debugCaptureColor) impl->saveDebugDepth();
  const bool ready=impl->debugEnabled && impl->debugCaptureColor && impl->debugValid && impl->debugScene;
#ifdef FO2_IOS
  if (!ready || !enabled) pendingProbeCamera={};
#else
  (void)enabled;
#endif
  if (!ready) return false;
  if(impl->lateSceneReady&&(impl->lateSceneColorSource!=impl->selectedColorSource||impl->lateSceneDepthSource!=impl->selectedDepthSource))impl->lateSceneReady=false;
  waterViewReady=impl->selectedWater()!=nullptr;
  return true;
}
void Renderer::traceReflections(const std::shared_ptr<Image>& base,bool mask,Draw& d) {
#ifdef FO2_IOS
  const auto camera=pendingProbeCamera;
  pendingProbeCamera={};
#endif
  auto water=impl->selectedWater();
  auto makeImage=[](uint32_t w,uint32_t h){auto out=std::make_shared<Image>();out->width=w;out->height=h;out->rgba={Bytes(size_t(w)*h*4)};return out;};
  const auto [w,h] = reflectionGrid(impl->width,impl->height,reflectionMode()==ReflectionMode::SSR);
  if(!impl->liveFrame.inPresentation() && impl->ssrHalf && impl->sharedFrameImage(impl->image(impl->ssrHalf))) impl->ssrHalf.reset();
  if(!impl->ssrHalf||impl->ssrHalf->width!=w||impl->ssrHalf->height!=h)impl->ssrHalf=makeImage(w,h);
  if(!impl->debugOutput||impl->debugOutput->width!=impl->width||impl->debugOutput->height!=impl->height)impl->debugOutput=makeImage(impl->width,impl->height);
  if(!impl->ssrPS){
    auto source=std::string(debugViewSource)+ssrSource;
    auto shader=[&](const char* entry,bool vertex,uint32_t samplers){auto s=std::make_shared<Shader>();setMetalSource(*s, source);s->entry=entry;s->vertex=vertex;s->samplerMask=samplers;return s;};
    // Use a separate VS because the debug-view library may not yet exist.
    impl->ssrPS=shader("ssrPS",false,127);impl->ssrCompositePS=shader("ssrCompositePS",false,32767);
    if(!impl->debugVS)impl->debugVS=shader("debugVS",true,0);
  }
  float constants[32]{};std::copy(impl->selectedProjection.values.begin(),impl->selectedProjection.values.end(),constants);
  constants[5]=waterReflectionGain();
  constants[12]=water?1:0;constants[13]=worldWaterMaterial().reflectivity;constants[14]=worldWaterMaterial().roughness;constants[15]=float(unsigned(MaterialCue::WorldWater));
  constants[6]=impl->selectedShift[0];constants[7]=impl->selectedShift[1];constants[8]=w;constants[9]=h;constants[10]=mask?1:0;constants[11]=impl->debugCaptureMaterials?1:0;
#ifdef FO2_IOS
  if(!mask&&camera.valid&&impl->debugCaptureMaterials&&impl->materialSaved&&!impl->carProbeFailed)try{
    if(!impl->carProbeAtlas)impl->carProbeAtlas=makeImage(carProbeWidth,carProbeHeight);
    auto atlas=impl->image(impl->carProbeAtlas);
    if(!impl->carProbe){
      impl->carProbe=std::make_unique<CarReflectionProbe>(impl->device,atlas.pixelFormat);
      std::puts("[FO2 CAR REFLECTION] local probe enabled");
    }
    for(unsigned row=0;row<4;++row)std::copy(camera.rows[row].begin(),camera.rows[row].end(),constants+16+row*4);
    impl->endPass();impl->begin();
    impl->carProbe->update(impl->command,impl->frames,constants,impl->image(impl->debugDepth),
      impl->image(impl->lateSceneReady?impl->lateScene:impl->debugScene),impl->image(impl->materialSaved),atlas);
    constants[19]=1;
    std::copy_n(constants+16,16,impl->activeProbeConstants.begin());
  }catch(const std::exception& error){
    impl->carProbeFailed=true;
    std::fprintf(stderr,"[FO2 CAR REFLECTION] %s; retaining the original reflection\n",error.what());
  }
#endif
  d.origin=Draw::Origin::Renderer;d.color=impl->ssrHalf;d.vs=impl->debugVS;d.ps=impl->ssrPS;d.count=3;
  d.raster.depthOn=d.raster.depthWrite=false;d.raster.viewport[2]=w;d.raster.viewport[3]=h;
  d.textures[0]=impl->debugDepth;d.textures[1]=impl->lateSceneReady?impl->lateScene:impl->debugScene;d.textures[2]=impl->materialSaved;d.textures[3]=water?water->normals:nullptr;d.textures[4]=water?water->depth:impl->debugDepth;d.textures[5]=impl->carProbeAtlas;d.textures[6]=impl->vehicleSelected?impl->vehicleSaved:nullptr;
  d.psConstants.resize(sizeof constants);std::memcpy(d.psConstants.data(),constants,sizeof constants);
  if(reflectionSSRPassEnabled()||mask){
    draw(d);++impl->liveSSRDraws;
    if (water && impl->inventory.enabled) impl->inventory.composition("graph-water-trace",
        {impl->image(water->normals),impl->image(water->depth)});
    if (impl->inventory.enabled) impl->inventory.composition("graph-trace",
        {impl->image(d.textures[0]),impl->image(d.textures[1])},impl->image(d.color));
  }
  else {float zero[4]{};clear(impl->ssrHalf,{},1,zero,1,0);}
  std::shared_ptr<Image> rtWater;
  if(impl->rtWaterOn&&impl->frames%300==0)std::printf("[FO2 RT WATER GATE] frame=%llu requested=%d water=%d scene=%d parts=%zu shift=(%.9g,%.9g) raster-compatible=%d\n",
    (unsigned long long)impl->frames,int(waterTraceRequested.load()),int(water!=nullptr),int(impl->selectedWaterTrace.has_value()),
    impl->selectedWaterTrace?impl->selectedWaterTrace->parts.size():0,constants[6],constants[7],int(traceRasterShiftMatches(constants[6],constants[7],impl->width,impl->height)));
  bool sceneMode=reflectionMode()==ReflectionMode::RT;
#if FO2_ADVANCED_METAL
  if(impl->rtWaterOn&&waterTraceRequested.load()&&(sceneMode||water)&&!mask&&traceRasterShiftMatches(constants[6],constants[7],impl->width,impl->height))try{
    auto snapshot=std::move(impl->selectedWaterTrace);impl->selectedWaterTrace.reset();
    if(snapshot&&!snapshot->parts.empty()){
      // The main and RT buffers use the same queue. Commit raster first so
      // Metal orders its texture writes before RT, while the CPU prepares RT.
      impl->submit(false);
      if(!impl->waterTrace)impl->waterTrace=std::make_unique<WaterTrace>(impl->device,false,impl->queue);
      auto texture=impl->waterTrace->render(std::move(*snapshot),impl->frames,constants,impl->image(impl->debugDepth),
        impl->image(impl->lateSceneReady?impl->lateScene:impl->debugScene),impl->image(water?water->normals:impl->debugScene),impl->image(water?water->depth:impl->debugDepth),
        [&](const std::shared_ptr<Image>& image,bool srgb){return impl->formatImage(image,srgb);},
        [&](const Sampler& sampler){return impl->sampler(sampler);},sceneMode,impl->materialSaved?impl->image(impl->materialSaved):nil);
      auto wrap=[](id<MTLTexture> value){
        auto out=std::make_shared<Image>();out->width=uint32_t(value.width);out->height=uint32_t(value.height);
        auto gpu=std::make_shared<GPUImage>();gpu->value=value;gpu->version=out->version;out->allocation.set(gpu);return out;
      };
      if(texture&&sceneMode){
        impl->primaryColor=wrap(impl->waterTrace->primaryImage());
        impl->primarySurface=wrap(impl->waterTrace->surfaceImage());
        auto tiles=impl->waterTrace->submergedImage();
        impl->submergedTiles=tiles?wrap(tiles):nullptr;d.textures[13]=impl->submergedTiles;
        auto uv=impl->waterTrace->refractionImage();
        impl->refractionUV=uv?wrap(uv):nullptr;d.textures[14]=impl->refractionUV;
        d.textures[11]=impl->primaryColor;d.textures[12]=impl->primarySurface;
      }
      if(texture){rtWater=wrap(texture);waterTraceState=2;}
    }
  }catch(const std::exception& e){impl->rtWaterOn=false;waterTraceState=3;impl->waterTraceScene.disable();impl->waterTrace.reset();
    std::fprintf(stderr,"[FO2 RT WATER] Disabled: %s; fallback=%s\n",e.what(),reflectionSSRPassEnabled()?"SSR":"native base (SSR disabled)");}
#endif
  impl->currentWaterTrace=rtWater;impl->currentWaterTraceFrame=impl->frames;
  constants[4]=rtWater?(sceneMode?3:0)+(Impl::cleanRTWater()?(water&&water->pool?3:2):1):0;std::memcpy(d.psConstants.data(),constants,sizeof constants);d.textures[8]=rtWater;d.textures[9]=(waterReplacementEnabled()||Impl::cleanRTWater())&&water?water->legacy:nullptr;d.textures[10]=water?water->color:nullptr;
  if(impl->rtWaterOn&&!mask)Impl::enablePoolRefraction(d,water);
  d.color=impl->debugOutput;d.ps=impl->ssrCompositePS;d.raster.viewport[2]=impl->width;d.raster.viewport[3]=impl->height;
  d.textures[0]=base;d.textures[1]=impl->lateSceneReady?impl->lateScene:impl->debugScene;d.textures[2]=impl->ssrHalf;d.textures[3]=impl->materialSaved;d.textures[4]=water?water->normals:nullptr;d.textures[5]=impl->lateSceneReady?impl->lateScene:(water?water->color:impl->debugScene);d.textures[6]=impl->debugDepth;d.textures[7]=water?water->depth:impl->debugDepth;
}
std::shared_ptr<Image> Renderer::compositeReflections(const Draw& d,bool mask) {
  const auto& base=d.textures[0];
  const auto& rtWater=d.textures[8];
  const auto w=impl->ssrHalf->width,h=impl->ssrHalf->height;
  const auto water=impl->selectedWater();
  draw(d);
  if (water && impl->inventory.enabled) impl->inventory.composition("graph-water-composite",
      {impl->image(water->normals),impl->image(water->depth),impl->image(water->color)});
  if (impl->inventory.enabled) impl->inventory.composition("graph-composite",
      {impl->image(base),impl->image(d.textures[1]),impl->image(d.textures[2]),impl->image(d.textures[6])},impl->image(d.color));
  if(impl->frames%300==0){
    std::printf("[FO2 SSR] %s %ux%u 48 steps, %s receiver mask; confidence-weighted surface resolve\n",!reflectionSSRPassEnabled()?"disabled (RT-only)":mask?"mask":"on",w,h,impl->debugCaptureMaterials?"material":"geometric");
    if(impl->debugCaptureMaterials){
      std::printf("[FO2 MATERIALS] draws:");
      for(size_t i=0;i<std::size(materialCueNames);++i)std::printf(" %s=%llu",materialCueNames[i],(unsigned long long)impl->materialDraws[i]);
      std::putchar('\n');impl->materialDraws={};
    }
    std::printf("[FO2 WATER] matched=%d captured=%llu dropped=%llu\n",water?1:0,(unsigned long long)impl->waterDraws,(unsigned long long)impl->waterDropped);impl->waterDraws=impl->waterDropped=0;
  }
  const char* captureRT=std::getenv("FO2_RT_WATER_CAPTURE");
#if FO2_ADVANCED_METAL
  if(rtWater&&impl->waterTrace&&impl->waterTrace->waterRayCount()>=4096&&impl->rtAutoInspections<3&&
     (impl->rtAutoInspections==0||impl->frames>=impl->rtInspectionFrame+300)&&(!captureRT||std::strcmp(captureRT,"0"))){
    const char* session=std::getenv("FO2_METAL_SESSION_DIR");if(session&&*session){
      ++impl->rtAutoInspections;impl->rtInspectionFrame=impl->frames;
      captureReflectionDiagnostics((fo2fs::path(session)/"rt-water-inspect").string(),base);
      if(impl->waterTrace->rayOnlyMaterialHitCount()>=16)impl->rayOnlyInspected=true;
      if(impl->waterTrace->detachedMaterialHitCount()>=16)impl->detachedInspected=true;
    }
  }
  if(rtWater&&impl->waterTrace&&!impl->rayOnlyInspected&&impl->waterTrace->rayOnlyMaterialHitCount()>=16&&
     (!captureRT||std::strcmp(captureRT,"0"))){
    const char* session=std::getenv("FO2_METAL_SESSION_DIR");if(session&&*session){
      impl->rayOnlyInspected=true;
      captureReflectionDiagnostics((fo2fs::path(session)/"rt-ray-only-inspect").string(),base);
      if(impl->waterTrace->detachedMaterialHitCount()>=16)impl->detachedInspected=true;
    }
  }
  if(rtWater&&impl->waterTrace&&!impl->detachedInspected&&impl->waterTrace->detachedMaterialHitCount()>=16&&
     (!captureRT||std::strcmp(captureRT,"0"))){
    const char* session=std::getenv("FO2_METAL_SESSION_DIR");if(session&&*session){
      impl->detachedInspected=true;
      captureReflectionDiagnostics((fo2fs::path(session)/"rt-detached-inspect").string(),base);
    }
  }
#endif
  return impl->debugOutput;
}
bool Renderer::captureReflectionDiagnostics(const std::string& directory,const std::shared_ptr<Image>& base){
#if FO2_ADVANCED_METAL
  FO2_GPU_ACTIVITY;
  if(!impl->debugEnabled||!impl->debugValid||!impl->debugScene||!impl->ssrPS)return false;
  if(base&&(base->width!=impl->width||base->height!=impl->height))return false;
  try{
    auto folder=fo2fs::path(directory)/("slot-"+std::to_string(impl->reflectionInspections++%8));
    fo2fs::create_directories(folder);
    fo2fs::remove(folder/"inspection.json");
    Impl::WaterLayer* water=nullptr;
    for(auto& layer:impl->waterLayers)if(layer.active&&layer.sourceColor==impl->selectedColorSource&&layer.sourceDepth==impl->selectedDepthSource){water=&layer;break;}
    auto makeImage=[](uint32_t w,uint32_t h){auto out=std::make_shared<Image>();out->width=w;out->height=h;out->rgba={Bytes(size_t(w)*h*4)};return out;};
    // Render into private inspection targets: neither displayed output nor the
    // cached reflection image may be overwritten by screenshot diagnostics.
    const auto [w,h] = reflectionGrid(impl->width,impl->height,reflectionMode()==ReflectionMode::SSR);
    auto mask=makeImage(impl->width,impl->height),hits=makeImage(w,h);
    float c[32]{};std::copy(impl->selectedProjection.values.begin(),impl->selectedProjection.values.end(),c);
    std::copy(impl->activeProbeConstants.begin(),impl->activeProbeConstants.end(),c+16);
    c[5]=waterReflectionGain();
    c[6]=impl->selectedShift[0];c[7]=impl->selectedShift[1];c[11]=impl->debugCaptureMaterials?1:0;
    c[12]=water?1:0;c[13]=worldWaterMaterial().reflectivity;c[14]=worldWaterMaterial().roughness;c[15]=float(unsigned(MaterialCue::WorldWater));
    Draw d;d.origin=Draw::Origin::Renderer;d.vs=impl->debugVS;d.ps=impl->ssrPS;d.count=3;d.raster.depthOn=d.raster.depthWrite=false;
    d.textures[0]=impl->debugDepth;d.textures[1]=impl->lateSceneReady?impl->lateScene:impl->debugScene;d.textures[2]=impl->materialSaved;
    d.textures[3]=water?water->normals:nullptr;d.textures[4]=water?water->depth:impl->debugDepth;d.textures[5]=impl->carProbeAtlas;d.textures[6]=impl->vehicleSelected?impl->vehicleSaved:nullptr;
    auto render=[&](const std::shared_ptr<Image>& target,bool receiverMask){
      d.color=target;d.raster.viewport[2]=target->width;d.raster.viewport[3]=target->height;
      c[8]=target->width;c[9]=target->height;c[10]=receiverMask?1:0;
      d.psConstants.resize(sizeof c);std::memcpy(d.psConstants.data(),c,sizeof c);draw(d);return read(target);
    };
    auto receivers=render(mask,true);Bytes reflections;
    if(impl->vehicleSelected && reflectionSSRPassEnabled()){
      c[8]=hits->width;c[9]=hits->height;c[10]=2;
      d.color=hits;d.raster.viewport[2]=hits->width;d.raster.viewport[3]=hits->height;
      std::memcpy(d.psConstants.data(),c,sizeof c);draw(d);
      auto cross=read(hits);
      size_t count=0;
      for(size_t i=0;i<cross.size();i+=4)
        if(cross[i]&&cross[i+1]&&cross[i]!=cross[i+1]&&cross[i+3])++count;
      std::printf("[FO2 SSR CARS] frame=%llu distinct_owner_hits=%zu\n",(unsigned long long)impl->frames,count);
    }
    if(reflectionSSRPassEnabled())reflections=render(hits,false);
    else {
      float zero[4]{};clear(hits,{},1,zero,1,0);reflections=read(hits);
      c[8]=hits->width;c[9]=hits->height;c[10]=0;
      d.psConstants.resize(sizeof c);std::memcpy(d.psConstants.data(),c,sizeof c);
    }
    auto save=[&](const char* name,const Bytes& bytes,unsigned w,unsigned h){
      std::ofstream f(folder/name,std::ios::binary);f.exceptions(std::ios::badbit|std::ios::failbit);
      writeDiagnosticPPM(f,bytes,w,h);
    };
    auto saveRGBA=[&](const char* name,const Bytes& bytes){
      std::ofstream file(folder/name,std::ios::binary);file.exceptions(std::ios::badbit|std::ios::failbit);
      file.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
    };
    save("receivers.ppm",receivers,mask->width,mask->height);
    save("reflection-radiance.ppm",reflections,hits->width,hits->height);
    uint64_t probeTexels=0,probeOnlyHits=0;
    if(c[19]>0&&impl->carProbeAtlas){
      auto atlas=read(impl->carProbeAtlas);
      for(size_t i=3;i<atlas.size();i+=4)if(atlas[i])++probeTexels;
      save("car-probe.ppm",atlas,impl->carProbeAtlas->width,impl->carProbeAtlas->height);
      c[19]=0;
      auto screenOnly=render(makeImage(hits->width,hits->height),false);
      for(size_t i=3;i<screenOnly.size();i+=4)if(!screenOnly[i]&&reflections[i])++probeOnlyHits;
      c[19]=1;
      std::memcpy(d.psConstants.data(),c,sizeof c);
    }
    save("opaque-scene.ppm",read(impl->debugScene),impl->width,impl->height);
    // The preceding synchronous read has completed the scene. Only inspect
    // dedicated textures here. Shared HDR storage may already hold post FX.
    if (std::getenv("FO2_CAPTURE_LAYERS")) {
      fo2fs::remove(folder/"motion-view.f32"); // Invalidate any previous slot contents.
      if (impl->reuseFrameImages || !impl->motionDone) throw error("Missing dedicated inspection layers");
      auto saveHalf=[&](id<MTLTexture> texture,MTLPixelFormat format,size_t channels,const char* name) {
        if (!texture || texture.pixelFormat!=format || texture.width!=impl->width ||
            texture.height!=impl->height || texture.heap) throw error("Invalid inspection layer");
        const size_t bytes=texture.width*channels*2, row=(bytes+255)&~size_t(255);
        auto output=[impl->device newBufferWithLength:row*texture.height options:MTLResourceStorageModeShared];
        auto cmd=[impl->queue commandBuffer];
        auto blit=[cmd blitCommandEncoder];
        if (!output || !blit) throw error("Inspection readback unavailable");
        [blit copyFromTexture:texture sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
                   sourceSize:MTLSizeMake(texture.width,texture.height,1) toBuffer:output destinationOffset:0
                   destinationBytesPerRow:row destinationBytesPerImage:row*texture.height];
        [blit endEncoding];
        [cmd commit];
        [cmd waitUntilCompleted];
        if (cmd.status!=MTLCommandBufferStatusCompleted) throw error("Inspection readback failed");
        std::ofstream file(folder/name,std::ios::binary);
        file.exceptions(std::ios::badbit|std::ios::failbit);
        for (size_t y=0;y<texture.height;++y)
          file.write(static_cast<const char*>(output.contents)+y*row,bytes);
      };
      saveHalf(impl->hdrLayer,MTLPixelFormatRGBA16Float,4,"scene-hdr.rgba16f");
      saveHalf(impl->velocity,MTLPixelFormatRG16Float,2,"motion.rg16f");
      const auto& view=impl->history.current;
      std::ofstream matrices(folder/"motion-view.f32",std::ios::binary);
      matrices.exceptions(std::ios::badbit|std::ios::failbit);
      for (const auto* matrix:{&view.camera,&view.projection})
        matrices.write(reinterpret_cast<const char*>(matrix->data()),matrix->size()*sizeof(float));
    }
    if(!impl->inspectionDepthPS){
      impl->inspectionDepthPS=std::make_shared<Shader>();auto& shader=*impl->inspectionDepthPS;
      shader.entry="inspectionDepthPS";shader.samplerMask=1;
      setMetalSource(shader, R"MSL(#include <metal_stdlib>
using namespace metal;
fragment float4 inspectionDepthPS(float4 p [[position]],depth2d<float,access::read> image [[texture(0)]]){
 uint bits=as_type<uint>(image.read(uint2(p.xy)));
 return float4(bits&255u,(bits>>8)&255u,(bits>>16)&255u,(bits>>24)&255u)/255.0;
}
)MSL");
    }
    auto saveDepth=[&](const std::shared_ptr<Image>& depth,const char* name){
      auto target=makeImage(impl->width,impl->height);Draw inspect;inspect.origin=Draw::Origin::Renderer;
      inspect.color=target;inspect.vs=impl->debugVS;inspect.ps=impl->inspectionDepthPS;inspect.count=3;
      inspect.raster.depthOn=inspect.raster.depthWrite=false;inspect.raster.viewport[2]=impl->width;inspect.raster.viewport[3]=impl->height;
      inspect.textures[0]=depth;draw(inspect);auto bytes=read(target);
      std::ofstream file(folder/name,std::ios::binary);file.exceptions(std::ios::badbit|std::ios::failbit);
      file.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());
      return bytes;
    };
    auto opaqueDepth=saveDepth(impl->debugDepth,"opaque-depth.f32");
    Bytes waterDepth,waterNormals;
    if(water){
      waterDepth=saveDepth(water->depth,"water-depth.f32");waterNormals=read(water->normals);
      save("water-normals.ppm",waterNormals,impl->width,impl->height);saveRGBA("water-normal-coverage.rgba8",waterNormals);
    }

    if(impl->lateSceneReady)save("pre-hud-scene.ppm",read(impl->lateScene),impl->width,impl->height);
    // The weights can already hold reflection data. Rebuild them in
    // independent scratch storage without disturbing the live composite.
    if (impl->aaDone && impl->aaInput.width==impl->width && impl->aaInput.height==impl->height) {
      auto before=makeImage(impl->width,impl->height),after=makeImage(impl->width,impl->height);
      auto input=impl->image(before),output=impl->image(after);
      impl->endPass();
      impl->begin();
      if (impl->inventory.enabled) impl->inventory.declare("inspect-aa",{impl->aaInput},{input},{},FramePlan::Operation::Copy);
      auto blit=[impl->command blitCommandEncoder];
      impl->inventory.transfer("inspect-aa",impl->aaInput,input);
      [blit copyFromTexture:impl->aaInput sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
            sourceSize:MTLSizeMake(impl->width,impl->height,1) toTexture:input
            destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0,0,0)];
      [blit endEncoding];
      auto weights=impl->aaWeights;
      if (!weights || impl->sharedFrameImage(weights)) {
          auto edges=impl->postImage(impl->width,impl->height,MTLPixelFormatRG8Unorm);
          weights=impl->postImage(impl->width,impl->height,MTLPixelFormatRGBA8Unorm);
          if (!edges || !weights) throw error("SMAA inspection scratch");
          impl->postDraw(@"Inspect SMAA edges",impl->aaEdgeState,edges,impl->aaInput,0,0);
          impl->postDraw(@"Inspect SMAA weights",impl->aaWeightState,weights,edges,0,0);
      }
      impl->postDraw(@"Inspect SMAA blend",impl->aaBlendState,output,impl->aaInput,0,0,weights);
      save("smaa-input.ppm",read(before),impl->width,impl->height);
      save("smaa-output.ppm",read(after),impl->width,impl->height);
    }
    if(water)save("water-pass-scene.ppm",read(water->color),impl->width,impl->height);
    std::array<unsigned,3> driverCounts{};
    uint64_t replacementPixels=0;
    if((waterReplacementEnabled()||Impl::cleanRTWater())&&water&&water->legacy){auto metadata=read(water->legacy);
      save("water-legacy-delta.ppm",metadata,impl->width,impl->height);saveRGBA("water-legacy-metadata.rgba8",metadata);
      for(size_t i=3;i<metadata.size();i+=4)if(metadata[i]>1)++replacementPixels;
    }
    Bytes strength=reflections;uint64_t receiverPixels=0,waterPixels=0,hitPixels=0,waterHitPixels=0;
    auto isWater=[&](size_t i){return receivers[i]==0&&receivers[i+1]==153&&receivers[i+2]==204;};
    for(size_t i=0;i<receivers.size();i+=4){if(isWater(i))++waterPixels;if(receivers[i]||receivers[i+1]||receivers[i+2])++receiverPixels;}
    for(unsigned y=0;y<hits->height;++y)for(unsigned x=0;x<hits->width;++x){
      size_t i=(size_t(y)*hits->width+x)*4;const auto alpha=reflections[i+3];
      strength[i]=strength[i+1]=strength[i+2]=alpha;
      if(alpha){++hitPixels;unsigned px=std::min(unsigned((x+.5)*mask->width/hits->width),mask->width-1);
        unsigned py=std::min(unsigned((y+.5)*mask->height/hits->height),mask->height-1);
        if(isWater((size_t(py)*mask->width+px)*4))++waterHitPixels;}
    }
    save("reflection-strength.ppm",strength,hits->width,hits->height);
    std::array<uint64_t,size_t(MaterialCue::Count)> cues{};
    Bytes material;
    if(impl->debugCaptureMaterials&&impl->materialSaved){material=read(impl->materialSaved);save("material-raw.ppm",material,impl->width,impl->height);
      for(size_t i=0;i<material.size();i+=4)if(material[i+2]<cues.size())++cues[material[i+2]];
    }
    uint64_t changedPixels=0,significantPixels=0,waterChangedPixels=0;
    uint64_t rtChanged=0,rtSignificant=0,rtWaterSignificant=0,rtNonwaterChanged=0;unsigned rtMaxDelta=0;
    struct DifferenceCounts {uint64_t changed=0,significant=0;unsigned maxDelta=0;};
    DifferenceCounts tileDelta,refractionDelta;
    bool rtCompared=base&&impl->currentWaterTrace&&impl->currentWaterTraceFrame==impl->frames;
    bool planeFallback=false;
    Bytes secondaryBaseline,rtComposite;

    if(base){
      auto composite=makeImage(impl->width,impl->height);d.color=composite;d.ps=impl->ssrCompositePS;
      d.raster.viewport[2]=impl->width;d.raster.viewport[3]=impl->height;
      d.textures[0]=base;d.textures[1]=impl->lateSceneReady?impl->lateScene:impl->debugScene;d.textures[2]=hits;d.textures[3]=impl->materialSaved;
      d.textures[4]=water?water->normals:nullptr;d.textures[5]=impl->lateSceneReady?impl->lateScene:(water?water->color:impl->debugScene);
      d.textures[6]=impl->debugDepth;d.textures[7]=water?water->depth:impl->debugDepth;
      draw(d);auto before=read(base),after=read(composite),difference=before;
      for(size_t i=0;i<before.size();i+=4){unsigned maximum=0;
        for(unsigned k=0;k<3;++k){unsigned delta=unsigned(std::abs(int(before[i+k])-int(after[i+k])));
          maximum=std::max(maximum,delta);difference[i+k]=uint8_t(std::min(255u,delta*8));}
        if(maximum)++changedPixels;if(maximum>=3){++significantPixels;if(isWater(i))++waterChangedPixels;}
      }
      save("base.ppm",before,impl->width,impl->height);save("composite.ppm",after,impl->width,impl->height);
      save("difference-x8.ppm",difference,impl->width,impl->height);
      if(impl->rtWaterOn&&fo2MetalSSREnabled())planeFallback=Impl::enablePoolRefraction(d,water);
      auto saveLayerDifference=[&](const Bytes& withLayer,Bytes other,const char* name,DifferenceCounts& counts){
        for(size_t i=0;i<other.size();i+=4){
          unsigned peak=0;
          for(unsigned k=0;k<3;++k){
            unsigned delta=unsigned(std::abs(int(withLayer[i+k])-int(other[i+k])));
            peak=std::max(peak,delta);other[i+k]=uint8_t(std::min(255u,delta*8));
          }
          if(peak)++counts.changed;
          if(peak>=3)++counts.significant;
          counts.maxDelta=std::max(counts.maxDelta,peak);
        }
        save(name,other,impl->width,impl->height);
      };
      if(!rtCompared&&planeFallback){
        draw(d);saveLayerDifference(after,read(composite),"pool-refraction-difference-x8.ppm",refractionDelta);
      }
      if(rtCompared){
        c[4]=Impl::cleanRTWater()?(water&&water->pool?3:2):1;
        if(impl->primaryColor){c[4]+=3;d.textures[11]=impl->primaryColor;d.textures[12]=impl->primarySurface;d.textures[13]=impl->submergedTiles;d.textures[14]=impl->refractionUV;}
        d.psConstants.resize(sizeof c);std::memcpy(d.psConstants.data(),c,sizeof c);
        d.textures[8]=impl->currentWaterTrace;d.textures[9]=(waterReplacementEnabled()||Impl::cleanRTWater())&&water?water->legacy:nullptr;d.textures[10]=water?water->color:nullptr;draw(d);auto hybrid=read(composite),rtDifference=after;
        for(size_t i=0;i<after.size();i+=4){unsigned maximum=0;
          for(unsigned k=0;k<3;++k){unsigned delta=unsigned(std::abs(int(after[i+k])-int(hybrid[i+k])));
            maximum=std::max(maximum,delta);rtDifference[i+k]=uint8_t(std::min(255u,delta*8));}
          rtMaxDelta=std::max(rtMaxDelta,maximum);if(maximum){++rtChanged;if(!isWater(i))++rtNonwaterChanged;}
          if(maximum>=3){++rtSignificant;if(isWater(i))++rtWaterSignificant;}
        }
        save("rt-composite.ppm",hybrid,impl->width,impl->height);
        save("rt-minus-ssr-x8.ppm",rtDifference,impl->width,impl->height);
        // Keep camera rays, surface reflections, postprocessing and HUD identical.
        auto compareLayer=[&](unsigned slot,const char* name,DifferenceCounts& counts){
          if(!d.textures[slot]&&!(slot==14&&planeFallback))return;
          auto withoutLayer=d;withoutLayer.textures[slot].reset();if(slot==14)withoutLayer.effects[58]=0;draw(withoutLayer);
          saveLayerDifference(hybrid,read(composite),name,counts);
        };
        compareLayer(13,"submerged-tile-difference-x8.ppm",tileDelta);
        compareLayer(14,"pool-refraction-difference-x8.ppm",refractionDelta);
        if(!impl->inspectionReflectionPS){impl->inspectionReflectionPS=std::make_shared<Shader>();
          auto& shader=*impl->inspectionReflectionPS;setMetalSource(shader, std::string(debugViewSource)+ssrSource);
          shader.entry="reflectionCopyPS";shader.samplerMask=1;}
        auto raw=makeImage(impl->currentWaterTrace->width,impl->currentWaterTrace->height);
        Draw inspect;inspect.origin=Draw::Origin::Renderer;inspect.color=raw;inspect.vs=impl->debugVS;inspect.ps=impl->inspectionReflectionPS;inspect.count=3;
        inspect.raster.depthOn=inspect.raster.depthWrite=false;inspect.raster.viewport[2]=raw->width;inspect.raster.viewport[3]=raw->height;
        inspect.textures[0]=impl->currentWaterTrace;draw(inspect);auto bytes=read(raw),strength=bytes;
        for(size_t i=0;i<strength.size();i+=4)strength[i]=strength[i+1]=strength[i+2]=uint8_t(std::min(255u,unsigned(bytes[i+3])*8));
        save("rt-radiance.ppm",bytes,raw->width,raw->height);save("rt-strength-x8.ppm",strength,raw->width,raw->height);
        saveRGBA("rt-water.rgba8",bytes);
        if(impl->primaryColor){
          inspect.textures[0]=impl->primaryColor;draw(inspect);
          save("rt-camera-color.ppm",read(raw),raw->width,raw->height);
          if(!material.empty() && reflectionMode()==ReflectionMode::RT){
            // Replay the same camera hits, native layers and HUD gates with
            // zero secondary confidence. A plain native-base comparison also
            // includes geometry and direct shading from the camera rays.
            auto noReflection=makeImage(raw->width,raw->height);
            float zero[4]{};clear(noReflection,{},1,zero,1,0);
            auto cameraOnly=d;cameraOnly.textures[8]=noReflection;
            cameraOnly.textures[13].reset();cameraOnly.textures[14].reset();cameraOnly.effects[58]=0;draw(cameraOnly);
            secondaryBaseline=read(cameraOnly.color);rtComposite=std::move(hybrid);
          }
        }
        driverCounts=impl->waterTrace->saveHitSources(folder/"rt-hit-source.pgm");
        for(unsigned mode=0;mode<2;++mode){
          if(!impl->inspectionWeightPS[mode]){
            auto shader=std::make_shared<Shader>();setMetalSource(*shader, reflectionWeightSource(metalSource(*impl->ssrCompositePS),mode));
            shader->entry="ssrCompositeWeightsPS";shader->samplerMask=32767;
            impl->inspectionWeightPS[mode]=shader;
          }
          Draw weights=d;weights.color=makeImage(impl->width,impl->height);weights.ps=impl->inspectionWeightPS[mode];
          draw(weights);auto values=read(weights.color);
          save(mode?"water-composite-gates.ppm":"rt-water-weights.ppm",values,impl->width,impl->height);
          saveRGBA(mode?"water-composite-gates.rgba8":"rt-water-weights.rgba8",values);
        }
        std::printf("[FO2 RT WATER INSPECT] frame=%llu same-frame RT vs %s: changed=%llu water>=3=%llu nonwater=%llu max-delta=%u; %s\n",
          (unsigned long long)impl->frames,reflectionSSRPassEnabled()?"SSR":"native base",(unsigned long long)rtChanged,(unsigned long long)rtWaterSignificant,
          (unsigned long long)rtNonwaterChanged,rtMaxDelta,folder.c_str());
      }

    }
    auto surfaceReport=[NSMutableDictionary dictionary];
    if(!material.empty()){
      auto counts=inspectMaterialSurfaces(material,opaqueDepth,waterNormals,waterDepth,secondaryBaseline,rtComposite);
      for(size_t i=0;i<counts.size();++i){
        auto key=i==backgroundBin?@"background":i==invalidCueBin?@"unrecognized-cue":i==waterLayerBin?@"water-layer":@(materialCueNames[i]);
        auto row=[NSMutableDictionary dictionaryWithObject:@(counts[i].pixels) forKey:@"pixels"];
        if(!secondaryBaseline.empty()){
          row[@"secondary_changed_pixels"]=@(counts[i].changed);
          row[@"secondary_changed_pixels_at_least_3_levels"]=@(counts[i].significant);
        }
        surfaceReport[key]=row;
      }
    }
    NSDictionary* report=@{@"raster_surface_pixels":surfaceReport,@"secondary_compared_to_same_camera":@(!secondaryBaseline.empty()),
      @"refraction_pool_plane":@(planeFallback),@"refraction_changed_pixels":@(refractionDelta.changed),@"refraction_changed_pixels_at_least_3_levels":@(refractionDelta.significant),
      @"refraction_max_channel_delta":@(refractionDelta.maxDelta),@"refraction_valid_samples":@(rtCompared?impl->waterTrace->refractionCount():0),
      @"submerged_tile_receivers":@(rtCompared?impl->waterTrace->tileReceiverCount():0),
      @"submerged_tile_driver_hits":@(rtCompared?impl->waterTrace->tileDriverCount():0),
      @"submerged_tile_shaded_hits":@(rtCompared?impl->waterTrace->tileShadedCount():0),
      @"submerged_tile_changed_pixels":@(tileDelta.changed),@"submerged_tile_changed_pixels_at_least_3_levels":@(tileDelta.significant),
      @"submerged_tile_max_channel_delta":@(tileDelta.maxDelta),
      @"reflection_mode":@(reflectionModeName()),@"ssr_trace_enabled":@(reflectionSSRPassEnabled()),@"live_ssr_draws_total":@(impl->liveSSRDraws),@"frame":@(impl->frames),@"ssr_display_enabled":@(fo2MetalSSREnabled()),@"water_layer_matched":@(water!=nullptr),
      @"depth_encoding":@"little-endian-float32",@"ssr_resolve":@"confidence-weighted-surface-bilinear-v1",@"projection":@[@(c[0]),@(c[1]),@(c[2]),@(c[3])],
      @"late_scene_reference":@(impl->lateSceneReady),@"receiver_pixels":@(receiverPixels),@"visible_water_receiver_pixels":@(waterPixels),@"half_resolution_nonzero_confidence_pixels":@(hitPixels),
      @"half_resolution_water_nonzero_confidence_pixels":@(waterHitPixels),@"opaque_unknown_pixels":@(cues[0]),@"opaque_cube_pixels":@(cues[1]),
      @"opaque_fixed_specular_pixels":@(cues[2]),@"opaque_water_cue_pixels":@(cues[3]),@"opaque_terrain_specular_pixels":@(cues[4]),
      @"rt_hit_source_codes":@[@"miss or no ray",@"screen",@"car material",@"geometry without radiance",@"prop diffuse material",@"screen and prop diffuse material"],
      @"ssr_reference_computed":@(reflectionSSRPassEnabled()),@"rt_prop_diffuse_hits":@(rtCompared&&impl->waterTrace?impl->waterTrace->propHitCount():0),@"rt_driver_draws":@(driverCounts[0]),@"rt_driver_hits":@(driverCounts[1]),@"rt_driver_screen_hits":@(driverCounts[2]),@"rt_camera_rays":@(rtCompared&&impl->primaryColor?size_t(impl->primaryColor->width)*impl->primaryColor->height:0),@"rt_camera_hits":@(rtCompared&&impl->primaryColor?impl->waterTrace->cameraHitCount():0),@"rt_camera_visible_candidates":@(rtCompared&&impl->primaryColor?impl->waterTrace->cameraVisibleCount():0),@"rt_reference":reflectionSSRPassEnabled()?@"ssr":@"native-base",@"rt_same_frame_compared":@(rtCompared),@"rt_source_frame":@(impl->currentWaterTraceFrame),
      @"weight_inspection_passes":@(rtCompared?2:0),
      @"weight_encoding":@"row-major RGBA8 UNORM; raw RT is quantized from float texture",
      @"rt_water_weights_channels":@[@"resolved hit alpha",@"replacement confidence",@"authored environment coefficient",@"authored/late agreement"],
      @"water_composite_gates_channels":@[@"HUD allowance",@"replacement mix",@"fallback mix",@"water receiver"],
      @"water_legacy_cube_disabled_requested":@(waterLegacyCubeDisabled()),
      @"water_cube_removed_draws_total":@(impl->waterCubeRemovedDraws),@"water_cube_removal_errors_total":@(impl->waterCubeRemovalErrors),
      @"water_reflection_gain":@(waterReflectionGain()),
      @"clean_rt_authored_weight":@(Impl::cleanRTWater()),@"water_legacy_replacement_enabled":@(waterReplacementEnabled()),@"water_legacy_replacement_pixels":@(replacementPixels),
      @"water_legacy_draw_audit":water?@{@"physical":@(water->replacement.physical),@"window_family":@(water->replacement.window),
        @"blend_rejected":@(water->replacement.blend),@"alpha_test_rejected":@0,@"alpha_test_draws":@(water->replacement.alphaTest),@"straight_alpha_accepted":@(water->replacement.straightAlpha),@"fill_rejected":@(water->replacement.fill),@"srgb_rejected":@(water->replacement.srgb),
        @"eligible":@(water->replacement.eligible),@"last_window_src":@(water->replacement.lastSrc),@"last_window_dst":@(water->replacement.lastDst),@"last_window_blend_op":@(water->replacement.lastBlend)}:@{},
      @"rt_near_visible_material_hits":@(rtCompared&&impl->waterTrace?impl->waterTrace->nearVisibleMaterialHitCount():0),
      @"rt_ray_only_material_hits":@(rtCompared&&impl->waterTrace?impl->waterTrace->rayOnlyMaterialHitCount():0),
      @"rt_detached_material_hits":@(rtCompared&&impl->waterTrace?impl->waterTrace->detachedMaterialHitCount():0),
      @"rt_vs_ssr_changed_pixels":@(rtChanged),@"rt_vs_ssr_changed_pixels_at_least_3_levels":@(rtSignificant),
      @"rt_vs_ssr_water_changed_pixels_at_least_3_levels":@(rtWaterSignificant),@"rt_vs_ssr_nonwater_changed_pixels":@(rtNonwaterChanged),@"rt_vs_ssr_max_channel_delta":@(rtMaxDelta),
      @"car_body_pixels":@(cues[unsigned(MaterialCue::CarBody)]),@"car_probe_covered_texels":@(probeTexels),@"car_probe_only_hits":@(probeOnlyHits),
      @"car_probe_camera":@[@(c[28]),@(c[29]),@(c[30])],
      @"car_probe_camera_forward":@[@(-c[24]),@(-c[25]),@(-c[26])],
      @"fresh_inspection_even_when_ssr_off":@YES,@"composite_compared":@(base!=nullptr),
      @"changed_pixels":@(changedPixels),@"changed_pixels_at_least_3_levels":@(significantPixels),@"water_changed_pixels_at_least_3_levels":@(waterChangedPixels),@"width":@(impl->width),@"height":@(impl->height)};
    NSError* error=nil;NSData* json=[NSJSONSerialization dataWithJSONObject:report options:NSJSONWritingPrettyPrinted error:&error];
    if(!json||![json writeToFile:[NSString stringWithUTF8String:(folder/"inspection.json").c_str()] options:NSDataWritingAtomic error:&error])
      throw std::runtime_error("SSR inspection report write failed");
    std::printf("[FO2 SSR INSPECT] frame=%llu receivers=%llu water=%llu hits=%llu water-hits=%llu changed=%llu water-changed=%llu: %s\n",
      (unsigned long long)impl->frames,(unsigned long long)receiverPixels,(unsigned long long)waterPixels,
      (unsigned long long)hitPixels,(unsigned long long)waterHitPixels,(unsigned long long)significantPixels,(unsigned long long)waterChangedPixels,folder.c_str());
    return true;
  }catch(const std::exception& error){std::fprintf(stderr,"[FO2 SSR INSPECT] Diagnostic failed: %s\n",error.what());return false;}
#else
  return false;
#endif
}
void Renderer::present(const std::shared_ptr<Image>& base,DebugView mode,bool reflections,
                       const OverlayCallback& overlayFrame,const CaptureCallback& capture) {
  FO2_GPU_ACTIVITY;
  using Route=PresentationGraph::Route;
  using Step=PresentationGraph::Step;
  const bool mask=mode==DebugView::SSRMask;
  bool ready=false;
  auto route=Route::Base;
  if (mask || mode==DebugView::SSR) {
    ready=prepareReflections(mask || reflections);
    if (ready && (mask || reflections)) route=Route::Reflections;
  } else if (mode!=DebugView::Off && impl->debugEnabled) {
    impl->saveDebugDepth();
    if (impl->debugValid) route=Route::Debug;
  }
  std::shared_ptr<Image> view;
  std::optional<Draw> composite;
  // Finish all prior producers before binding the presentation inputs.
  impl->endPass();
  const bool cube=impl->prepareCube();
  using Water=PresentationGraph::Water;
  auto* water=route==Route::Reflections ? impl->selectedWater() : nullptr;
  const auto layer=!water ? Water::None : water->legacy && (waterReplacementEnabled() || Impl::cleanRTWater())
      ? Water::Replacement : Water::Surface;
  auto finishScene=[&] {
    if (impl->unifiedActive) impl->endPass();
    impl->scenePost.reset();
  };
  auto bind=[&](FramePlan::Id slot,const FramePlan::Resource& resource)->FramePlan::Id {
    switch (slot) {
    case PresentationGraph::WaterNormals: return impl->frameImage(impl->image(water->normals));
    case PresentationGraph::WaterDepth: return impl->frameImage(impl->image(water->depth));
    case PresentationGraph::WaterColor: return impl->frameImage(impl->image(water->color));
    case PresentationGraph::WaterLegacy: return impl->frameImage(impl->image(water->legacy));
    case PresentationGraph::Base: return impl->frameImage(impl->image(base));
    case PresentationGraph::Scene:
      return impl->frameImage(impl->image(impl->lateSceneReady ? impl->lateScene : impl->debugScene));
    case PresentationGraph::Depth: return impl->frameImage(impl->image(impl->debugDepth));
    case PresentationGraph::Reflected: return impl->bindFrameReflection();
    case PresentationGraph::CubeHistory: return impl->frameImage(impl->trackCube,resource.lifetime);
    case PresentationGraph::CubeDepth: return impl->frameImage(impl->cubeDepth);
    default: return 0; // Graph-local reflection and view intermediates.
    }
  };
  std::vector<FramePlan::Id> cubeInputs;
  if (cube) {
    impl->replayInputs(impl->cubeDraws,cubeInputs);
    for (const auto& draw:impl->cubeDraws) {
      if (draw.base) cubeInputs.push_back(impl->frameImage(draw.base));
      if (draw.detail) cubeInputs.push_back(impl->frameImage(draw.detail));
    }
  }
  impl->liveFrame.execute(PresentationGraph::get(route,bool(capture),cube,layer),bind,[&](Step step,const FramePlan::Pass& pass) {
    auto selected=[&]() -> const std::shared_ptr<Image>& {
      return pass.reads.front().version.resource==PresentationGraph::View ? view : base;
    };
    switch (step) {
    case Step::Trace:
      traceReflections(base,mask,composite.emplace());
      break;
    case Step::Composite:
      view=compositeReflections(*composite,mask);
      break;
    case Step::Debug:
      view=debugView(mode);
      ready=bool(view);
      if (!ready) view=base;
      break;
    case Step::Overlay:
      if (overlayFrame) overlayFrame(selected(),ready);
      break;
    case Step::Capture: {
      const auto started=impl->profileFrames ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
      const auto& image=selected();
      auto pixels=read(image);
      if (impl->inventory.enabled) impl->inventory.composition("graph-capture",{impl->image(image)});
      capture(image,pixels);
      if (impl->profileFrames) {
        const auto elapsed=std::chrono::steady_clock::now()-started;
        std::fprintf(stderr,"[FO2 CAPTURE TIME] frame=%llu us=%llu\n",uint64_t(impl->frames+1),
                     uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count()));
      }
      break;
    }
    case Step::CubeFace:
      finishScene();
      impl->encodeCubeFace();
      break;
    case Step::Present:
      if (!cube) finishScene();
      display(selected());
      break;
    }
  },[&](Step step,auto& inputs) {
    if (step==Step::CubeFace) inputs.insert(inputs.end(),cubeInputs.begin(),cubeInputs.end());
  });
  impl->finishLiveFrame();
}
void Renderer::display(const std::shared_ptr<Image> &image) {
  impl->atmosphereDepth=nil;
  impl->atmosphereDone=false;
  impl->aaDone=false;
  if (!impl->temporalDone) impl->temporalValid=false;
  impl->temporalDone=false;
  if (!impl->fxDone) impl->fxValid=false;
  impl->fxDone=false;
  if (!impl->motionDone && impl->history.current.width) impl->history={};
  impl->motionDone=false;
  auto threadCpuNs=[](){timespec time{};return clock_gettime(CLOCK_THREAD_CPUTIME_ID,&time)==0?uint64_t(time.tv_sec)*1000000000ull+uint64_t(time.tv_nsec):0ull;};
  if(!impl->frames){impl->cpuReportNs=threadCpuNs();impl->cpuReportFrame=0;}
  if(!impl->frames)std::printf("[FO2 STARTUP] first Metal present %.3f seconds after renderer initialization\n",std::chrono::duration<double>(std::chrono::steady_clock::now()-impl->lastReport).count());
  @autoreleasepool {
    bool acquired=false;
    if (impl->layer) {
      const auto drawableRequested=std::chrono::steady_clock::now();
      id<CAMetalDrawable> drawable = [impl->layer nextDrawable];
      const auto drawableWait=std::chrono::steady_clock::now()-drawableRequested;
      impl->drawableWaitNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(drawableWait).count();
#ifdef FO2_IOS
      const double drawableWaitMs=std::chrono::duration<double, std::milli>(drawableWait).count();
#endif
      acquired=drawable!=nil;
      if (drawable) {
        auto shown=image;
        if(fo2TestSceneCurtain()){
          if(!impl->sceneCurtain){impl->sceneCurtain=std::make_shared<Image>();impl->sceneCurtain->width=impl->sceneCurtain->height=1;
            impl->sceneCurtain->rgba={Bytes{12,18,24,255}};}
          shown=impl->sceneCurtain;
        }
#ifdef FO2_IOS
        auto source=impl->image(shown);
        auto fitted=fitPresentation(source.width,source.height,drawable.texture.width,drawable.texture.height);
        uint32_t rect[]={fitted.x,fitted.y,fitted.width,fitted.height};
        impl->blit(source,drawable.texture,nullptr,rect,true,true);
        impl->sampleBenchmark(drawableWaitMs);
#else
        impl->blit(impl->image(shown), drawable.texture);
#endif
        if (impl->inventory.enabled) impl->inventory.composition(shown==image ? "graph-display" : "graph-curtain",
            {impl->image(shown)},drawable.texture);
        if (impl->inventory.enabled) impl->inventory.declare("present",{drawable.texture},{},{},FramePlan::Operation::Present);
        [impl->command presentDrawable:drawable];
        if (impl->inventory.enabled) impl->inventory.transfer("present",drawable.texture,nil,FramePlan::Operation::Present);
      }
    }
    impl->submit(false);
    ++impl->frames;
    if (impl->inventory.enabled) impl->inventory.finish(impl->frames,fo2MetalRaceActive());
    if (impl->profileFrames) {
      auto cpu=threadCpuNs();
      if (impl->profileCpu && cpu>=impl->profileCpu)
        std::fprintf(stderr,"[FO2 RENDER TIME] frame=%llu racing=%d cpu=%llu drawable=%llu slot=%llu submissions=%llu width=%u height=%u layer=%d acquired=%d\n",
            impl->frames,int(fo2MetalRaceActive()),(cpu-impl->profileCpu)/1000,
            (impl->drawableWaitNs-impl->profileDrawable)/1000,(impl->slotWaitNs-impl->profileSlot)/1000,
            impl->profileSubmissions,unsigned(impl->width),unsigned(impl->height),int(impl->layer!=nil),int(acquired));
      impl->profileCpu=cpu;
      impl->profileDrawable=impl->drawableWaitNs;
      impl->profileSlot=impl->slotWaitNs;
      impl->profileSubmissions=0;
    }
    if (impl->measureBuffers && !(impl->frames%120)) {
      if (auto* stats=geometryMetrics()) stats->report(impl->frames,fo2MetalRaceActive());
      const auto& s=impl->uploads;
      std::fprintf(stderr,"[FO2 BUFFERS] frame=%llu racing=%d pooled=%d creates=%llu pages=%llu reused=%llu bytes=%llu hits=%llu saved=%llu\n",
          impl->frames,int(fo2MetalRaceActive()),int(impl->streamGeometry),
          s.creates,s.pages,s.reused,s.bytes,s.hits,s.saved);
      const auto& r=impl->streams;
      std::fprintf(stderr,"[FO2 STREAM] frame=%llu racing=%d enabled=%d scene=%llu other=%llu served=%llu uploaded=%llu creates=%llu hits=%llu resident=%zu\n",
          impl->frames,int(fo2MetalRaceActive()),int(impl->keepStreams),r.scene,r.other,
          r.served,r.uploaded,r.creates,r.hits,impl->residentStreams.residentBytes());
      impl->streams={};
      const auto& q=impl->quads;
      std::fprintf(stderr,"[FO2 QUAD] frame=%llu racing=%d enabled=%d sprites=%llu overlay=%llu other=%llu indices=%llu packed=%llu saved=%llu reused=%llu\n",
          impl->frames,int(fo2MetalRaceActive()),int(impl->compactSprites),q.sprites,q.overlay,q.other,q.indices,q.packed,q.saved,q.reused);
      impl->quads={};
      const auto& b=impl->batches;
      std::fprintf(stderr,"[FO2 BATCH] frame=%llu racing=%d enabled=%d scene=%llu sceneCalls=%llu shadow=%llu shadowCalls=%llu sets=%llu skips=%llu joined=%llu runs=%llu indexBytes=%llu indexHits=%llu indexSaved=%llu contiguousCalls=%llu motion=%llu motionCalls=%llu\n",
          impl->frames,int(fo2MetalRaceActive()),int(impl->batchEnabled),b.scene,b.sceneCalls,b.shadow,b.shadowCalls,b.sets,b.skips,b.joined,b.runs,b.indexBytes,b.indexHits,b.indexSaved,b.contiguousCalls,b.motion,b.motionCalls);
      const auto& c=impl->culling;
      std::fprintf(stderr,"[FO2 CULL] frame=%llu racing=%d enabled=%d objects=%llu hidden=%llu triangles=%llu casters=%llu unused=%llu tiles=%llu shadowTriangles=%llu\n",
          impl->frames,int(fo2MetalRaceActive()),int(impl->cullEnabled),c.objects,c.hidden,c.triangles,
          c.casters,c.unused,c.tiles,c.shadowTriangles);
      impl->materialStats.report(impl->frames,fo2MetalRaceActive());
      impl->culling={};
      impl->batches={};
      impl->uploads={};
    }
    if (fo2scene::coverage::enabled() || fo2scene::coverage::inventory())
      fo2scene::coverage::window.present(fo2MetalRaceActive());
    if (fo2scene::live()) {
      if (!(impl->frames%60)) {
        impl->staticCache.prune();
        impl->residentStreams.prune(impl->frames);
        auto& buffers=impl->nativeBuffers;
        for(auto it=buffers.begin();it!=buffers.end();)
          if(it->second.owner.expired()) it=buffers.erase(it); else ++it;
      }
      if (impl->nativeGroups && !(impl->frames%120)) {
        std::fprintf(stderr,"[FO2 NATIVE] frame=%llu groups=%llu draws=%llu resident=%zu created=%llu upload=%llu hdr_resolves=%llu seeds=%llu linear_draws=%llu replaced_post=%llu atmosphere=%llu metered=%llu bloom=%llu smaa=%llu taa=%llu metalfx=%llu body=%llu/%llu glass=%llu direct_body=%llu tires=%llu windshields=%llu drivers=%llu springs=%llu cube_faces=%llu cube_meshes=%llu cube_culled=%llu\n",
          (unsigned long long)impl->frames,(unsigned long long)impl->nativeGroups,
          (unsigned long long)impl->nativeDraws,impl->nativeBuffers.size(),
          (unsigned long long)impl->nativeCreates,(unsigned long long)impl->nativeBytes,
          (unsigned long long)impl->hdrResolves,(unsigned long long)impl->seeds,
          (unsigned long long)impl->linearDraws,(unsigned long long)impl->replacedPost,
          (unsigned long long)impl->atmospherePasses,
          (unsigned long long)impl->meterPasses,(unsigned long long)impl->bloomPasses,(unsigned long long)impl->aaFrames,(unsigned long long)impl->temporalFrames,(unsigned long long)impl->fxFrames,
          (unsigned long long)impl->bodyDraws,(unsigned long long)impl->paintDraws,(unsigned long long)impl->glassDraws,(unsigned long long)impl->directBodyDraws,
          (unsigned long long)impl->directTireDraws,(unsigned long long)impl->directGlassDraws,
          (unsigned long long)impl->driverDraws,(unsigned long long)impl->springDraws,
          (unsigned long long)impl->cubeUpdates,(unsigned long long)impl->cubeMeshes,(unsigned long long)impl->cubeCulled);
        auto& counts=impl->environmentDraws;
        if (fo2scene::coverage::enabled()) {
          using E=fo2scene::Environment;
          std::fprintf(stderr,"[FO2 ENV] asphalt=%llu soil=%llu mud=%llu concrete=%llu metal=%llu leaf=%llu bark=%llu puddle=%llu\n",
            counts[unsigned(E::Asphalt)],counts[unsigned(E::Soil)],counts[unsigned(E::Mud)],
            counts[unsigned(E::Concrete)],counts[unsigned(E::Metal)],counts[unsigned(E::Leaf)],counts[unsigned(E::Bark)],(unsigned long long)impl->puddleDraws);
        }
        if (impl->motionFrames && fo2scene::coverage::enabled())
          std::fprintf(stderr,"[FO2 MOTION] frames=%llu matched=%llu/%llu bodies=%llu rims=%llu deformed=%llu driverPoses=%llu springPoses=%llu replays=%llu\n",
            (unsigned long long)impl->motionFrames,(unsigned long long)impl->motionMatched,
            (unsigned long long)impl->motionObjects,(unsigned long long)impl->motionBodies,
            (unsigned long long)impl->motionRims,(unsigned long long)impl->motionChanged,
            (unsigned long long)impl->driverPoses,(unsigned long long)impl->springPoses,(unsigned long long)impl->motionReplays);
        impl->motionFrames=impl->motionMatched=impl->motionObjects=impl->motionBodies=impl->motionRims=impl->motionChanged=impl->driverPoses=impl->springPoses=impl->motionReplays=0;
        impl->puddleDraws=0;
        counts.fill(0);
        impl->cubeUpdates=impl->cubeMeshes=impl->cubeCulled=0;
        impl->directBodyDraws=impl->directTireDraws=impl->directGlassDraws=impl->driverDraws=impl->springDraws=0;
        impl->bodyDraws=impl->paintDraws=impl->glassDraws=0;
        impl->atmospherePasses=impl->meterPasses=impl->bloomPasses=impl->aaFrames=impl->temporalFrames=impl->fxFrames=0;
        impl->hdrResolves=impl->seeds=impl->linearDraws=impl->replacedPost=0;
        impl->nativeGroups=impl->nativeDraws=impl->nativeCreates=impl->nativeBytes=0;
      }
    }
    impl->physicalWater.report(impl->frames);
    impl->traceCapture.present(fo2MetalRaceActive(),impl->frames);
#if FO2_ADVANCED_METAL
    if(impl->liveTrace.enabled())try{
      bool racing=fo2MetalRaceActive();
      if(!racing&&impl->traceWasRacing&&impl->traceUpdates)impl->traceUpdates->invalidate();impl->traceWasRacing=racing;
      if(impl->traceUpdates&&impl->traceUpdates->failed())impl->liveTrace.disable();
      else {auto snapshot=impl->liveTrace.present(racing,impl->frames,!impl->traceUpdates||impl->traceUpdates->canAccept());
        if(snapshot){if(!impl->traceUpdates){impl->traceUpdates=std::make_unique<TraceUpdates>();std::puts("[FO2 RT UPDATE] Worker started after racing warmup; startup/menu had no RT thread.");}
          impl->traceUpdates->submit(std::move(*snapshot));}}
    }catch(const std::exception& error){impl->liveTrace.disable();if(impl->traceUpdates)impl->traceUpdates->invalidate();std::fprintf(stderr,"[FO2 RT UPDATE] Disabled: %s; gameplay remains SSR\n",error.what());}
#endif
    impl->resetDebugFrame();
    impl->waterTraceScene.beginDisplayFrame(fo2MetalRaceActive()&&impl->rtWaterOn&&waterTraceRequested.load(),impl->frames);
    if (impl->frames % 300 == 0) {
      auto now = std::chrono::steady_clock::now();
      double elapsed =
          std::chrono::duration<double>(now - impl->lastReport).count();
      auto completed = impl->metrics->completed.exchange(0);
      auto ns = impl->metrics->gpuNs.exchange(0);
      std::printf(
          "[FO2 METAL] frame=%llu %.1f FPS, %.1f draws/frame, CPU encode %.3f "
          "ms/frame, GPU %.3f ms/submission, pipelines=%zu, "
          "passes/frame=%.1f\n",
          (unsigned long long)impl->frames, 300.0 / elapsed,
          impl->draws / 300.0, impl->encodeNs / 300e6,
          completed ? ns / (completed * 1e6) : 0, impl->pipelines.size()+impl->blitPipelines.size(),
          impl->passes / 300.0);
      double load[3]{};
      int nload=getloadavg(load,3);
      std::printf("[FO2 METAL WAIT] ms/frame: raster GPU %.2f, drawable %.2f, command slot %.2f; system load 1m %.1f 5m %.1f\n",
        ns/300e6,impl->drawableWaitNs/300e6,impl->slotWaitNs/300e6,nload>=1?load[0]:-1.,nload>=2?load[1]:-1.);
      impl->drawableWaitNs=impl->slotWaitNs=0;
      impl->profileDrawable=impl->profileSlot=0;
      const auto cpuNow=threadCpuNs();
      if(impl->cpuReportNs&&cpuNow>=impl->cpuReportNs&&impl->frames>impl->cpuReportFrame)
        std::printf("[FO2 METAL CPU] render-thread %.3f ms/frame; interval wall %.3f ms/frame (draw encode above measures wall time, including nested water replays)\n",
          double(cpuNow-impl->cpuReportNs)/double(impl->frames-impl->cpuReportFrame)/1e6,elapsed*1000/300);
      impl->cpuReportNs=cpuNow;impl->cpuReportFrame=impl->frames;
      impl->lastReport = now;
      impl->draws = impl->encodeNs = impl->passes = 0;
    }
  }
}
void Renderer::wait() {
  FO2_GPU_ACTIVITY;
  impl->submit(true);
  dispatch_semaphore_wait(impl->slots, DISPATCH_TIME_FOREVER);
  dispatch_semaphore_wait(impl->slots, DISPATCH_TIME_FOREVER);
  dispatch_semaphore_signal(impl->slots);
  dispatch_semaphore_signal(impl->slots);
}
} // namespace fo2render
#include "scene_preview.inc"

const fo2render::BackendControls& fo2render::backendControls() {
    static const BackendControls controls = [] {
        BackendControls result{fo2MetalRaceActive, fo2MetalSetRaceActive, fo2MetalSetAppActive};
        result.debugReady = fo2MetalDebugReady;
        result.waterReady = fo2MetalWaterReady;
#ifdef FO2_IOS
        result.beginRaceBenchmark = fo2MetalBeginRaceBenchmark;
#endif
#ifndef FO2_PRODUCTION
        result.diagnosticMark = requestMetalDiagnosticMark;
        result.toggleWaterTrace = fo2MetalToggleWaterTrace;
        result.toggleSSR = fo2MetalToggleSSR;
#endif
        result.preview = fo2PreviewScene;
        return result;
    }();
    return controls;
}

int fo2render::checkBackendArguments(int argc, char** argv, bool fixtures) {
#ifdef FO2_PRODUCTION
    if (argc>1 && std::strncmp(argv[1],"--metal-",8)==0 && std::strstr(argv[1],"raytracing")) {
        std::fprintf(stderr,"Ray tracing requires a developer build.\n");
        return 2;
    }
#endif
    if (!fixtures) {
        if(argc>1 && (!std::strcmp(argv[1],"--metal-check-memory") || !std::strcmp(argv[1],"--metal-check"))) {
            std::fprintf(stderr,"Run this check with fo2-diagnostics.\n");
            return 2;
        }
    }
#ifdef FO2_NATIVE_ONLY
    if(argc>1 && (!std::strcmp(argv[1],"--metal-check-shaders") || !std::strcmp(argv[1],"--metal-compile-shaders"))) {
        std::fprintf(stderr,"Shader translation tests require the developer build.\n");
        return 2;
    }
#endif
    return -1;
}
