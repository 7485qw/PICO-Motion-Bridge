#include "../src/pose_timing.hpp"
#include "../src/foot_lock.hpp"

#include <cassert>
#include <iomanip>
#include <iostream>
#include <vector>

using namespace pico;
using namespace std::chrono_literals;

namespace {
constexpr float pi = 3.14159265359f, omega = 2 * pi * 1.2f;
const TimePoint origin{1s};

Pose pose(float x, float angle = 0) {
    return {{x, 0, 0}, rotationQuat({0, angle, 0})};
}

struct Metrics {
    double still, angle, lag, roughness, repeats;
};

// Same packets and 90 Hz observation instants in every run. The old path
// gets ideal receive times (no additional RunFrame polling delay).
Metrics replay(const FilterSettings& settings, int hz, bool legacy, bool stamped, bool uneven = true) {
    BodyMotion still, moving;
    PoseTimeline clock;
    std::vector<float> positions;
    double jitter = 0, mean = 0, angleJitter = 0, inPhase = 0, quadrature = 0, roughness = 0;
    int repeats = 0;
    int seq = 0;
    const auto arrivalTime = [&](int n) {
        const double variation = .0025 * std::sin(n * 1.73) + .0015 * std::sin(n * .64);
        return double(n) / hz + .005 + (uneven ? variation + (n % 67 == 10 ? .008 : 0.) : 0.);
    };
    for (int frame = 0; frame < 12 * 180; ++frame) {
        const double at = double(frame) / 180;
        const auto now = origin + poseDuration(at);
        while (arrivalTime(seq) <= at) {
            const float t = float(seq) / hz;
            const float noise = .004f * std::cos(2*pi*13*t) + .002f * std::sin(2*pi*7*t);
            const auto arrival = origin + poseDuration(arrivalTime(seq));
            const uint32_t micros = 0xfffe0000u + uint32_t(std::llround(1e6 * seq / hz));
            const auto time = legacy ? arrival : clock.accept(arrival, seq, stamped ? micros : 0);
            Packet packet{};
            packet.validMask = 2;
            packet.joints[1] = pose(noise, noise * 4);
            still.submit(packet, 2, time, settings);
            auto sample = pose(.22f * std::sin(omega*t) + noise, .75f * std::sin(omega*t));
            if (seq % 3 == 1) sample.q = {-sample.q.x, -sample.q.y, -sample.q.z, -sample.q.w};
            packet.joints[1] = sample;
            moving.submit(packet, 2, time, settings);
            ++seq;
            if (uneven && seq % 113 == 32) ++seq;
        }
        if (!still.active()) continue;
        const auto target = clock.target(now, settings);
        const auto render = [&](BodyMotion& track) {
            return track.render(target, settings)[1].pose;
        };
        const auto a = render(still), b = render(moving);
        assert(valid(a) && valid(b) && std::abs(dot(b.q,b.q) - 1) < 1e-5f);
        if (frame % 2 || frame < 360) continue;
        jitter += a.p.x * a.p.x;
        mean += a.p.x;
        const auto angle = rotationVector(a.q).y;
        angleJitter += angle * angle;
        inPhase += b.p.x * std::sin(omega * at);
        quadrature += b.p.x * std::cos(omega * at);
        positions.push_back(b.p.x);
    }
    const double lag = -std::atan2(quadrature, inPhase) / omega;
    const auto n = positions.size();
    for (size_t i = 2; i < n; ++i) {
        const auto residual = [&](size_t k) {
            return positions[k] - .22 * std::sin(omega * (2. + double(k)/90 - lag));
        };
        const double difference = residual(i) - 2*residual(i-1) + residual(i-2);
        roughness += difference * difference;
        if (std::abs(positions[i] - positions[i-1]) < .000001f) ++repeats;
    }
    // A planted foot can have a small fixed anchor bias. Report its jitter
    // around that point and check absolute bias separately.
    mean /= n;
    assert(std::abs(mean) < .004);
    return {1000 * std::sqrt(std::max(0., jitter / n - mean*mean)), 180 / pi * std::sqrt(angleJitter / n), lag * 1000,
            1000 * std::sqrt(roughness / (n-2)), 100. * repeats / (n-2)};
}

void testCurve() {
    auto settings = recording;
    settings.position = settings.rotation = FilterKind::Raw;
    settings.rejectSpikes = false;
    PoseFilter curve;
    curve.submit(pose(.1f, 2.95f), origin, settings);
    curve.submit(pose(.5f, 3.12f), origin + 17ms, settings);
    curve.submit(pose(.3f, 3.30f), origin + 41ms, settings);
    curve.submit(pose(.3f, 3.30f), origin + 60ms, settings);
    float prior = 0, lastAngle = 0;
    for (int i = 0; i <= 60; ++i) {
        const auto result = curve.render(origin + std::chrono::milliseconds(i), settings).pose;
        assert(valid(result));
        assert(result.p.x >= .099999f && result.p.x <= .500001f);
        if (i > 0 && i <= 17) assert(result.p.x >= prior - 1e-6f);
        if (i > 17) assert(result.p.x <= prior + 1e-6f);
        const float angle = rotationVector(multiply(result.q, conjugate(pose(0,2.95f).q))).y;
        assert(angle >= lastAngle - 1e-5f && angle <= .35001f);
        lastAngle = angle;
        prior = result.p.x;
    }
    curve.reset();
    for (int i = 0; i < 4; ++i) curve.submit(pose(i * .02f), origin + i*20ms, everyday);
    const auto ahead = curve.render(origin + 72ms, everyday);
    assert(ahead.source == PoseSource::Predicted && ahead.pose.p.x > .06f);
    const auto capped = curve.render(origin + 100ms, everyday);
    assert(capped.source == PoseSource::Held && capped.pose.p.x < .096f);
    assert(length(capped.pose.p - curve.render(origin + 300ms, everyday).pose.p) < 1e-6f);
    curve.submit(pose(.06f), origin + 80ms, everyday);
    assert(curve.render(origin + 96ms, everyday).pose.p.x < .061f);
    curve.submit(pose(.03f), origin + 100ms, everyday);
    assert(curve.render(origin + 110ms, everyday).pose.p.x < .035f);
    curve.submit(pose(-.6f), origin + 400ms, everyday);
    assert(curve.render(origin + 390ms, everyday).pose.p.x == -.6f);
}

void testClock() {
    PoseTimeline clock;
    const auto a = clock.accept(origin, 0xfffffffeu, 0xfffff000u);
    const auto b = clock.accept(origin + 21ms, 0xffffffffu, 0xfffff000u + 14000u);
    const auto c = clock.accept(origin + 22ms, 0, 0xfffff000u + 28000u);
    assert(std::abs(seconds(b,a) - .014f) < .0005f && std::abs(seconds(c,b) - .014f) < .0005f);
    assert(clock.jitter() > 0 && clock.timestamped());
    const auto later = clock.accept(origin + 57ms, 2, 0xfffff000u + 56000u);
    assert(std::abs(seconds(later,c) - .028f) < .0005f);
    auto previous = clock.target(origin + 57ms, everyday);
    for (int i = 1; i <= 200; ++i) {
        auto now = origin + 57ms + 10ms*i;
        if (i % 3 == 0) clock.accept(now, 2 + i / 3, 0);
        auto target = clock.target(now, everyday);
        assert(target > previous && target <= now && now - target <= 28ms);
        previous = target;
    }
    assert(!clock.timestamped());
    assert(clock.accept(origin + 3s, 124, 0) == origin + 3s);
}

void testStepping() {
    for (const auto& settings : {everyday, dance, planted, recording, unevenLan}) {
        PoseFilter feet;
        for (int n = 0; n < 70; ++n) feet.submit(pose(.002f * (n % 2 ? 1.f : -1.f)), origin + n*14ms, settings);
        feet.submit({{0,.035f,0}, rotationQuat({.2f,0,0})},origin + 980ms,settings);
        auto lifted = feet.render(origin + 980ms, settings).pose;
        assert(lifted.p.y > .020f && rotationVector(lifted.q).x > .11f);
        feet.submit(pose(.9f),origin + 994ms,settings);
        assert(feet.render(origin + 994ms, settings).pose.p.x < .01f);
        feet.submit(pose(.01f),origin + 1008ms,settings);
        assert(feet.render(origin + 1008ms, settings).pose.p.x < .02f);
    }
}

// Some runtimes send two display frames for one body sample. Run a clean
// continuous sweep so speed changes caused by repeated poses are measurable.
double duplicateSweep(int rate, int repeat) {
    PoseFilter filter;
    PoseTimeline clock;
    float last = 0;
    double sum = 0;
    int count = 0, sequence = 0;
    for (int tick = 0; tick < 6*180; ++tick) {
        const auto now = origin + poseDuration(double(tick)/180);
        while (sequence * 180 <= tick * rate) {
            const auto at = origin + poseDuration(double(sequence)/rate);
            const auto time = clock.accept(at, uint32_t(sequence), uint32_t(1 + sequence * 1000000 / rate),
                                           sequence % repeat != 0);
            const float x = .55f * float(sequence - sequence % repeat) / rate;
            if (!clock.skipDuplicate()) filter.submit(pose(x), time, everyday);
            ++sequence;
        }
        const float x = filter.render(clock.target(now, everyday), everyday).pose.p.x;
        if (tick >= 180) {
            const float error = 180 * (x - last) - .55f;
            sum += error * error;
            ++count;
        }
        last = x;
    }
    return std::sqrt(sum / count);
}

void testDroppedBursts() {
    PoseTimeline clock;
    auto now = origin;
    auto previous = now;
    for (uint32_t i = 0; i < 600; ++i) {
        const auto dt = (i/40) % 2 ? 14ms : 42ms;
        if (i % 11 == 1) now += 2*dt;
        else if (i % 11 != 2) now += dt;
        const auto sample = clock.accept(now, i, 0);
        assert(sample > previous && seconds(sample, previous) < .12f);
        assert(std::abs(seconds(now, sample)) < .055f);
        previous = sample;
    }
}
}

int main() {
    testClock();
    testCurve();
    testStepping();
    testDroppedBursts();
    for (int rate : {60, 72, 90, 120}) {
        const auto normal = duplicateSweep(rate, 1), twice = duplicateSweep(rate, 2);
        assert(normal < .001 && twice < .001);
        std::cout << "Constant-speed error (m/s), " << rate << " Hz unique: " << normal
                  << ", repeated twice: " << twice << '\n';
    }
    FilterSettings old;
    old.positionHz = 14; old.rotationHz = 16; old.positionBeta = 4; old.rotationBeta = 1;
    old.bufferMs = 18; old.resample = Resample::Interpolate;

    std::cout << "Input    Mode             Still mm   Deg   Lag ms   Step RMS mm   Repeats %\n";
    for (int hz : {30,35,45,60,72,90,120}) {
        const auto report = [hz](const char* name, Metrics m) {
            std::cout << std::fixed << std::setprecision(2) << std::setw(4) << hz << " Hz  "
                      << std::left << std::setw(18) << name << std::right << std::setw(6) << m.still
                      << std::setw(7) << m.angle << std::setw(9) << m.lag << std::setw(13) << m.roughness
                      << std::setw(11) << m.repeats << '\n';
        };
        const auto baseline = replay(old, hz, true, false);
        const auto smart = replay(everyday, hz, false, true);
        const auto compatible = replay(everyday, hz, false, false);
        const auto quick = replay(dance, hz, false, true);
        const auto steady = replay(planted, hz, false, true);
        const auto smooth = replay(recording, hz, false, true);
        report("1.4.1 18ms", baseline);
        report("Smart/old APK", compatible);
        report("Smart", smart);
        report("Dance", quick);
        report("Steady feet", steady);
        report("Recording", smooth);
        assert(smart.still < baseline.still && smart.angle < baseline.angle);
        assert(steady.still < baseline.still && quick.lag < baseline.lag);
        assert(smart.roughness < baseline.roughness && smart.lag < baseline.lag);
        assert(compatible.roughness < baseline.roughness && compatible.lag < baseline.lag);
    }
}
