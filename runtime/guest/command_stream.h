#pragma once
#include <cstdint>
#include <vector>
#include "images.h"
#ifdef FO2_D3DX_LIFTED
// Only after tryQueueGuestGraphics declined the call.
uint32_t finishGuestGraphics(uint32_t token,const uint32_t* args,uint32_t* argumentCount);
// R36S render thread: queue the call if it is deferrable (no guest machine needed); false otherwise.
bool tryQueueGuestGraphics(uint32_t token,const uint32_t* args,uint32_t* argumentCount,uint32_t* result);
#endif
#include <functional>
// Provided by the guest runtime: runs wait() with the guest machine released (other guest threads may
// run meanwhile). Used by the R36S render thread while the game waits for the previous frame.
void waitWithoutGuestMachine(const std::function<void()>& wait);
#if defined(FO2_IOS) && !defined(FO2_NO_CAR_PROBE)
#include "../render/car_probe.h"
void queueCarProbeCamera(const fo2render::CarProbeCamera&);
#endif
