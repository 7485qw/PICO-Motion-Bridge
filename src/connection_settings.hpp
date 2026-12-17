#pragma once

#include "protocol.hpp"

#include <charconv>
#include <filesystem>
#include <fstream>
#include <string>

namespace pico {
inline constexpr wchar_t lanSettingsFile[] = L"lan-settings.txt";
inline constexpr wchar_t legacySettingsFile[] = L"settings.txt";

struct ConnectionSettings {
    unsigned port = defaultPort;
    uint32_t roles = defaultMask;
    uint32_t revision = 0;
};

inline bool readConnectionSettings(const std::filesystem::path& path, ConnectionSettings& settings,
                                   Key* legacyKey = nullptr) {
    std::ifstream input(path);
    std::string port, mask, revision, key, extra;
    if (!(input >> port) || (legacyKey && !(input >> key)) || !(input >> mask >> revision) || input >> extra)
        return false;
    if (port.compare(0, 3, "\xef\xbb\xbf") == 0) port.erase(0, 3);
    const auto number = [](const std::string& text, auto& value) {
        const auto end = text.data() + text.size();
        const auto result = std::from_chars(text.data(), end, value);
        return result.ec == std::errc{} && result.ptr == end;
    };
    ConnectionSettings value;
    if (!number(port, value.port) || !value.port || value.port > 65535 ||
        !number(mask, value.roles) || (value.roles & ~roleMask) || !number(revision, value.revision)) return false;
    if (legacyKey) {
        if (key.size() != 2 * legacyKey->size()) return false;
        Key decoded{};
        bool nonzero = false;
        for (size_t i = 0; i < decoded.size(); ++i) {
            unsigned byte = 0;
            const auto begin = key.data() + 2 * i;
            const auto result = std::from_chars(begin, begin + 2, byte, 16);
            if (result.ec != std::errc{} || result.ptr != begin + 2) return false;
            decoded[i] = uint8_t(byte);
            nonzero |= byte != 0;
        }
        if (!nonzero) return false;
        *legacyKey = decoded;
    }
    settings = value;
    return true;
}
}
