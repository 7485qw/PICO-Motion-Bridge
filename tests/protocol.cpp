#include "../src/alignment.hpp"

#include <cassert>
#include <limits>

using namespace pico;

int main() {
    Key key{};
    uint8_t input[64]{};
    for (size_t i = 0; i < key.size(); ++i) key[i] = uint8_t(i);
    for (size_t i = 0; i < sizeof(input); ++i) input[i] = uint8_t(i);
    assert(sipHash(input, 0, key) == 0x726fdb47dd0e0e31ULL);
    assert(sipHash(input, 1, key) == 0x74f839c593dc67fdULL);
    assert(sipHash(input, 15, key) == 0xa129ca6149be45e5ULL);
    assert(sipHash(input, 63, key) == 0x958a324ceb064572ULL);

    Packet frame{};
    frame.signature = magic;
    frame.streamId = 1;
    frame.status = Status::Tracking;
    frame.head = {{0,1.7f,0}, {0,0,0,1}};
    frame.headValid = 1;
    frame.tag = tag(frame, key);
    assert(validPacket(frame, key));
    auto timed = frame;
    timed.sampleMicros = 0xffffff00u;
    timed.tag = tag(timed, key);
    assert(!validPacket(timed, key));
    timed.signature = lanMagic;
    timed.tag = tag(timed, lanChecksumSeed);
    assert(validPacket(timed, lanChecksumSeed, lanMagic));
    timed.sampleMicros++;
    assert(!validPacket(timed, lanChecksumSeed, lanMagic));
    auto duplicate = frame;
    duplicate.validMask = 1;
    duplicate.joints[0] = frame.head;
    auto changed = duplicate;
    ++changed.sequence;
    changed.head.p.x = .2f;
    assert(sameMotion(duplicate, changed));
    changed.joints[0].p.z = .02f;
    assert(!sameMotion(duplicate, changed));
    frame.sequence++;
    assert(!validPacket(frame, key));
    frame.validMask = 1u << roleCount;
    frame.tag = tag(frame, key);
    assert(!validPacket(frame, key));
    frame.validMask = 0;
    frame.head.p.x = std::numeric_limits<float>::infinity();
    frame.tag = tag(frame, key);
    assert(!validPacket(frame, key));
    frame.head.p.x = 0;
    frame.physicalCount = 3;
    frame.status = Status::ObjectTracking;
    frame.objectMask = 1;
    frame.objects[0] = {{0, 0.5f, -0.8f}, {0,0,0,1}};
    frame.objectIds[0] = 17;
    frame.tag = tag(frame, key);
    assert(validPacket(frame, key));
    frame.objectMask |= 2;
    frame.objects[1] = frame.objects[0];
    frame.objectIds[1] = frame.objectIds[0];
    frame.tag = tag(frame, key);
    assert(!validPacket(frame, key));
    frame.objectIds[1] = 21;
    frame.tag = tag(frame, key);
    assert(validPacket(frame, key));
    auto objects = frame;
    assert(sameMotion(frame, objects));
    objects.objectIds[0]++;
    assert(!sameMotion(frame, objects));
    frame.status = Status::Tracking;
    frame.tag = tag(frame, key);
    assert(!validPacket(frame, key));

    const Pose origin{{2, 0.2f, 0.8f}, normal({0, 0.38f, 0, 0.92f})};
    const Pose xrHead{{0, 1.7f, 0}, {0,0,0,1}};
    const Pose foot{{0.2f, 0, -0.3f}, {0,0,0,1}};
    Alignment alignment;
    alignment.sample(xrHead, compose(origin, xrHead));
    assert(!alignment.ready());
    for (int i = 0; i < 24; ++i) alignment.sample(xrHead, compose(origin, xrHead));
    assert(alignment.ready());
    assert(length(alignment.transform(foot).p - compose(origin, foot).p) < 1e-4f);
    assert(dot(alignment.transform(foot).q, origin.q) > 0.9999f);
    for (int i = 0; i < 50; ++i) alignment.sample(xrHead, xrHead);
    assert(!alignment.ready());
    for (int i = 0; i < 24; ++i) alignment.sample(xrHead, xrHead);
    assert(alignment.ready());
    assert(length(alignment.transform(foot).p - foot.p) < 1e-4f);
    alignment.reset();
    assert(!alignment.ready());
}
