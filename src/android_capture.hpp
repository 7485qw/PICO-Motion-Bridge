#pragma once

#include "pico_motion.hpp"

#include <android/log.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <mutex>

namespace pico::android {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

inline pico::Pose fromXr(const XrPosef& pose) {
    return {{pose.position.x, pose.position.y, pose.position.z},
            {pose.orientation.x, pose.orientation.y, pose.orientation.z, pose.orientation.w}};
}

class Sender {
public:
    Sender(in_addr ipv4, uint16_t port, const pico::Key& key) : Sender(ipv4, port, key, false) {}
    Sender(in_addr ipv4, uint16_t port) : Sender(ipv4, port, pico::lanChecksumSeed, true) {}
    Sender(const Sender&) = delete;
    Sender& operator=(const Sender&) = delete;

private:
    Sender(in_addr ipv4, uint16_t port, const pico::Key& key, bool lan) : key_(key), lan_(lan) {
        peer_.sin_family = AF_INET;
        peer_.sin_addr = ipv4;
        peer_.sin_port = htons(port);
    }

public:
    bool send(pico::Packet& packet, XrTime poseTime) {
        if (!peer_.sin_port || !peer_.sin_addr.s_addr) return false;
        if (socket_ < 0) {
            socket_ = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
            if (socket_ < 0) return false;
            if (connect(socket_, reinterpret_cast<const sockaddr*>(&peer_), sizeof(peer_)) != 0) {
                close(socket_);
                socket_ = -1;
                return false;
            }
        }
        if (!stream_) {
            int entropy = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
            if (entropy < 0) return false;
            const auto count = read(entropy, &stream_, sizeof(stream_));
            close(entropy);
            if (count != sizeof(stream_) || !stream_) {
                stream_ = 0;
                return false;
            }
        }
        packet.signature = lan_ ? pico::lanMagic : pico::magic;
        packet.streamId = stream_;
        packet.sequence = ++sequence_;
        // New receivers advertise this extension. Stop using it on a driver
        // downgrade or reconnect if the advertisement is no longer renewed.
        packet.sampleMicros = 0;
        if (lan_ && poseTime > 0 && Clock::now() < clockUntil_) {
            packet.sampleMicros = static_cast<uint32_t>(poseTime / 1000);
            if (!packet.sampleMicros) packet.sampleMicros = 1;
        }
        packet.tag = pico::tag(packet, key_);
        const bool sent = ::send(socket_, &packet, sizeof(packet), MSG_DONTWAIT) == sizeof(packet);
        for (unsigned i = 0; i < 4; ++i) {
            pico::Ack ack{};
            const auto count = recv(socket_, &ack, sizeof(ack), MSG_DONTWAIT | MSG_TRUNC);
            if (count < 0) break;
            if (count == sizeof(ack) && ack.signature == (lan_ ? pico::lanAckMagic : pico::ackMagic) && ack.streamId == stream_ &&
                (!ack.reserved || (lan_ && ack.reserved == pico::clockCapability)) &&
                sequence_ - ack.sequence < 180 && ack.tag == pico::tag(ack, key_)) {
                receivedAt_ = Clock::now();
                if (ack.reserved == pico::clockCapability) clockUntil_ = receivedAt_ + 2s;
            }
        }
        return sent;
    }

    bool receiverOnline() const { return Clock::now() - receivedAt_ < 2s; }

    uint64_t objectId(const pico::TrackerSerial& serial) const {
        const auto* bytes = reinterpret_cast<const uint8_t*>(serial.value);
        const auto length = strnlen(serial.value, sizeof(serial.value));
        const auto value = pico::sipHash(bytes, length, key_);
        return value ? value : 1;
    }

    ~Sender() { if (socket_ >= 0) close(socket_); }

private:
    int socket_ = -1;
    sockaddr_in peer_{};
    pico::Key key_{};
    bool lan_;
    uint64_t stream_ = 0;
    uint32_t sequence_ = 0;
    Clock::time_point receivedAt_{}, clockUntil_{};
};

struct Capture {
    Capture(in_addr ipv4, uint16_t port, const pico::Key& key) : sender(ipv4, port, key) {}
    Capture(in_addr ipv4, uint16_t port) : sender(ipv4, port) {}

    PFN_xrCreateReferenceSpace createSpace = nullptr;
    PFN_xrLocateSpace locateSpace = nullptr;
    PFN_xrDestroySpace destroySpace = nullptr;
    std::mutex lock;
    Sender sender;
    XrInstance instance = XR_NULL_HANDLE;
    XrSession session = XR_NULL_HANDLE;
    XrSpace base = XR_NULL_HANDLE;
    XrSpace localSpace = XR_NULL_HANDLE;
    XrBodyTrackerBD tracker = XR_NULL_HANDLE;
    PFN_xrCreateBodyTrackerBD create = nullptr;
    PFN_xrDestroyBodyTrackerBD destroy = nullptr;
    PFN_xrLocateBodyJointsBD locate = nullptr;
    pico::GetBodyState getBodyState = nullptr;
    pico::GetMotionConnections getConnections = nullptr;
    pico::GetMotionMode getMode = nullptr;
    pico::GetMotionLocations getLocations = nullptr;
    pico::ConnectionState motion{-1, {}};
    unsigned epoch = 0;
    XrTime lastTime = 0, resetTime = 0;
    Clock::time_point lastSend{}, lastAttempt{};
    Clock::time_point nextMotionQuery{}, nextStatusQuery{};
    int32_t mode = -1, bodyState = -1, bodyMessage = -1;
    bool bodyAvailable = false, running = false;

    void releaseBody() {
        if (tracker && destroy) destroy(tracker);
        tracker = XR_NULL_HANDLE;
        lowerBodyOnly = false;
        lastAttempt = {};
        createResult = XR_SUCCESS;
    }

    void clearSession() {
        releaseBody();
        if (localSpace && destroySpace) destroySpace(localSpace);
        localSpace = XR_NULL_HANDLE;
        session = XR_NULL_HANDLE;
        base = XR_NULL_HANDLE;
        lastTime = resetTime = 0;
        nextMotionQuery = nextStatusQuery = {};
        mode = bodyState = bodyMessage = -1;
        motion.count = -1;
        running = false;
        ++epoch;
    }

    void readMotionState(Clock::time_point now) {
        if (now < nextMotionQuery) return;
        nextMotionQuery = now + 750ms;
        int32_t newMode = -1;
        if (getMode && XR_SUCCEEDED(getMode(instance, &newMode)) &&
            (newMode == 0 || newMode == 1) && newMode != mode) {
            mode = newMode;
            bodyState = bodyMessage = -1;
            nextStatusQuery = {};
            ++epoch;
            if (mode == 1) releaseBody();
        }
        pico::ConnectionState fresh{};
        if (getConnections && XR_SUCCEEDED(getConnections(instance, &fresh)) &&
            fresh.count >= 0 && fresh.count <= int32_t(pico::maxPhysical)) {
            motion = fresh;
        } else {
            motion.count = -1;
        }
    }

    void collectObjects(XrSpace space, XrTime time, pico::Packet& packet) {
        packet.status = pico::Status::ObjectWaiting;
        if (!getLocations) {
            packet.status = pico::Status::ObjectUnavailable;
            return;
        }
        if (motion.count <= 0) return;
        if (!createSpace || !locateSpace) return;
        if (!localSpace) {
            const XrReferenceSpaceCreateInfo desc{XR_TYPE_REFERENCE_SPACE_CREATE_INFO, nullptr,
                                                  XR_REFERENCE_SPACE_TYPE_LOCAL, {{0,0,0,1},{}}};
            packet.xrResult = createSpace(session, &desc, &localSpace);
            if (XR_FAILED(packet.xrResult)) return;
        }
        XrSpaceLocation relative{XR_TYPE_SPACE_LOCATION, nullptr, 0, {}};
        packet.xrResult = locateSpace(localSpace, space, time, &relative);
        constexpr auto flags = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        auto offset = fromXr(relative.pose);
        if (XR_FAILED(packet.xrResult) || (relative.locationFlags & flags) != flags ||
            !pico::valid(offset)) return;
        offset.q = pico::normal(offset.q);
        size_t slot = 0;
        for (int32_t i = 0; i < motion.count && slot < pico::objectCount; ++i) {
            if (!motion.serials[i].value[0]) continue;
            pico::MotionLocations locations{};
            locations.confidence = 255;
            const auto result = getLocations(instance, time, &motion.serials[i], &locations);
            if (XR_FAILED(result)) {
                packet.xrResult = result;
                continue;
            }
            auto pose = fromXr(locations.local.pose);
            if (locations.confidence > 1 || !pico::valid(pose)) continue;
            const auto id = sender.objectId(motion.serials[i]);
            const auto end = packet.objectIds + slot;
            if (std::find(packet.objectIds, end, id) != end) continue;
            pose.q = pico::normal(pose.q);
            packet.objectIds[slot] = id;
            packet.objects[slot] = pico::compose(offset, pose);
            packet.objectMask |= 1u << slot++;
        }
        if (packet.objectMask) packet.status = pico::Status::ObjectTracking;
    }

    pico::Packet sample(XrSpace space, XrTime time, const pico::Pose* head, Clock::time_point now) {
        if (base != space || (resetTime && time >= resetTime)) {
            base = space;
            if (time >= resetTime) resetTime = 0;
            ++epoch;
        }
        if (running) readMotionState(now);
        pico::Packet packet{};
        packet.bodyMessage = -1;
        packet.physicalCount = motion.count >= 0 ? uint32_t(motion.count) + 1 : 0;
        packet.spaceEpoch = epoch;
        if (head && pico::valid(*head)) {
            packet.head = *head;
            packet.headValid = 1;
        }
        if (!running) {
            packet.status = pico::Status::Paused;
        } else if (mode == 1) {
            collectObjects(space, time, packet);
        } else if (!bodyAvailable) {
            packet.status = pico::Status::ExtensionUnavailable;
        } else {
            if (getBodyState && now >= nextStatusQuery) {
                nextStatusQuery = now + 500ms;
                int32_t state = -1, message = -1;
                if (XR_SUCCEEDED(getBodyState(instance, &state, &message))) {
                    bodyState = state;
                    bodyMessage = message;
                }
            }
            packet.bodyMessage = bodyMessage;
            if (!tracker && now - lastAttempt >= 1s) {
                lastAttempt = now;
                XrBodyTrackerCreateInfoBD createInfo{XR_TYPE_BODY_TRACKER_CREATE_INFO_BD, nullptr,
                                                    XR_BODY_JOINT_SET_FULL_BODY_JOINTS_BD};
                auto result = create(session, &createInfo, &tracker);
                if (result == XR_ERROR_FEATURE_UNSUPPORTED || result == XR_ERROR_VALIDATION_FAILURE) {
                    createInfo.jointSet = XR_BODY_JOINT_SET_BODY_WITHOUT_ARM_BD;
                    result = create(session, &createInfo, &tracker);
                    lowerBodyOnly = XR_SUCCEEDED(result);
                }
                if (XR_FAILED(result)) {
                    tracker = XR_NULL_HANDLE;
                    __android_log_print(ANDROID_LOG_WARN, "PicoSteamTrack",
                                        "xrCreateBodyTrackerBD: %d", result);
                }
                createResult = result;
            }
            if (tracker) {
                const XrBodyJointsLocateInfoBD locateInfo{XR_TYPE_BODY_JOINTS_LOCATE_INFO_BD,
                                                         nullptr, space, time};
                std::array<XrBodyJointLocationBD, XR_BODY_JOINT_COUNT_BD> joints{};
                const uint32_t jointCount = lowerBodyOnly ? XR_BODY_JOINT_WITHOUT_ARM_COUNT_BD : XR_BODY_JOINT_COUNT_BD;
                XrBodyJointLocationsBD locations{XR_TYPE_BODY_JOINT_LOCATIONS_BD, nullptr, XR_FALSE,
                                                jointCount, joints.data()};
                packet.xrResult = locate(tracker, &locateInfo, &locations);
                packet.status = bodyMessage == 1 || bodyMessage == 2 || bodyState == 0
                    ? pico::Status::Calibrate : pico::Status::BodyLost;
                if (XR_SUCCEEDED(packet.xrResult)) {
                    constexpr auto validFlags = XR_SPACE_LOCATION_POSITION_VALID_BIT |
                                                XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
                    constexpr auto trackedFlags = XR_SPACE_LOCATION_POSITION_TRACKED_BIT |
                                                  XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
                    for (size_t i = 0; i < pico::roleCount; ++i) {
                        const auto index = pico::roles[i].joint;
                        if (index >= locations.jointLocationCount) continue;
                        const auto& joint = joints[index];
                        const auto pose = fromXr(joint.pose);
                        if ((joint.locationFlags & validFlags) != validFlags ||
                            ((joint.locationFlags & trackedFlags) != trackedFlags &&
                             !locations.allJointPosesTracked) || !pico::valid(pose)) continue;
                        packet.joints[i] = pose;
                        packet.validMask |= 1u << i;
                    }
                    if (packet.validMask) packet.status = pico::Status::Tracking;
                } else if (bodyState != 0 && bodyMessage != 1 && bodyMessage != 2) {
                    packet.status = pico::Status::TrackerError;
                }
            } else {
                packet.status = pico::Status::TrackerError;
                packet.xrResult = createResult;
            }
        }
        return packet;
    }

    XrResult createResult = XR_SUCCESS;
    bool lowerBodyOnly = false;
};

} // namespace pico::android
