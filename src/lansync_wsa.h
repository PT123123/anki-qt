#pragma once

#include <mutex>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>

namespace lansync {

// Process-wide Winsock init refcount. Every LanSyncServer/Client grabs a
// reference for its own lifetime; WSACleanup fires only at true zero. This
// replaces the per-object startup/cleanup pair, whose cleanup-on-stop raced
// other live sockets: the second node's start() ran WSACleanup while the
// first node's listen socket was still serving, detaching Winsock for the
// whole process and killing the first node's accept loop (observed as
// "first node started always dies", 2026-11-18).
inline std::mutex lanWsaMutex;
inline int lanWsaRefs = 0;

inline bool lanWsaAcquire()
{
    std::lock_guard<std::mutex> lock(lanWsaMutex);
    if (lanWsaRefs == 0) {
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
            return false;
        }
    }
    ++lanWsaRefs;
    return true;
}

inline void lanWsaRelease()
{
    std::lock_guard<std::mutex> lock(lanWsaMutex);
    if (lanWsaRefs > 0 && --lanWsaRefs == 0) {
        WSACleanup();
    }
}

} // namespace lansync
