#include "../../src/discovery_win.hpp"
#include <commctrl.h>
#include <shellapi.h>

#include "ui_text.hpp"
#include "motion_preview.hpp"
#include "../../src/trace_win.hpp"

#include <bit>
#include <charconv>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace bridge {
namespace {
constexpr wchar_t windowClass[] = L"PicoMotionBridge.Native";
constexpr wchar_t viewportClass[] = L"PicoMotionBridge.Viewport";
constexpr COLORREF paper = RGB(242, 247, 246), white = RGB(255, 255, 255);
constexpr COLORREF ink = RGB(17, 39, 41), muted = RGB(69, 96, 98), teal = RGB(0, 107, 94);
constexpr COLORREF blue = RGB(58, 100, 169), border = RGB(216, 228, 227);
constexpr COLORREF orange = RGB(198, 103, 31);
constexpr auto wrapText = DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL;

enum Page : int { Root = -2, Summary, Tracking, Filtering, Connection, Guide };
enum class Face { Body, Heading, Title, Metric, Small };
enum class Tone { Normal, Secondary };
enum Id : int {
    Title = 100, Version, Notice, NavTracking, NavFilter, NavConnection,
    SummaryCaption = 120, SummaryValue = 130,
    RoleTitle = 140, RoleDetail, Recenter, ChartTitle, ChartLegend, Chart, TrackingDetail,
    RolePresetBase = 150, RoleBase = 160,
    FilterTitle = 180, OpenGuide, ProfileLabel, Profile, PositionLabel, Position, RotationLabel, Rotation,
    WindowLabel, WindowSize, Spikes, FilterDetail, TimingTitle, TemporalLabel, Temporal, TemporalDetail,
    PosHzLabel = 200, PosHz, PosBetaLabel, PosBeta, RotHzLabel, RotHz, RotBetaLabel, RotBeta,
    BufferLabel, Buffer, PredictionLabel, Prediction,
    EffectHeading, PresetDetail, StabilityLabel, StabilitySlider, LockLabel, LockSlider, LockState,
    ToggleAdvanced, CompareRaw, PreviewTitle, PreviewLegend, PreviewGraph, PreviewStats,
    TraceJointLabel, TraceJoint, TraceAxisLabel, TraceAxis, RateLabel, Rate,
    NetworkTitle = 240, ComputerName, DiscoveryState, NetworkDetail,
    DriverTitle, Register, Remove, DriverDetail,
    SpinBase = 310, GuideTitle = 330, CloseGuide, GuideEntry = 340,
    LanguageSystem = 500, LanguageEnglish, LanguageChinese
};
static_assert(Rate < NetworkTitle && DriverDetail < SpinBase);

struct Numeric {
    int id;
    float minimum, maximum, step;
    float FilterSettings::*real;
    unsigned FilterSettings::*whole;
};
constexpr Numeric numbers[] = {
    {Buffer, 0, 55, 1, nullptr, &FilterSettings::bufferMs},
    {Prediction, 0, 24, 1, nullptr, &FilterSettings::predictionMs},
    {PosHz, 1, 24, .5f, &FilterSettings::positionHz, nullptr},
    {RotHz, 1, 24, .5f, &FilterSettings::rotationHz, nullptr},
    {PosBeta, 0, 20, .1f, &FilterSettings::positionBeta, nullptr},
    {RotBeta, 0, 20, .1f, &FilterSettings::rotationBeta, nullptr},
};

struct Control {
    HWND hwnd;
    Page group;
    Face face;
    Tone tone;
    RECT rect{};
    RECT applied{};
    bool placed = false;
    bool shown = false;
};

std::wstring text(HWND window) {
    std::wstring value(static_cast<size_t>(GetWindowTextLengthW(window)) + 1, L'\0');
    value.resize(GetWindowTextW(window, value.data(), static_cast<int>(value.size())));
    return value;
}

std::wstring trimmed(std::wstring value) {
    const auto first = value.find_first_not_of(L" \t");
    if (first == value.npos) return {};
    return value.substr(first, value.find_last_not_of(L" \t") - first + 1);
}

template<class T>
std::optional<T> parseNumber(const std::wstring& value) {
    const auto trimmedValue = trimmed(value);
    if (trimmedValue.empty() || trimmedValue.find_first_not_of(L"0123456789.,") != value.npos) return {};
    std::string ascii;
    for (const auto ch : trimmedValue) ascii += ch == L',' ? '.' : static_cast<char>(ch);
    T number{};
    const auto end = ascii.data() + ascii.size();
    const auto parsed = std::from_chars(ascii.data(), end, number);
    if (parsed.ec != std::errc{} || parsed.ptr != end) return {};
    return number;
}

std::wstring heading(const Status& status) {
    const std::pair<std::string_view, std::wstring_view> headings[] = {
        {"tracking", tr(L"Body tracking active", L"身体追踪中")}, {"objects", tr(L"Object tracking active", L"物体追踪中")}, {"alignment", tr(L"Aligning", L"正在对齐")},
        {"steamlink", tr(L"Waiting for Steam Link", L"等待 Steam Link")}, {"head_pose", tr(L"Waiting for headset pose", L"等待头显姿态")}, {"socket", tr(L"Could not open UDP port", L"端口打开失败")},
        {"pico_calibration", tr(L"Calibrate on the headset", L"请在头显校准")}, {"body_lost", tr(L"Waiting for body poses", L"等待身体姿态")}, {"paused", tr(L"Waiting for OpenXR", L"等待 OpenXR")},
        {"no_roles", tr(L"Waiting for enabled joints", L"等待已启用关节")}, {"object_waiting", tr(L"Waiting for object poses", L"等待物体姿态")},
        {"unsupported", tr(L"Tracking unavailable", L"追踪接口不可用")}, {"object_unsupported", tr(L"Tracking unavailable", L"追踪接口不可用")},
        {"xr_error", tr(L"OpenXR error", L"OpenXR 错误")}, {"waiting", tr(L"Waiting for headset", L"等待头显")}, {"object_limit", tr(L"Waiting for tracker registration", L"等待设备注册")},
        {"config", tr(L"Waiting for connection settings", L"等待连接设置")},
    };
    for (const auto& [key, value] : headings) if (status.state == key) return std::wstring(value);
    return tr(L"SteamVR disconnected", L"SteamVR 未连接");
}

std::wstring trackingSummary(const Status& status) {
    if (status.state == "offline") return tr(L"Start SteamVR to see driver status.", L"启动 SteamVR 后，这里会显示驱动状态。");
    std::wstring active;
    for (size_t i = 0; i < roleNames.size(); ++i) {
        if (status.roles & (1u << i)) {
            if (!active.empty()) active += tr(L", ", L"、");
            active += roleNames[i].get();
        }
    }
    std::wstring detail = tr(L"Physical trackers: ", L"实体追踪器 ") + (status.physical < 0 ? tr(L"Unknown", L"未知") : std::to_wstring(status.physical)) +
        tr(L"  ·  Tracked objects: ", L"  ·  独立物体 ") + std::to_wstring(status.objects) + L"\n" +
        (active.empty() ? tr(L"Waiting for body tracking", L"等待身体追踪点") : active);
    if (status.state == "xr_error") detail += tr(L"\nOpenXR result: ", L"\nOpenXR 返回值 ") + std::to_wstring(status.xr);
    if (!status.motion.rate) detail += tr(L"\nAn older driver is loaded. Register the 1.5 driver under Connection & driver and restart SteamVR for foot lock and adaptive timing.", L"\n正在使用旧版驱动。请在「连接与驱动」注册 1.5 驱动并重启 SteamVR，以启用锁脚和智能插帧。");
    return detail;
}

bool isCombo(int id) {
    return id == Profile || id == Position || id == Rotation || id == WindowSize || id == Temporal ||
           id == Rate || id == TraceJoint || id == TraceAxis;
}

std::wstring choiceText(HWND control, int index) {
    const auto length = SendMessageW(control, CB_GETLBTEXTLEN, index, 0);
    if (length == CB_ERR) return {};
    std::wstring value(static_cast<size_t>(length + 1), L'\0');
    const auto count = SendMessageW(control, CB_GETLBTEXT, index, reinterpret_cast<LPARAM>(value.data()));
    value.resize(static_cast<size_t>(std::max<LRESULT>(0, count)));
    return value;
}

class Window {
public:
    Window(HINSTANCE module, Store store, bool testing)
        : module_(module), store_(std::move(store)), testing_(testing) {}
    ~Window() {
        if (compareEvent_) CloseHandle(compareEvent_);
        if (IsWindow(hwnd_)) DestroyWindow(hwnd_);
        discovery_.close();
        if (discoveryWinsock_) WSACleanup();
        for (auto font : fonts_) if (font) DeleteObject(font);
        DeleteObject(paperBrush_);
    }

    void create(int show);
    bool dialogMessage(MSG& message) { return IsDialogMessageW(hwnd_, &message) != FALSE; }
    void verify(const fs::path& output);

private:
    static LRESULT CALLBACK route(HWND window, UINT msg, WPARAM wparam, LPARAM lparam);
    static LRESULT CALLBACK routeViewport(HWND window, UINT msg, WPARAM wparam, LPARAM lparam);
    static LRESULT CALLBACK inputProc(HWND window, UINT msg, WPARAM wparam, LPARAM lparam,
                                      UINT_PTR id, DWORD_PTR data);
    LRESULT handle(HWND window, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT viewportMessage(UINT msg, WPARAM wparam, LPARAM lparam);

    HWND add(int id, Page page, const wchar_t* kind, std::wstring_view value, DWORD style,
             Face face = Face::Body, Tone tone = Tone::Normal, DWORD extended = 0);
    void label(int id, Page page, std::wstring_view value, Face face = Face::Body, Tone tone = Tone::Normal);
    void button(int id, Page page, std::wstring_view value);
    HWND combo(int id, std::initializer_list<const wchar_t*> options);
    void edit(int id, Page page);
    void checkbox(int id, Page page, std::wstring_view value);
    void buildControls();
    void buildLanguageMenu();
    void changeLanguage(Language language);
    void setFonts();

    int px(int value) const { return MulDiv(value, static_cast<int>(dpi_), 96); }
    HWND item(int id) const { return controls_.at(id).hwnd; }
    bool setText(int id, const std::wstring& value);
    void selected(int id, int index) { SendMessageW(item(id), CB_SETCURSEL, index, 0); }
    int selection(int id) const { return static_cast<int>(SendMessageW(item(id), CB_GETCURSEL, 0, 0)); }
    void checked(int id, bool enabled) { SendMessageW(item(id), BM_SETCHECK, enabled ? BST_CHECKED : BST_UNCHECKED, 0); }
    bool checked(int id) const { return SendMessageW(item(id), BM_GETCHECK, 0, 0) == BST_CHECKED; }
    void enabled(int id, bool enable) { EnableWindow(item(id), enable); }

    int lineHeight(Face face) const;
    int textWidth(int id, const std::wstring& value) const;
    int labelHeight(int id, int width) const;
    void place(int id, int x, int y, int width, int height);
    int placeLabel(int id, int x, int y, int width);
    int flow(const std::vector<int>& ids, int x, int y, int width);
    int field(int labelId, int input, int x, int y, int width);
    int pairFields(int left, int right, int x, int y, int width);
    int summary(int x, int y, int width);
    int tracking(int x, int y, int width, bool wide);
    int filtering(int x, int y, int width, bool wide);
    int connection(int x, int y, int width, bool wide);
    int guidePage(int x, int y, int width);
    int card(int x, int y, int width, const std::function<int(int, int, int)>& content);
    void layout();
    void positionControls();
    void scrollTo(int offset);
    void ensureVisible(const Control& control);
    void paintViewport();
    void paintCards(HDC dc, const RECT& bounds);
    void drawChart(const DRAWITEMSTRUCT& item) const;
    void drawPreview(const DRAWITEMSTRUCT& item) const;
    void updatePreview();
    void adjustSlider(int id, bool commit);
    void compare(bool raw);

    void switchPage(Page page);
    void dispatch(int id, int event);
    bool spin(int id, const NMUPDOWN& change);
    void applyRoles(unsigned mask, bool save);
    void loadFilters(const FilterSettings& value);
    void describeFilters();
    void saveFilters();
    float numericValue(const Numeric& field) const;
    bool commitNumber(int id);
    void changeFilter(int id);
    void updateStatus();
    void pollDiscovery();
    void showStatus(const Status& status);
    void tell(const std::wstring& message);
    void startRegistration(bool remove);
    void checkRegistration();
    void runAction(const std::function<void()>& command);
    void capture(const fs::path& file);

    HINSTANCE module_;
    Store store_;
    bool testing_;
    HWND hwnd_ = nullptr, view_ = nullptr;
    std::map<int, Control> controls_;
    std::array<HFONT, 5> fonts_{};
    HBRUSH paperBrush_ = CreateSolidBrush(paper);
    HDC measure_ = nullptr;
    UINT dpi_ = 96;
    Page page_ = Tracking;
    Language language_ = Language::System;
    int scroll_ = 0, documentHeight_ = 0, wheelDelta_ = 0;
    bool built_ = false, layingOut_ = false, updating_ = false, closing_ = false, closeAfterRegistration_ = false;
    bool activeTracking_ = false;
    unsigned activeRoles_ = 0;
    bool advanced_ = false;
    bool comparison_ = false;
    HANDLE compareEvent_ = nullptr;
    Status::Motion motion_{};
    pico::TraceLink previewLink_;
    pico::MotionTrace liveTrace_{}, demo_{};
    bool discoveryWinsock_ = false;
    uint16_t discoveryPosePort_ = pico::defaultPort;
    pico::discovery::Responder discovery_;
    std::vector<RECT> cards_;
    FilterSettings filters_, savedFilters_;
    std::array<POINT, 48> history_{};
    size_t nextSample_ = 0;
    std::future<std::wstring> registration_;
};

void Window::create(int show) {
    language_ = parseLanguage(store_.language());
    useLanguage(language_);
    const WNDCLASSW top{CS_HREDRAW | CS_VREDRAW, route, 0, 0, module_, LoadIconW(nullptr, IDI_APPLICATION),
        LoadCursorW(nullptr, IDC_ARROW), paperBrush_, nullptr, windowClass};
    const WNDCLASSW child{0, routeViewport, 0, 0, module_, nullptr, LoadCursorW(nullptr, IDC_ARROW),
        nullptr, nullptr, viewportClass};
    if (!RegisterClassW(&top) || !RegisterClassW(&child))
        throw Error{tr(L"Could not initialize the Windows classes.", L"无法初始化 Windows 窗口。")};
    hwnd_ = CreateWindowExW(WS_EX_CONTROLPARENT, windowClass, L"PICO Motion Bridge",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, testing_ ? -16000 : CW_USEDEFAULT, testing_ ? -16000 : CW_USEDEFAULT,
        1032, 735, nullptr, nullptr, module_, this);
    if (!hwnd_) throw Error{tr(L"Could not create the PICO Motion Bridge window.", L"无法创建 PICO Motion Bridge 窗口。")};
    dpi_ = GetDpiForWindow(hwnd_);
    view_ = CreateWindowExW(WS_EX_CONTROLPARENT, viewportClass, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN,
        0, 0, 1, 1, hwnd_, nullptr, module_, this);
    if (!view_) throw Error{tr(L"Could not create the settings view.", L"无法创建设置区域。")};

    buildLanguageMenu();
    buildControls();
    SetWindowPos(view_, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOACTIVATE);
    setFonts();
    const auto connection = store_.connection();
    discoveryPosePort_ = static_cast<uint16_t>(connection.port);
    if (!testing_) {
        WSADATA winsock{};
        discoveryWinsock_ = WSAStartup(MAKEWORD(2, 2), &winsock) == 0;
        if (discoveryWinsock_) {
            discovery_.open(discoveryPosePort_, pico::discovery::Availability::Standby);
            SetTimer(hwnd_, 2, 60, nullptr);
        }
    }
    applyRoles(connection.roles, false);
    savedFilters_ = store_.filters();
    loadFilters(savedFilters_);
    built_ = true;
    updateStatus();
    const DWORD style = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    RECT size{0, 0, px(1000), px(715)};
    AdjustWindowRectExForDpi(&size, style, TRUE, WS_EX_CONTROLPARENT, dpi_);
    MONITORINFO monitor{sizeof(MONITORINFO)};
    GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor);
    const auto& area = monitor.rcWork;
    const int width = std::min(size.right - size.left, area.right - area.left);
    const int height = std::min(size.bottom - size.top, area.bottom - area.top);
    SetWindowPos(hwnd_, nullptr, testing_ ? -16000 : area.left + (area.right - area.left - width) / 2,
        testing_ ? -16000 : area.top + (area.bottom - area.top - height) / 2, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    switchPage(Tracking);
    ShowWindow(hwnd_, show);
    UpdateWindow(hwnd_);
    if (!testing_) SetTimer(hwnd_, 1, 400, nullptr);
}

HWND Window::add(int id, Page page, const wchar_t* kind, std::wstring_view value, DWORD style,
                 Face face, Tone tone, DWORD extended) {
    if (const auto existing = controls_.find(id); existing != controls_.end()) {
        if (!value.empty()) setText(id, std::wstring(value));
        return existing->second.hwnd;
    }
    const auto parent = page == Root ? hwnd_ : view_;
    HWND control = CreateWindowExW(extended, kind, std::wstring(value).c_str(),
        WS_CHILD | WS_CLIPSIBLINGS | style, 0, 0, 1, 1, parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), module_, nullptr);
    if (!control) throw Error{tr(L"Could not create the Windows control.", L"无法创建 Windows 控件。")};
    controls_.emplace(id, Control{control, page, face, tone});
    if (style & WS_TABSTOP)
        SetWindowSubclass(control, inputProc, static_cast<UINT_PTR>(id), reinterpret_cast<DWORD_PTR>(this));
    return control;
}

void Window::label(int id, Page page, std::wstring_view value, Face face, Tone tone) {
    add(id, page, WC_STATICW, value, SS_LEFT | SS_NOPREFIX, face, tone);
}

void Window::button(int id, Page page, std::wstring_view value) {
    add(id, page, WC_BUTTONW, value, WS_TABSTOP | BS_PUSHBUTTON);
}

HWND Window::combo(int id, std::initializer_list<const wchar_t*> options) {
    auto control = add(id, Filtering, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL);
    SendMessageW(control, CB_RESETCONTENT, 0, 0);
    for (auto option : options) SendMessageW(control, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(option));
    return control;
}

void Window::edit(int id, Page page) {
    auto control = add(id, page, WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, Face::Body, Tone::Normal, WS_EX_CLIENTEDGE);
    SendMessageW(control, EM_SETLIMITTEXT, 16, 0);
}

void Window::checkbox(int id, Page page, std::wstring_view value) {
    add(id, page, WC_BUTTONW, value, WS_TABSTOP | BS_AUTOCHECKBOX);
}

void Window::buildControls() {
    label(Title, Root, L"PICO Motion Bridge", Face::Title);
    label(Version, Root, L"Windows 1.5.0", Face::Small, Tone::Secondary);
    button(NavTracking, Root, tr(L"Trackers", L"追踪器"));
    button(NavFilter, Root, tr(L"Filters", L"滤波与插帧"));
    button(NavConnection, Root, tr(L"Connection && driver", L"连接与驱动"));
    label(Notice, Root, L"", Face::Small, Tone::Secondary);
    const wchar_t* captions[] = {tr(L"Stream status", L"串流状态"), tr(L"Headset packets/s", L"头显入包 / 秒"), tr(L"SteamVR updates/s", L"SteamVR 提交 / 秒"), tr(L"SteamVR trackers", L"SteamVR 追踪点")};
    for (int i = 0; i < 4; ++i) {
        label(SummaryCaption + i, Summary, captions[i], Face::Small, Tone::Secondary);
        label(SummaryValue + i, Summary, i ? L"—" : tr(L"SteamVR disconnected", L"SteamVR 未连接"), i ? Face::Metric : Face::Heading);
    }

    label(RoleTitle, Tracking, tr(L"Body tracking points", L"身体追踪点"), Face::Heading);
    label(RoleDetail, Tracking, tr(L"Assign game roles in SteamVR's Manage Trackers settings.", L"在 SteamVR 的「管理追踪器」里分配游戏角色。"), Face::Body, Tone::Secondary);
    for (int i = 0; i < std::size(rolePresets); ++i) button(RolePresetBase + i, Tracking, rolePresets[i].label.get());
    for (int i = 0; i < std::size(roleNames); ++i) checkbox(RoleBase + i, Tracking, roleNames[i].get());
    button(Recenter, Tracking, tr(L"Realign SteamVR", L"重新对齐 SteamVR"));
    label(ChartTitle, Tracking, tr(L"Signal monitor", L"信号监测"), Face::Heading);
    label(ChartLegend, Tracking, tr(L"Headset packets (green) / SteamVR updates (blue)", L"头显入包（绿） / SteamVR 提交（蓝）"), Face::Small, Tone::Secondary);
    add(Chart, Tracking, WC_STATICW, tr(L"Chart of headset packet and SteamVR update rates", L"头显入包和 SteamVR 提交速率折线图"), SS_OWNERDRAW);
    label(TrackingDetail, Tracking, L"", Face::Body, Tone::Secondary);

    label(EffectHeading, Filtering, tr(L"Movement", L"动作效果"), Face::Heading);
    label(FilterTitle, Filtering, tr(L"Pose filters", L"姿态滤波"), Face::Heading);
    button(OpenGuide, Filtering, tr(L"Filter guide", L"算法怎么选"));
    label(ProfileLabel, Filtering, tr(L"Preset", L"预设"));
    const auto profile = combo(Profile, {});
    for (const auto& preset : profiles)
        SendMessageW(profile, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(preset.name.get()));
    SendMessageW(profile, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(tr(L"Custom", L"自定义")));
    label(PresetDetail, Filtering, L"", Face::Body, Tone::Secondary);
    for (const int id : {StabilitySlider, LockSlider}) {
        label(id - 1, Filtering, L"");
        const auto range = add(id, Filtering, TRACKBAR_CLASSW,
            id == LockSlider ? tr(L"Foot lock", L"锁脚强度") : tr(L"Smoothing", L"平滑强度"),
            WS_TABSTOP | TBS_HORZ | TBS_NOTICKS);
        SendMessageW(range, TBM_SETRANGE, TRUE, MAKELONG(0, 100));
        SendMessageW(range, TBM_SETPAGESIZE, 0, 5);
    }
    label(LockState, Filtering, L"", Face::Small, Tone::Secondary);
    button(ToggleAdvanced, Filtering, tr(L"Advanced settings", L"高级设置"));
    button(CompareRaw, Filtering, tr(L"Compare raw", L"对比原始动作"));
    label(PreviewTitle, Filtering, L"", Face::Heading);
    label(TraceJointLabel, Filtering, tr(L"Tracker", L"追踪点"));
    combo(TraceJoint, {roleNames[1].get(), roleNames[2].get(), roleNames[0].get()});
    selected(TraceJoint, 0);
    label(TraceAxisLabel, Filtering, tr(L"Axis", L"观察方向"));
    combo(TraceAxis, {tr(L"Side to side", L"左右移动"), tr(L"Height", L"抬脚高度"), tr(L"Front to back", L"前后移动")});
    selected(TraceAxis, 0);
    label(PreviewLegend, Filtering, L"", Face::Small, Tone::Secondary);
    add(PreviewGraph, Filtering, WC_STATICW, tr(L"Incoming and processed positions", L"原始与处理后的位置曲线"), SS_OWNERDRAW);
    label(PreviewStats, Filtering, L"", Face::Small, Tone::Secondary);
    label(PositionLabel, Filtering, tr(L"Position filter", L"位置算法"));
    label(RotationLabel, Filtering, tr(L"Rotation filter", L"旋转算法"));
    auto fillMethods = [&](int id) {
        auto control = combo(id, {});
        for (const auto& method : methods) SendMessageW(control, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(method.name.get()));
    };
    fillMethods(Position);
    fillMethods(Rotation);
    label(WindowLabel, Filtering, tr(L"Window size", L"窗口长度"));
    combo(WindowSize, {tr(L"3 frames", L"3 帧"), tr(L"5 frames", L"5 帧"), tr(L"7 frames", L"7 帧")});
    checkbox(Spikes, Filtering, tr(L"Reject isolated spikes", L"抑制孤立跳点"));
    label(FilterDetail, Filtering, L"", Face::Body, Tone::Secondary);
    label(TimingTitle, Filtering, tr(L"Latency and response", L"延迟与响应"), Face::Heading);
    label(TemporalLabel, Filtering, tr(L"Output mode", L"输出方式"));
    const auto temporal = combo(Temporal, {});
    for (const auto& mode : temporalChoices)
        SendMessageW(temporal, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(mode.name.get()));
    label(RateLabel, Filtering, tr(L"Target rate", L"目标提交率"));
    const auto rate = combo(Rate, {});
    for (const auto hz : pico::outputRates) {
        const auto option = std::to_wstring(hz) + L" Hz";
        SendMessageW(rate, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(option.c_str()));
    }
    const wchar_t* numericLabels[] = {tr(L"Buffer (ms)", L"缓冲 ms"), tr(L"Prediction (ms)", L"预测 ms"),
        tr(L"Position (Hz)", L"位置 Hz"), tr(L"Rotation (Hz)", L"旋转 Hz"), tr(L"Position β", L"位置 β"),
        tr(L"Rotation β", L"旋转 β")};
    for (size_t i = 0; i < std::size(numbers); ++i) {
        const int id = numbers[i].id;
        label(id - 1, Filtering, numericLabels[i]);
        edit(id, Filtering);
        auto buddy = add(SpinBase + static_cast<int>(i), Filtering, UPDOWN_CLASSW, L"", UDS_ARROWKEYS | UDS_NOTHOUSANDS);
        SendMessageW(buddy, UDM_SETBUDDY, reinterpret_cast<WPARAM>(item(id)), 0);
        SendMessageW(buddy, UDM_SETRANGE32, 0, 1000);
        SendMessageW(buddy, UDM_SETPOS32, 0, 500);
    }
    label(TemporalDetail, Filtering, L"", Face::Body, Tone::Secondary);

    label(NetworkTitle, Connection, tr(L"LAN discovery", L"局域网发现"), Face::Heading);
    wchar_t host[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD hostLength = static_cast<DWORD>(std::size(host));
    const auto name = GetComputerNameW(host, &hostLength) ? host : tr(L"Motion Bridge PC", L"Motion Bridge 电脑");
    label(ComputerName, Connection, std::wstring(tr(L"PC name: ", L"电脑名称：")) + name);
    label(DiscoveryState, Connection, L"");
    label(NetworkDetail, Connection, tr(L"Keep this console open, then select this computer in Find a PC on the headset. "
          L"You can start Steam Link afterward.",
          L"保持本控制台打开，在头显上点「发现电脑」并选择这台电脑，随后打开 Steam Link 即可。"),
          Face::Body, Tone::Secondary);
    label(DriverTitle, Connection, tr(L"SteamVR driver", L"SteamVR 驱动"), Face::Heading);
    button(Register, Connection, tr(L"Register driver", L"注册驱动"));
    button(Remove, Connection, tr(L"Remove driver", L"移除驱动"));
    label(DriverDetail, Connection, tr(L"Restart SteamVR after installing or switching drivers. You can close this console while streaming.", L"安装或切换驱动后重启 SteamVR。日常串流可关闭本控制台。"),
          Face::Body, Tone::Secondary);

    label(GuideTitle, Guide, tr(L"Choosing filters and output modes", L"怎么选滤波和插帧"), Face::Heading);
    button(CloseGuide, Guide, tr(L"Back to filters", L"返回滤波设置"));
    for (int i = 0; i < std::size(guide); ++i) {
        label(GuideEntry + i * 2, Guide, guide[i].title.get(), Face::Heading);
        label(GuideEntry + i * 2 + 1, Guide, guide[i].text.get(), Face::Body, Tone::Secondary);
    }
}

void Window::buildLanguageMenu() {
    const auto bar = CreateMenu();
    const auto menu = CreatePopupMenu();
    if (!bar || !menu) {
        if (bar) DestroyMenu(bar);
        if (menu) DestroyMenu(menu);
        throw Error{tr(L"Could not create the language menu.", L"无法创建语言菜单。")};
    }
    AppendMenuW(menu, MF_STRING, LanguageSystem, L"System default / 跟随系统");
    AppendMenuW(menu, MF_STRING, LanguageEnglish, L"English");
    AppendMenuW(menu, MF_STRING, LanguageChinese, L"简体中文");
    CheckMenuRadioItem(menu, LanguageSystem, LanguageChinese, LanguageSystem + static_cast<int>(language_), MF_BYCOMMAND);
    AppendMenuW(bar, MF_POPUP, reinterpret_cast<UINT_PTR>(menu), L"Language / 语言");
    SetMenu(hwnd_, bar);
}

void Window::changeLanguage(Language language) {
    if (language_ == language) return;
    store_.saveLanguage(languageCode(language));
    language_ = language;
    useLanguage(language);
    updating_ = true;
    const std::pair<int, int> selections[] = {
        {Position, selection(Position)}, {Rotation, selection(Rotation)},
        {WindowSize, selection(WindowSize)}, {Temporal, selection(Temporal)},
        {Rate, selection(Rate)}, {TraceJoint, selection(TraceJoint)}, {TraceAxis, selection(TraceAxis)},
    };
    buildControls();
    for (const auto& [id, index] : selections) selected(id, index);
    describeFilters();
    updating_ = false;
    CheckMenuRadioItem(GetSubMenu(GetMenu(hwnd_), 0), LanguageSystem, LanguageChinese,
        LanguageSystem + static_cast<int>(language_), MF_BYCOMMAND);
    setText(Notice, L"");
    updateStatus();
    layout();
}

void Window::setFonts() {
    const auto previous = fonts_;
    constexpr int logicalHeights[] = {15, 20, 30, 26, 13};
    for (size_t i = 0; i < fonts_.size(); ++i) {
        fonts_[i] = CreateFontW(-px(logicalHeights[i]), 0, 0, 0, i == 0 || i == 4 ? FW_NORMAL : FW_SEMIBOLD,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    }
    for (auto& [id, control] : controls_) {
        SendMessageW(control.hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(fonts_[static_cast<size_t>(control.face)]), TRUE);
        control.applied = {};
    }
    for (auto font : previous) if (font) DeleteObject(font);
}

bool Window::setText(int id, const std::wstring& value) {
    auto window = item(id);
    if (text(window) == value) return false;
    SetWindowTextW(window, value.c_str());
    return true;
}

int Window::lineHeight(Face face) const {
    const auto previous = SelectObject(measure_, fonts_[static_cast<size_t>(face)]);
    TEXTMETRICW metric{};
    GetTextMetricsW(measure_, &metric);
    SelectObject(measure_, previous);
    return metric.tmHeight;
}

int Window::textWidth(int id, const std::wstring& value) const {
    const auto previous = SelectObject(measure_, fonts_[static_cast<size_t>(controls_.at(id).face)]);
    SIZE size{};
    GetTextExtentPoint32W(measure_, value.data(), static_cast<int>(value.size()), &size);
    SelectObject(measure_, previous);
    return size.cx;
}

int Window::labelHeight(int id, int width) const {
    const auto& control = controls_.at(id);
    const auto value = text(control.hwnd);
    RECT bounds{0, 0, std::max(1, width - px(3)), 0};
    const auto previous = SelectObject(measure_, fonts_[static_cast<size_t>(control.face)]);
    DrawTextW(measure_, value.c_str(), -1, &bounds, wrapText | DT_CALCRECT);
    SelectObject(measure_, previous);
    return std::max(lineHeight(control.face), static_cast<int>(bounds.bottom)) + px(4);
}

void Window::place(int id, int x, int y, int width, int height) {
    auto& control = controls_.at(id);
    control.rect = {x, y, x + std::max(1, width), y + std::max(1, height)};
    control.placed = true;
}

int Window::placeLabel(int id, int x, int y, int width) {
    const int height = labelHeight(id, width);
    place(id, x, y, width, height);
    return y + height;
}

int Window::flow(const std::vector<int>& ids, int x, int y, int width) {
    const int gap = px(8), height = std::max(px(34), lineHeight(Face::Body) + px(12));
    int left = x;
    for (const auto id : ids) {
        const int itemWidth = std::min(width, textWidth(id, text(item(id))) + px(28));
        if (left != x && left + itemWidth > x + width) {
            y += height + gap;
            left = x;
        }
        place(id, left, y, itemWidth, height);
        left += itemWidth + gap;
    }
    return y + height;
}

int Window::field(int labelId, int input, int x, int y, int width) {
    const int line = lineHeight(Face::Body);
    const int labelWidth = std::min(px(115), width / 3);
    const int height = std::max(px(32), line + px(12));
    const auto control = item(input);
    int natural = 0;
    if (isCombo(input)) {
        const auto count = SendMessageW(control, CB_GETCOUNT, 0, 0);
        for (int i = 0; i < count; ++i) natural = std::max(natural, textWidth(input, choiceText(control, i)));
    }
    y += px(3);
    const bool stacked = width - labelWidth < natural + px(33);
    const int inputWidth = stacked ? width : width - labelWidth;
    if (isCombo(input)) SendMessageW(control, CB_SETDROPPEDWIDTH, std::max(inputWidth, natural + px(34)), 0);
    if (stacked) {
        y = placeLabel(labelId, x, y, width) + px(3);
        place(input, x, y, inputWidth, height);
        return y + height + px(8);
    }
    const int descriptionHeight = labelHeight(labelId, labelWidth - px(8));
    place(labelId, x, y + std::max(0, (height - descriptionHeight) / 2), labelWidth - px(8), descriptionHeight);
    place(input, x + labelWidth, y, inputWidth, height);
    return y + std::max(height, descriptionHeight) + px(8);
}

int Window::pairFields(int left, int right, int x, int y, int width) {
    const int gap = px(14), fieldWidth = (width - gap) / 2;
    const int height = std::max(px(31), lineHeight(Face::Body) + px(10));
    const int arrowWidth = px(23);
    const int top = y + std::max(labelHeight(left - 1, fieldWidth), labelHeight(right - 1, fieldWidth)) + px(3);
    for (const auto id : {left, right}) {
        placeLabel(id - 1, x, y, fieldWidth);
        place(id, x, top, fieldWidth - arrowWidth, height);
        const auto index = std::find_if(std::begin(numbers), std::end(numbers), [id](const Numeric& n) {
            return n.id == id;
        }) - std::begin(numbers);
        place(SpinBase + static_cast<int>(index), x + fieldWidth - arrowWidth, top, arrowWidth, height);
        x += fieldWidth + gap;
    }
    return top + height + px(9);
}

int Window::card(int x, int y, int width, const std::function<int(int, int, int)>& content) {
    const int inset = px(17);
    const int bottom = content(x + inset, y + inset, width - 2 * inset) + inset;
    cards_.push_back({x, y, x + width, bottom});
    return bottom;
}

int Window::summary(int x, int y, int width) {
    const int count = width >= px(664) ? 4 : 2;
    const int gap = px(10), inset = px(12);
    const int colWidth = (width - (count - 1) * gap) / count;
    const int textWidth = colWidth - 2 * inset;
    for (int row = 0; row < 4; row += count) {
        int captionHeight = 0, valueHeight = 0;
        for (int i = row; i < row + count; ++i) {
            captionHeight = std::max(captionHeight, labelHeight(SummaryCaption + i, textWidth));
            valueHeight = std::max(valueHeight, labelHeight(SummaryValue + i, textWidth));
        }
        const int height = 2 * inset + captionHeight + valueHeight + px(3);
        for (int col = 0; col < count; ++col) {
            const int left = x + col * (colWidth + gap);
            const int i = row + col;
            cards_.push_back({left, y, left + colWidth, y + height});
            place(SummaryCaption + i, left + inset, y + inset, textWidth, captionHeight);
            place(SummaryValue + i, left + inset, y + inset + captionHeight + px(3), textWidth, valueHeight);
        }
        y += height + gap;
    }
    return y + px(3);
}

int Window::tracking(int x, int y, int width, bool wide) {
    const int gutter = px(12), leftWidth = wide ? (width - gutter) * 56 / 100 : width;
    const int leftEnd = card(x, y, leftWidth, [&](int l, int t, int w) {
        t = placeLabel(RoleTitle, l, t, w) + px(3);
        t = placeLabel(RoleDetail, l, t, w) + px(10);
        t = flow({RolePresetBase, RolePresetBase + 1, RolePresetBase + 2, RolePresetBase + 3,
                  RolePresetBase + 4, RolePresetBase + 5}, l, t, w) + px(10);
        int roleWidth = 0;
        for (size_t i = 0; i < roleNames.size(); ++i)
            roleWidth = std::max(roleWidth, textWidth(RoleBase + static_cast<int>(i), roleNames[i].get()) + px(26));
        const int cols = std::clamp(w / std::max(1, roleWidth), 1, 3);
        const int columnWidth = w / cols, height = std::max(px(29), lineHeight(Face::Body) + px(7));
        for (int i = 0; i < static_cast<int>(roleNames.size()); ++i)
            place(RoleBase + i, l + (i % cols) * columnWidth, t + (i / cols) * height, columnWidth, height);
        t += ((static_cast<int>(roleNames.size()) + cols - 1) / cols) * height + px(6);
        return flow({Recenter}, l, t, w);
    });
    const int rightEnd = card(wide ? x + leftWidth + gutter : x, wide ? y : leftEnd + gutter,
        wide ? width - leftWidth - gutter : width, [&](int l, int t, int w) {
            t = placeLabel(ChartTitle, l, t, w) + px(3);
            t = placeLabel(ChartLegend, l, t, w) + px(8);
            place(Chart, l, t, w, px(142));
            return placeLabel(TrackingDetail, l, t + px(152), w);
        });
    return std::max(leftEnd, rightEnd);
}

int Window::filtering(int x, int y, int width, bool wide) {
    const int gutter = px(12), leftWidth = wide ? (width - gutter) / 2 : width;
    const int quickEnd = card(x, y, leftWidth, [&](int l, int t, int w) {
        const int buttonWidth = textWidth(OpenGuide, text(item(OpenGuide))) + px(24);
        const int buttonHeight = lineHeight(Face::Body) + px(12);
        const int headingWidth = w - buttonWidth - px(8);
        const int titleHeight = labelHeight(EffectHeading, headingWidth);
        place(EffectHeading, l, t + std::max(0, (buttonHeight - titleHeight) / 2), headingWidth, titleHeight);
        place(OpenGuide, l + w - buttonWidth, t, buttonWidth, buttonHeight);
        t += std::max(titleHeight, buttonHeight) + px(7);
        t = field(ProfileLabel, Profile, l, t, w);
        t = placeLabel(PresetDetail, l, t + px(4), w) + px(12);
        for (int slider : {StabilitySlider, LockSlider}) {
            t = placeLabel(slider - 1, l, t, w);
            place(slider, l, t, w, px(30));
            t += px(36);
        }
        t = placeLabel(LockState, l, t, w) + px(12);
        return flow({CompareRaw, ToggleAdvanced}, l, t, w);
    });
    const int previewEnd = card(wide ? x + leftWidth + gutter : x, wide ? y : quickEnd + gutter,
        wide ? width - leftWidth - gutter : width, [&](int l, int t, int w) {
            t = placeLabel(PreviewTitle, l, t, w) + px(6);
            t = field(TraceJointLabel, TraceJoint, l, t, w);
            t = field(TraceAxisLabel, TraceAxis, l, t, w);
            t = placeLabel(PreviewLegend, l, t, w) + px(5);
            place(PreviewGraph, l, t, w, px(122));
            return placeLabel(PreviewStats, l, t + px(132), w);
        });
    if (!advanced_) return std::max(quickEnd, previewEnd);
    y = std::max(quickEnd, previewEnd) + gutter;
    const int leftEnd = card(x, y, leftWidth, [&](int l, int t, int w) {
        t = placeLabel(FilterTitle, l, t, w) + px(5);
        for (const auto id : {Position, Rotation, WindowSize}) t = field(id - 1, id, l, t, w);
        const int checkHeight = std::max(px(29), lineHeight(Face::Body) + px(7));
        place(Spikes, l, t, w, checkHeight);
        return placeLabel(FilterDetail, l, t + checkHeight + px(6), w);
    });
    const int rightEnd = card(wide ? x + leftWidth + gutter : x, wide ? y : leftEnd + gutter,
        wide ? width - leftWidth - gutter : width, [&](int l, int t, int w) {
            t = placeLabel(TimingTitle, l, t, w) + px(5);
            t = field(TemporalLabel, Temporal, l, t, w);
            t = field(RateLabel, Rate, l, t, w);
            t = pairFields(Buffer, Prediction, l, t, w);
            t = pairFields(PosHz, RotHz, l, t, w);
            t = pairFields(PosBeta, RotBeta, l, t, w);
            return placeLabel(TemporalDetail, l, t + px(4), w);
        });
    return std::max(leftEnd, rightEnd);
}

int Window::connection(int x, int y, int width, bool wide) {
    const int gutter = px(12), leftWidth = wide ? (width - gutter) / 2 : width;
    const int leftEnd = card(x, y, leftWidth, [&](int l, int t, int w) {
        t = placeLabel(NetworkTitle, l, t, w) + px(5);
        t = placeLabel(ComputerName, l, t, w) + px(6);
        t = placeLabel(DiscoveryState, l, t, w) + px(8);
        return placeLabel(NetworkDetail, l, t, w);
    });
    const int rightEnd = card(wide ? x + leftWidth + gutter : x, wide ? y : leftEnd + gutter,
        wide ? width - leftWidth - gutter : width, [&](int l, int t, int w) {
            t = placeLabel(DriverTitle, l, t, w) + px(6);
            t = flow({Register, Remove}, l, t, w) + px(10);
            return placeLabel(DriverDetail, l, t, w);
        });
    return std::max(leftEnd, rightEnd);
}

int Window::guidePage(int x, int y, int width) {
    return card(x, y, width, [&](int l, int t, int w) {
        t = flow({CloseGuide}, l, t, w) + px(12);
        t = placeLabel(GuideTitle, l, t, w) + px(10);
        for (int i = 0; i < std::size(guide); ++i) {
            t = placeLabel(GuideEntry + i * 2, l, t, w) + px(2);
            t = placeLabel(GuideEntry + i * 2 + 1, l, t, w) + px(12);
        }
        return t;
    });
}

void Window::layout() {
    if (!built_ || layingOut_ || IsIconic(hwnd_)) return;
    layingOut_ = true;
    RECT client{};
    GetClientRect(hwnd_, &client);
    measure_ = GetDC(hwnd_);
    for (auto& [id, control] : controls_) control.placed = false;
    const int inset = px(22), right = std::max(inset + 1, static_cast<int>(client.right) - inset);
    const int width = right - inset;
    const int titleY = px(14);
    const int versionWidth = textWidth(Version, text(item(Version))) + px(8);
    int navY;
    if (width >= px(470)) {
        const int titleHeight = labelHeight(Title, width - versionWidth - px(10));
        place(Title, inset, titleY, width - versionWidth - px(10), titleHeight);
        placeLabel(Version, right - versionWidth, titleY + px(8), versionWidth);
        navY = titleY + titleHeight + px(6);
    } else {
        navY = placeLabel(Title, inset, titleY, width);
        navY = placeLabel(Version, inset, navY, width) + px(5);
    }
    const int navBottom = flow({NavTracking, NavFilter, NavConnection}, inset, navY, width);
    const int viewportTop = navBottom + px(12);
    const int footerHeight = text(item(Notice)).empty() ? 0 : labelHeight(Notice, width) + px(8);
    if (footerHeight) place(Notice, inset, static_cast<int>(client.bottom) - footerHeight,
                            width, footerHeight - px(5));
    const int viewHeight = std::max(1, static_cast<int>(client.bottom) - viewportTop - footerHeight);
    SetWindowPos(view_, nullptr, 0, viewportTop, client.right, viewHeight, SWP_NOZORDER | SWP_NOACTIVATE);
    RECT viewport{};
    GetClientRect(view_, &viewport);
    const int bodyWidth = std::max(px(126), static_cast<int>(viewport.right) - 2 * inset);
    const bool wide = bodyWidth >= px(760);
    cards_.clear();
    const int top = summary(inset, 0, bodyWidth);
    int bottom = top;
    switch (page_) {
    case Tracking: bottom = tracking(inset, top, bodyWidth, wide); break;
    case Filtering: bottom = filtering(inset, top, bodyWidth, wide); break;
    case Connection: bottom = connection(inset, top, bodyWidth, wide); break;
    case Guide: bottom = guidePage(inset, top, bodyWidth); break;
    default: break;
    }
    documentHeight_ = bottom + px(16);
    ReleaseDC(hwnd_, measure_);
    measure_ = nullptr;
    scrollTo(scroll_);
    layingOut_ = false;
}

void Window::positionControls() {
    for (auto& [id, control] : controls_) {
        if (!control.placed) {
            if (control.shown) {
                control.shown = false;
                ShowWindow(control.hwnd, SW_HIDE);
            }
            continue;
        }
        RECT rect = control.rect;
        if (control.group != Root) OffsetRect(&rect, 0, -scroll_);
        if (isCombo(id)) rect.bottom += px(230); // This height includes the drop-down list.
        if (control.shown && EqualRect(&rect, &control.applied)) continue;
        const UINT flags = SWP_NOACTIVATE | SWP_NOZORDER | (control.shown ? 0 : SWP_SHOWWINDOW);
        control.applied = rect;
        control.shown = true;
        SetWindowPos(control.hwnd, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, flags);
    }
}

void Window::scrollTo(int offset) {
    RECT client{};
    GetClientRect(view_, &client);
    scroll_ = std::clamp(offset, 0, std::max(0, documentHeight_ - static_cast<int>(client.bottom)));
    SCROLLINFO info{sizeof(SCROLLINFO), SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL,
        0, std::max(0, documentHeight_ - 1), static_cast<UINT>(client.bottom), scroll_, 0};
    SetScrollInfo(view_, SB_VERT, &info, TRUE);
    positionControls();
    InvalidateRect(view_, nullptr, FALSE);
}

void Window::ensureVisible(const Control& control) {
    if (!control.placed || control.group == Root || layingOut_) return;
    RECT viewport{};
    GetClientRect(view_, &viewport);
    if (control.rect.top < scroll_) scrollTo(control.rect.top);
    else if (control.rect.bottom > scroll_ + viewport.bottom)
        scrollTo(std::max(static_cast<int>(control.rect.top), static_cast<int>(control.rect.bottom - viewport.bottom)));
}

void Window::paintViewport() {
    PAINTSTRUCT paint{};
    const auto dc = BeginPaint(view_, &paint);
    paintCards(dc, paint.rcPaint);
    EndPaint(view_, &paint);
}

void Window::paintCards(HDC dc, const RECT& bounds) {
    FillRect(dc, &bounds, paperBrush_);
    for (RECT rect : cards_) {
        OffsetRect(&rect, 0, -scroll_);
        RECT overlap{};
        if (IntersectRect(&overlap, &rect, &bounds))
            FillRect(dc, &overlap, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
    }
}

void Window::drawChart(const DRAWITEMSTRUCT& draw) const {
    const auto dc = draw.hDC;
    RECT rect = draw.rcItem;
    FillRect(dc, &rect, paperBrush_);
    InflateRect(&rect, -px(12), -px(12));
    const int width = rect.right - rect.left, height = rect.bottom - rect.top;
    if (width <= 0 || height <= 0) return;
    const auto grid = CreatePen(PS_SOLID, 1, border);
    const auto previous = SelectObject(dc, grid);
    for (int i = 0; i < 4; ++i) {
        const int y = rect.top + i * height / 3;
        MoveToEx(dc, rect.left, y, nullptr);
        LineTo(dc, rect.right, y);
    }
    long peak = 90;
    for (const auto& rate : history_) peak = std::max({peak, rate.x, rate.y});
    for (const bool output : {false, true}) {
        const auto pen = CreatePen(PS_SOLID, std::max(1, px(2)), output ? blue : teal);
        SelectObject(dc, pen);
        std::array<POINT, 48> points{};
        for (size_t i = 0; i < points.size(); ++i) {
            const auto rate = history_[(i + nextSample_) % history_.size()];
            points[i] = {rect.left + static_cast<long>(i) * width / static_cast<long>(points.size() - 1),
                rect.bottom - MulDiv(output ? rate.y : rate.x, height, peak)};
        }
        Polyline(dc, points.data(), static_cast<int>(points.size()));
        SelectObject(dc, previous);
        DeleteObject(pen);
    }
    DeleteObject(grid);
}

void Window::compare(bool raw) {
    if (raw == comparison_) return;
    if (raw && !testing_) {
        compareEvent_ = CreateEventW(nullptr, TRUE, TRUE, pico::compareEventName);
        if (!compareEvent_) throw Error{tr(L"Could not start raw comparison.", L"无法启动原始动作对比。")};
    } else if (compareEvent_) {
        CloseHandle(compareEvent_);
        compareEvent_ = nullptr;
    }
    comparison_ = raw;
    describeFilters();
    tell(raw ? tr(L"Raw comparison is on. Restore effects here or close the console to end the comparison.",
                  L"正在对比原始动作。点「恢复处理效果」或关闭控制台即可结束对比。") :
               tr(L"Effects restored.", L"已恢复处理效果。"));
    layout();
}

void Window::adjustSlider(int id, bool commit) {
    if (updating_ || !IsWindowEnabled(item(id))) return;
    auto& value = id == LockSlider ? filters_.footLock : filters_.stability;
    value = static_cast<unsigned>(SendMessageW(item(id), TBM_GETPOS, 0, 0));
    if (comparison_) compare(false);
    const auto name = id == LockSlider ? tr(L"Foot lock   ", L"锁脚强度   ") : tr(L"Smoothing   ", L"平滑强度   ");
    setText(id - 1, name + std::to_wstring(value) + L"%");
    if (commit) {
        KillTimer(hwnd_, 3);
        saveFilters();
    } else {
        // Preview every change while coalescing file writes during a drag.
        if (!liveTrace_.count) {
            demo_ = previewMotion(filters_);
            updatePreview();
        }
        SetTimer(hwnd_, 3, 110, nullptr);
    }
}

void Window::updatePreview() {
    const bool live = liveTrace_.count != 0;
    const auto& preview = live ? liveTrace_ : demo_;
    const auto joint = (selection(TraceJoint) + 1) % 3;
    const bool available = preview.count && (preview[preview.count - 1].valid & (1u << joint));
    setText(PreviewTitle, live ? tr(L"Live comparison", L"实时轨迹对比") : tr(L"Demo · step and drift", L"模拟预览 · 漂移与迈步"));
    if (available) {
        const auto axis = selection(TraceAxis);
        const auto range = [&](bool output) {
            float lo = 1000.f, hi = -1000.f;
            for (size_t i = 0; i < preview.count; ++i) {
                const auto& frame = preview[i];
                if (!(frame.valid & (1u << joint))) continue;
                const auto& pair = frame.points[joint];
                const auto v = output ? pair.output : pair.raw;
                const float component = axis == 1 ? v.y : axis == 2 ? v.z : v.x;
                lo = std::min(lo, component);
                hi = std::max(hi, component);
            }
            return widen(decimal(std::round((hi - lo) * 10000.f) / 10.f));
        };
        setText(PreviewLegend, tr(L"Range  ·  Raw (orange) ", L"位移范围  ·  原始（橙）") + range(false) +
            tr(L" mm    Output (green) ", L" mm    输出（绿）") + range(true) + L" mm");
    } else setText(PreviewLegend, tr(L"Select an active waist or foot tracker.", L"请选择正在追踪的腰部或脚部。"));
    std::wstring lock;
    if (comparison_ || !filters_.footLock) lock = tr(L"Foot lock off", L"锁脚已关闭");
    else if (activeTracking_ && motion_.rate) {
        const auto state = [&](unsigned side) {
            constexpr unsigned left = (1u << pico::BodyMotion::leftFoot) | (1u << pico::BodyMotion::leftAnkle);
            if (!(activeRoles_ & (left << side)))
                return tr(L"inactive", L"未追踪");
            return motion_.locks & (1u << side) ? tr(L"locked", L"已锁定") : tr(L"free", L"自由");
        };
        lock = tr(L"Left: ", L"左脚 ") + std::wstring(state(0)) + tr(L"    Right: ", L"    右脚 ") + state(1);
    } else lock = tr(L"Stand still to engage. Lift or turn to release.", L"站稳后自动锁定，抬脚或转向时松开。");
    setText(LockState, lock);
    std::wstring stats;
    if (motion_.rate && activeTracking_) {
        const auto& n = motion_.sources;
        const auto total = std::max(1u, n[0] + n[1] + n[2] + n[3]);
        const auto percent = [&](unsigned count) {
            return std::to_wstring((100 * count + total / 2) / total) + L"%";
        };
        stats = std::wstring(motion_.timed ? tr(L"Headset clock", L"头显时间戳") : tr(L"Estimated timing", L"估算采样节奏")) +
            tr(L"   ·   Buffer ", L"   ·   缓冲 ") + std::to_wstring(motion_.delay) +
            tr(L" ms   ·   Jitter ", L" ms   ·   到包波动 ") + std::to_wstring(motion_.jitterTenths / 10) + L"." +
            std::to_wstring(motion_.jitterTenths % 10) + L" ms\n" +
            tr(L"Blended ", L"插值 ") + percent(n[1]) + tr(L"   Predicted ", L"   预测 ") + percent(n[2]) +
            tr(L"   Held ", L"   保持 ") + percent(n[3]) + tr(L"   Direct ", L"   直出 ") + percent(n[0]);
        if (!comparison_ && motion_.stride > 1)
            stats += tr(L"\nRepeated input detected. One pose every ", L"\n检测到重复帧，每 ") + std::to_wstring(motion_.stride) +
                     tr(L" packets.", L" 个包更新一次姿态。");
    } else if (activeTracking_ && !motion_.rate) {
        stats = tr(L"Restart SteamVR with the 1.5 driver to see live timing.", L"使用 1.5 驱动并重启 SteamVR 后可查看实时数据。");
    } else {
        stats = tr(L"Simulated 35 Hz input. Adjust the sliders to preview the effect. Live data appears during body tracking.",
                   L"当前为 35 Hz 模拟输入。拖动滑块可预览效果，身体追踪接通后自动换成实时数据。");
    }
    setText(PreviewStats, stats);
    if (IsWindowVisible(item(PreviewGraph))) InvalidateRect(item(PreviewGraph), nullptr, FALSE);
}

void Window::drawPreview(const DRAWITEMSTRUCT& draw) const {
    const auto& trace = liveTrace_.count ? liveTrace_ : demo_;
    const auto joint = (selection(TraceJoint) + 1) % 3;
    const auto axis = selection(TraceAxis);
    const auto component = [&](pico::Vec value) { return axis == 1 ? value.y : axis == 2 ? value.z : value.x; };
    const auto& box = draw.rcItem;
    const int width = box.right - box.left, height = box.bottom - box.top;
    if (width <= 1 || height <= 1) return;
    const auto dc = CreateCompatibleDC(draw.hDC);
    const auto bitmap = CreateCompatibleBitmap(draw.hDC, width, height);
    const auto oldBitmap = SelectObject(dc, bitmap);
    FillRect(dc, &box, paperBrush_);
    float low = 1000, high = -1000;
    for (size_t i = 0; i < trace.count; ++i) {
        const auto& frame = trace[i];
        if (!(frame.valid & (1u << joint))) continue;
        const auto& values = frame.points[joint];
        low = std::min({low, component(values.raw), component(values.output)});
        high = std::max({high, component(values.raw), component(values.output)});
    }
    const int pad = px(10);
    const int left = px(56), right = width - pad;
    if (high >= low && right > left) {
        const auto span = std::max(.005f, high - low);
        const auto base = (high + low - span) * .5f;
        const auto grid = CreatePen(PS_SOLID, 1, border);
        const auto original = SelectObject(dc, grid);
        const auto oldFont = SelectObject(dc, fonts_[static_cast<size_t>(Face::Small)]);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, muted);
        for (int i = 0; i <= 4; ++i) {
            const int y = pad + i * (height - 2*pad) / 4;
            MoveToEx(dc, left, y, nullptr);
            LineTo(dc, right, y);
        }
        const auto range = std::to_wstring(std::lround(span * 1000));
        RECT units{0, 0, left - px(6), height};
        DrawTextW(dc, range.c_str(), -1, &units, DT_SINGLELINE | DT_RIGHT | DT_TOP);
        DrawTextW(dc, L"mm", -1, &units, DT_SINGLELINE | DT_RIGHT | DT_VCENTER);
        DrawTextW(dc, L"0", -1, &units, DT_SINGLELINE | DT_RIGHT | DT_BOTTOM);
        SelectObject(dc, oldFont);
        for (bool output : {false, true}) {
            const auto pen = CreatePen(PS_SOLID, std::max(1, px(output ? 3 : 2)), output ? teal : orange);
            SelectObject(dc, pen);
            bool connected = false;
            for (size_t i = 0; i < trace.count; ++i) {
                const auto& frame = trace[i];
                if (!(frame.valid & (1u << joint))) {
                    connected = false;
                    continue;
                }
                const auto& point = frame.points[joint];
                const float value = component(output ? point.output : point.raw);
                const auto x = right - MulDiv(static_cast<int>(trace.count - 1 - i), right - left,
                                              static_cast<int>(trace.capacity - 1));
                const int y = height - pad - std::lround((value - base) / span * float(height - 2*pad));
                if (connected) LineTo(dc, x, y);
                else MoveToEx(dc, x, y, nullptr);
                connected = true;
            }
            SelectObject(dc, original);
            DeleteObject(pen);
        }
        DeleteObject(grid);
    }
    BitBlt(draw.hDC, box.left, box.top, width, height, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

void Window::switchPage(Page page) {
    page_ = page;
    if (!testing_ && page == Filtering) {
        SetTimer(hwnd_, 4, 50, nullptr);
        if (motion_.publisher) previewLink_.read(liveTrace_);
        updatePreview();
    } else {
        KillTimer(hwnd_, 4);
    }
    scroll_ = 0;
    const auto selectedPage = page == Guide ? Filtering : page;
    for (const auto id : {NavTracking, NavFilter, NavConnection})
        SendMessageW(item(id), BM_SETSTYLE, id == NavTracking + static_cast<int>(selectedPage) ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON, TRUE);
    const auto before = GetFocus();
    layout();
    if (page == Guide) SetFocus(item(CloseGuide));
    else if (before && !IsWindowVisible(before)) SetFocus(item(NavTracking + static_cast<int>(page)));
}

void Window::applyRoles(unsigned mask, bool save) {
    if (save) {
        auto config = store_.connection();
        config.roles = mask;
        store_.saveConnection(config);
    }
    for (int i = 0; i < static_cast<int>(roleNames.size()); ++i) checked(RoleBase + i, (mask & (1u << i)) != 0);
    if (save) tell(tr(L"Enabled ", L"已启用 ") + std::to_wstring(std::popcount(mask)) + tr(L" body tracking points.", L" 个身体追踪点。"));
}

void Window::loadFilters(const FilterSettings& value) {
    updating_ = true;
    filters_ = value;
    selected(Position, static_cast<int>(value.position));
    selected(Rotation, static_cast<int>(value.rotation));
    selected(Temporal, static_cast<int>(value.resample));
    const auto rate = std::ranges::find(pico::outputRates, value.outputHz);
    selected(Rate, static_cast<int>(rate - std::begin(pico::outputRates)));
    SendMessageW(item(StabilitySlider), TBM_SETPOS, TRUE, value.stability);
    SendMessageW(item(LockSlider), TBM_SETPOS, TRUE, value.footLock);
    selected(WindowSize, static_cast<int>((value.window - 3) / 2));
    checked(Spikes, value.rejectSpikes);
    for (const auto& number : numbers) {
        const auto text = number.real ? widen(decimal(value.*number.real)) : std::to_wstring(value.*number.whole);
        setText(number.id, text);
    }
    describeFilters();
    updating_ = false;
}

void Window::describeFilters() {
    const auto match = std::ranges::find(profiles, filters_, &FilterPreset::settings);
    selected(Profile, static_cast<int>(match - std::begin(profiles)));
    const auto p = filters_.position, r = filters_.rotation;
    const auto withWindow = [](FilterKind kind) {
        return kind >= FilterKind::Average && kind <= FilterKind::Savitzky;
    };
    const auto strength = [](FilterKind kind) {
        return kind == FilterKind::Ema || kind == FilterKind::OneEuro || kind == FilterKind::Butterworth ||
               kind == FilterKind::AlphaBeta || kind == FilterKind::Kalman || kind == FilterKind::Spring;
    };
    enabled(WindowSize, withWindow(p) || withWindow(r));
    const bool smart = filters_.resample == Resample::Smart;
    const bool adaptive = p == FilterKind::Adaptive || r == FilterKind::Adaptive;
    enabled(StabilitySlider, adaptive);
    setText(StabilityLabel, adaptive ?
        tr(L"Smoothing   ", L"平滑强度   ") + std::to_wstring(filters_.stability) + L"%" :
        tr(L"Smoothing · choose an adaptive filter", L"平滑强度 · 选择动静自适应后可调"));
    setText(LockLabel, tr(L"Foot lock   ", L"锁脚强度   ") + std::to_wstring(filters_.footLock) + L"%");
    setText(PresetDetail, presetHint(filters_));
    setText(ToggleAdvanced, advanced_ ? tr(L"Hide advanced", L"收起高级设置") : tr(L"Advanced settings", L"高级设置"));
    setText(CompareRaw, comparison_ ? tr(L"Restore effects", L"恢复处理效果") : tr(L"Compare raw", L"对比原始动作"));
    enabled(CompareRaw, comparison_ || !(filters_ == profiles[offIndex].settings));
    setText(BufferLabel, smart ? tr(L"Max buffer (ms)", L"最大缓冲 ms") : tr(L"Buffer (ms)", L"缓冲 ms"));
    setText(PredictionLabel, tr(L"Max prediction (ms)", L"预测上限 ms"));
    const bool adjustable[] = {smart || filters_.resample == Resample::Interpolate || filters_.resample == Resample::Cubic,
                              smart || filters_.resample == Resample::Predict,
                              strength(p), strength(r), p == FilterKind::OneEuro, r == FilterKind::OneEuro};
    for (int i = 0; i < static_cast<int>(std::size(numbers)); ++i) {
        enabled(numbers[i].id, adjustable[i]);
        enabled(SpinBase + i, adjustable[i]);
    }
    const auto describe = [](FilterKind method) {
        const auto& text = methods[static_cast<int>(method)];
        return std::wstring(text.title.get()) + L"\n" + text.detail.get();
    };
    setText(FilterDetail, p == r ? describe(p) : tr(L"Position · ", L"位置 · ") + describe(p) + tr(L"\n\nRotation · ", L"\n\n旋转 · ") + describe(r));
    const auto& timing = temporalChoices[static_cast<int>(filters_.resample)];
    std::wstring detail = timing.detail.get();
    if (filters_.resample == Resample::Interpolate)
        detail = tr(L"Buffer: ", L"缓冲 ") + std::to_wstring(filters_.bufferMs) + tr(L" ms. ", L" ms。 ") + detail;
    if (filters_.resample == Resample::Predict)
        detail = tr(L"Prediction limit: ", L"预测上限 ") + std::to_wstring(filters_.predictionMs) + tr(L" ms. ", L" ms。 ") + detail;
    setText(TemporalDetail, detail);
    demo_ = previewMotion(comparison_ ? pico::rawTracking : filters_);
    updatePreview();
}

void Window::saveFilters() {
    if (filters_ == savedFilters_) return;
    if (comparison_) compare(false);
    try {
        store_.saveFilters(filters_);
    } catch (...) {
        loadFilters(savedFilters_);
        layout();
        throw;
    }
    savedFilters_ = filters_;
    describeFilters();
    setText(Notice, tr(L"Saved. The driver picks up changes automatically.", L"已保存，驱动会自动应用。"));
    layout();
}

float Window::numericValue(const Numeric& field) const {
    return field.real ? filters_.*field.real : static_cast<float>(filters_.*field.whole);
}

bool Window::commitNumber(int id) {
    const auto found = std::find_if(std::begin(numbers), std::end(numbers), [id](const Numeric& n) { return n.id == id; });
    if (found == std::end(numbers) || !IsWindowEnabled(item(id))) return false;
    const auto& field = *found;
    const auto original = numericValue(field);
    const auto input = text(item(id));
    const auto value = parseNumber<float>(input);
    const auto canonical = [&](float v) { return field.real ? widen(decimal(v)) : std::to_wstring(static_cast<unsigned>(v)); };
    if (!value || *value < field.minimum || *value > field.maximum || (field.whole && std::trunc(*value) != *value)) {
        setText(id, canonical(original));
        tell(tr(L"Enter a value from ", L"请输入 ") + canonical(field.minimum) + tr(L" to ", L" 到 ") + canonical(field.maximum) +
             (field.whole ? tr(L" (whole numbers only).", L" 之间的整数。") : tr(L".", L" 之间的数值。")));
        return true;
    }
    setText(id, canonical(*value));
    if (field.real) filters_.*field.real = *value;
    else filters_.*field.whole = static_cast<unsigned>(*value);
    saveFilters();
    return true;
}

bool Window::spin(int id, const NMUPDOWN& change) {
    if (id < SpinBase || id >= SpinBase + static_cast<int>(std::size(numbers))) return false;
    const auto& field = numbers[id - SpinBase];
    const auto input = parseNumber<float>(text(item(field.id)));
    const float start = input.value_or(numericValue(field));
    const float stepped = std::round((start / field.step + change.iDelta)) * field.step;
    float value = std::clamp(stepped, field.minimum, field.maximum);
    if (field.real) value = std::round(value * 10) / 10;
    setText(field.id, widen(decimal(value)));
    commitNumber(field.id);
    return true;
}

void Window::changeFilter(int id) {
    if (selection(id) == CB_ERR && id != Spikes) return;
    if (id == TraceJoint || id == TraceAxis) {
        updatePreview();
        layout();
        return;
    }
    if (id == Profile) {
        const auto choice = selection(id);
        if (choice < 0) return;
        if (choice < static_cast<int>(std::size(profiles))) {
            compare(false);
            loadFilters(profiles[choice].settings);
            saveFilters();
        } else {
            advanced_ = true;
            setText(ToggleAdvanced, tr(L"Hide advanced", L"收起高级设置"));
            layout();
            scrollTo(controls_.at(FilterTitle).rect.top - px(8));
        }
        return;
    }
    const auto rate = selection(Rate);
    if (rate < 0 || rate >= static_cast<int>(std::size(pico::outputRates))) return;
    compare(false);
    filters_.outputHz = pico::outputRates[rate];
    filters_.position = static_cast<FilterKind>(selection(Position));
    filters_.rotation = static_cast<FilterKind>(selection(Rotation));
    filters_.resample = static_cast<Resample>(selection(Temporal));
    filters_.window = 3 + 2 * selection(WindowSize);
    filters_.rejectSpikes = checked(Spikes);
    if ((filters_.position == FilterKind::Savitzky || filters_.rotation == FilterKind::Savitzky) && filters_.window < 5) {
        filters_.window = 5;
        selected(WindowSize, 1);
    }
    saveFilters();
}

void Window::updateStatus() {
    if (IsIconic(hwnd_)) return;
    try {
        showStatus(store_.status());
    } catch (const Error&) {
        showStatus({});
    }
}

void Window::pollDiscovery() {
    if (discoveryWinsock_) discovery_.poll();
}

void Window::showStatus(const Status& status) {
    if (motion_.publisher != status.motion.publisher) liveTrace_.clear();
    motion_ = status.motion;
    activeRoles_ = status.roles;
    if (!testing_) {
        if (status.state == "tracking" && previewLink_.open(motion_.publisher)) {
            if (page_ == Filtering) previewLink_.read(liveTrace_);
        } else {
            previewLink_.close();
            liveTrace_.clear();
        }
    }
    const bool previousAccent = activeTracking_;
    activeTracking_ = status.state == "tracking" || status.state == "objects";
    bool changed = setText(SummaryValue, heading(status));
    const std::wstring metrics[] = {
        status.filterDriver ? std::to_wstring(status.input) : L"—",
        status.filterDriver ? std::to_wstring(status.output) : L"—",
        status.state == "offline" ? L"—" : std::to_wstring(std::popcount(status.roles) + status.objects),
    };
    for (int i = 0; i < static_cast<int>(std::size(metrics)); ++i) {
        const auto item = this->item(SummaryValue + 1 + i);
        const auto oldText = text(item);
        if (oldText != metrics[i]) {
            SetWindowTextW(item, metrics[i].c_str());
            changed |= oldText.size() != metrics[i].size();
        }
    }
    changed |= setText(TrackingDetail, trackingSummary(status)) && page_ == Tracking;
    if (page_ == Filtering || testing_) {
        updatePreview();
        changed = true;
    }
    const wchar_t* discoveryStatus;
    if (status.discovery == Status::Discovery::Ready)
        discoveryStatus = tr(L"Discoverable on the local network", L"局域网可发现");
    else if (discovery_.active())
        discoveryStatus = tr(L"Discoverable now. Waiting for the SteamVR driver.", L"可发现，等待 SteamVR 驱动。");
    else
        discoveryStatus = tr(L"LAN discovery unavailable. Check the local network and other running bridge instances.",
                             L"局域网发现不可用。请检查网络以及是否打开了其他桥接程序。");
    changed |= setText(DiscoveryState, discoveryStatus) && page_ == Connection;
    if (changed) layout();
    if (previousAccent != activeTracking_) InvalidateRect(item(SummaryValue), nullptr, TRUE);
    const POINT sample{std::max(0, status.input), std::max(0, status.output)};
    const bool redraw = page_ == Tracking && std::ranges::any_of(history_, [sample](const POINT& old) {
        return sample.x != old.x || sample.y != old.y;
    });
    history_[nextSample_] = sample;
    nextSample_ = (nextSample_ + 1) % history_.size();
    if (redraw && IsWindowVisible(item(Chart))) InvalidateRect(item(Chart), nullptr, FALSE);
}

void Window::tell(const std::wstring& message) {
    if (setText(Notice, message)) layout();
}

void Window::startRegistration(bool remove) {
    if (registration_.valid()) return;
    registration_ = std::async(std::launch::async, [store = store_, remove]() -> std::wstring {
        try {
            store.registerDriver(remove);
            return remove ? tr(L"Driver removed. Restart SteamVR.", L"驱动已移除。请重启 SteamVR。") : tr(L"Driver registered. Restart SteamVR.", L"驱动已注册。请重启 SteamVR。");
        } catch (const Error& error) {
            return error.message;
        } catch (...) {
            return tr(L"Could not update the SteamVR driver registration. Try again.", L"无法更新 SteamVR 驱动注册，请重试。");
        }
    });
    enabled(Register, false);
    enabled(Remove, false);
    tell(remove ? tr(L"Removing driver…", L"正在移除驱动…") : tr(L"Registering driver…", L"正在注册驱动…"));
}

void Window::checkRegistration() {
    using namespace std::chrono_literals;
    if (!registration_.valid() || registration_.wait_for(0s) != std::future_status::ready) return;
    const auto result = registration_.get();
    if (closeAfterRegistration_) {
        DestroyWindow(hwnd_);
        return;
    }
    enabled(Register, true);
    enabled(Remove, true);
    tell(result);
}

void Window::runAction(const std::function<void()>& command) {
    try { command(); }
    catch (const Error& error) { tell(error.message); }
    catch (const std::exception&) { tell(tr(L"The operation failed. Check that the console can read and write local settings.", L"操作失败。请确认控制台可以读取和写入本地设置。")); }
}

void Window::dispatch(int id, int event) {
    if (!built_ || updating_ || closing_) return;
    if (event == EN_KILLFOCUS) {
        runAction([&] { commitNumber(id); });
        return;
    }
    if (isCombo(id) && event == CBN_SELCHANGE) {
        runAction([&] { changeFilter(id); });
        return;
    }
    if (event != BN_CLICKED) return;
    runAction([&] {
        if (id >= NavTracking && id <= NavConnection) return switchPage(static_cast<Page>(id - NavTracking));
        if (id >= RolePresetBase && id < RolePresetBase + static_cast<int>(std::size(rolePresets)))
            return applyRoles(rolePresets[id - RolePresetBase].mask, true);
        if (id >= RoleBase && id < RoleBase + static_cast<int>(roleNames.size())) {
            const auto original = store_.connection().roles;
            unsigned mask = 0;
            for (int i = 0; i < static_cast<int>(roleNames.size()); ++i) if (checked(RoleBase + i)) mask |= 1u << i;
            try { applyRoles(mask, true); } catch (...) { applyRoles(original, false); throw; }
            return;
        }
        switch (id) {
        case CompareRaw: compare(!comparison_); break;
        case ToggleAdvanced:
            advanced_ = !advanced_;
            describeFilters();
            layout();
            scrollTo(controls_.at(advanced_ ? FilterTitle : EffectHeading).rect.top - px(8));
            break;
        case Spikes: changeFilter(id); break;
        case OpenGuide: switchPage(Guide); break;
        case CloseGuide: switchPage(Filtering); SetFocus(item(OpenGuide)); break;
        case Recenter: {
            auto config = store_.connection();
            ++config.revision;
            store_.saveConnection(config);
            tell(tr(L"Realignment requested. Wear the headset, face forward, and stay still for about two seconds.", L"已请求重新对齐。戴好头显，面朝前静止约两秒。"));
            break;
        }
        case Register: startRegistration(false); break;
        case Remove: startRegistration(true); break;
        default: break;
        }
    });
}

LRESULT CALLBACK Window::route(HWND window, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_NCCREATE) {
        const auto create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    const auto self = reinterpret_cast<Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->handle(window, msg, wparam, lparam) : DefWindowProcW(window, msg, wparam, lparam);
}

LRESULT CALLBACK Window::routeViewport(HWND window, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_NCCREATE) {
        const auto create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    const auto self = reinterpret_cast<Window*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self && self->view_ == window) return self->viewportMessage(msg, wparam, lparam);
    return DefWindowProcW(window, msg, wparam, lparam);
}

LRESULT CALLBACK Window::inputProc(HWND window, UINT msg, WPARAM wparam, LPARAM lparam,
                                  UINT_PTR id, DWORD_PTR data) {
    auto& app = *reinterpret_cast<Window*>(data);
    const int controlId = static_cast<int>(id);
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(window, inputProc, id);
    if (msg == WM_SETFOCUS && app.built_) app.ensureVisible(app.controls_.at(controlId));
    if (msg == WM_MOUSEWHEEL && (!isCombo(controlId) || !SendMessageW(window, CB_GETDROPPEDSTATE, 0, 0))) {
        return SendMessageW(app.view_, msg, wparam, lparam);
    }
    const bool editEnter = std::ranges::any_of(numbers, [controlId](const Numeric& number) { return controlId == number.id; });
    if (editEnter && msg == WM_GETDLGCODE && lparam &&
        reinterpret_cast<MSG*>(lparam)->wParam == VK_RETURN)
        return DefSubclassProc(window, msg, wparam, lparam) | DLGC_WANTMESSAGE;
    if (editEnter && msg == WM_KEYDOWN && wparam == VK_RETURN) {
        app.runAction([&] { app.commitNumber(controlId); });
        return 0;
    }
    if (editEnter && msg == WM_CHAR && wparam == L'\r') return 0;
    return DefSubclassProc(window, msg, wparam, lparam);
}

LRESULT Window::handle(HWND window, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
    case WM_SIZE:
        layout();
        return 0;
    case WM_GETMINMAXINFO: {
        const auto info = reinterpret_cast<MINMAXINFO*>(lparam);
        const UINT dpi = GetDpiForWindow(window);
        RECT minimum{0, 0, MulDiv(500, dpi ? dpi : 96, 96), MulDiv(375, dpi ? dpi : 96, 96)};
        AdjustWindowRectExForDpi(&minimum, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, GetMenu(window) != nullptr,
            WS_EX_CONTROLPARENT, dpi ? dpi : 96);
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) {
            info->ptMinTrackSize.x = std::min(minimum.right - minimum.left, monitor.rcWork.right - monitor.rcWork.left);
            info->ptMinTrackSize.y = std::min(minimum.bottom - minimum.top, monitor.rcWork.bottom - monitor.rcWork.top);
        }
        return 0;
    }
    case WM_DPICHANGED: {
        const UINT next = LOWORD(wparam);
        if (!next || !built_) return 0;
        scroll_ = MulDiv(scroll_, next, dpi_);
        dpi_ = next;
        setFonts();
        const auto rect = reinterpret_cast<const RECT*>(lparam);
        SetWindowPos(hwnd_, nullptr, rect->left, rect->top, rect->right - rect->left, rect->bottom - rect->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        layout();
        return 0;
    }
    case WM_CTLCOLORSTATIC:
        SetTextColor(reinterpret_cast<HDC>(wparam), muted);
        SetBkColor(reinterpret_cast<HDC>(wparam), paper);
        if (GetDlgCtrlID(reinterpret_cast<HWND>(lparam)) == Title) SetTextColor(reinterpret_cast<HDC>(wparam), ink);
        return reinterpret_cast<LRESULT>(paperBrush_);
    case WM_COMMAND:
        if (lparam) dispatch(LOWORD(wparam), HIWORD(wparam));
        else if (const auto id = LOWORD(wparam); id >= LanguageSystem && id <= LanguageChinese)
            runAction([&] { changeLanguage(static_cast<Language>(id - LanguageSystem)); });
        return 0;
    case WM_MOUSEWHEEL:
        if (view_) return SendMessageW(view_, msg, wparam, lparam);
        break;
    case WM_TIMER:
        if (wparam == 2) { pollDiscovery(); return 0; }
        if (wparam == 4) {
            if (!IsIconic(window) && page_ == Filtering && previewLink_.read(liveTrace_))
                InvalidateRect(item(PreviewGraph), nullptr, FALSE);
            return 0;
        }
        if (wparam == 3) {
            KillTimer(hwnd_, 3);
            runAction([&] { saveFilters(); });
            return 0;
        }
        if (discoveryWinsock_ && !discovery_.active())
            discovery_.open(discoveryPosePort_, pico::discovery::Availability::Standby);
        checkRegistration();
        if (IsWindow(window)) updateStatus();
        return 0;
    case WM_CLOSE:
        if (registration_.valid()) {
            closeAfterRegistration_ = true;
            tell(tr(L"This window will close when the SteamVR driver operation finishes.", L"SteamVR 驱动操作完成后将关闭窗口。"));
            return 0;
        }
        if (const auto focus = GetFocus(); focus && IsChild(hwnd_, focus))
            runAction([&] { commitNumber(GetDlgCtrlID(focus)); });
        if (!(filters_ == savedFilters_)) runAction([&] { saveFilters(); });
        closing_ = true;
        DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        KillTimer(window, 4);
        KillTimer(window, 3);
        KillTimer(window, 2);
        discovery_.close();
        KillTimer(window, 1);
        PostQuitMessage(0);
        return 0;
    default: break;
    }
    return DefWindowProcW(window, msg, wparam, lparam);
}

LRESULT Window::viewportMessage(UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
    case WM_PAINT: paintViewport(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEWHEEL: {
        UINT lines = 3;
        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
        RECT rect{};
        GetClientRect(view_, &rect);
        wheelDelta_ += GET_WHEEL_DELTA_WPARAM(wparam);
        const int ticks = wheelDelta_ / WHEEL_DELTA;
        wheelDelta_ %= WHEEL_DELTA;
        const int distance = lines == WHEEL_PAGESCROLL ? rect.bottom : px(18) * static_cast<int>(lines);
        if (ticks) scrollTo(scroll_ - ticks * distance);
        return 0;
    }
    case WM_HSCROLL: {
        if (!lparam) break;
        const auto id = GetDlgCtrlID(reinterpret_cast<HWND>(lparam));
        if (id != LockSlider && id != StabilitySlider) break;
        runAction([&] { adjustSlider(id, LOWORD(wparam) != TB_THUMBTRACK); });
        return 0;
    }
    case WM_VSCROLL: {
        if (lparam) return 0;
        SCROLLINFO scroll{sizeof(SCROLLINFO), SIF_ALL};
        GetScrollInfo(view_, SB_VERT, &scroll);
        int next = scroll_;
        switch (LOWORD(wparam)) {
        case SB_LINEUP: next -= px(22); break;
        case SB_LINEDOWN: next += px(22); break;
        case SB_PAGEUP: next -= scroll.nPage; break;
        case SB_PAGEDOWN: next += scroll.nPage; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: next = scroll.nTrackPos; break;
        case SB_TOP: next = 0; break;
        case SB_BOTTOM: next = documentHeight_; break;
        default: return 0;
        }
        scrollTo(next);
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        const int id = GetDlgCtrlID(reinterpret_cast<HWND>(lparam));
        const auto entry = controls_.find(id);
        if (entry == controls_.end()) break;
        const auto tone = entry->second.tone;
        const auto dc = reinterpret_cast<HDC>(wparam);
        SetTextColor(dc, id == SummaryValue && activeTracking_ ? teal : tone == Tone::Secondary ? muted : ink);
        SetBkColor(dc, white);
        return reinterpret_cast<LRESULT>(GetStockObject(WHITE_BRUSH));
    }
    case WM_COMMAND:
        if (lparam) dispatch(LOWORD(wparam), HIWORD(wparam));
        return 0;
    case WM_NOTIFY: {
        const auto header = reinterpret_cast<const NMHDR*>(lparam);
        if (header->code == UDN_DELTAPOS) {
            if (!updating_ && !closing_)
                runAction([&] { spin(static_cast<int>(header->idFrom), *reinterpret_cast<const NMUPDOWN*>(lparam)); });
            return TRUE;
        }
        break;
    }
    case WM_DRAWITEM:
        if (wparam == PreviewGraph) {
            drawPreview(*reinterpret_cast<const DRAWITEMSTRUCT*>(lparam));
            return TRUE;
        }
        if (wparam == Chart) {
            drawChart(*reinterpret_cast<const DRAWITEMSTRUCT*>(lparam));
            return TRUE;
        }
        break;
    default: break;
    }
    return DefWindowProcW(view_, msg, wparam, lparam);
}

void Window::capture(const fs::path& file) {
    RECT rect{};
    GetClientRect(hwnd_, &rect);
    const int width = rect.right - rect.left, height = rect.bottom - rect.top;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    info.bmiHeader.biSizeImage = width * height * 4;
    void* pixels = nullptr;
    const auto dc = CreateCompatibleDC(nullptr);
    const auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!bitmap) { DeleteDC(dc); throw Error{tr(L"Could not create the layout test screenshot.", L"无法创建布局验证截图。")}; }
    const auto old = SelectObject(dc, bitmap);
    // Off-screen windows can have stale, clipped DWM surfaces after a DPI
    // change. Ask the actual Win32 controls to draw into a client-sized DIB.
    FillRect(dc, &rect, paperBrush_);
    RECT viewport{};
    GetClientRect(view_, &viewport);
    MapWindowPoints(view_, hwnd_, reinterpret_cast<POINT*>(&viewport), 2);
    const auto saved = SaveDC(dc);
    SetViewportOrgEx(dc, viewport.left, viewport.top, nullptr);
    RECT bounds{};
    GetClientRect(view_, &bounds);
    paintCards(dc, bounds);
    RestoreDC(dc, saved);
    for (const auto& [id, control] : controls_) {
        if (!control.shown) continue;
        RECT box{};
        GetWindowRect(control.hwnd, &box);
        MapWindowPoints(HWND_DESKTOP, hwnd_, reinterpret_cast<POINT*>(&box), 2);
        const auto state = SaveDC(dc);
        if (control.group != Root)
            IntersectClipRect(dc, viewport.left, viewport.top, viewport.right, viewport.bottom);
        IntersectClipRect(dc, box.left, box.top, box.right, box.bottom);
        SetViewportOrgEx(dc, box.left, box.top, nullptr);
        SendMessageW(control.hwnd, WM_PRINT, reinterpret_cast<WPARAM>(dc),
                     PRF_CLIENT | PRF_ERASEBKGND | PRF_NONCLIENT | PRF_CHILDREN);
        RestoreDC(dc, state);
    }
    GdiFlush();
    std::ofstream output(file, std::ios::binary);
    BITMAPFILEHEADER header{};
    header.bfType = 0x4d42;
    header.bfOffBits = sizeof(header) + sizeof(info.bmiHeader);
    header.bfSize = header.bfOffBits + info.bmiHeader.biSizeImage;
    output.write(reinterpret_cast<const char*>(&header), sizeof(header));
    output.write(reinterpret_cast<const char*>(&info.bmiHeader), sizeof(info.bmiHeader));
    output.write(static_cast<const char*>(pixels), info.bmiHeader.biSizeImage);
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    if (!output) throw Error{tr(L"Could not save the layout test screenshot.", L"无法保存布局验证截图。")};
}

void Window::verify(const fs::path& output) {
    const auto require = [](bool condition, const std::wstring& message) {
        if (!condition) throw Error{message};
    };
    const auto initial = store_.connection();
    require(initial.roles == 31 && initial.port == 49601 && initial.revision == 6,
            L"Legacy port, roles, or alignment revision did not migrate.");
    dispatch(RolePresetBase + 4, BN_CLICKED);
    require(store_.connection().roles == pico::roleMask && checked(RoleBase + 13), L"Role preset did not round-trip.");
    checked(RoleBase + 13, false);
    dispatch(RoleBase + 13, BN_CLICKED);
    require(store_.connection().roles == (pico::roleMask ^ (1u << 13)), L"Individual role did not round-trip.");
    dispatch(Recenter, BN_CLICKED);
    require(store_.connection().revision == initial.revision + 1, L"Alignment revision did not save.");
    switchPage(Filtering);
    require(SendMessageW(item(Profile), CB_GETCOUNT, 0, 0) == static_cast<LRESULT>(std::size(profiles) + 1),
            L"Preset menu is incomplete.");
    for (int i = 0; i < static_cast<int>(std::size(profiles)); ++i) {
        selected(Profile, i);
        dispatch(Profile, CBN_SELCHANGE);
        const auto persisted = store_.filters();
        require(persisted == profiles[i].settings, L"Preset did not save: " + std::wstring(profiles[i].name.get()));
        loadFilters(persisted);
        require(selection(Profile) == i && choiceText(item(Profile), i) == profiles[i].name.get(),
                L"Preset did not reload into the menu.");
    }
    const auto off = store_.filters();
    require(choiceText(item(Profile), selection(Profile)) == tr(L"Off", L"关闭") &&
            off.position == FilterKind::Raw && off.rotation == FilterKind::Raw &&
            off.resample == Resample::Direct && !off.rejectSpikes &&
            !IsWindowEnabled(item(Buffer)) && !IsWindowEnabled(item(Prediction)),
            L"Off preset did not bypass pose processing.");
    selected(Profile, 0);
    dispatch(Profile, CBN_SELCHANGE);
    require(IsWindowEnabled(item(LockSlider)) && IsWindowEnabled(item(StabilitySlider)) &&
            filters_ == pico::everyday, L"Everyday settings are unavailable.");
    SendMessageW(item(LockSlider), TBM_SETPOS, TRUE, 100);
    SendMessageW(view_, WM_HSCROLL, TB_ENDTRACK, reinterpret_cast<LPARAM>(item(LockSlider)));
    require(store_.filters().footLock == 100 && filters_.stability == 55, L"Foot lock did not save separately.");
    SendMessageW(item(StabilitySlider), TBM_SETPOS, TRUE, 25);
    SendMessageW(view_, WM_HSCROLL, TB_ENDTRACK, reinterpret_cast<LPARAM>(item(StabilitySlider)));
    require(store_.filters().stability == 25 && filters_.footLock == 100, L"Stability slider changed foot lock.");
    const auto before = store_.filters();
    dispatch(CompareRaw, BN_CLICKED);
    require(comparison_ && store_.filters() == before, L"Comparison overwrote the saved profile.");
    dispatch(CompareRaw, BN_CLICKED);
    require(!comparison_ && filters_ == before, L"Raw comparison did not restore the profile.");
    dispatch(ToggleAdvanced, BN_CLICKED);
    require(advanced_ && controls_.at(Temporal).placed, L"Cannot reach advanced controls.");
    selected(Profile, 3);
    dispatch(Profile, CBN_SELCHANGE);
    setText(Buffer, L"36");
    dispatch(Buffer, EN_KILLFOCUS);
    require(store_.filters().bufferMs == 36 && selection(Profile) == static_cast<int>(std::size(profiles)),
            L"Custom buffer edit was not saved.");
    setText(Buffer, L"36.5");
    dispatch(Buffer, EN_KILLFOCUS);
    require(text(item(Buffer)) == L"36" && store_.filters().bufferMs == 36, L"Numeric edit accepted a fractional buffer.");
    NMUPDOWN up{{item(SpinBase), SpinBase, UDN_DELTAPOS}, 500, 1};
    SendMessageW(view_, WM_NOTIFY, SpinBase, reinterpret_cast<LPARAM>(&up));
    require(store_.filters().bufferMs == 37, L"Up-down edit was not saved.");
    selected(Position, 7);
    dispatch(Position, CBN_SELCHANGE);
    require(store_.filters().window == 5 && store_.filters().position == FilterKind::Savitzky,
            L"Savitzky-Golay did not select a valid window.");
    selected(Rotation, 9);
    dispatch(Rotation, CBN_SELCHANGE);
    switchPage(Connection);
    require(!text(item(ComputerName)).empty() && store_.connection().port == initial.port &&
            std::ranges::none_of(controls_, [](const auto& entry) {
                return entry.second.group == Connection && entry.second.hwnd &&
                    (GetWindowLongPtrW(entry.second.hwnd, GWL_EXSTYLE) & WS_EX_CLIENTEDGE);
            }), L"Connection settings should be discovered without editable address fields.");
    pico::ConnectionSettings legacy;
    pico::Key legacyKey{};
    require(pico::readConnectionSettings(store_.root / pico::legacySettingsFile, legacy, &legacyKey) &&
            legacy.port == initial.port && legacy.roles == initial.roles && legacy.revision == initial.revision,
            L"Legacy recovery settings changed.");
    auto status = Status{"xr_error", pico::roleMask, -123456, -1, 4, 240, 120, true, true, Status::Discovery::Ready};
    unsigned layouts = 0;
    const auto checkLayout = [&](UINT dpi, int wide, int tall) {
        scroll_ = 0;
        dpi_ = dpi;
        setFonts();
        RECT frame{0, 0, px(wide), px(tall)};
        AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, TRUE,
                                 WS_EX_CONTROLPARENT, GetDpiForWindow(hwnd_));
        SetWindowPos(hwnd_, nullptr, 0, 0, frame.right - frame.left, frame.bottom - frame.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        for (const auto page : {Tracking, Filtering, Filtering, Connection, Guide}) {
            ++layouts;
            if (page == Filtering) {
                advanced_ = !advanced_;
                describeFilters();
            }
            switchPage(page);
            scrollTo(0);
            RECT viewport{}, root{};
            GetClientRect(view_, &viewport);
            GetClientRect(hwnd_, &root);
            measure_ = GetDC(hwnd_);
            for (const auto& [id, control] : controls_) {
                const auto note = std::to_wstring(dpi) + L" DPI, width " + std::to_wstring(wide) + L", control " +
                    std::to_wstring(id) + L" " + text(control.hwnd);
                const bool advancedControl = id == FilterTitle || (id >= PositionLabel && id <= TemporalDetail) ||
                    (id >= PosHzLabel && id <= Prediction) || (id >= SpinBase && id < GuideTitle) ||
                    id == RateLabel || id == Rate;
                const bool expected = (control.group == page && (!advancedControl || advanced_)) ||
                                      control.group == Summary || control.group == Root;
                if (!control.placed) {
                    require((!expected || id == Notice) && !IsWindowVisible(control.hwnd), L"Hidden control: " + note);
                    continue;
                }
                require(expected && IsWindowVisible(control.hwnd), L"Unexpected control: " + note);
                const auto& rect = control.rect;
                for (const auto& [otherId, other] : controls_) {
                    if (otherId >= id || !other.placed || (other.group == Root) != (control.group == Root)) continue;
                    RECT overlap{};
                    require(!IntersectRect(&overlap, &rect, &other.rect),
                            L"Control overlaps " + std::to_wstring(otherId) + L": " + note);
                }
                const auto& container = control.group == Root ? root : viewport;
                require(rect.left >= 0 && rect.right <= container.right && rect.top >= 0 &&
                    rect.bottom <= (control.group == Root ? root.bottom : documentHeight_), L"Bounds: " + note);
                wchar_t kind[24]{};
                GetClassNameW(control.hwnd, kind, static_cast<int>(std::size(kind)));
                const auto width = rect.right - rect.left, height = rect.bottom - rect.top;
                if (std::wstring_view(kind) == WC_STATICW && id != Chart && id != PreviewGraph)
                    require(height >= labelHeight(id, width), L"Clipped label: " + note);
                if (std::wstring_view(kind) == WC_BUTTONW) {
                    const bool check = (GetWindowLongPtrW(control.hwnd, GWL_STYLE) & BS_TYPEMASK) == BS_AUTOCHECKBOX;
                    require(width >= textWidth(id, text(item(id))) + px(check ? 23 : 14) &&
                        height >= lineHeight(control.face) + px(4), L"Clipped button: " + note);
                }
                if (isCombo(id)) {
                    COMBOBOXINFO info{sizeof(COMBOBOXINFO)};
                    GetComboBoxInfo(control.hwnd, &info);
                    const auto count = SendMessageW(control.hwnd, CB_GETCOUNT, 0, 0);
                    for (int i = 0; i < count; ++i)
                        require(info.rcItem.right - info.rcItem.left >= textWidth(id, choiceText(control.hwnd, i)) + px(4),
                                L"Clipped selection: " + note);
                    require(info.rcItem.bottom - info.rcItem.top >= lineHeight(control.face),
                            L"Clipped selected row: " + note);
                }
                if ((GetWindowLongPtrW(control.hwnd, GWL_STYLE) & WS_TABSTOP) && control.group != Root) {
                    ensureVisible(control);
                    RECT actual{};
                    GetWindowRect(control.hwnd, &actual);
                    MapWindowPoints(HWND_DESKTOP, view_, reinterpret_cast<POINT*>(&actual), 2);
                    require(actual.left >= 0 && actual.right <= viewport.right && actual.top >= 0 &&
                        actual.bottom <= viewport.bottom, L"Control could not be reached: " + note);
                }
            }
            ReleaseDC(hwnd_, measure_);
            measure_ = nullptr;
            if (documentHeight_ > viewport.bottom) {
                scrollTo(documentHeight_);
                require(scroll_ > 0 && scroll_ + viewport.bottom == documentHeight_, L"Document end not reachable.");
            }
        }
    };
    const auto nativeDpi = dpi_;
    const auto currentFilters = filters_;
    for (const auto language : {Language::English, Language::Chinese}) {
        SendMessageW(hwnd_, WM_COMMAND, LanguageSystem + static_cast<int>(language), 0);
        const bool chinese = language == Language::Chinese;
        require(parseLanguage(store_.language()) == language &&
                text(item(NavFilter)) == (chinese ? L"滤波与插帧" : L"Filters") &&
                choiceText(item(Profile), 0) == (chinese ? L"日常 · 智能跟随" : L"Everyday · Auto"),
                L"Language choice did not update the menu and controls.");
        require(store_.connection().port == initial.port && filters_ == currentFilters && selection(Position) == 7,
                L"Changing language modified the user's controls or filters.");
        showStatus(status);
        require(text(item(SummaryValue)) == (chinese ? L"OpenXR 错误" : L"OpenXR error"),
                L"Driver status was not localized.");
        require(text(item(DiscoveryState)) == (chinese ? L"局域网可发现" : L"Discoverable on the local network"),
                L"LAN discovery status was not localized.");
        tell(tr(L"Find your computer on the headset to start forwarding. "
                L"Assign game roles in SteamVR's Manage Trackers settings.",
                L"在头显上发现并连接电脑后开始转发。"
                L"在 SteamVR 的「管理追踪器」里分配游戏角色。"));
        auto live = status;
        live.state = "tracking";
        live.motion.rate = 180;
        live.motion.timed = true;
        live.motion.locks = 1;
        live.motion.stride = 2;
        liveTrace_ = previewMotion(pico::everyday);
        live.motion.sources = {0, 120, 58, 2};
        showStatus(live);
        require(text(item(PreviewTitle)) == (chinese ? L"实时轨迹对比" : L"Live comparison"), L"Live graph unavailable.");
        checkLayout(nativeDpi, 1032, 735);
        checkLayout(nativeDpi, 520, 400);
        liveTrace_.clear();
        showStatus(status);
        const auto name = widen(languageCode(language));
        for (const auto dpi : {96u, 120u, 144u, 168u, 192u, 240u}) {
            for (const auto& [width, height] : {std::pair{1032, 735}, std::pair{620, 470}, std::pair{520, 400}}) {
                checkLayout(dpi, width, height);
                if (dpi == 96 && width == 1032) {
                    advanced_ = false;
                    loadFilters(pico::everyday);
                    showStatus({});
                    tell(L"");
                    switchPage(Filtering);
                    scrollTo(0);
                    capture(output / (L"filter-wide-" + name + L".bmp"));
                    advanced_ = true;
                    loadFilters(currentFilters);
                    showStatus(status);
                }
                if (dpi == 192 && width == 520) {
                    switchPage(Filtering);
                    scrollTo(controls_.at(EffectHeading).rect.top - px(12));
                    capture(output / (L"filter-compact-200-" + name + L".bmp"));
                }
            }
        }
    }
    SendMessageW(hwnd_, WM_COMMAND, LanguageSystem, 0);
    require(store_.language() == "system", L"System language choice was not saved.");
    std::ofstream(output / L"verified.txt") << "OK. Native DPI " << nativeDpi << ", " << layouts << " bilingual page layouts.\n";
}

int run(HINSTANCE module, int show) {
    useLanguage(Language::System);
    int count = 0;
    auto** argv = CommandLineToArgvW(GetCommandLineW(), &count);
    fs::path verification;
    if (argv && count == 3 && std::wstring_view(argv[1]) == L"--verify") verification = argv[2];
    LocalFree(argv);
    try {
        INITCOMMONCONTROLSEX common{sizeof(common), ICC_STANDARD_CLASSES | ICC_UPDOWN_CLASS | ICC_BAR_CLASSES};
        if (!InitCommonControlsEx(&common)) throw Error{tr(L"Could not load Windows common controls.", L"无法加载 Windows 通用控件。")};
        if (!verification.empty()) {
            const auto state = verification / L"state";
            fs::create_directories(state);
            std::ofstream(state / pico::legacySettingsFile) << "49601\n0123456789abcdef0123456789abcdef\n31\n6\n";
            Window test(module, {state, verification / L"driver", verification / L"openvrpaths.vrpath"}, true);
            test.create(SW_SHOWNOACTIVATE);
            test.verify(verification);
            return 0;
        }
        const auto mutex = CreateMutexW(nullptr, FALSE, L"Local\\PicoMotionBridgeGui");
        if (!mutex) throw Error{tr(L"Could not start PICO Motion Bridge.", L"无法启动 PICO Motion Bridge。")};
        const bool duplicate = GetLastError() == ERROR_ALREADY_EXISTS;
        const std::unique_ptr<void, decltype(&CloseHandle)> lock(mutex, CloseHandle);
        if (duplicate) {
            if (const auto existing = FindWindowW(windowClass, nullptr)) {
                ShowWindow(existing, SW_RESTORE);
                SetForegroundWindow(existing);
            } else {
                MessageBoxW(nullptr, tr(L"The console is already running.", L"控制台已在运行。"), L"PICO Motion Bridge", MB_OK | MB_ICONINFORMATION);
            }
            return 0;
        }
        Window app(module, Store::installed(), false);
        app.create(show);
        MSG message{};
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            if (app.dialogMessage(message)) continue;
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        return static_cast<int>(message.wParam);
    } catch (...) {
        std::wstring message = tr(L"Could not start PICO Motion Bridge.", L"无法启动 PICO Motion Bridge。");
        try { throw; }
        catch (const Error& error) { message = error.message; }
        catch (const std::exception& error) { message += L"\n" + widen(error.what()); }
        catch (...) {}
        if (verification.empty()) {
            MessageBoxW(nullptr, message.c_str(), L"PICO Motion Bridge", MB_OK | MB_ICONERROR);
        } else {
            fs::create_directories(verification);
            const auto bytes = WideCharToMultiByte(CP_UTF8, 0, message.c_str(), -1, nullptr, 0, nullptr, nullptr);
            std::string utf8(static_cast<size_t>(bytes), '\0');
            if (bytes) {
                WideCharToMultiByte(CP_UTF8, 0, message.c_str(), -1, utf8.data(), bytes, nullptr, nullptr);
                utf8.pop_back();
            }
            std::ofstream(verification / L"error.txt") << utf8;
        }
        return 1;
    }
}
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    return bridge::run(instance, show);
}
