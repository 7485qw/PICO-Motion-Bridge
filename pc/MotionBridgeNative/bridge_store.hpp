#pragma once

#include "../../src/pose_filter.hpp"
#include "../../src/connection_settings.hpp"

#include <filesystem>
#include <string>
#include <string_view>

namespace bridge {
namespace fs = std::filesystem;

struct Error {
    std::wstring message;
};

struct Status {
    std::string state = "offline";
    unsigned roles = 0;
    int xr = 0;
    int physical = -1;
    int objects = 0;
    int input = 0;
    int output = 0;
    bool filterDriver = false;
    bool lanDriver = false;
    enum class Discovery { Unknown, Ready, Unavailable } discovery = Discovery::Unknown;
    struct Motion {
        unsigned rate = 0, delay = 0, jitterTenths = 0;
        bool timed = false;
        unsigned locks = 0;
        std::array<unsigned, 4> sources{};
        unsigned publisher = 0;
        unsigned stride = 1;
    } motion{};
};

struct Store {
    fs::path root;
    fs::path driver;
    fs::path vrPaths;

    static Store installed();
    pico::ConnectionSettings connection() const;
    void saveConnection(const pico::ConnectionSettings& config) const;
    pico::FilterSettings filters() const;
    void saveFilters(const pico::FilterSettings& config) const;
    Status status() const;
    std::string language() const;
    void saveLanguage(std::string_view language) const;
    void registerDriver(bool remove) const;
};

std::string decimal(float value);
std::wstring widen(std::string_view value);
}
