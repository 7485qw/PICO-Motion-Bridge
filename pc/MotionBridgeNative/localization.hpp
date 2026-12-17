#pragma once

#include <windows.h>

#include <atomic>
#include <string_view>

namespace bridge {

enum class Language : int { System, English, Chinese };

inline std::atomic<bool> chineseUi{false};

inline void useLanguage(Language language) {
    const auto system = GetUserDefaultUILanguage();
    const auto region = SUBLANGID(system);
    const bool simplified = PRIMARYLANGID(system) == LANG_CHINESE &&
        (region == SUBLANG_CHINESE_SIMPLIFIED || region == SUBLANG_CHINESE_SINGAPORE || region == SUBLANG_NEUTRAL);
    chineseUi = language == Language::Chinese || (language == Language::System && simplified);
}

struct UiText {
    const wchar_t* english;
    const wchar_t* chinese;

    const wchar_t* get() const {
        return chineseUi.load(std::memory_order_relaxed) ? chinese : english;
    }
};

inline const wchar_t* tr(const wchar_t* english, const wchar_t* chinese) {
    return UiText{english, chinese}.get();
}

constexpr const char* languageCode(Language language) {
    if (language == Language::English) return "en";
    if (language == Language::Chinese) return "zh-CN";
    return "system";
}

constexpr Language parseLanguage(std::string_view code) {
    if (code == "en") return Language::English;
    if (code == "zh-CN") return Language::Chinese;
    return Language::System;
}
}
