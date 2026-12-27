#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string_view>

namespace pico::discovery {
inline constexpr uint16_t primaryPort = 47983, fallbackPort = 47984;
inline constexpr std::string_view queryMagic = "PMBFind1", replyMagic = "PMBHost1";
inline constexpr size_t nonceSize = 8;
inline constexpr size_t querySize = queryMagic.size() + nonceSize;
inline constexpr size_t replyHeaderSize = querySize + 2;
inline constexpr size_t maxNameSize = 63;
using Query = std::array<char, querySize>;
using Reply = std::array<char, replyHeaderSize + maxNameSize>;

inline size_t buildReply(Reply& reply, const Query& query, uint16_t port, std::string_view host) {
    if (!std::equal(queryMagic.begin(), queryMagic.end(), query.begin()) || !port) return 0;
    std::copy(replyMagic.begin(), replyMagic.end(), reply.begin());
    std::copy(query.begin() + queryMagic.size(), query.end(), reply.begin() + replyMagic.size());
    reply[querySize] = static_cast<char>(port >> 8);
    reply[querySize + 1] = static_cast<char>(port & 255);
    const size_t length = std::min(host.size(), maxNameSize);
    std::copy_n(host.begin(), length, reply.begin() + replyHeaderSize);
    return replyHeaderSize + length;
}
}
