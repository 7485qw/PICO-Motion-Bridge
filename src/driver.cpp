#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>

#include "openvr_driver.h"
#include "alignment.hpp"
#include "connection_settings.hpp"
#include "discovery.hpp"
#include "pose_filter.hpp"

#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>

namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr char driverName[] = "pico_steamlink";

struct Settings : pico::ConnectionSettings {
    pico::Key key = pico::lanChecksumSeed;
    bool lan = true;
};

bool onLink(const sockaddr_in& peer) {
    const auto first = ntohl(peer.sin_addr.s_addr) >> 24;
    if (!first || first >= 224) return false;
    MIB_IPFORWARDROW route{};
    return GetBestRoute(peer.sin_addr.s_addr, 0, &route) == NO_ERROR && route.dwForwardType == MIB_IPROUTE_TYPE_DIRECT;
}

SOCKET listenUdp(uint16_t port) {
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

std::string discoveryName() {
    wchar_t name[MAX_COMPUTERNAME_LENGTH + 1]{};
    DWORD length = static_cast<DWORD>(std::size(name));
    if (!GetComputerNameW(name, &length)) return {};
    char utf8[pico::discovery::maxNameSize]{};
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, name, static_cast<int>(length),
        utf8, static_cast<int>(std::size(utf8)), nullptr, nullptr);
    return size > 0 ? std::string(utf8, size) : std::string{};
}

pico::Pose fromMatrix(const vr::HmdMatrix34_t& matrix) {
    const auto& m = matrix.m;
    pico::Quat q{};
    const auto trace = m[0][0] + m[1][1] + m[2][2];
    if (trace > 0) {
        const auto s = 2 * std::sqrt(1 + trace);
        q = {(m[2][1]-m[1][2])/s, (m[0][2]-m[2][0])/s, (m[1][0]-m[0][1])/s, s/4};
    } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        const auto s = 2 * std::sqrt(1 + m[0][0] - m[1][1] - m[2][2]);
        q = {s/4, (m[0][1]+m[1][0])/s, (m[0][2]+m[2][0])/s, (m[2][1]-m[1][2])/s};
    } else if (m[1][1] > m[2][2]) {
        const auto s = 2 * std::sqrt(1 + m[1][1] - m[0][0] - m[2][2]);
        q = {(m[0][1]+m[1][0])/s, s/4, (m[1][2]+m[2][1])/s, (m[0][2]-m[2][0])/s};
    } else {
        const auto s = 2 * std::sqrt(1 + m[2][2] - m[0][0] - m[1][1]);
        q = {(m[0][2]+m[2][0])/s, (m[1][2]+m[2][1])/s, s/4, (m[1][0]-m[0][1])/s};
    }
    return {{m[0][3], m[1][3], m[2][3]}, q};
}

vr::DriverPose_t asDriverPose(const pico::Pose* pose, bool connected) {
    vr::DriverPose_t result{};
    result.qWorldFromDriverRotation.w = result.qDriverFromHeadRotation.w = result.qRotation.w = 1;
    result.deviceIsConnected = connected;
    result.result = connected ? vr::TrackingResult_Running_OutOfRange : vr::TrackingResult_Uninitialized;
    if (pose) {
        result.poseIsValid = true;
        result.result = vr::TrackingResult_Running_OK;
        result.vecPosition[0] = pose->p.x;
        result.vecPosition[1] = pose->p.y;
        result.vecPosition[2] = pose->p.z;
        result.qRotation = {pose->q.w, pose->q.x, pose->q.y, pose->q.z};
    }
    return result;
}

class Tracker final : public vr::ITrackedDeviceServerDriver {
public:
    Tracker(std::string serial, bool object) : serial_(std::move(serial)), object_(object) {}
    const std::string& serial() const { return serial_; }

    vr::EVRInitError Activate(uint32_t index) override {
        const auto props = vr::VRProperties()->TrackedDeviceToPropertyContainer(index);
        auto* properties = vr::VRProperties();
        properties->SetStringProperty(props, vr::Prop_SerialNumber_String, serial_.c_str());
        properties->SetStringProperty(props, vr::Prop_TrackingSystemName_String, driverName);
        properties->SetStringProperty(props, vr::Prop_ModelNumber_String,
                                      object_ ? "PICO Object Tracker" : "PICO Motion Tracker");
        properties->SetStringProperty(props, vr::Prop_ManufacturerName_String, "PICO");
        const auto type = std::string(driverName) + "/" + serial_;
        properties->SetStringProperty(props, vr::Prop_RegisteredDeviceType_String, type.c_str());
        properties->SetStringProperty(props, vr::Prop_ControllerType_String, "vive_tracker");
        properties->SetStringProperty(props, vr::Prop_InputProfilePath_String,
                                      "{htc}/input/vive_tracker_profile.json");
        properties->SetStringProperty(props, vr::Prop_RenderModelName_String, "{htc}vr_tracker_vive_1_0");
        properties->SetInt32Property(props, vr::Prop_ControllerRoleHint_Int32, vr::TrackedControllerRole_OptOut);
        properties->SetBoolProperty(props, vr::Prop_DeviceIsWireless_Bool, true);
        properties->SetStringProperty(props, vr::Prop_NamedIconPathDeviceOff_String,
                                      "{htc}/icons/tracker_status_off.png");
        properties->SetStringProperty(props, vr::Prop_NamedIconPathDeviceSearching_String,
                                      "{htc}/icons/tracker_status_searching.gif");
        properties->SetStringProperty(props, vr::Prop_NamedIconPathDeviceReady_String,
                                      "{htc}/icons/tracker_status_ready.png");
        properties->SetStringProperty(props, vr::Prop_NamedIconPathDeviceNotReady_String,
                                      "{htc}/icons/tracker_status_error.png");
        std::scoped_lock guard(lock_);
        index_ = index;
        return vr::VRInitError_None;
    }

    void Deactivate() override {
        std::scoped_lock guard(lock_);
        index_ = vr::k_unTrackedDeviceIndexInvalid;
    }
    void EnterStandby() override {}
    void* GetComponent(const char*) override { return nullptr; }
    void DebugRequest(const char*, char* response, uint32_t size) override {
        if (response && size) response[0] = '\0';
    }
    vr::DriverPose_t GetPose() override {
        std::scoped_lock guard(lock_);
        return pose_;
    }
    void update(const pico::Pose* pose, bool connected) {
        const auto fresh = asDriverPose(pose, connected);
        uint32_t index;
        {
            std::scoped_lock guard(lock_);
            if (!connected && !pose_.deviceIsConnected) return;
            pose_ = fresh;
            index = index_;
        }
        if (index != vr::k_unTrackedDeviceIndexInvalid) {
            vr::VRServerDriverHost()->TrackedDevicePoseUpdated(index, fresh, sizeof(fresh));
        }
    }
private:
    std::string serial_;
    bool object_;
    std::mutex lock_;
    vr::DriverPose_t pose_ = asDriverPose(nullptr, false);
    uint32_t index_ = vr::k_unTrackedDeviceIndexInvalid;
};

class Driver final : public vr::IServerTrackedDeviceProvider {
public:
    vr::EVRInitError Init(vr::IVRDriverContext* context) override {
        VR_INIT_SERVER_DRIVER_CONTEXT(context);
        WSADATA winsock{};
        if (WSAStartup(MAKEWORD(2, 2), &winsock)) {
            VR_CLEANUP_SERVER_DRIVER_CONTEXT();
            return vr::VRInitError_Driver_Failed;
        }
        wchar_t local[32768];
        const auto size = GetEnvironmentVariableW(L"LOCALAPPDATA", local, uint32_t(std::size(local)));
        if (size && size < std::size(local)) {
            root_ = std::filesystem::path(local) / L"PicoSteamLink";
            std::error_code error;
            std::filesystem::create_directories(root_, error);
        }
        vr::VRDriverLog()->Log("PICO Steam Link tracking driver initialized");
        discoveryName_ = discoveryName();
        return vr::VRInitError_None;
    }
    void Cleanup() override {
        closeReceiver();
        closeDiscovery();
        for (auto& device : devices_) device.reset();
        for (auto& object : objects_) object = {};
        if (!root_.empty()) {
            std::error_code error;
            std::filesystem::remove(root_ / L"status.txt", error);
        }
        WSACleanup();
        VR_CLEANUP_SERVER_DRIVER_CONTEXT();
    }
    const char* const* GetInterfaceVersions() override { return vr::k_InterfaceVersions; }
    bool ShouldBlockStandbyMode() override { return false; }
    void EnterStandby() override {}
    void LeaveStandby() override {}

    void RunFrame() override {
        const auto now = Clock::now();
        if (now >= nextConfig_) {
            loadSettings();
            pico::FilterSettings filter;
            if (!root_.empty() && pico::loadFilterSettings(root_ / L"filters.txt", filter) &&
                !(filter == filters_)) {
                filters_ = filter;
                resetFilters();
            }
            nextConfig_ = now + 250ms;
        }
        const auto received = receive(now);
        if (discovery_ != INVALID_SOCKET && now >= nextDiscovery_) {
            replyToDiscovery();
            nextDiscovery_ = now + 40ms;
        }
        const bool online = lastPacket_ != Clock::time_point{} && now - lastPacket_ <= 350ms;
        const bool objectMode = packet_.status == pico::Status::ObjectTracking ||
                                packet_.status == pico::Status::ObjectWaiting ||
                                packet_.status == pico::Status::ObjectUnavailable;
        const bool usable = online && packet_.status != pico::Status::Paused &&
                            packet_.status != pico::Status::ExtensionUnavailable;
        const bool hmd = usable && steamLinkHead();
        if (!hmd) alignment_.reset();
        if (received && hmd && packet_.headValid) alignment_.sample(packet_.head, head_);
        const bool aligned = hmd && alignment_.ready();
        if (!aligned && wasAligned_) resetFilters();
        wasAligned_ = aligned;
        uint32_t tracked = 0;
        for (size_t i = 0; i < devices_.size(); ++i) {
            const uint32_t bit = 1u << i;
            const bool enabled = settings_.roles & bit;
            const bool present = aligned && !objectMode && (packet_.validMask & bit) &&
                                 pico::valid(packet_.joints[i]);
            if (enabled && present && !devices_[i] && now >= retry_[i]) {
                auto device = std::make_unique<Tracker>("PICO-STL-" + std::string(pico::roles[i].id), false);
                if (vr::VRServerDriverHost()->TrackedDeviceAdded(device->serial().c_str(),
                                                               vr::TrackedDeviceClass_GenericTracker,
                                                               device.get())) {
                    devices_[i] = std::move(device);
                } else {
                    retry_[i] = now + 5s;
                }
            }
            if (!devices_[i]) continue;
            if (enabled && present) {
                bodyFilters_[i].submit(packet_.joints[i], lastPacket_, filters_);
                const auto pose = alignment_.transform(bodyFilters_[i].output(now, filters_));
                devices_[i]->update(&pose, true);
                tracked |= bit;
            } else {
                bodyFilters_[i].reset();
                devices_[i]->update(nullptr, hmd && enabled && !objectMode);
            }
        }
        const auto objects = updateObjects(online && objectMode, aligned, now);
        if (now >= nextStatus_) {
            const char* status = "waiting";
            if (!settings_.port) status = "config";
            else if (receiver_ == INVALID_SOCKET) status = "socket";
            else if (online) {
                switch (packet_.status) {
                case pico::Status::ExtensionUnavailable: status = "unsupported"; break;
                case pico::Status::TrackerError: status = "xr_error"; break;
                case pico::Status::Calibrate: status = "pico_calibration"; break;
                case pico::Status::BodyLost: status = "body_lost"; break;
                case pico::Status::Tracking:
                    status = !hmd ? "steamlink" : !packet_.headValid ? "head_pose" :
                             !aligned ? "alignment" : tracked ? "tracking" : "no_roles";
                    break;
                case pico::Status::ObjectTracking:
                    status = !hmd ? "steamlink" : !packet_.headValid ? "head_pose" :
                             !aligned ? "alignment" : objects ? "objects" : "object_limit";
                    break;
                case pico::Status::ObjectWaiting: status = "object_waiting"; break;
                case pico::Status::ObjectUnavailable: status = "object_unsupported"; break;
                case pico::Status::Paused: status = "paused"; break;
                default: break;
                }
            }
            const auto elapsed = pico::seconds(now, lastStats_);
            const auto inputHz = elapsed > 0 && elapsed < 2 ? unsigned(packets_ / elapsed + .5f) : 0;
            const auto outputHz = elapsed > 0 && elapsed < 2 ? unsigned(outputFrames_ / elapsed + .5f) : 0;
            writeStatus(status, tracked, objects, online, inputHz, outputHz);
            lastStats_ = now;
            packets_ = outputFrames_ = 0;
            nextStatus_ = now + 500ms;
        }
        if (tracked || objects) ++outputFrames_;
    }

private:
    struct Object {
        uint64_t id = 0;
        std::unique_ptr<Tracker> device;
        Clock::time_point retry{};
        bool seen = false;
        pico::PoseFilter filter;
    };

    void resetFilters() {
        for (auto& filter : bodyFilters_) filter.reset();
        for (auto& object : objects_) object.filter.reset();
    }

    unsigned updateObjects(bool active, bool aligned, Clock::time_point now) {
        unsigned tracked = 0;
        for (auto& object : objects_) object.seen = false;
        if (active && aligned) {
            for (size_t i = 0; i < pico::objectCount; ++i) {
                if (!(packet_.objectMask & (1u << i))) continue;
                const auto id = packet_.objectIds[i];
                Object* unused = nullptr;
                Object* entry = nullptr;
                for (auto& object : objects_) {
                    if (!object.id && !unused) unused = &object;
                    if (object.id == id) entry = &object;
                }
                if (!entry) entry = unused;
                if (!entry) continue;
                entry->id = id;
                if (!entry->device && now >= entry->retry) {
                    char name[40]{};
                    std::snprintf(name, sizeof(name), "PICO-STL-OBJ-%016llX", (unsigned long long)id);
                    auto tracker = std::make_unique<Tracker>(name, true);
                    if (vr::VRServerDriverHost()->TrackedDeviceAdded(name, vr::TrackedDeviceClass_GenericTracker,
                                                                   tracker.get())) {
                        entry->device = std::move(tracker);
                    } else {
                        entry->retry = now + 5s;
                    }
                }
                if (!entry->device) continue;
                entry->seen = true;
                entry->filter.submit(packet_.objects[i], lastPacket_, filters_);
                const auto pose = alignment_.transform(entry->filter.output(now, filters_));
                entry->device->update(&pose, true);
                ++tracked;
            }
        }
        for (auto& object : objects_) {
            if (object.device && !object.seen) {
                object.filter.reset();
                object.device->update(nullptr, false);
            }
        }
        return tracked;
    }

    void loadSettings() {
        if (root_.empty()) return;
        Settings value;
        const auto lanPath = root_ / pico::lanSettingsFile;
        if (!pico::readConnectionSettings(lanPath, value)) {
            std::error_code error;
            if (std::filesystem::exists(lanPath, error) || error) return;
            if (pico::readConnectionSettings(root_ / pico::legacySettingsFile, value, &value.key))
                value.lan = false;
        }
        if (value.port != settings_.port || value.lan != settings_.lan || value.key != settings_.key) {
            closeDiscovery();
            closeReceiver();
            lastPacket_ = {};
            currentStream_ = 0;
            sender_ = {};
            retired_.fill(0);
            nextAck_ = {};
            alignment_.reset();
            resetFilters();
        }
        if (value.revision != settings_.revision) {
            alignment_.reset();
            resetFilters();
        }
        settings_ = value;
        if (receiver_ == INVALID_SOCKET) receiver_ = listenUdp(static_cast<uint16_t>(value.port));
        if (settings_.lan && receiver_ != INVALID_SOCKET && discovery_ == INVALID_SOCKET) {
            discovery_ = listenUdp(pico::discovery::primaryPort);
            if (discovery_ == INVALID_SOCKET) discovery_ = listenUdp(pico::discovery::fallbackPort);
        }
    }

    void closeReceiver() {
        if (receiver_ != INVALID_SOCKET) closesocket(receiver_);
        receiver_ = INVALID_SOCKET;
    }

    void closeDiscovery() {
        if (discovery_ != INVALID_SOCKET) closesocket(discovery_);
        discovery_ = INVALID_SOCKET;
    }

    void replyToDiscovery() {
        using namespace pico::discovery;
        for (int i = 0; i < 8; ++i) {
            Query query{};
            sockaddr_in peer{};
            int peerSize = sizeof(peer);
            const int count = recvfrom(discovery_, query.data(), static_cast<int>(query.size()), 0,
                reinterpret_cast<sockaddr*>(&peer), &peerSize);
            if (count == SOCKET_ERROR) {
                if (WSAGetLastError() == WSAEMSGSIZE) continue;
                break;
            }
            if (count != static_cast<int>(query.size())) continue;
            Reply reply{};
            const auto size = buildReply(reply, query, static_cast<uint16_t>(settings_.port), discoveryName_);
            if (!size || !onLink(peer)) continue;
            sendto(discovery_, reply.data(), static_cast<int>(size), 0,
                   reinterpret_cast<const sockaddr*>(&peer), peerSize);
        }
    }

    bool receive(Clock::time_point now) {
        if (receiver_ == INVALID_SOCKET) return false;
        bool fresh = false;
        for (unsigned attempt = 0; attempt < 48; ++attempt) {
            pico::Packet incoming{};
            sockaddr_in peer{};
            int peerSize = sizeof(peer);
            const auto count = recvfrom(receiver_, reinterpret_cast<char*>(&incoming), sizeof(incoming), 0,
                                        reinterpret_cast<sockaddr*>(&peer), &peerSize);
            if (count == SOCKET_ERROR) {
                if (WSAGetLastError() == WSAEMSGSIZE) continue;
                break;
            }
            if (count != sizeof(incoming) ||
                !pico::validPacket(incoming, settings_.key, settings_.lan ? pico::lanMagic : pico::magic)) continue;
            if (incoming.streamId == currentStream_) {
                const uint32_t delta = incoming.sequence - packet_.sequence;
                if (!delta || delta >= 0x80000000u) continue;
                if (settings_.lan && (peer.sin_addr.s_addr != sender_.sin_addr.s_addr || peer.sin_port != sender_.sin_port)) {
                    if (now - lastPacket_ < 350ms || !onLink(peer)) continue;
                    sender_ = peer;
                }
            } else {
                if (currentStream_ && now - lastPacket_ < 350ms) continue;
                bool seen = false;
                for (auto stream : retired_) seen |= stream == incoming.streamId;
                if (seen) continue;
                if (settings_.lan && !onLink(peer)) continue;
                retired_[retiredIndex_++ % retired_.size()] = currentStream_;
                currentStream_ = incoming.streamId;
                sender_ = peer;
                alignment_.reset();
                resetFilters();
            }
            if (packet_.spaceEpoch != incoming.spaceEpoch || now - lastPacket_ > 350ms ||
                packet_.status != incoming.status) {
                if (packet_.spaceEpoch != incoming.spaceEpoch || now - lastPacket_ > 350ms) alignment_.reset();
                resetFilters();
            }
            packet_ = incoming;
            fresh = true;
            lastPacket_ = now;
            ++packets_;
            if (now >= nextAck_) {
                pico::Ack ack{settings_.lan ? pico::lanAckMagic : pico::ackMagic,
                              incoming.streamId, incoming.sequence, 0, 0};
                ack.tag = pico::tag(ack, settings_.key);
                sendto(receiver_, reinterpret_cast<const char*>(&ack), sizeof(ack), 0,
                       reinterpret_cast<const sockaddr*>(&peer), peerSize);
                nextAck_ = now + 250ms;
            }
        }
        return fresh;
    }

    bool steamLinkHead() {
        constexpr auto hmdIndex = vr::k_unTrackedDeviceIndex_Hmd;
        const auto props = vr::VRProperties()->TrackedDeviceToPropertyContainer(hmdIndex);
        const auto name = vr::VRProperties()->GetStringProperty(props, vr::Prop_ActualTrackingSystemName_String);
        const auto type = vr::VRProperties()->GetStringProperty(props, vr::Prop_RegisteredDeviceType_String);
        if (name != "vrlink" && type.rfind("vrlink/", 0) != 0) return false;
        vr::TrackedDevicePose_t pose{};
        vr::VRServerDriverHost()->GetRawTrackedDevicePoses(0, &pose, 1);
        if (!pose.bDeviceIsConnected || !pose.bPoseIsValid) return false;
        head_ = fromMatrix(pose.mDeviceToAbsoluteTracking);
        return pico::valid(head_);
    }

    void writeStatus(const char* name, uint32_t tracked, unsigned objects, bool online,
                     unsigned inputHz, unsigned outputHz) {
        if (root_.empty()) return;
        const auto pending = root_ / L"status.tmp";
        const auto destination = root_ / L"status.txt";
        std::ofstream status(pending, std::ios::trunc);
        if (!status) return;
        const int physical = online ? int(packet_.physicalCount) - 1 : -1;
        status << name << '\n' << tracked << '\n' << (online ? packet_.xrResult : 0) << '\n'
               << physical << '\n' << objects << '\n' << (online ? packet_.bodyMessage : -1) << '\n'
               << inputHz << '\n' << outputHz << "\nfilter-v1\nlan-v1\n"
               << (discovery_ == INVALID_SOCKET ? "discovery-unavailable\n" : "discovery-ready\n");
        status.close();
        if (status) MoveFileExW(pending.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING);
    }

    std::filesystem::path root_;
    Settings settings_{{0}};
    pico::FilterSettings filters_;
    SOCKET receiver_ = INVALID_SOCKET;
    SOCKET discovery_ = INVALID_SOCKET;
    std::string discoveryName_;
    Clock::time_point nextConfig_{}, nextStatus_{}, lastPacket_{}, nextAck_{};
    Clock::time_point nextDiscovery_{};
    Clock::time_point lastStats_{};
    unsigned packets_ = 0, outputFrames_ = 0;
    bool wasAligned_ = false;
    std::array<Clock::time_point, pico::roleCount> retry_{};
    std::array<std::unique_ptr<Tracker>, pico::roleCount> devices_{};
    std::array<pico::PoseFilter, pico::roleCount> bodyFilters_{};
    std::array<Object, 12> objects_{};
    std::array<uint64_t, 8> retired_{};
    size_t retiredIndex_ = 0;
    uint64_t currentStream_ = 0;
    sockaddr_in sender_{};
    pico::Packet packet_{};
    pico::Pose head_{};
    pico::Alignment alignment_;
};
Driver driver;
}

extern "C" __declspec(dllexport) void* HmdDriverFactory(const char* name, int* result) {
    if (name && std::strcmp(name, vr::IServerTrackedDeviceProvider_Version) == 0) {
        if (result) *result = vr::VRInitError_None;
        return &driver;
    }
    if (result) *result = vr::VRInitError_Init_InterfaceNotFound;
    return nullptr;
}
