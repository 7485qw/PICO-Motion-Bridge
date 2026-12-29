#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace pico {

struct Role {
    const char* id;
    const char* steamRole;
    unsigned joint;
};

// Indices from XrBodyJointBD. The IDs and ordering are part of the protocol.
inline constexpr Role roles[] = {
    {"waist", "Waist", 0},
    {"left_foot", "LeftFoot", 10}, {"right_foot", "RightFoot", 11},
    {"left_knee", "LeftKnee", 4}, {"right_knee", "RightKnee", 5},
    {"left_elbow", "LeftElbow", 18}, {"right_elbow", "RightElbow", 19},
    {"chest", "Chest", 9},
    {"left_ankle", "LeftAnkle", 7}, {"right_ankle", "RightAnkle", 8},
    {"left_shoulder", "LeftShoulder", 16}, {"right_shoulder", "RightShoulder", 17},
    {"left_wrist", "LeftWrist", 20}, {"right_wrist", "RightWrist", 21},
};
inline constexpr auto roleCount = sizeof(roles) / sizeof(Role);
inline constexpr uint32_t roleMask = (1u << roleCount) - 1;
inline constexpr uint32_t defaultMask = 7;
inline constexpr uint16_t defaultPort = 47982;
inline constexpr uint64_t magic = 0x3230524B544C5350; // PSLTKR02
inline constexpr uint64_t ackMagic = 0x32304B43414C5350; // PSLACK02
inline constexpr uint64_t lanMagic = 0x3330524B544C5350; // PSLTKR03
inline constexpr uint64_t lanAckMagic = 0x33304B43414C5350; // PSLACK03
// A second LAN acknowledgement advertises support for the optional OpenXR clock.
// An older PC only sends the ordinary acknowledgement and keeps receiving v3 packets.
inline constexpr uint32_t clockCapability = 0x314B4C43; // CLK1
inline constexpr uint32_t maxPhysical = 6;
inline constexpr size_t objectCount = 3;
using Key = std::array<uint8_t, 16>;
// Public seed for integrity checks and stable object IDs in LAN mode. It is not a credential.
inline constexpr Key lanChecksumSeed{'P','I','C','O','-','L','A','N','-','T','R','A','C','K','0','3'};

enum class Status : uint32_t {
    Searching, ExtensionUnavailable, TrackerError, Calibrate, Tracking, Paused,
    BodyLost, ObjectWaiting, ObjectTracking, ObjectUnavailable
};

struct Vec {
    float x, y, z;
};

struct Quat {
    float x, y, z, w;
};

struct Pose {
    Vec p;
    Quat q;
};

// Android arm64 and Windows x64 share little-endian IEEE 754 and this layout.
struct Packet {
    uint64_t signature;
    uint64_t streamId;
    uint32_t sequence;
    uint32_t spaceEpoch;
    Status status;
    int32_t xrResult;
    uint32_t validMask;
    uint32_t headValid;
    Pose head;
    Pose joints[roleCount];
    uint32_t physicalCount; // 0 means unavailable, otherwise actual count plus one.
    uint32_t objectMask;
    int32_t bodyMessage; // PICO status message, -1 when unavailable.
    uint64_t objectIds[objectCount];
    Pose objects[objectCount];
    uint32_t sampleMicros; // Low 32 bits of the OpenXR pose time in us. Zero selects arrival timing.
    uint64_t tag;
};
static_assert(sizeof(Packet) == 592);
static_assert(sizeof(Pose) == 28);

inline bool sameMotion(const Packet& a, const Packet& b) {
    if (a.status != b.status || a.streamId != b.streamId || a.spaceEpoch != b.spaceEpoch) return false;
    if (b.status == Status::Tracking) {
        if (a.validMask != b.validMask || !b.validMask) return false;
        for (size_t i = 0; i < roleCount; ++i)
            if ((b.validMask & (1u << i)) && std::memcmp(&a.joints[i], &b.joints[i], sizeof(Pose))) return false;
        return true;
    }
    if (b.status != Status::ObjectTracking || a.objectMask != b.objectMask || !b.objectMask) return false;
    for (size_t i = 0; i < objectCount; ++i) {
        if (!(b.objectMask & (1u << i))) continue;
        if (a.objectIds[i] != b.objectIds[i] || std::memcmp(&a.objects[i], &b.objects[i], sizeof(Pose))) return false;
    }
    return true;
}

struct Ack {
    uint64_t signature;
    uint64_t streamId;
    uint32_t sequence;
    uint32_t reserved;
    uint64_t tag;
};
static_assert(sizeof(Ack) == 32);

inline uint64_t rotateLeft(uint64_t value, unsigned shift) {
    return (value << shift) | (value >> (64 - shift));
}

inline uint64_t sipHash(const uint8_t* bytes, size_t length, const Key& key) {
    uint64_t key0, key1;
    std::memcpy(&key0, key.data(), 8);
    std::memcpy(&key1, key.data() + 8, 8);
    uint64_t a = key0 ^ 0x736f6d6570736575ULL, b = key1 ^ 0x646f72616e646f6dULL;
    uint64_t c = key0 ^ 0x6c7967656e657261ULL, d = key1 ^ 0x7465646279746573ULL;
    const auto round = [&] {
        a += b; b = rotateLeft(b, 13) ^ a; a = rotateLeft(a, 32);
        c += d; d = rotateLeft(d, 16) ^ c;
        a += d; d = rotateLeft(d, 21) ^ a;
        c += b; b = rotateLeft(b, 17) ^ c; c = rotateLeft(c, 32);
    };
    const auto absorb = [&](uint64_t value) {
        d ^= value;
        round();
        round();
        a ^= value;
    };
    size_t offset = 0;
    for (; offset + 8 <= length; offset += 8) {
        uint64_t word;
        std::memcpy(&word, bytes + offset, 8);
        absorb(word);
    }
    uint64_t last = uint64_t(length & 255) << 56;
    for (size_t i = 0; offset + i < length; ++i) last |= uint64_t(bytes[offset + i]) << (8 * i);
    absorb(last);
    c ^= 255;
    for (unsigned i = 0; i < 4; ++i) round();
    return a ^ b ^ c ^ d;
}

inline uint64_t tag(const Packet& packet, const Key& key) {
    return sipHash(reinterpret_cast<const uint8_t*>(&packet), sizeof(Packet) - sizeof(packet.tag), key);
}

inline uint64_t tag(const Ack& ack, const Key& key) {
    return sipHash(reinterpret_cast<const uint8_t*>(&ack), sizeof(Ack) - sizeof(ack.tag), key);
}

inline float dot(Quat a, Quat b) {
    return a.x*b.x + a.y*b.y + a.z*b.z + a.w*b.w;
}
inline Quat normal(Quat q) {
    const auto length = std::sqrt(dot(q, q));
    return {q.x/length, q.y/length, q.z/length, q.w/length};
}
inline bool valid(Pose pose) {
    const auto squared = dot(pose.q, pose.q);
    return squared > 0.8f && squared < 1.2f && std::abs(pose.p.x) < 100 &&
           std::abs(pose.p.y) < 100 && std::abs(pose.p.z) < 100;
}
inline Vec operator+(Vec a, Vec b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
inline Vec operator-(Vec a, Vec b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }
inline Vec operator*(Vec a, float s) { return {a.x*s, a.y*s, a.z*s}; }
inline float length(Vec a) { return std::sqrt(a.x*a.x + a.y*a.y + a.z*a.z); }
inline Quat conjugate(Quat q) { return {-q.x, -q.y, -q.z, q.w}; }
inline Quat multiply(Quat a, Quat b) {
    return {a.w*b.x+a.x*b.w+a.y*b.z-a.z*b.y, a.w*b.y-a.x*b.z+a.y*b.w+a.z*b.x,
            a.w*b.z+a.x*b.y-a.y*b.x+a.z*b.w, a.w*b.w-a.x*b.x-a.y*b.y-a.z*b.z};
}
inline Vec rotate(Quat q, Vec v) {
    const auto r = multiply(multiply(q, {v.x, v.y, v.z, 0}), conjugate(q));
    return {r.x, r.y, r.z};
}
inline Pose compose(Pose a, Pose b) {
    return {a.p + rotate(a.q, b.p), multiply(a.q, b.q)};
}
inline Pose inverse(Pose pose) {
    const auto q = conjugate(pose.q);
    return {rotate(q, pose.p * -1), q};
}
inline Quat mix(Quat a, Quat b, float weight) {
    const auto sign = dot(a,b) < 0 ? -1.f : 1.f;
    const auto other = 1.f - weight;
    return normal({other*a.x + sign*weight*b.x, other*a.y + sign*weight*b.y,
                   other*a.z + sign*weight*b.z, other*a.w + sign*weight*b.w});
}

inline bool validPacket(const Packet& packet, const Key& key, uint64_t signature = magic) {
    if (packet.signature != signature || packet.streamId == 0 || (signature != lanMagic && packet.sampleMicros) ||
        packet.tag != tag(packet, key) || packet.headValid > 1 ||
        (packet.validMask & ~roleMask) || packet.status > Status::ObjectUnavailable ||
        (packet.headValid && !valid(packet.head)) ||
        (packet.status != Status::Tracking && packet.validMask != 0) ||
        packet.physicalCount > maxPhysical + 1 || packet.objectMask >= (1u << objectCount) ||
        (packet.status != Status::ObjectTracking && packet.objectMask != 0)) return false;
    for (size_t i = 0; i < objectCount; ++i) {
        if (!(packet.objectMask & (1u << i))) continue;
        if (!packet.objectIds[i] || !valid(packet.objects[i])) return false;
        for (size_t j = 0; j < i; ++j) {
            if ((packet.objectMask & (1u << j)) && packet.objectIds[i] == packet.objectIds[j]) return false;
        }
    }
    return true;
}

} // namespace pico
