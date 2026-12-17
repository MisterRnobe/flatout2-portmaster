#pragma once
#include <cstdint>
#include <vector>
#include "surface_bitmap.h"
#include "surface_upload.h"
#if defined(NFS_R36S) && !defined(__ANDROID__)
typedef void ANativeWindow;
#else
struct ANativeWindow;
#endif
void configureD3D9Bridge(void* guestBase,uint32_t (*allocator)(uint32_t),void (*deallocator)(uint32_t));
void shutdownD3D9Bridge();
void setD3D9HostWindow(ANativeWindow* window);
void setD3D9RenderSize(unsigned width,unsigned height);
// Launcher compatibility options; call before the game creates its device.
void setD3D9Compatibility(bool cpuTextures,unsigned backBuffers);
#ifdef FO2_METAL
uint32_t openGuestAdapter();
// A zero texture selects the original standalone surface argument.
struct UploadMip { uint32_t texture=0,face=0,level=0; };
bool fo2CanUploadMip(UploadMip mip);
bool transferPackedSurface(uint32_t handle,UploadMip mip,fo2guest::SurfaceInfo dst,std::vector<uint8_t>& bytes,bool upload);
fo2guest::SurfaceInfo guestSurfaceInfo(uint32_t handle,UploadMip mip);
uint32_t guestSurfaceBitmap(uint32_t handle,const fo2guest::BitmapRect* crop,std::vector<uint8_t>& out);
#endif
uint32_t createGuestD3D9(uint32_t sdk);
// Only after tryQueueGuestGraphics declined the call.
uint32_t finishGuestGraphics(uint32_t token,const uint32_t* args,uint32_t* argumentCount);
// R36S render thread: queue the call if it is deferrable (no guest machine needed); false otherwise.
bool tryQueueGuestGraphics(uint32_t token,const uint32_t* args,uint32_t* argumentCount,uint32_t* result);
#include <functional>
// Provided by the guest runtime: runs wait() with the guest machine released (other guest threads may
// run meanwhile). Used by the R36S render thread while the game waits for the previous frame.
void d3d9BridgeWaitWithoutMachine(const std::function<void()>& wait);
#ifdef FO2_IOS
#include "../render/car_probe.h"
void d3d9QueueCarProbeCamera(const fo2render::CarProbeCamera&);
#endif

#if defined(FO2_METAL) && defined(__APPLE__)
// Transfer a full compressed startup texture level.
bool uploadStartupBlocks(uint32_t surface,UploadMip mip,uint32_t format,const std::vector<uint8_t>& bytes);
#endif
