#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>

#include "openvr_driver.h"
#include "../src/connection_settings.hpp"
#include "../src/discovery.hpp"
#include "../src/discovery_win.hpp"
#include "../src/protocol.hpp"
#include "../src/pose_filter.hpp"
#include "../src/trace_win.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>

using namespace vr;

struct Runtime final : IVRDriverContext, IVRProperties, IVRServerDriverHost, IVRDriverLog {
    std::vector<std::string> serials;
    std::vector<DriverPose_t> poses;
    std::mutex lock;
    unsigned validUpdates = 0;

    DriverPose_t pose(size_t slot) {
        std::scoped_lock guard(lock);
        return poses.at(slot);
    }
    unsigned count() {
        std::scoped_lock guard(lock);
        return validUpdates;
    }

    void* GetGenericInterface(const char* name, EVRInitError* error) override {
        if (error) *error = VRInitError_None;
        if (!std::strcmp(name, IVRProperties_Version)) return static_cast<IVRProperties*>(this);
        if (!std::strcmp(name, IVRServerDriverHost_Version)) return static_cast<IVRServerDriverHost*>(this);
        if (!std::strcmp(name, IVRDriverLog_Version)) return static_cast<IVRDriverLog*>(this);
        // OpenVR checks the presence of the other interfaces at initialization.
        return this;
    }
    DriverHandle_t GetDriverHandle() override { return 1; }
    void Log(const char*) override {}
    PropertyContainerHandle_t TrackedDeviceToPropertyContainer(TrackedDeviceIndex_t index) override {
        return index + 1;
    }
    ETrackedPropertyError ReadPropertyBatch(PropertyContainerHandle_t container, PropertyRead_t* batch,
                                            uint32_t count) override {
        for (uint32_t i = 0; i < count; ++i) {
            auto& property = batch[i];
            property.eError = TrackedProp_UnknownProperty;
            if (container != 1 || property.prop != Prop_ActualTrackingSystemName_String) continue;
            constexpr char name[] = "vrlink";
            property.unTag = k_unStringPropertyTag;
            property.unRequiredBufferSize = sizeof(name);
            property.eError = TrackedProp_BufferTooSmall;
            if (property.unBufferSize >= sizeof(name)) {
                std::memcpy(property.pvBuffer, name, sizeof(name));
                property.eError = TrackedProp_Success;
            }
        }
        return TrackedProp_Success;
    }
    ETrackedPropertyError WritePropertyBatch(PropertyContainerHandle_t, PropertyWrite_t*,
                                             uint32_t) override { return TrackedProp_Success; }
    const char* GetPropErrorNameFromEnum(ETrackedPropertyError) override { return ""; }
    bool TrackedDeviceAdded(const char* serial, ETrackedDeviceClass deviceClass,
                            ITrackedDeviceServerDriver* device) override {
        assert(deviceClass == TrackedDeviceClass_GenericTracker);
        std::scoped_lock guard(lock);
        poses.emplace_back();
        serials.emplace_back(serial);
        assert(device->Activate(uint32_t(poses.size())) == VRInitError_None);
        return true;
    }
    void TrackedDevicePoseUpdated(uint32_t index, const DriverPose_t& pose, uint32_t size) override {
        std::scoped_lock guard(lock);
        assert(index && index <= poses.size() && size == sizeof(pose));
        if (pose.poseIsValid && index == 1) ++validUpdates;
        poses[index - 1] = pose;
    }
    void GetRawTrackedDevicePoses(float, TrackedDevicePose_t* result, uint32_t count) override {
        assert(count == 1);
        result->bDeviceIsConnected = result->bPoseIsValid = true;
        result->mDeviceToAbsoluteTracking = {{{1,0,0,1},{0,1,0,1.7f},{0,0,1,0}}};
    }
    void VsyncEvent(double) override {}
    void VendorSpecificEvent(uint32_t, EVREventType, const VREvent_Data_t&, double) override {}
    bool IsExiting() override { return false; }
    bool PollNextEvent(VREvent_t*, uint32_t) override { return false; }
    void RequestRestart(const char*, const char*, const char*, const char*) override {}
    uint32_t GetFrameTimings(Compositor_FrameTiming*, uint32_t) override { return 0; }
    void SetDisplayEyeToHead(uint32_t, const HmdMatrix34_t&, const HmdMatrix34_t&) override {}
    void SetDisplayProjectionRaw(uint32_t, const HmdRect2_t&, const HmdRect2_t&) override {}
    void SetRecommendedRenderTargetSize(uint32_t, uint32_t, uint32_t) override {}
};

int wmain(int argc, wchar_t** argv) {
    assert(argc >= 3 && argc <= 5);
    const std::wstring mode = argc > 3 ? argv[3] : L"";
    const bool live = mode == L"--headset";
    const bool fallback = mode == L"--discovery-fallback";
    const bool handoff = mode == L"--handoff";
    const bool lan = live || mode == L"--lan" || fallback || handoff;
    assert(!live || argc == 5);
    assert(SetEnvironmentVariableW(L"LOCALAPPDATA", argv[2]));
    const auto settings = std::filesystem::path(argv[2]) / L"PicoSteamLink";
    std::filesystem::create_directories(settings);
    WSADATA wsa;
    assert(!WSAStartup(MAKEWORD(2,2), &wsa));
    auto socketHandle = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    assert(socketHandle != INVALID_SOCKET);
    sockaddr_in endpoint{};
    endpoint.sin_family = AF_INET;
    endpoint.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    assert(!bind(socketHandle, reinterpret_cast<const sockaddr*>(&endpoint), sizeof(endpoint)));
    int addrLength = sizeof(endpoint);
    assert(!getsockname(socketHandle, reinterpret_cast<sockaddr*>(&endpoint), &addrLength));
    closesocket(socketHandle);
    socketHandle = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    assert(socketHandle != INVALID_SOCKET);
    u_long nonblocking = 1;
    assert(!ioctlsocket(socketHandle, FIONBIO, &nonblocking));

    if (live) {
        const auto port = std::stoul(argv[4]);
        assert(port && port <= 65535);
        endpoint.sin_port = htons(static_cast<uint16_t>(port));
    }
    if (fallback) endpoint.sin_port = htons(pico::discovery::primaryPort);
    const pico::Key legacyKey{1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
    std::ofstream(settings / L"settings.txt")
        << ntohs(endpoint.sin_port) << "\n0102030405060708090a0b0c0d0e0f10\n7\n0\n";
    if (lan) std::ofstream(settings / pico::lanSettingsFile) << ntohs(endpoint.sin_port) << "\n7\n0\n";
    pico::discovery::Responder standby;
    if (handoff) {
        standby.open(ntohs(endpoint.sin_port), pico::discovery::Availability::Standby);
        assert(standby.active());
        auto waitAddress = endpoint;
        waitAddress.sin_port = htons(pico::discovery::fallbackPort);
        pico::discovery::Query query{'P','M','B','F','i','n','d','2',0,1,2,3,4,5,6,7};
        assert(sendto(socketHandle, query.data(), static_cast<int>(query.size()), 0,
                      reinterpret_cast<const sockaddr*>(&waitAddress), sizeof(waitAddress)) == query.size());
        Sleep(50);
        standby.poll();
        pico::discovery::Reply waiting{};
        const auto length = recv(socketHandle, waiting.data(), static_cast<int>(waiting.size()), 0);
        assert(length >= static_cast<int>(pico::discovery::replyHeaderSize + 1));
        assert(std::equal(pico::discovery::replyMagic2.begin(), pico::discovery::replyMagic2.end(), waiting.begin()));
        assert(waiting[pico::discovery::replyHeaderSize] == 0);
    }
    const auto& key = lan ? pico::lanChecksumSeed : legacyKey;
    HMODULE library = LoadLibraryW(argv[1]);
    assert(library);
    using Factory = void* (*)(const char*, int*);
    auto factory = reinterpret_cast<Factory>(GetProcAddress(library, "HmdDriverFactory"));
    assert(factory);
    Runtime runtime;
    auto driver = static_cast<IServerTrackedDeviceProvider*>(factory(IServerTrackedDeviceProvider_Version, nullptr));
    assert(driver && driver->Init(&runtime) == VRInitError_None);
    driver->RunFrame();

    if (live) {
        unsigned peakInput = 0, peakOutput = 0;
        std::string lastState;
        std::wcout << L"Listening on UDP " << ntohs(endpoint.sin_port) << std::endl;
        const auto end = GetTickCount64() + 25000;
        while (GetTickCount64() < end) {
            driver->RunFrame();
            std::ifstream status(settings / L"status.txt");
            std::string state, line;
            unsigned input = 0, output = 0;
            if (std::getline(status, state)) {
                for (int field = 0; field < 5; ++field) std::getline(status, line);
                if (status >> input >> output && input) {
                    lastState = state;
                    peakInput = std::max(peakInput, input);
                    peakOutput = std::max(peakOutput, output);
                }
            }
            // Release the old snapshot before waiting. A Windows ifstream
            // without delete sharing would block the worker's atomic replace.
            status.close();
            Sleep(8);
        }
        std::cout << "Live headset: peak input=" << peakInput << "/s, peak pose output=" << peakOutput
                  << "/s, last receiving state=" << lastState << ", registered trackers="
                  << runtime.serials.size() << '\n';
        driver->Cleanup();
        FreeLibrary(library);
        closesocket(socketHandle);
        WSACleanup();
        return peakInput > 0 ? 0 : 1;
    }

    using namespace pico::discovery;
    sockaddr_in discovery = endpoint;
    discovery.sin_port = htons(fallback ? fallbackPort : primaryPort);
    Query query{'P','M','B','F','i','n','d','1',0,1,2,3,4,5,6,7};
    Reply reply{};
    const auto search = [&] {
        assert(sendto(socketHandle, query.data(), static_cast<int>(query.size()), 0,
                      reinterpret_cast<const sockaddr*>(&discovery), sizeof(discovery)) == query.size());
        Sleep(50);
        driver->RunFrame();
        return recv(socketHandle, reply.data(), static_cast<int>(reply.size()), 0);
    };
    const auto noDiscoveryReply = [](int count) {
        const int error = WSAGetLastError();
        return count == SOCKET_ERROR && (error == WSAEWOULDBLOCK || error == WSAECONNRESET);
    };
    query[0] = 'X';
    assert(noDiscoveryReply(search()));
    query[0] = 'P';
    const int replyLength = search();
    if (lan) {
        assert(replyLength >= static_cast<int>(replyHeaderSize) && replyLength <= static_cast<int>(reply.size()));
        assert(std::equal(replyMagic.begin(), replyMagic.end(), reply.begin()));
        assert(std::equal(query.begin() + queryMagic.size(), query.end(), reply.begin() + replyMagic.size()));
        const auto advertised = (static_cast<uint8_t>(reply[querySize]) << 8) | static_cast<uint8_t>(reply[querySize + 1]);
        assert(advertised == ntohs(endpoint.sin_port));
        query[7] = '2';
        assert(search() >= static_cast<int>(replyHeaderSize + 1));
        assert(std::equal(replyMagic2.begin(), replyMagic2.end(), reply.begin()) && reply[replyHeaderSize] == 1);
    } else {
        assert(noDiscoveryReply(replyLength));
    }

    pico::Packet packet{};
    packet.signature = lan ? pico::lanMagic : pico::magic;
    packet.streamId = 1;
    packet.headValid = 1;
    packet.head = {{0,1.7f,0},{0,0,0,1}};
    packet.physicalCount = 3;
    packet.status = pico::Status::Tracking;
    packet.validMask = 7;
    for (int i = 0; i < 3; ++i) packet.joints[i] = {{float(i),0,0},{0,0,0,1}};
    const auto frames = [&](int count, bool correctTag) {
        for (int i = 0; i < count; ++i) {
            ++packet.sequence;
            packet.tag = pico::tag(packet, key) ^ uint64_t(!correctTag);
            const auto sent = sendto(socketHandle, reinterpret_cast<const char*>(&packet), sizeof(packet), 0,
                                     reinterpret_cast<const sockaddr*>(&endpoint), sizeof(endpoint));
            assert(sent == sizeof(packet));
            Sleep(2);
            driver->RunFrame();
        }
        Sleep(18);
        driver->RunFrame();
        Sleep(12);
    };
    frames(30, false);
    assert(runtime.serials.empty());
    pico::Ack response{};
    assert(recv(socketHandle, reinterpret_cast<char*>(&response), sizeof(response), 0) == SOCKET_ERROR);
    assert(WSAGetLastError() == WSAEWOULDBLOCK);
    if (lan) {
        const auto validSignature = packet.signature;
        packet.signature = pico::magic;
        frames(3, true);
        assert(recv(socketHandle, reinterpret_cast<char*>(&response), sizeof(response), 0) == SOCKET_ERROR);
        assert(WSAGetLastError() == WSAEWOULDBLOCK);
        packet.signature = validSignature;
    }
    frames(42, true);
    assert(recv(socketHandle, reinterpret_cast<char*>(&response), sizeof(response), 0) == sizeof(response));
    assert(response.signature == (lan ? pico::lanAckMagic : pico::ackMagic) && response.streamId == packet.streamId);
    assert(response.sequence > 30 && response.sequence <= packet.sequence && !response.reserved);
    assert(response.tag == pico::tag(response, key));
    if (lan) {
        pico::Ack offer{};
        assert(recv(socketHandle, reinterpret_cast<char*>(&offer), sizeof(offer), 0) == sizeof(offer));
        assert(offer.sequence == response.sequence && offer.reserved == pico::clockCapability);
        assert(offer.tag == pico::tag(offer, key));
    }
    assert(runtime.serials.size() == 3 && runtime.serials[0] == "PICO-STL-waist");
    assert(runtime.pose(0).poseIsValid && std::abs(runtime.pose(0).vecPosition[0] - 1) < 1e-5);

    if (lan) {
        const auto other = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        assert(other != INVALID_SOCKET);
        auto competing = packet;
        competing.sequence += 100;
        competing.joints[0].p.x = .25f;
        for (const auto stream : {packet.streamId, packet.streamId + 1}) {
            competing.streamId = stream;
            competing.tag = pico::tag(competing, key);
            assert(sendto(other, reinterpret_cast<const char*>(&competing), sizeof(competing), 0,
                reinterpret_cast<const sockaddr*>(&endpoint), sizeof(endpoint)) == sizeof(competing));
            Sleep(5);
            driver->RunFrame();
            assert(runtime.pose(0).poseIsValid && std::abs(runtime.pose(0).vecPosition[0] - 1) < 1e-5);
        }
        closesocket(other);
    }

    if (argc > 3) {
        std::ofstream(settings / L"filters.txt") << "1 1 0 0 1 12 0 0 3 28 8 0\n";
        const auto pumpConfig = [&] {
            const auto until = GetTickCount64() + 265;
            do { frames(2, true); } while (GetTickCount64() < until);
        };
        pumpConfig();
        packet.joints[0].p.x = .03f;
        frames(1, true);
        const auto eased = runtime.pose(0).vecPosition[0];
        assert(eased > 1.0 && eased < 1.03);
        std::ofstream(settings / L"filters.txt") << "1 0 0 0 1 12 0 0 3 28 8 0\n";
        pumpConfig();
        assert(std::abs(runtime.pose(0).vecPosition[0] - 1.03) < 1e-5);
    }

    if (lan) {
        // Timed packets with clock rollover, then legacy packets.
        std::ofstream(settings / pico::filterSettingsFile) << "2 10 10 4 10 12 3 0.7 3 28 16 1 55 100 180\n";
        packet.joints[0].p.x = 0;
        for (int i = 0; i < 64; ++i) {
            packet.sampleMicros = 0xfffe0000u + i * 14000u;
            ++packet.sequence;
            packet.tag = pico::tag(packet, key);
            assert(sendto(socketHandle, reinterpret_cast<const char*>(&packet), sizeof(packet), 0,
                          reinterpret_cast<const sockaddr*>(&endpoint), sizeof(endpoint)) == sizeof(packet));
            Sleep(14);
            driver->RunFrame();
        }
        const unsigned start = runtime.count();
        Sleep(180);
        const unsigned independent = runtime.count() - start;
        std::cout << "180 Hz worker during 180 ms without RunFrame: " << independent << " valid ticks\n";
        assert(independent >= 15 && independent <= 44);
        std::ifstream status(settings / L"status.txt");
        std::string line;
        while (std::getline(status,line) && line != "motion-v2") {}
        int rate = 0, delay = 0, jitter = 0, timed = 0, locks = 0;
        assert(status >> rate >> delay >> jitter >> timed >> locks);
        assert(rate == 180 && timed == 1 && locks == 3 && delay >= 0 && delay <= 28);
        unsigned sample = 0, blended = 0, predicted = 0, held = 0, pid = 0;
        assert(status >> sample >> blended >> predicted >> held >> pid);
        status.close();
        assert(pid == GetCurrentProcessId() && blended + held + sample > 0);
        pico::TraceLink trace;
        assert(trace.open(pid));
        pico::MotionTrace snapshot;
        assert(trace.read(snapshot) && snapshot.count > 8);
        const auto& last = snapshot[snapshot.count-1];
        assert(last.valid == 7 && std::abs(last.points[1].output.x - 1.f) < .0001f);
        packet.sampleMicros = 0;
        if (mode == L"--lan") {
            const auto settleUntil = GetTickCount64() + 300;
            do { frames(3, true); } while (GetTickCount64() < settleUntil);
            const auto before = runtime.pose(1).vecPosition[0];
            for (int n = 0; n < 12; ++n) {
                packet.joints[1].p.x += .001f;
                frames(1, true);
            }
            const auto locked = runtime.pose(1).vecPosition[0];
            std::cout << "After 12 mm of simulated drift, planted movement = " << 1000*(locked-before)
                      << " mm" << std::endl;
            assert(std::abs(before - locked) < .001f);
            assert(trace.read(snapshot));
            const auto& foot = snapshot[snapshot.count-1].points[1];
            assert(foot.raw.x - foot.output.x > .009f);
            // The compare event closes on console exit. Profiles never change.
            const auto raw = CreateEventW(nullptr, TRUE, TRUE, pico::compareEventName);
            assert(raw && GetLastError() != ERROR_ALREADY_EXISTS);
            const auto rawUntil = GetTickCount64() + 300;
            do { frames(3, true); } while (GetTickCount64() < rawUntil);
            assert(std::abs(runtime.pose(1).vecPosition[0] - (before + .012)) < .0005);
            CloseHandle(raw);
            const auto restoredUntil = GetTickCount64() + 300;
            do { frames(3, true); } while (GetTickCount64() < restoredUntil);
            assert(std::abs(runtime.pose(1).vecPosition[0] - before) < .001);
            std::cout << "Live preview, contact hold and reversible raw comparison passed.\n";
        }
    }
    ++packet.spaceEpoch;
    packet.status = pico::Status::ObjectTracking;
    packet.validMask = 0;
    packet.objectMask = 3;
    packet.objectIds[0] = 20;
    packet.objectIds[1] = 40;
    packet.objects[0] = {{0,0.1f,0},{0,0,0,1}};
    packet.objects[1] = {{0,0.2f,0},{0,0,0,1}};
    frames(42, true);
    assert(runtime.serials.size() == 5 && !runtime.pose(0).deviceIsConnected);
    assert(runtime.pose(3).poseIsValid && std::abs(runtime.pose(3).vecPosition[1] - 0.1) < 1e-5);
    std::swap(packet.objectIds[0], packet.objectIds[1]);
    std::swap(packet.objects[0], packet.objects[1]);
    frames(5, true);
    assert(runtime.serials.size() == 5 && std::abs(runtime.pose(3).vecPosition[1] - 0.1) < 1e-5);
    Sleep(400);
    driver->RunFrame();
    assert(!runtime.pose(3).deviceIsConnected && !runtime.pose(3).poseIsValid);
    standby.close();
    driver->Cleanup();
    assert(driver->Init(&runtime) == VRInitError_None);
    driver->RunFrame();
    driver->Cleanup();
    assert(!std::filesystem::exists(settings / L"status.txt"));
    FreeLibrary(library);
    closesocket(socketHandle);
    WSACleanup();
}
