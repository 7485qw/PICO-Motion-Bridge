#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>

#include "openvr_driver.h"
#include "alignment.hpp"
#include "connection_settings.hpp"
#include "discovery_win.hpp"
#include "pose_timing.hpp"
#include "foot_lock.hpp"
#include "trace_win.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr char driverName[] = "pico_steamlink";

struct Settings : pico::ConnectionSettings {
    pico::Key key = pico::lanChecksumSeed;
    bool lan = true;
};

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

    // Only RunFrame registers devices. Pose submission runs independently.
    void registerDevice() {
        registered_.store(vr::VRServerDriverHost()->TrackedDeviceAdded(
            serial_.c_str(), vr::TrackedDeviceClass_GenericTracker, this));
        pending_.store(false);
    }
    bool request(Clock::time_point now) {
        if (registered_ || now < retry_ || pending_.exchange(true)) return false;
        retry_ = now + 5s;
        return true;
    }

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
    bool update(const pico::Pose* pose, bool connected) {
        const auto fresh = asDriverPose(pose, connected);
        uint32_t index;
        {
            std::scoped_lock guard(lock_);
            if (!connected && !pose_.deviceIsConnected) return false;
            pose_ = fresh;
            index = index_;
        }
        if (index != vr::k_unTrackedDeviceIndexInvalid) {
            vr::VRServerDriverHost()->TrackedDevicePoseUpdated(index, fresh, sizeof(fresh));
            return true;
        }
        return false;
    }
private:
    std::string serial_;
    bool object_;
    std::atomic<bool> registered_{false}, pending_{false};
    Clock::time_point retry_{};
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
        stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        readable_ = WSACreateEvent();
        timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!timer_) timer_ = CreateWaitableTimerW(nullptr, FALSE, nullptr);
        if (!stop_ || !timer_ || readable_ == WSA_INVALID_EVENT) {
            Cleanup();
            return vr::VRInitError_Driver_Failed;
        }
        try {
            loadSettings();
            preview_.open(GetCurrentProcessId(), true);
            preview_.publish(trace_);
            worker_ = std::thread([this] { work(); });
        } catch (...) {
            Cleanup();
            return vr::VRInitError_Driver_Failed;
        }
        vr::VRDriverLog()->Log("PICO Motion Bridge 1.5.0: pose worker started");
        return vr::VRInitError_None;
    }

    void Cleanup() override {
        if (stop_) SetEvent(stop_);
        if (worker_.joinable()) worker_.join();
        closeReceiver();
        discovery_.close();
        if (readable_ != WSA_INVALID_EVENT) WSACloseEvent(readable_);
        if (timer_) CloseHandle(timer_);
        if (stop_) CloseHandle(stop_);
        readable_ = WSA_INVALID_EVENT;
        stop_ = timer_ = nullptr;
        for (auto& device : devices_) device.reset();
        for (auto& object : objects_) object = {};
        pendingCount_ = 0;
        if (!root_.empty()) {
            std::error_code error;
            std::filesystem::remove(root_ / L"status.txt", error);
        }
        resetFilters();
        preview_.close();
        settings_ = Settings{{0}};
        filters_ = pico::everyday;
        root_.clear();
        alignment_.reset();
        currentStream_ = 0;
        retired_.fill(0);
        packet_ = {};
        head_ = {};
        headTime_ = lastPacket_ = lastStats_ = nextAck_ = nextStatus_ = nextConfig_ = nextDiscovery_ = {};
        nextHead_ = {};
        wasAligned_ = comparing_ = false;
        packets_ = outputFrames_ = 0;
        WSACleanup();
        VR_CLEANUP_SERVER_DRIVER_CONTEXT();
    }
    const char* const* GetInterfaceVersions() override { return vr::k_InterfaceVersions; }
    bool ShouldBlockStandbyMode() override { return false; }
    void EnterStandby() override {}
    void LeaveStandby() override {}

    void RunFrame() override {
        // Never wait for network traffic or timer deadlines on SteamVR's thread.
        const auto now = Clock::now();
        const bool pollHead = now >= nextHead_;
        pico::Pose head{};
        if (pollHead) {
            if (!steamLinkHead(head)) head = {};
            nextHead_ = now + 4ms;
        }
        decltype(pending_) requests{};
        size_t count = 0;
        {
            std::scoped_lock guard(hostLock_);
            if (pollHead) {
                head_ = head;
                headTime_ = now;
            }
            count = pendingCount_;
            std::copy_n(pending_.begin(), count, requests.begin());
            pendingCount_ = 0;
        }
        // Activation can call back into the driver. Hold no locks across it.
        for (size_t i = 0; i < count; ++i) requests[i]->registerDevice();
    }

private:
    struct Object {
        uint64_t id = 0;
        std::unique_ptr<Tracker> device;
        bool seen = false;
        pico::Pose raw{};
        pico::PoseFilter filter;
    };

    void request(Tracker& tracker, Clock::time_point now) {
        if (!tracker.request(now)) return;
        std::scoped_lock guard(hostLock_);
        pending_[pendingCount_++] = &tracker;
    }

    bool readHead(Clock::time_point now, pico::Pose& pose) {
        std::scoped_lock guard(hostLock_);
        pose = head_;
        return now - headTime_ <= 350ms && pico::valid(pose);
    }

    void work() {
        auto nextOutput = Clock::now();
        const HANDLE events[] = {stop_, timer_, readable_};
        while (WaitForSingleObject(stop_, 0) == WAIT_TIMEOUT) {
            auto now = Clock::now();
            if (now >= nextConfig_) {
                loadSettings();
                const auto compare = OpenEventW(SYNCHRONIZE, FALSE, pico::compareEventName);
                if (comparing_ != (compare != nullptr)) {
                    comparing_ = compare != nullptr;
                    clearPreview();
                    sources_.fill(0);
                }
                if (compare) CloseHandle(compare);
                pico::FilterSettings value;
                if (!root_.empty() && pico::readFilters(root_, value) && !(value == filters_)) {
                    const auto old = filters_;
                    filters_ = value;
                    // Delay, output rate, strength and foot-lock edits can
                    // take effect in place, preserving an existing stance.
                    if (old.position != value.position || old.rotation != value.rotation ||
                        old.window != value.window || old.rejectSpikes != value.rejectSpikes) {
                        resetFilters();
                        if (now - lastPacket_ <= 120ms) submitPacket();
                    } else if (!value.footLock) {
                        body_.unlock();
                    }
                }
                nextConfig_ = now + 200ms;
            }
            if (discovery_.active() && now >= nextDiscovery_) {
                discovery_.poll();
                nextDiscovery_ = now + 25ms;
            }
            if (receiver_ != INVALID_SOCKET) {
                WSANETWORKEVENTS ready{};
                WSAEnumNetworkEvents(receiver_, readable_, &ready);
                receive();
            }
            now = Clock::now();
            if (now >= nextOutput) {
                const bool active = publish(now);
                const auto step = active ? pico::poseDuration(1. / filters_.outputHz) : 10ms;
                nextOutput += step;
                if (nextOutput <= now) nextOutput = now + step;
            }
            // A high resolution one-shot timer keeps the pose clock independent
            // of RunFrame. Arrival wakes are serviced without shifting the clock.
            LARGE_INTEGER due{};
            const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(nextOutput - Clock::now()).count();
            due.QuadPart = -std::max<long long>(1, ns / 100);
            const bool armed = SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE) != FALSE;
            const auto result = WaitForMultipleObjects(3, events, FALSE, armed ? 30 : 2);
            if (result == WAIT_OBJECT_0 || result == WAIT_FAILED) break;
        }
    }

    bool publish(Clock::time_point now) {
        const bool online = lastPacket_ != Clock::time_point{} && now - lastPacket_ <= 350ms;
        const bool objectMode = packet_.status == pico::Status::ObjectTracking ||
                                packet_.status == pico::Status::ObjectWaiting ||
                                packet_.status == pico::Status::ObjectUnavailable;
        pico::Pose head{};
        const bool hmd = online && packet_.status != pico::Status::Paused &&
                         packet_.status != pico::Status::ExtensionUnavailable && readHead(now, head);
        if (!hmd) alignment_.reset();
        const bool aligned = hmd && alignment_.ready();
        if (!aligned && wasAligned_) resetFilters();
        wasAligned_ = aligned;
        const auto target = timeline_.target(now, filters_);
        auto body = body_.render(target, filters_);
        uint32_t tracked = 0;
        for (size_t i = 0; i < devices_.size(); ++i) {
            const uint32_t bit = 1u << i;
            const bool enabled = settings_.roles & bit;
            const bool present = aligned && !objectMode && (body_.active() & bit);
            auto& device = devices_[i];
            if (enabled && present) {
                if (!device) device = std::make_unique<Tracker>("PICO-STL-" + std::string(pico::roles[i].id), false);
                request(*device, now);
                if (comparing_) {
                    auto raw = packet_.joints[i];
                    raw.q = pico::normal(raw.q);
                    body[i] = {raw, pico::PoseSource::Sample};
                }
                const auto pose = alignment_.transform(body[i].pose);
                if (device->update(&pose, true)) {
                    tracked |= bit;
                    recordSource(body[i].source);
                }
            } else if (device) {
                device->update(nullptr, hmd && enabled && !objectMode);
            }
        }
        const auto objects = updateObjects(aligned && objectMode, now, target);
        if (tracked || objects) {
            ++outputFrames_;
            previousSequence_ = packet_.sequence;
        }
        if (tracked & 7u) {
            pico::MotionTrace::Frame frame;
            frame.valid = tracked & 7u;
            for (int i = 0; i < 3; ++i) {
                if (frame.valid & (1u << i)) frame.points[i] = {packet_.joints[i].p, body[i].pose.p};
            }
            if (trace_.add(frame, now)) preview_.publish(trace_);
        } else clearPreview();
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
            sources_.fill(0);
            nextStatus_ = now + 400ms;
        }
        return aligned && (tracked || objects);
    }

    void recordSource(pico::PoseSource source) {
        if (source == pico::PoseSource::Sample && previousSequence_ == packet_.sequence)
            source = pico::PoseSource::Held;
        ++sources_[static_cast<size_t>(source)];
    }

    void clearPreview() {
        if (!trace_.count) return;
        trace_.clear();
        preview_.publish(trace_);
    }

    void resetFilters() {
        body_.reset();
        timeline_.reset();
        clearPreview();
        sources_.fill(0);
        for (auto& object : objects_) {
            object.seen = false;
            object.filter.reset();
        }
    }

    void submitPacket(bool repeated = false) {
        const auto at = timeline_.accept(lastPacket_, packet_.sequence, packet_.sampleMicros, repeated);
        if (filters_.resample == pico::Resample::Smart && timeline_.skipDuplicate()) return;
        if (packet_.status == pico::Status::Tracking) {
            body_.submit(packet_, settings_.roles, at, filters_);
        } else if (packet_.status == pico::Status::ObjectTracking) {
            for (auto& object : objects_) object.seen = false;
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
                entry->seen = true;
                entry->raw = packet_.objects[i];
                entry->raw.q = pico::normal(entry->raw.q);
                entry->filter.submit(packet_.objects[i], at, filters_);
            }
            for (auto& object : objects_) if (!object.seen) object.filter.reset();
        }
    }

    unsigned updateObjects(bool active, Clock::time_point now, Clock::time_point target) {
        unsigned tracked = 0;
        for (auto& object : objects_) {
            if (active && object.seen && object.filter.ready()) {
                if (!object.device) {
                    char name[40]{};
                    std::snprintf(name, sizeof(name), "PICO-STL-OBJ-%016llX", (unsigned long long)object.id);
                    object.device = std::make_unique<Tracker>(name, true);
                }
                request(*object.device, now);
                auto sample = object.filter.render(target, filters_);
                if (comparing_) sample = {object.raw, pico::PoseSource::Sample};
                const auto pose = alignment_.transform(sample.pose);
                if (object.device->update(&pose, true)) {
                    ++tracked;
                    recordSource(sample.source);
                }
            } else if (object.device) {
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
            discovery_.close();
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
        if (receiver_ == INVALID_SOCKET) {
            receiver_ = pico::listenUdp(static_cast<uint16_t>(value.port));
            if (receiver_ != INVALID_SOCKET && WSAEventSelect(receiver_, readable_, FD_READ) != 0) closeReceiver();
        }
        if (settings_.lan && receiver_ != INVALID_SOCKET)
            discovery_.open(static_cast<uint16_t>(value.port), pico::discovery::Availability::DriverReady);
    }

    void closeReceiver() {
        if (receiver_ != INVALID_SOCKET) closesocket(receiver_);
        receiver_ = INVALID_SOCKET;
        if (readable_ != WSA_INVALID_EVENT) WSAResetEvent(readable_);
    }

    void receive() {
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
            const auto now = Clock::now();
            if (incoming.streamId == currentStream_) {
                const uint32_t delta = incoming.sequence - packet_.sequence;
                if (!delta || delta >= 0x80000000u) continue;
                if (settings_.lan && (peer.sin_addr.s_addr != sender_.sin_addr.s_addr || peer.sin_port != sender_.sin_port)) {
                    if (now - lastPacket_ < 350ms || !pico::onLink(peer)) continue;
                    sender_ = peer;
                }
            } else {
                if (currentStream_ && now - lastPacket_ < 350ms) continue;
                bool seen = false;
                for (auto stream : retired_) seen |= stream == incoming.streamId;
                if (seen) continue;
                if (settings_.lan && !pico::onLink(peer)) continue;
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
            const bool repeated = filters_.resample == pico::Resample::Smart &&
                                  pico::sameMotion(packet_, incoming);
            packet_ = incoming;
            lastPacket_ = now;
            pico::Pose head{};
            if (packet_.headValid && readHead(now, head)) alignment_.sample(packet_.head, head);
            submitPacket(repeated);
            ++packets_;
            if (now >= nextAck_) {
                pico::Ack ack{settings_.lan ? pico::lanAckMagic : pico::ackMagic,
                              incoming.streamId, incoming.sequence, 0, 0};
                ack.tag = pico::tag(ack, settings_.key);
                sendto(receiver_, reinterpret_cast<const char*>(&ack), sizeof(ack), 0,
                       reinterpret_cast<const sockaddr*>(&peer), peerSize);
                if (settings_.lan) {
                    ack.reserved = pico::clockCapability;
                    ack.tag = pico::tag(ack, settings_.key);
                    sendto(receiver_, reinterpret_cast<const char*>(&ack), sizeof(ack), 0,
                           reinterpret_cast<const sockaddr*>(&peer), peerSize);
                }
                nextAck_ = now + 250ms;
            }
        }
    }

    bool steamLinkHead(pico::Pose& head) {
        constexpr auto hmdIndex = vr::k_unTrackedDeviceIndex_Hmd;
        const auto props = vr::VRProperties()->TrackedDeviceToPropertyContainer(hmdIndex);
        const auto name = vr::VRProperties()->GetStringProperty(props, vr::Prop_ActualTrackingSystemName_String);
        const auto type = vr::VRProperties()->GetStringProperty(props, vr::Prop_RegisteredDeviceType_String);
        if (name != "vrlink" && type.rfind("vrlink/", 0) != 0) return false;
        vr::TrackedDevicePose_t pose{};
        vr::VRServerDriverHost()->GetRawTrackedDevicePoses(0, &pose, 1);
        if (!pose.bDeviceIsConnected || !pose.bPoseIsValid) return false;
        head = fromMatrix(pose.mDeviceToAbsoluteTracking);
        return pico::valid(head);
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
               << (!discovery_.active() ? "discovery-unavailable\n" : "discovery-ready\n");
        status << "motion-v2\n" << filters_.outputHz << ' ' << (comparing_ ? 0 : std::lround(timeline_.delay() * 1000))
               << ' ' << std::lround(timeline_.jitter() * 10000) << ' ' << timeline_.timestamped()
               << ' ' << (tracked && !comparing_ ? body_.locks() : 0);
        for (const auto count : sources_) status << ' ' << count;
        status << ' ' << GetCurrentProcessId() << ' ' << timeline_.stride() << '\n';
        status.close();
        if (status) MoveFileExW(pending.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING);
    }

    std::filesystem::path root_;
    Settings settings_{{0}};
    pico::FilterSettings filters_ = pico::everyday;
    SOCKET receiver_ = INVALID_SOCKET;
    pico::discovery::Responder discovery_;
    Clock::time_point nextConfig_{}, nextStatus_{}, lastPacket_{}, nextAck_{};
    Clock::time_point nextDiscovery_{};
    Clock::time_point lastStats_{};
    unsigned packets_ = 0, outputFrames_ = 0;
    bool wasAligned_ = false;
    bool comparing_ = false;
    HANDLE stop_ = nullptr, timer_ = nullptr;
    WSAEVENT readable_ = WSA_INVALID_EVENT;
    std::thread worker_;
    std::mutex hostLock_;
    std::array<Tracker*, pico::roleCount + 12> pending_{};
    size_t pendingCount_ = 0;
    Clock::time_point headTime_{}, nextHead_{};
    uint32_t previousSequence_ = 0;
    std::array<unsigned, 4> sources_{};
    std::array<std::unique_ptr<Tracker>, pico::roleCount> devices_{};
    pico::BodyMotion body_;
    pico::PoseTimeline timeline_;
    pico::MotionTrace trace_;
    pico::TraceLink preview_;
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
