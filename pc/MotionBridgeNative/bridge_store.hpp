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
    std::wstring address() const;
    void saveAddress(const std::wstring& address) const;
    std::string language() const;
    void saveLanguage(std::string_view language) const;
    void registerDriver(bool remove) const;
};

bool validAddress(const std::wstring& address);
std::string decimal(float value);
std::wstring widen(std::string_view value);
}
