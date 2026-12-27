#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace pico::discovery {
inline constexpr uint16_t primaryPort = 47983, fallbackPort = 47984;
inline constexpr std::string_view queryMagic = "PMBFind1", replyMagic = "PMBHost1";
inline constexpr std::string_view queryMagic2 = "PMBFind2", replyMagic2 = "PMBHost2";
inline constexpr size_t nonceSize = 8;
inline constexpr size_t querySize = queryMagic.size() + nonceSize;
inline constexpr size_t replyHeaderSize = querySize + 2;
inline constexpr size_t maxNameSize = 63;
using Query = std::array<char, querySize>;
using Reply = std::array<char, replyHeaderSize + 1 + maxNameSize>;
enum class Availability : char { Standby = 0, DriverReady = 1 };

inline size_t buildReply(Reply& reply, const Query& query, uint16_t port, std::string_view host,
                         Availability availability = Availability::DriverReady) {
    const bool modern = std::equal(queryMagic2.begin(), queryMagic2.end(), query.begin());
    if (!port || (!modern && (availability == Availability::Standby ||
        !std::equal(queryMagic.begin(), queryMagic.end(), query.begin())))) return 0;
    const auto signature = modern ? replyMagic2 : replyMagic;
    std::copy(signature.begin(), signature.end(), reply.begin());
    std::copy(query.begin() + queryMagic.size(), query.end(), reply.begin() + replyMagic.size());
    reply[querySize] = static_cast<char>(port >> 8);
    reply[querySize + 1] = static_cast<char>(port & 255);
    const size_t headerSize = replyHeaderSize + (modern ? 1 : 0);
    if (modern) reply[replyHeaderSize] = static_cast<char>(availability);
    const size_t length = std::min(host.size(), maxNameSize);
    std::copy_n(host.begin(), length, reply.begin() + headerSize);
    return headerSize + length;
}
}
