#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <iphlpapi.h>
#include <shlobj.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>

#include "bridge_store.hpp"
#include "localization.hpp"

#include <charconv>
#include <memory>
#include <sstream>
#include <vector>

namespace bridge {
namespace {
using namespace std::chrono_literals;
using winrt::Windows::Data::Json::IJsonObjectStatics;
using winrt::Windows::Data::Json::JsonObject;
using winrt::Windows::Data::Json::JsonValueType;

struct CloseHandleDeleter {
    void operator()(HANDLE value) const { CloseHandle(value); }
};
using Handle = std::unique_ptr<void, CloseHandleDeleter>;

std::string randomHex() {
    pico::Key bytes{};
    if (BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        throw Error{tr(L"Could not generate a temporary filename.", L"无法生成临时文件名。")};
    const char hex[] = "0123456789abcdef";
    std::string result;
    for (auto byte : bytes) {
        result += hex[byte >> 4];
        result += hex[byte & 15];
    }
    return result;
}

std::string read(const fs::path& path, FILETIME* time = nullptr) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        if (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND) return {};
        throw Error{tr(L"Could not read ", L"无法读取 ") + path.filename().wstring() + tr(L".", L"。")};
    }
    const Handle handle(file);
    if (time && !GetFileTime(file, nullptr, nullptr, time)) return {};
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 || size.QuadPart > 2 * 1024 * 1024)
        throw Error{tr(L"File could not be read or exceeds the size limit: ", L"文件无法读取或超出大小限制：") + path.filename().wstring()};
    std::string data(static_cast<size_t>(size.QuadPart), '\0');
    DWORD count = 0;
    if (!ReadFile(file, data.data(), static_cast<DWORD>(data.size()), &count, nullptr))
        throw Error{tr(L"Could not read ", L"无法读取 ") + path.filename().wstring() + tr(L".", L"。")};
    data.resize(count);
    if (data.starts_with("\xef\xbb\xbf")) data.erase(0, 3);
    return data;
}

void atomicWrite(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    auto temp = path;
    temp += L"." + widen(randomHex()) + L".tmp";
    const HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) throw Error{tr(L"Could not save ", L"无法保存 ") + path.filename().wstring() + tr(L".", L"。")};
    DWORD written = 0;
    bool ok = WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) &&
        written == text.size();
    CloseHandle(file);
    // A driver reader may briefly hold the destination without FILE_SHARE_DELETE.
    for (int retry = 0; ok && retry < 4; ++retry) {
        if (MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) return;
        if (GetLastError() != ERROR_SHARING_VIOLATION && GetLastError() != ERROR_ACCESS_DENIED) break;
        Sleep(10);
    }
    DeleteFileW(temp.c_str());
    throw Error{tr(L"Could not save ", L"无法保存 ") + path.filename().wstring() + tr(L".", L"。")};
}

std::string trim(std::string value) {
    const auto start = value.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return {};
    return value.substr(start, value.find_last_not_of(" \t\r\n") - start + 1);
}

template<class T>
T number(const std::string& text, T fallback = 0) {
    T value{};
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end ? value : fallback;
}

std::vector<std::string> lines(const std::string& text) {
    std::istringstream input(text);
    std::vector<std::string> result;
    for (std::string line; std::getline(input, line);) result.push_back(trim(std::move(line)));
    while (!result.empty() && result.back().empty()) result.pop_back();
    return result;
}

uint64_t ticks(FILETIME time) {
    return (static_cast<uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

fs::path executableDirectory() {
    std::wstring path(32768, L'\0');
    const auto size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!size || size >= path.size()) throw Error{tr(L"Could not find the console directory.", L"无法定位控制台目录。")};
    path.resize(size);
    return fs::path(path).parent_path();
}

std::vector<fs::path> jsonPaths(const JsonObject& json, std::wstring_view field) {
    std::vector<fs::path> result;
    if (!json) return result;
    const auto array = json.TryLookup(winrt::hstring(field));
    if (!array || array.ValueType() != JsonValueType::Array) return result;
    for (const auto& entry : array.GetArray()) {
        if (entry.ValueType() != JsonValueType::String) continue;
        const std::wstring path(entry.GetString());
        if (!path.empty() && path.find(L'\0') == std::wstring::npos) result.emplace_back(path);
    }
    return result;
}

fs::path runtimeRegistry() {
    const wchar_t key[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Steam App 250820";
    for (DWORD view : {RRF_SUBKEY_WOW6464KEY, RRF_SUBKEY_WOW6432KEY}) {
        wchar_t directory[32768];
        DWORD bytes = sizeof(directory);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, key, L"InstallLocation", RRF_RT_REG_SZ | view,
                         nullptr, directory, &bytes) == ERROR_SUCCESS)
            return directory;
    }
    return {};
}

bool samePath(const fs::path& a, const fs::path& b) {
    std::error_code ignored;
    if (fs::equivalent(a, b, ignored)) return true;
    auto normalize = [](const fs::path& path) {
        auto value = fs::absolute(path).lexically_normal().make_preferred();
        if (!value.has_filename() && value != value.root_path()) value = value.parent_path();
        return value;
    };
    return CompareStringOrdinal(normalize(a).c_str(), -1, normalize(b).c_str(), -1, TRUE) == CSTR_EQUAL;
}

bool bridgeManifest(const fs::path& path, const IJsonObjectStatics& parser) {
    try {
        JsonObject json{nullptr};
        if (!parser.TryParse(widen(read(path / L"driver.vrdrivermanifest")), json)) return false;
        const auto name = json.TryLookup(L"name");
        return name && name.ValueType() == JsonValueType::String && name.GetString() == L"pico_steamlink";
    } catch (const Error&) {
        return false;
    }
}

void runRegistration(const fs::path& program, std::wstring_view verb, const fs::path& path) {
    // Windows file names cannot contain quotes. A terminal backslash would escape the closing quote.
    auto directory = path.wstring();
    if (directory.find(L'"') != directory.npos)
        throw Error{tr(L"The driver directory is invalid.", L"驱动目录无效。")};
    if (directory.ends_with(L'\\')) directory += L'\\';
    std::wstring command = L"\"" + program.wstring() + L"\" " + std::wstring(verb) + L" \"" + directory + L"\"";
    STARTUPINFOW start{};
    start.cb = sizeof(start);
    PROCESS_INFORMATION result{};
    if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &start, &result))
        throw Error{tr(L"Could not start the SteamVR registration tool.", L"无法启动 SteamVR 注册工具。")};
    const Handle process(result.hProcess), thread(result.hThread);
    if (WaitForSingleObject(process.get(), 8000) != WAIT_OBJECT_0) {
        TerminateProcess(process.get(), 1);
        WaitForSingleObject(process.get(), 1000);
        throw Error{tr(L"The SteamVR registration tool timed out. Try again.", L"SteamVR 注册工具超时，请稍后重试。")};
    }
    DWORD exitCode = 0;
    if (!GetExitCodeProcess(process.get(), &exitCode) || exitCode != 0)
        throw Error{tr(L"The SteamVR registration tool returned error ", L"SteamVR 注册工具返回错误 ") + std::to_wstring(exitCode) + tr(L".", L"。")};
}
}

std::wstring widen(std::string_view value) {
    if (value.empty()) return {};
    const auto size = static_cast<int>(value.size());
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), size, nullptr, 0);
    if (!length) return {};
    std::wstring result(length, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), size, result.data(), length);
    return result;
}

std::string decimal(float value) {
    char buffer[32];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::fixed);
    return std::string(buffer, result.ptr);
}

Store Store::installed() {
    PWSTR directory = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &directory)))
        throw Error{tr(L"Could not find the user's local data directory.", L"无法定位当前用户的本地数据目录。")};
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> storage(directory, CoTaskMemFree);
    const fs::path local(directory);
    return {local / L"PicoSteamLink", executableDirectory() / L"driver", local / L"openvr/openvrpaths.vrpath"};
}

pico::ConnectionSettings Store::connection() const {
    pico::ConnectionSettings config;
    const auto path = root / pico::lanSettingsFile;
    if (pico::readConnectionSettings(path, config)) return config;
    if (fs::exists(path)) throw Error{tr(L"Could not read PC connection settings: ", L"电脑连接设置无法读取：") + path.wstring()};
    pico::Key previousKey{};
    pico::readConnectionSettings(root / pico::legacySettingsFile, config, &previousKey);
    saveConnection(config);
    return config;
}

void Store::saveConnection(const pico::ConnectionSettings& config) const {
    atomicWrite(root / pico::lanSettingsFile, std::to_string(config.port) + "\n" +
                std::to_string(config.roles) + "\n" + std::to_string(config.revision) + "\n");
}

pico::FilterSettings Store::filters() const {
    pico::FilterSettings value;
    pico::loadFilterSettings(root / L"filters.txt", value);
    return value;
}

void Store::saveFilters(const pico::FilterSettings& f) const {
    atomicWrite(root / L"filters.txt", "1 " + std::to_string(static_cast<unsigned>(f.position)) + " " +
        std::to_string(static_cast<unsigned>(f.rotation)) + " " + std::to_string(static_cast<unsigned>(f.resample)) +
        " " + decimal(f.positionHz) + " " + decimal(f.rotationHz) + " " + decimal(f.positionBeta) +
        " " + decimal(f.rotationBeta) + " " + std::to_string(f.window) + " " +
        std::to_string(f.bufferMs) + " " + std::to_string(f.predictionMs) + (f.rejectSpikes ? " 1\n" : " 0\n"));
}

Status Store::status() const {
    FILETIME time{}, now{};
    const auto entries = lines(read(root / L"status.txt", &time));
    GetSystemTimeAsFileTime(&now);
    constexpr uint64_t maxAge = 3 * 10'000'000ULL;
    if (entries.size() < 6 || ticks(time) + maxAge < ticks(now)) return {};
    return {entries[0], number<unsigned>(entries[1]) & pico::roleMask, number<int>(entries[2]),
        number(entries[3], -1), number<int>(entries[4]),
        entries.size() > 6 ? number<int>(entries[6]) : 0, entries.size() > 7 ? number<int>(entries[7]) : 0,
        entries.size() > 8 && entries[8] == "filter-v1", entries.size() > 9 && entries[9] == "lan-v1"};
}

bool validAddress(const std::wstring& address) {
    IN_ADDR value{};
    if (InetPtonW(AF_INET, address.c_str(), &value) != 1) return false;
    wchar_t canonical[INET_ADDRSTRLEN]{};
    const auto first = value.S_un.S_un_b.s_b1;
    return InetNtopW(AF_INET, &value, canonical, INET_ADDRSTRLEN) && address == canonical &&
        first > 0 && first != 127 && first < 224;
}

std::wstring Store::address() const {
    const auto saved = widen(trim(read(root / L"address.txt")));
    if (validAddress(saved)) return saved;
    ULONG size = 16'384;
    std::vector<std::byte> storage(size);
    constexpr ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST |
        GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    for (int attempt = 0; attempt < 3; ++attempt) {
        auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data());
        const auto result = GetAdaptersAddresses(AF_INET, flags, nullptr, adapters, &size);
        if (result == ERROR_BUFFER_OVERFLOW) {
            storage.resize(size);
            continue;
        }
        if (result != NO_ERROR) break;
        for (auto* nic = adapters; nic; nic = nic->Next) {
            if (nic->OperStatus != IfOperStatusUp || !nic->FirstGatewayAddress) continue;
            for (auto* ip = nic->FirstUnicastAddress; ip; ip = ip->Next) {
                if (!ip->Address.lpSockaddr || ip->Address.lpSockaddr->sa_family != AF_INET) continue;
                const auto* socket = reinterpret_cast<const sockaddr_in*>(ip->Address.lpSockaddr);
                wchar_t value[INET_ADDRSTRLEN]{};
                if (InetNtopW(AF_INET, &socket->sin_addr, value, INET_ADDRSTRLEN) && validAddress(value)) return value;
            }
        }
        break;
    }
    return {};
}

void Store::saveAddress(const std::wstring& address) const {
    if (!validAddress(address)) throw Error{tr(L"Enter a valid LAN IPv4 address.", L"请输入有效的局域网 IPv4 地址。")};
    std::string ascii;
    for (const auto ch : address) ascii += static_cast<char>(ch);
    atomicWrite(root / L"address.txt", ascii + "\n");
}

std::string Store::language() const {
    return trim(read(root / L"language.txt"));
}

void Store::saveLanguage(std::string_view language) const {
    atomicWrite(root / L"language.txt", std::string(language) + "\n");
}

void Store::registerDriver(bool remove) const {
    winrt::init_apartment();
    struct Apartment { ~Apartment() { winrt::uninit_apartment(); } } apartment;
    // Keep the parser local to this COM apartment. Registration workers can start and stop repeatedly.
    const auto parser = winrt::try_get_activation_factory<JsonObject, IJsonObjectStatics>();
    if (!parser) throw Error{tr(L"Could not load the Windows JSON parser.", L"无法加载 Windows 的 JSON 解析组件。")};
    JsonObject json{nullptr};
    const auto configured = read(vrPaths);
    if (!configured.empty() && !parser.TryParse(widen(configured), json))
        throw Error{tr(L"Could not read the SteamVR paths. Start SteamVR once, then try again.", L"SteamVR 路径配置无法读取。请先启动一次 SteamVR。")};
    auto runtimes = jsonPaths(json, L"runtime");
    const auto installed = runtimeRegistry();
    if (!installed.empty()) runtimes.push_back(installed);
    fs::path utility;
    for (const auto& runtime : runtimes) {
        const auto candidate = runtime / L"bin/win64/vrpathreg.exe";
        if (fs::is_regular_file(candidate)) {
            utility = candidate;
            break;
        }
    }
    if (utility.empty()) throw Error{tr(L"SteamVR was not found. Start SteamVR once, then try again.", L"找不到 SteamVR。请先启动 SteamVR 一次。")};
    const auto external = jsonPaths(json, L"external_drivers");
    const auto already = std::ranges::any_of(external, [&](const auto& entry) { return samePath(entry, driver); });
    if (remove) {
        if (already) runRegistration(utility, L"removedriver", driver);
        return;
    }
    if (!fs::is_regular_file(driver / L"bin/win64/driver_pico_steamlink.dll"))
        throw Error{tr(L"SteamVR driver DLL missing. Extract the full release ZIP.", L"请完整解压安装包。找不到 SteamVR 驱动 DLL。")};
    std::vector<const fs::path*> removed;
    removed.reserve(external.size());
    try {
        for (const auto& entry : external) {
            if (samePath(entry, driver) || !bridgeManifest(entry, parser)) continue;
            runRegistration(utility, L"removedriver", entry);
            removed.push_back(&entry);
        }
        if (!already) runRegistration(utility, L"adddriver", driver);
    } catch (...) {
        bool restored = true;
        for (const auto* entry : removed) {
            try { runRegistration(utility, L"adddriver", *entry); }
            catch (const Error&) { restored = false; }
        }
        if (!restored) throw Error{tr(L"Driver registration failed and a previous registration could not be restored. Check SteamVR add-ons.", L"驱动注册失败，且有旧注册项未能恢复。请检查 SteamVR 的加载项。")};
        throw;
    }
}
}
