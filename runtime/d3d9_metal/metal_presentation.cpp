#include "material_draw.h"
#include "device_profile.h"
#include "../render/host_window.h"
#include "metal_context.h"
#include "../host/frame_stats.h"
#include "../render/commands.h"
#include "../render/display.h"
#include "../render/diagnostic_ppm.h"
#include "../render/diagnostic_mark.h"
#include "../render/reflection_mode.h"
#include "../render/particle_strip.h"
#include "../scene/coverage.h"
#include "../scene/strict.h"
#include "../scene/diagnostics.h"
#include <chrono>
#include "../platform/files.h"
#include <fstream>
#include <iomanip>
#include <sstream>
#include <sys/resource.h>

extern bool fo2MetalRaceActive();
extern bool fo2MetalSSREnabled();
extern const char* fo2MetalWaterTraceLabel();
extern void fo2MetalSetDebugReady(bool);
namespace fo2metal {
static void sampleDerbyFrame(bool interrupted){
  using Clock=std::chrono::steady_clock;
  static Clock::time_point start,previous;
  static std::vector<double> samples;
  const auto now=Clock::now();
  if(start==Clock::time_point{}||interrupted){
    start=previous=now;samples.clear();return;
  }
  double elapsed=std::chrono::duration<double>(now-start).count();
  double interval=std::chrono::duration<double,std::milli>(now-previous).count();
  previous=now;
  if(elapsed-interval/1000<5)return;
  samples.push_back(interval);
  if(elapsed<35)return;
  fo2host::finishDerbyBenchmark();
  std::sort(samples.begin(),samples.end());
  const char* session=std::getenv("FO2_METAL_SESSION_DIR");
  if(!session)return;
  std::ofstream report(fo2fs::path(session)/"derby-benchmark.json");
  report<<"{\"mode\":\""<<fo2render::reflectionModeName()<<"\",\"frames\":"<<samples.size()
        <<",\"median_frame_ms\":"<<samples[(samples.size()-1)/2]
        <<",\"p95_frame_ms\":"<<samples[size_t(std::ceil(samples.size()*.95))-1]<<"}\n";
  std::printf("[FO2 BENCH] %zu frames after warmup, report %s/derby-benchmark.json\n",samples.size(),session);
}
using namespace fo2render;
static DiagnosticMarkQueue diagnosticMarks;
static const auto diagnosticMarkStarted=std::chrono::steady_clock::now();
static int64_t diagnosticUnixMs(){return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
static double diagnosticElapsedMs(){return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-diagnosticMarkStarted).count();}

struct PresentationContext : RenderContext {
  using RenderContext::RenderContext;
  ~PresentationContext() override { renderer->wait(); }
  void presentQueuedFrame() override;
};
static bool saveDiagnosticMark(const DiagnosticMark& mark,Renderer& renderer,const std::shared_ptr<Image>& shown,
    const std::shared_ptr<Image>& base,uint32_t frame,int64_t unixMs,double elapsedMs,bool frameSSR,const std::string& frameRTStatus){
  try{
    const char* session=std::getenv("FO2_METAL_SESSION_DIR");
    const auto root=session&&*session?fo2fs::path(session)/"marks":fo2fs::path("work/metal/marks");
    fo2fs::create_directories(root);const auto slot=DiagnosticMarkQueue::slot(mark);
    const auto pending=root/(slot+".pending"),destination=root/slot;
    fo2fs::remove_all(pending);fo2fs::create_directory(pending);
    auto pixels=renderer.read(shown);if(pixels.size()!=size_t(shown->width)*shown->height*4)throw std::runtime_error("Mark screenshot size mismatch");
    {std::ofstream image(pending/"screen.ppm",std::ios::binary);
      fo2render::writeDiagnosticPPM(image,pixels,shown->width,shown->height);
      image.close();if(!image)throw std::runtime_error("Mark screenshot write failed");}
    bool reflection=false;if(debugMode()==DebugView::SSR||debugMode()==DebugView::SSRMask)
      reflection=renderer.captureReflectionDiagnostics((pending/"reflection").string(),base);
    std::ostringstream metadata;metadata.imbue(std::locale::classic());metadata<<std::setprecision(12);
    metadata<<"{\"id\":"<<mark.id<<",\"requested_frame\":"<<mark.requestedFrame<<",\"captured_present_frame\":"<<frame
      <<",\"captured_renderer_frame\":"<<renderer.frames()<<",\"requested_unix_ms\":"<<mark.requestedUnixMs<<",\"captured_unix_ms\":"<<unixMs
      <<",\"requested_elapsed_ms\":"<<mark.requestedElapsedMs<<",\"captured_elapsed_ms\":"<<elapsedMs<<",\"completed_unix_ms\":"<<diagnosticUnixMs()
      <<",\"ssr_enabled\":"<<(frameSSR?"true":"false")<<",\"debug_view\":"<<std::quoted(debugViewName(debugMode()))
      <<",\"rt_status\":"<<std::quoted(frameRTStatus)<<",\"reflection_ready\":"<<(reflection?"true":"false")
      <<",\"image\":\"screen.ppm\",\"reflection_directory\":\"reflection\",\"slot\":"<<std::quoted(slot)<<"}";
    {std::ofstream report(pending/"mark.json");report<<metadata.str()<<'\n';report.close();if(!report)throw std::runtime_error("Mark metadata write failed");}
    fo2fs::remove_all(destination);fo2fs::rename(pending,destination);
    {std::ofstream index(root/"index.jsonl",std::ios::app);index<<metadata.str()<<'\n';}
    std::printf("[FO2 MARK] saved id=%llu requested-frame=%u frame=%u renderer-frame=%llu elapsed-ms=%.1f reflection=%d path=%s\n",
      (unsigned long long)mark.id,mark.requestedFrame,frame,(unsigned long long)renderer.frames(),elapsedMs,int(reflection),destination.c_str());return true;
  }catch(const std::exception& error){std::fprintf(stderr,"[FO2 MARK] failed id=%llu frame=%u: %s\n",(unsigned long long)mark.id,frame,error.what());return false;}
}

void PresentationContext::presentQueuedFrame() {
  if (auditObjects) {
      auto& s=objectStats;
      std::fprintf(stderr,"[FO2 OBJECT GRAPH] groups=%u singles=%u objects=%u uploads=%u prepared=%u issued=%u applied=%u published=%u segments=%u batched=%u\n",
                   s.groups,s.singles,s.objects,s.uploads,s.prepared,s.issued,s.applied,s.published,s.segments,s.batched);
      s={};
  }
  const bool frameSSR=fo2MetalSSREnabled();
  // Drain even suppressed requests so they cannot leak into a later frame.
  static const bool timingOnly=std::getenv("FO2_FRAME_PROFILE") && !std::getenv("FO2_PROFILE_CAPTURE");
  const bool captureScreenshot=fo2render::takeScreenshotRequest() && !timingOnly;
  const auto mode=fo2MetalRaceActive() ? debugMode() : DebugView::Off;
  auto overlayFrame=[&](const std::shared_ptr<Image>& image,bool debugReady) {
      fo2MetalSetDebugReady(debugReady);
      if(debugReady && fo2render::presentedFrames()%60==0){
        if(const char* path=std::getenv("FO2_DEBUG_STATUS")){
          std::ofstream f(path);f << "{\"ready\":true,\"mode\":\"" << debugViewName(debugMode())
            << "\",\"frame\":" << fo2render::presentedFrames() << ",\"width\":" << image->width << ",\"height\":" << image->height << "}\n";
        }
      }
      static auto start = std::chrono::steady_clock::now();
      static unsigned frames = 0;
      static char label[80] = "-- FPS";
      ++frames;
      auto now = std::chrono::steady_clock::now();
      double elapsed = std::chrono::duration<double>(now - start).count();
      if (elapsed >= 0.5) {
#ifdef FO2_PRODUCTION
        std::snprintf(label, sizeof(label), "%.1f FPS", frames / elapsed);
#else
        std::snprintf(label, sizeof(label), "METAL %.1f FPS | %.2f ms",
                      frames / elapsed, elapsed * 1000 / frames);
#endif
        frames = 0;
        start = now;
      }
      const bool showFps=fo2host::fpsVisible();
      std::string overlay=showFps?label:"";
#ifdef FO2_PRODUCTION
      if(showFps) overlay += reflectionMode()==ReflectionMode::SSR ? " | SSR" : " | STANDARD";
      renderer->overlay(image, overlay.c_str());
#else
      if(reflectionMode()!=ReflectionMode::Legacy)overlay+=" | MODE "+std::string(reflectionModeName());
      if(debugMode()!=DebugView::Off)overlay += std::string(" | ")+(debugMode()==DebugView::Depth?"DEPTH":debugMode()==DebugView::Normals?"GEOMETRIC NORMALS":debugMode()==DebugView::SSRMask?(debugMaterials()?"SSR MATERIAL MASK":"SSR GEOMETRIC MASK"):frameSSR?(reflectionSSRPassEnabled()?"SSR ON [F8]":"RT MODE / SSR OFF [F8]"):"REFLECTIONS OFF [F8]")+
        (debugReady?"":(fo2MetalRaceActive()?" WAITING FOR DEPTH":" WAITING FOR RACE"));
      const std::string frameRTStatus=fo2MetalWaterTraceLabel();
      if(debugMode()==DebugView::SSR&&frameSSR)overlay+=frameRTStatus;
      const auto mark=diagnosticMarks.take();const auto markUnix=mark?diagnosticUnixMs():0;const auto markElapsed=mark?diagnosticElapsedMs():0;
      static std::string markLabel;static auto markShownUntil=std::chrono::steady_clock::time_point{};
      if(mark){markLabel="MARK "+std::to_string(mark->id);markShownUntil=now+std::chrono::seconds(3);}
      if(!markLabel.empty()&&now<markShownUntil)overlay=markLabel+" | "+overlay;
      else if(debugMode()!=DebugView::Off)overlay+=" | F6 MARK";
      renderer->overlay(image, overlay.c_str());
      if(mark){const bool saved=saveDiagnosticMark(*mark,*renderer,image,back->view,fo2render::presentedFrames(),markUnix,markElapsed,frameSSR,frameRTStatus);
        markLabel="MARK "+std::to_string(mark->id)+(saved?" SAVED":" FAILED");markShownUntil=std::chrono::steady_clock::now()+std::chrono::seconds(3);}
#endif
#ifndef FO2_PRODUCTION
      if(fo2host::derbyBenchmarkActive())sampleDerbyFrame(bool(mark)||captureScreenshot);
#endif
  };
  Renderer::CaptureCallback capture;
  if (captureScreenshot) capture=[&](const std::shared_ptr<Image>& image,const Bytes& pixels) {
        const char* captureDir=std::getenv("FO2_SCREENSHOT_DIR");
        const std::string folder=captureDir&&*captureDir?captureDir:"work/metal/captures";
        fo2fs::create_directories(folder);
        std::ofstream file(folder+"/frame-" +
                               std::to_string(fo2render::presentedFrames()) + ".ppm",
                           std::ios::binary);
        fo2render::writeDiagnosticPPM(file,pixels,image->width,image->height);
        if(debugMode()==DebugView::SSR||debugMode()==DebugView::SSRMask)
          renderer->captureReflectionDiagnostics(folder+"/ssr-inspect",back->view);
  };
  renderer->present(back->view,mode,frameSSR,overlayFrame,capture);
  const auto frame = fo2host::publishFrame();
  if (fo2scene::coverage::inventory() && (frame%120==0 || fo2MetalRaceActive())) {
    auto& f=frontendStats;
    if (f.textured || f.color || f.paint || f.diffuse || f.glass || f.other) {
#ifdef FO2_NATIVE_ONLY
      constexpr auto unhandled="rejected";
#else
      constexpr auto unhandled="compatibility";
#endif
      std::fprintf(stderr,"[FO2 FRONTEND] frame=%u textured=%u color=%u paint=%u diffuse=%u glass=%u %s=%u\n",
                   unsigned(frame),f.textured,f.color,f.paint,f.diffuse,f.glass,unhandled,f.other);
      f={};
    }
  }
  if (fo2scene::strict::requested()) fo2scene::strict::window.present(frame,strictRace());
  if (frame%120==0 && textureStats()) textureStats()->report();
  if (frame % 300 == 0) {
    const auto &p = particleCounters;
    std::printf("[FO2 METAL PARTICLES] frame=%u candidates=%llu flat=%llu indexed=%llu strips=%llu corrected=%llu vertices=%llu static2x=%llu sprites=%llu direct_static=%llu direct_sprites=%llu\n",
        unsigned(frame), (unsigned long long)p.candidates, (unsigned long long)p.flat,
        (unsigned long long)p.indexed, (unsigned long long)p.strips,
        (unsigned long long)p.corrected, (unsigned long long)p.vertices,
        (unsigned long long)p.static2x, (unsigned long long)p.modulate,
        (unsigned long long)p.directStatic, (unsigned long long)p.directSprites);
    if (fo2scene::coverage::enabled())
      std::fprintf(stderr,"[FO2 LIT] frame=%u diffuse=%llu specular=%llu lamps=%llu glass=%llu masks=%llu projections=%llu faded_paint=%llu faded_driver=%llu\n",
          unsigned(frame),(unsigned long long)p.diffuse,(unsigned long long)p.specular,(unsigned long long)p.lamps,
          (unsigned long long)p.glass,(unsigned long long)p.shadowMasks,(unsigned long long)p.projections,
          (unsigned long long)p.fadedPaint,(unsigned long long)p.fadedDriver);
    if (fo2scene::coverage::enabled())
      std::fprintf(stderr,"[FO2 OVERLAY] frame=%u hud=%llu effects=%llu visibility=%llu unbound=%llu\n",
          unsigned(frame),(unsigned long long)p.hud,(unsigned long long)p.overlays,(unsigned long long)p.visibility,
          (unsigned long long)p.unboundOverlays);
    if (fo2scene::coverage::inventory())
      std::fprintf(stderr,"[FO2 GROUPS] frame=%u draws=%llu mismatches=%llu diffuse=%llu specular=%llu lamp=%llu directional=%llu screen=%llu texture=%llu water=%llu\n",
          unsigned(frame),(unsigned long long)p.groupDraws,(unsigned long long)p.programMismatches,
          (unsigned long long)p.groupDiffuse,(unsigned long long)p.groupSpecular,
          (unsigned long long)p.groupLamp,(unsigned long long)p.groupDirectional,(unsigned long long)p.groupScreen,
          (unsigned long long)p.textureDraws,(unsigned long long)p.waterDraws);
    if (fo2scene::coverage::inventory())
      std::fprintf(stderr,"[FO2 PASSES] frame=%u masks=%llu projections=%llu glass=%llu fallback_sprites=%llu fallback_lit=%llu fallback_vehicle=%llu\n",
          unsigned(frame),(unsigned long long)p.groupMasks,(unsigned long long)p.groupProjections,
          (unsigned long long)p.groupGlass,(unsigned long long)p.fallbackSprites,
          (unsigned long long)p.fallbackLit,(unsigned long long)p.fallbackVehicle);
    particleCounters = {};
  }
}
} // namespace fo2metal
extern "C" {
unsigned long long g_nfs_call_count = 0;
}
void requestMetalDiagnosticMark(){
  using namespace fo2metal;
  auto mark=diagnosticMarks.request(fo2render::presentedFrames(),diagnosticUnixMs(),diagnosticElapsedMs());
  if(mark)std::printf("[FO2 MARK] requested id=%llu frame=%u elapsed-ms=%.1f\n",(unsigned long long)mark->id,mark->requestedFrame,mark->requestedElapsedMs);
  else std::puts("[FO2 MARK] request coalesced: a capture is already pending");
}



namespace fo2render {
DisplayProfile backendDisplayProfile(uint32_t width, uint32_t height) {
    constexpr auto limits=fo2metal::limits;
    constexpr bool depth=limits.depth.select(false)!=DepthFormat::Unavailable;
    constexpr bool stencil=limits.depth.select(true)!=DepthFormat::Unavailable;
    // The guest requests logical formats. Metal backs each with float depth.
    return {width,height,60,"Metal","Apple Metal native renderer",
            "Display",0x106b,std::min(2048u,limits.textureDimension),16,depth,depth,depth,stencil};
}

Session openSession(void* window, const Presentation& request) {
    // Headless checks can create attachments without a drawable layer.
    auto renderer = Renderer::open(window);
    if (!renderer) return {};
    const auto budget=renderer->capabilities().limits.textureBudgetBytes;
    auto context = std::make_shared<fo2metal::PresentationContext>(std::move(renderer));
    if (context->resetPresentation(request)!=ResetResult::Ready) return {};
    return {std::move(context), budget};
}
}
