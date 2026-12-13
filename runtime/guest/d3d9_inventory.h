#pragma once

#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <tuple>

namespace fo2guest::inventory {
// Only count the path that consumed a call. A rejected shortcut can be
// retried several times before it reaches synchronous dispatch.
enum class Route { deferred, sync, shortcut, hud, factory };
inline bool enabled() {
    static const bool on=[] {
        const auto* flag=std::getenv("FO2_D3D9_INVENTORY");
        return flag && flag[0]=='1';
    }();
    return on;
}

struct Counts {
    using Key=std::tuple<Route,unsigned,unsigned>;
    std::mutex mutex;
    std::map<Key,unsigned long long> calls;
    unsigned long long frame=0;

    void add(Route route,unsigned kind,unsigned method) {
        std::lock_guard<std::mutex> guard(mutex);
        ++calls[{route,kind,method}];
    }

    std::string finish(bool race) {
        static constexpr const char* names[]={"deferred","sync","shortcut","hud","factory"};
        std::lock_guard<std::mutex> guard(mutex);
        std::string line="[FO2 D3D9] frame="+std::to_string(++frame)+(race ? " race" : " frontend");
        for (const auto& [key,count]:calls) {
            const auto [route,kind,method]=key;
            line+=' ';
            line+=names[static_cast<unsigned>(route)];
            line+='/'+std::to_string(kind)+'/'+std::to_string(method)+'='+std::to_string(count);
        }
        calls.clear();
        return line;
    }
};

inline Counts& counts() { static Counts data; return data; }
inline void record(Route route,unsigned kind,unsigned method) {
    if (enabled()) counts().add(route,kind,method);
}
}
