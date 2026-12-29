#include "../src/foot_lock.hpp"
#include "../src/pose_timing.hpp"

#include <cassert>
#include <iomanip>
#include <iostream>

using namespace pico;
using namespace std::chrono_literals;

namespace {
const auto start = TimePoint{10s};
constexpr Quat identity{0, 0, 0, 1};

struct Rig {
    explicit Rig(unsigned strength, float hz = 72) : interval(poseDuration(1 / hz)) {
        settings.position = settings.rotation = FilterKind::Raw;
        settings.footLock = strength;
        packet.validMask = 7 | (3u << BodyMotion::leftAnkle);
        packet.joints[0] = {{0, -.55f, 0}, identity};
        for (size_t side = 0; side < 2; ++side) {
            const float x = side ? .18f : -.18f;
            packet.joints[BodyMotion::leftFoot + side] = {{x, -1.54f, -.12f}, identity};
            packet.joints[BodyMotion::leftAnkle + side] = {{x, -1.48f, 0}, identity};
        }
    }

    BodyMotion::Output step() {
        time += interval;
        body.submit(packet, roles, time, settings);
        const auto poses = body.render(time, settings);
        if ((roles & packet.validMask & 0x102u) == 0x102u) {
            const auto before = packet.joints[8].p - packet.joints[1].p;
            const auto after = poses[8].pose.p - poses[1].pose.p;
            assert(length(before - after) < 1e-5f);
            assert(std::abs(packet.joints[1].p.y - poses[1].pose.p.y) < 1e-5f);
        }
        return poses;
    }

    void still(int n) { for (int i = 0; i < n; ++i) step(); }
    void shift(size_t side, Vec delta) {
        packet.joints[1+side].p = packet.joints[1+side].p + delta;
        packet.joints[8+side].p = packet.joints[8+side].p + delta;
    }

    PoseClock::duration interval;
    TimePoint time = start;
    FilterSettings settings{};
    Packet packet{};
    uint32_t roles = roleMask;
    BodyMotion body;
};

void drift(unsigned hz) {
    for (unsigned strength : {0u, 30u, 60u, 80u, 100u}) {
        Rig rig(strength, float(hz));
        rig.still(hz/2);
        assert(rig.body.locks() == (strength ? 3u : 0u));
        const float x = rig.step()[1].pose.p.x;
        for (unsigned i = 0; i < 2*hz; ++i) {
            rig.shift(0,{.04f / (2*hz),0,0});
            rig.step();
        }
        const float slip = rig.step()[1].pose.p.x - x;
        assert(std::abs(slip - .04f * (1.f - float(strength)*.01f)) < .00015f);
        if (hz == 72) std::cout << std::setw(3) << strength << "% lock, 40 mm input slide -> "
                                << std::fixed << std::setprecision(2) << 1000 * slip << " mm\n";
        rig.shift(0,{0,.032f,0});
        auto pose = rig.step();
        assert(rig.body.locks() == (strength ? 2u : 0u));
        assert(std::abs(pose[1].pose.p.y + 1.508f) < 1e-5f);
        // Horizontal compensation fades out smoothly. Never return to the
        // previous anchor when an elevated foot stops in mid-air.
        rig.still(hz);
        assert(rig.body.locks() == (strength ? 2u : 0u));
        assert(std::abs(rig.step()[1].pose.p.x - rig.packet.joints[1].p.x) < 1e-6f);
        rig.shift(0,{0,-.032f,0});
        rig.still(hz/2);
        assert(rig.body.locks() == (strength ? 3u : 0u));
        assert(std::abs(rig.step()[1].pose.p.x - rig.packet.joints[1].p.x) < 1e-6f);
    }
}

void pivotsAndSteps() {
    Rig rig(100);
    rig.still(30);
    assert(rig.body.locks()==3);
    // Roll onto the toes; the heel is allowed to rise.
    for (int i = 1; i <= 10; ++i) {
        rig.packet.joints[8].p.y += .004f;
        rig.packet.joints[1].q = rotationQuat({.02f*i,0,0});
        auto result = rig.step();
        assert(rig.body.locks() == 3);
        assert(std::abs(rotationVector(result[1].pose.q).x - .02f*i) < 1e-5f);
        assert(std::abs(result[8].pose.p.y - rig.packet.joints[8].p.y) < 1e-6f);
    }
    rig.packet.joints[1].q = rotationQuat({.1f,.5f,0});
    rig.step();
    assert(rig.body.locks()==2);
    rig.still(30);
    rig.shift(1,{.019f,0,0});
    const auto result = rig.step();
    assert(!(rig.body.locks() & 2));
    assert(std::abs(result[2].pose.p.x - .199f) < 1e-6f);
    rig.still(45);
    assert(rig.body.locks()==3);
    for (int i = 0; i < 35; ++i) {
        rig.shift(0,{.005f,0,0});
        rig.step();
    }
    assert(rig.body.locks()==2);
    assert(std::abs(rig.step()[1].pose.p.x - rig.packet.joints[1].p.x) < 1e-5f);
    rig.shift(0,{0,.05f,0});
    rig.shift(1,{0,.05f,0});
    rig.still(30);
    assert(rig.body.locks()==0);
}

void missingAndReset() {
    Rig rig(80);
    rig.still(28);
    assert(rig.body.locks()==3);
    rig.packet.validMask = 5 | (1u << 9);
    rig.step();
    assert(rig.body.locks()==2);
    rig.packet.validMask = 7;
    rig.roles = 6;
    rig.still(30);
    assert(rig.body.locks()==3);
    rig.time += 200ms;
    rig.step();
    assert(!rig.body.locks());
    rig.still(35);
    rig.body.reset();
    assert(!rig.body.active() && !rig.body.locks());
    rig.packet.validMask = rig.roles = 3u << 8;
    rig.still(30);
    assert(rig.body.locks()==3);
    rig.settings.footLock = 0;
    rig.step();
    assert(!rig.body.locks());
    rig.shift(0,{.04f,0,0});
    assert(std::abs(rig.step()[8].pose.p.x + .14f) < 1e-6f);
}

void shuffleAndRelock(unsigned hz) {
    Rig rig(100, float(hz));
    rig.still(hz / 2);
    assert(rig.body.locks() == 3);
    for (unsigned i = 0; i < hz / 3; ++i) {
        rig.shift(0, {.12f / hz, 0, 0});
        rig.step();
    }
    assert(rig.body.locks() == 2);
    assert(std::abs(rig.step()[1].pose.p.x - rig.packet.joints[1].p.x) < .001f);
    rig.still(hz / 2);
    assert(rig.body.locks() == 3);
}
}

int main() {
    for (auto hz : {30u,35u,60u,72u,90u,120u}) {
        drift(hz);
        shuffleAndRelock(hz);
    }
    pivotsAndSteps();
    missingAndReset();
    std::cout << "Independent stance, roll, pivot, slide, jump, missing points, ankle-only and reset passed.\n";
}
