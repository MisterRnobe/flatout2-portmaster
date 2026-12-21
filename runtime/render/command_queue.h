#pragma once
#include "backend.h"
#include <atomic>
#include <exception>
#include <functional>

namespace fo2render::fifo {
// Commands are copied into a single-producer ring. Variable-sized inputs
// live in the frame arena. A synchronous callback borrows its caller's slot
// until the consumer publishes completion.
enum Op:uint16_t {
    OpPresent,OpClear,OpTransfer,OpDraw,OpRelease,OpStateBlock,OpFunction,
    OpBufferUpdate,OpTexUpload,OpSurfaceUpload,OpScene,
    OpStateUpdate,OpTextureCopy,
#if defined(FO2_IOS) && !defined(FO2_NO_CAR_PROBE)
    OpCarProbeCamera,
#endif
    OpMaterialPass,OpBlockChain,OpCount
};
enum SceneKind : uint16_t { MeshScene, ObjectScene };
struct SyncSlot {
    std::exception_ptr error;
    std::function<void()> fn;
    std::atomic<bool> done{false};
};
struct Cmd {
    uint16_t op,detail;
    uint32_t a[9];
    const void* p0;
    const void* p1;
    union { void* obj=nullptr; fo2render::CommandContext* context; };
    union { void* obj2=nullptr; const MaterialSampling* sampling; fo2render::StateSnapshot* snapshot; void (*retire)(void*); };
    // Only OpFunction borrows a synchronous slot. Material prefixes can
    // accompany draws and state updates without growing the ring entry.
    union { SyncSlot* sync=nullptr; const StateUpdate* material; };
    uint8_t materialCount=0;
    uint8_t rayOnly=0;
    template<class T> void store(const T& value) {
        static_assert(std::is_trivially_copyable_v<T> && sizeof(T)<=sizeof a);
        std::memcpy(a,&value,sizeof value);
    }
    template<class T> T load() const {
        static_assert(std::is_trivially_copyable_v<T> && sizeof(T)<=sizeof a);
        T value;
        std::memcpy(&value,a,sizeof value);
        return value;
    }
};
static_assert(std::is_trivially_copyable_v<Cmd>);
inline bool canPrefix(const Cmd& next,CommandContext* context,uint8_t rayOnly,uint8_t nextRayOnly) {
    return (next.op==OpDraw || next.op==OpScene || next.op==OpStateUpdate) &&
           !next.materialCount && context && context==next.context && rayOnly==nextRayOnly;
}
}
