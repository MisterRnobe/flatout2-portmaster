#pragma once
#include <cstdlib>
#include <cstring>

namespace fo2guest {
enum class SceneQueueMode { Original, Mirror, Compare, Native };

inline SceneQueueMode selectQueueMode(bool production,const char* native,const char* primary,
                                      const char* mirror,bool verifySort) {
    auto on=[](const char* flag){return flag && !std::strcmp(flag,"1");};
    // Diagnostics must be able to observe the original writers even when
    // the production player normally bypasses them.
    if (!verifySort && on(primary)) return SceneQueueMode::Compare;
    if (on(mirror)) return SceneQueueMode::Mirror;
    if (!verifySort && (native ? on(native) : production)) return SceneQueueMode::Native;
    return SceneQueueMode::Original;
}

inline SceneQueueMode sceneQueueMode() {
#if defined(FO2_NATIVE_ONLY) && defined(FO2_METAL) && defined(NFS_R36S)
    constexpr bool production=true;
#else
    constexpr bool production=false;
#endif
    static const auto mode=selectQueueMode(production,std::getenv("FO2_NATIVE_QUEUES"),
        std::getenv("FO2_PRIMARY_QUEUES"),std::getenv("FO2_MIRROR_NODES"),std::getenv("FO2_VERIFY_SORT")!=nullptr);
    return mode;
}
}
