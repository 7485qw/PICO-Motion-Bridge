#include <windows.h>
#include "../pc/MotionBridgeNative/bridge_store.hpp"
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;

std::string read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), {}};
}
void write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}
std::string quote(const fs::path& p) {
    const auto value = p.generic_u8string();
    return "\"" + std::string(reinterpret_cast<const char*>(value.data()), value.size()) + "\"";
}
void require(bool value, const char* issue) {
    if (!value) throw std::runtime_error(issue);
}
int wmain(int argc, wchar_t** argv) {
    const auto program = fs::absolute(argv[0]);
    if (program.filename() == L"vrpathreg.exe") {
        if (argc != 3) return 9;
        const auto root = program.parent_path().parent_path().parent_path().parent_path();
        const auto name = fs::path(argv[2]).filename().wstring();
        const auto* driver = name == L"新版 驱动" ? "new" : name == L"旧版 驱动" ? "old" : "other";
        const bool add = std::wstring_view(argv[1]) == L"adddriver";
        std::ofstream(root / L"actions.txt", std::ios::binary | std::ios::app)
            << (add ? "add " : "remove ") << driver << '\n';
        return add && std::string_view(driver) == "new" && fs::exists(root / L"fail") ? 3 : 0;
    }
    try {
        require(argc == 2, "expected a fixture directory");
        const auto root = fs::absolute(argv[1]);
        const auto runtime = root / L"Runtime 空间";
        const auto utility = runtime / L"bin/win64/vrpathreg.exe";
        fs::create_directories(utility.parent_path());
        fs::copy_file(program, utility, fs::copy_options::overwrite_existing);
        const auto current = root / L"新版 驱动";
        const auto old = root / L"旧版 驱动";
        const auto other = root / L"第三方 驱动";
        const auto settings = root / L"openvrpaths.vrpath";
        const auto log = root / L"actions.txt";
        const auto openvr = "{\"runtime\":[" + quote(runtime) + "],\"external_drivers\":[";
        write(current / L"bin/win64/driver_pico_steamlink.dll", "");
        write(old / L"driver.vrdrivermanifest", "{\"name\":\"pico_steamlink\"}");
        write(other / L"driver.vrdrivermanifest", "{\"name\":\"Other\"}");
        bridge::Store store{root / L"state", current, settings};
        write(settings, "\xef\xbb\xbf" + openvr + quote(old) + "," + quote(other) + "]}");
        store.registerDriver(false);
        require(read(log) == "remove old\nadd new\n", "did not replace only the earlier bridge driver");
        write(log, "");
        write(root / L"fail", "");
        bool threw = false;
        try { store.registerDriver(false); }
        catch (const bridge::Error&) { threw = true; }
        require(threw && read(log) == "remove old\nadd new\nadd old\n", "failed replacement did not roll back");
        fs::remove(root / L"fail");
        write(log, "");
        write(settings, openvr + quote(current) + "," + quote(other) + "]}");
        store.registerDriver(false);
        require(read(log).empty(), "re-registering the same version changed registration");
        store.registerDriver(true);
        require(read(log) == "remove new\n", "remove changed other registrations");
        std::cout << "Registration switch, idempotence, removal, and rollback passed with Unicode paths.\n";
        return 0;
    } catch (const bridge::Error& error) {
        std::wcerr << error.message << L'\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
    }
    return 1;
}
