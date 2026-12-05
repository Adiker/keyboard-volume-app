#pragma once

#include <cstdint>
#include <list>
#include <sys/epoll.h>
#include <vector>

class EvdevDevice;

struct PollSource
{
    enum class Type : std::uint8_t
    {
        EvdevInput,
        UinputOutput,
        Inotify,
    };

    Type type;
    EvdevDevice* dev;
    int fd;
};

// Keep the source storage alive until the current epoll batch has been handled:
// that batch may contain both the evdev and uinput entries for this device.
template <typename Container>
inline void retirePollSources(int epfd, Container& sources, EvdevDevice* dev)
{
    for (auto& source : sources)
    {
        if (source.dev != dev) continue;
        epoll_ctl(epfd, EPOLL_CTL_DEL, source.fd, nullptr);
        source.dev = nullptr;
        source.fd = -1;
    }
}

// Call only after the current epoll_wait() batch finishes. Using std::list keeps
// addresses of surviving PollSource nodes stable for active epoll registrations.
inline void pruneRetiredPollSources(std::list<PollSource>& sources)
{
    sources.remove_if([](const PollSource& source) { return source.fd < 0; });
}
