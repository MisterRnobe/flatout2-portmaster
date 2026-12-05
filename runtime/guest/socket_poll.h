#pragma once
#include <poll.h>
#include <cstddef>
#include <map>
#include <vector>

namespace fo2net {
// Darwin poll registers only the last event mask for repeated descriptors.
// Winsock select can place one socket in three sets, so poll it once with ORed events.
struct PollSet {
    std::vector<pollfd> items;
    std::map<int, std::size_t> indices;

    std::size_t add(int fd, short events) {
        const auto [it, inserted] = indices.try_emplace(fd, items.size());
        if (inserted) {
            items.push_back({fd, events, 0});
        } else {
            items[it->second].events |= events;
        }
        return it->second;
    }
};

inline bool selectReady(unsigned set, short events, int connectError) {
    if (connectError) return set == 2;
    if (set == 0) return (events & (POLLIN | POLLHUP | POLLERR)) != 0;
    if (set == 1) return (events & POLLOUT) != 0;
    return (events & POLLPRI) != 0;
}
}
