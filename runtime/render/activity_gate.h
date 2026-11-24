#pragma once
#include <condition_variable>
#include <mutex>

namespace fo2render {
// Serialize the transition to inactivity with GPU entry points. Suspension
// drains work already encoded while further calls wait for foregrounding.
// Recursive acquisition permits public renderer methods to call one another.
class ActivityGate {
    std::recursive_mutex mutex_;
    std::condition_variable_any changed_;
    bool active_=true;
public:
    using Lease=std::unique_lock<std::recursive_mutex>;
    Lease enter() {
        Lease lock(mutex_);
        changed_.wait(lock,[this]{return active_;});
        return lock;
    }
    template<class Drain> void setActive(bool active,Drain drain) {
        Lease lock(mutex_);
        if(active_==active)return;
        if(!active)drain();
        active_=active;
        if(active)changed_.notify_all();
    }
};
}
