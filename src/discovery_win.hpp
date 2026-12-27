#pragma once

#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>

#include "discovery.hpp"
#include <string>

namespace pico {

inline bool onLink(const sockaddr_in& peer) {
    const auto first = ntohl(peer.sin_addr.s_addr) >> 24;
    if (!first || first >= 224) return false;
    MIB_IPFORWARDROW route{};
    return GetBestRoute(peer.sin_addr.s_addr, 0, &route) == NO_ERROR && route.dwForwardType == MIB_IPROUTE_TYPE_DIRECT;
}

inline SOCKET listenUdp(uint16_t port) {
    const auto handle = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (handle == INVALID_SOCKET) return handle;
    u_long nonblocking = 1;
    int exclusive = 1;
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(port);
    if (!setsockopt(handle, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                    reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) &&
        !ioctlsocket(handle, FIONBIO, &nonblocking) &&
        !bind(handle, reinterpret_cast<const sockaddr*>(&local), sizeof(local))) return handle;
    closesocket(handle);
    return INVALID_SOCKET;
}

namespace discovery {
class Responder {
public:
    Responder() = default;
    Responder(const Responder&) = delete;
    Responder& operator=(const Responder&) = delete;
    ~Responder() { close(); }

    bool active() const { return socket_ != INVALID_SOCKET; }

    void open(uint16_t posePort, Availability availability) {
        if (active() && posePort_ == posePort) return;
        close();
        const bool standby = availability == Availability::Standby;
        // Leave the primary port to the driver when both processes are running.
        for (const auto port : {standby ? fallbackPort : primaryPort, standby ? primaryPort : fallbackPort}) {
            if (port == posePort) continue;
            socket_ = listenUdp(port);
            if (active()) break;
        }
        if (!active()) return;
        posePort_ = posePort;
        availability_ = availability;
        if (name_.empty()) {
            wchar_t host[MAX_COMPUTERNAME_LENGTH + 1]{};
            DWORD length = MAX_COMPUTERNAME_LENGTH + 1;
            char utf8[maxNameSize]{};
            if (GetComputerNameW(host, &length)) {
                const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, host, static_cast<int>(length),
                    utf8, static_cast<int>(maxNameSize), nullptr, nullptr);
                if (size > 0) name_.assign(utf8, static_cast<size_t>(size));
            }
        }
    }

    void close() {
        if (active()) closesocket(socket_);
        socket_ = INVALID_SOCKET;
    }

    void poll() {
        if (!active()) return;
        for (int i = 0; i < 8; ++i) {
            Query query{};
            sockaddr_in peer{};
            int peerSize = sizeof(peer);
            const int count = recvfrom(socket_, query.data(), static_cast<int>(query.size()), 0,
                reinterpret_cast<sockaddr*>(&peer), &peerSize);
            if (count == SOCKET_ERROR) {
                if (WSAGetLastError() == WSAEMSGSIZE) continue;
                break;
            }
            if (count != static_cast<int>(query.size())) continue;
            Reply reply{};
            const auto size = buildReply(reply, query, posePort_, name_, availability_);
            if (!size || !onLink(peer)) continue;
            sendto(socket_, reply.data(), static_cast<int>(size), 0,
                   reinterpret_cast<const sockaddr*>(&peer), peerSize);
        }
    }

private:
    SOCKET socket_ = INVALID_SOCKET;
    uint16_t posePort_ = 0;
    Availability availability_ = Availability::Standby;
    std::string name_;
};
}
}
