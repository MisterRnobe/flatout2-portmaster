#include "../host/scene_repeat.h"
#include "../host/frame_pipeline.h"
// Single producer and ordered worker. The registry, staging arenas and
// publication cursors are private to this translation unit. Frontends call
// the queue directly and cannot retain registry entries across retirement.
#include "content_texture.h"
#include "../content/block_path.h"
#include "effect_registers.h"
#include "material_registers.h"
#include "packed_programs.h"
#include "command_stream.h"
#include "vertex_input.h"
#include "session.h"
#include "session_queue.h"
#include "../render/host_window.h"
#include "../render/presentation.h"
#include "frame_submission.h"
#include "depth_choice.h"
#include "sampler_submission.h"
#include "raster_submission.h"
#ifdef FO2_D3DX_LIFTED
#include "graphics_descriptor.h"
#endif
#ifdef FO2_D3DX_LIFTED
#include "d3d9_inventory.h"
#endif
#include "buffer_bindings.h"
#include "state_update.h"
#include "draw_range.h"
#include "surface_transfer.h"
#include "../scene/model_upload.h"
#include "../scene/submission.h"
#include "../scene/material_batch.h"
#include "group_geometry.h"
#include "group_scope.h"
#include "geometry_queue.h"
#include "register_queue.h"
#include "../scene/post_gate.h"
#include "../render/reflection_mode.h"
#include "../scene/coverage.h"

#include "pixel_input.h"
#include "../render/backend.h"
#include "../render/command_queue.h"
#include "object_snapshot.h"
#include "pass_audit.h"
#include "material_sampling.h"
#include "../render/resource_bindings.h"
#include "../render/row_upload.h"
#include "../render/command_payload.h"
#include "guest_runtime.h"
#include "../render/ray_only_scope.h"
extern "C" int fo2OffcameraRayOnlyDraw();
#include "runtime_log.h"
#include "dxt_shadow.h"
#include <algorithm>
#include <map>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <cstring>
#include <stdexcept>
#ifdef __ANDROID__
#include <android/native_window.h>
#endif
#include <atomic>
#include <chrono>
#include <thread>
#include <mutex>
#include <cstdlib>
#include <unistd.h>

#include "../render/commands.h"
using namespace fo2guest::session;
namespace keys=fo2guest::keys;
namespace input=fo2guest::input;
namespace rt{void forgetDevice(fo2render::CommandContext*);void forgetBufferShadow(uint32_t address);void forgetTextureLocks(uint32_t address);}  // command_producer.inc (R36S)
#include "resource_registry.inc"
#include "command_producer.inc"
#include "image_queue.h"

static int32_t captureGameFrame(fo2render::CommandContext* device,BackendSurface* target) {
    return backendReadBackBuffer(device,target) ? 0 : fo2guest::keys::status::INVALIDCALL;
}

static int32_t accessFrame(BackendSurface* surface,const fo2guest::FrameAccess& access) {
    if (!surface) return fo2guest::keys::status::INVALIDCALL;
    auto pixels=backendSurfacePixels(surface);
    fo2render::PixelInfo info{};
    if (!backendPixelInfo(pixels,info) || info.descriptor.encoding!=fo2render::PixelEncoding::BGRA8)
        return fo2guest::keys::status::INVALIDCALL;
    fo2render::PixelAccess view{};
    auto mapping=backendMapPixels(pixels,view,nullptr,false);
    if (!mapping) return fo2guest::keys::status::INVALIDCALL;
    const auto ok=access(view.bytes,info.width,info.height,view.pitch);
    return mapping->finish() && ok ? 0 : fo2guest::keys::status::INVALIDCALL;
}

static int32_t encodeGameBitmap(BackendSurface* surface,const fo2guest::BitmapRect* crop,
                                std::vector<uint8_t>& out) {
    return accessFrame(surface,[&](const void* data,uint32_t w,uint32_t h,int32_t pitch){
        return fo2guest::surfaceBitmap(data,w,h,pitch,crop,out);
    });
}
#include "state_commands.inc"

#if defined(NFS_R36S)
static bool sceneDeviceCurrent(uint32_t handle,bool allowRecording=false) {
    if (!rt::enabled || !rt::commandContext || handle!=rt::deviceHandle || !rt::shadow ||
        (!allowRecording && rt::recordingBlock) || fo2scene::unavailable.load()) return false;
    if (hostSession.context) return rt::commandContext==hostSession.context.get();
    if (rt::deviceHandleEpoch==handlesRetiredEpoch.load(std::memory_order_acquire)) return true;
    auto device=rt::cachedObject(handle);
    return device && device->kind==Kind::Device && device->context==rt::commandContext && device->serial==rt::deviceSerial;
}

// Session policy stays in session.cpp. Only the producer publishes the device.
bool fo2guest::SessionQueue::running() {
    return bool(rt::enabled);
}
bool fo2guest::SessionQueue::occupied() {
    return rt::commandContext!=nullptr;
}
void fo2guest::SessionQueue::start() {
    rt::start();
}
void fo2guest::SessionQueue::stop() {
    rt::stop();
}
void fo2guest::SessionQueue::execute(std::function<void()> job) {
    rt::runOnRenderThread(std::move(job));
}
bool fo2guest::SessionQueue::attach(fo2render::CommandContext* context) {
    if (!context) return false;
    std::lock_guard<std::recursive_mutex> lock(objectsMutex);
    rt::deviceSerial=nextObjectSerial++;
    rt::commandContext=context;
    return true;
}
void fo2guest::SessionQueue::invalidate() {
    rt::resetBindings(); rt::dropSurfaceShadows();
}
void fo2guest::SessionQueue::detach() {
    rt::forgetDevice(nullptr);
}
void fo2guest::SessionQueue::releaseResources() {
    releaseSessionResources();
}
fo2render::CommandContext* fo2guest::SessionQueue::current() {
    return rt::commandContext;
}
bool fo2guest::SessionQueue::valid() {
    return sceneDeviceCurrent(rt::deviceHandle);
}
bool fo2guest::SessionQueue::recording() {
    return rt::groupScope || rt::recordingBlock || rt::materialScope.active();
}
void fo2guest::SessionQueue::present() {
    rt::queuePresent();
}

// Cold operations whose result is needed before the lifted caller resumes.
// Never hold objectsMutex while waiting for earlier FIFO work to finish.
template<class Work> static uint32_t orderedResource(Work work) {
    uint32_t status=0;
    rt::runOnRenderThread([&]{
        std::lock_guard<std::recursive_mutex> lock(objectsMutex);
        status=work();
    });
    return status;
}

static fo2render::PixelTarget uploadTarget(const Object& object,UploadMip mip) {
    if (!mip.texture) return object.kind==Kind::Surface ? object.pixels : fo2render::PixelTarget{};
    if (!object.texture) return {};
    return {object.pixels.storage,mip.face,mip.level};
}

static bool prepareSurfaceWrite(uint32_t handle) {
    auto shadow=rt::surfaceShadows.find(handle);
    if (shadow!=rt::surfaceShadows.end()) {
        if (shadow->second.locked) return false;
        rt::dropSurfaceShadows(shadow->second.parent);
    }
    return true;
}

#include "geometry_queue.inc"
#include "image_queue.inc"

bool fo2guest::RegisterQueue::ready() {
    return rt::commandContext && rt::queue;
}
bool fo2guest::RegisterQueue::scene() {
    return sceneDeviceCurrent(rt::deviceHandle);
}
bool fo2guest::RegisterQueue::current(GroupContext handle) {
    return fo2GroupCurrent(handle);
}
void fo2guest::RegisterQueue::pose(unsigned rows) {
    if (rt::auditPasses) {
        ++rt::passAudit.poses;
        rt::passAudit.bones+=(rows-5)/4;
    }
}
bool fo2guest::RegisterQueue::submit(bool vertex,uint32_t first,uint32_t rows,const void* source) {
    return rt::queueParameters(vertex,first,rows,source,rt::commandContext);
}

bool fo2QueueBlock(uint32_t method,const uint32_t* args) {
    // Capture/Apply validate the block handle in queueBlock. Finish must
    // be allowed to close an active recording on the current device.
    if (!sceneDeviceCurrent(method<=5 ? rt::deviceHandle : args[0],method==61)) return false;
    uint32_t count=0;
    if (!rt::queueBlock(method,args,&count,nullptr)) return false;
    ++rt::stateStats.directBlocks;
    return true;
}

bool fo2QueueState(uint32_t method,const uint32_t* args) {
    // During BeginStateBlock the queue records setters without filtering
    // them against live state. Restrict this to fields without live mirrors.
    const bool recordable=method==87 ||
#ifdef FO2_D3DX_LIFTED
                          method==57 || method==65 || method==69 ||
#endif
                          method==92 || method==94 || method==107 || method==109;
    if (!sceneDeviceCurrent(args[0],recordable)) return false;
    uint32_t count=0;
    if (!rt::queueState(fo2guest::stateMethod(method),method,args,&count,rt::commandContext)) return false;
    ++rt::stateStats.direct;
    return true;
}

#include "material_commands.inc"
#include "scene_commands.inc"
#if defined(FO2_D3DX_LIFTED) || !defined(FO2_NO_GRAPHICS_FIXTURES)
#include "backend_compat.h"
#include "program_input.h"
using namespace fo2guest::gfx;
#include "fixture_registry.inc"
#endif
#ifdef FO2_D3DX_LIFTED
#include "d3d9_dispatch.inc"
#endif
#ifndef FO2_NO_GRAPHICS_FIXTURES
#include "command_checks.inc"
#endif
#endif
