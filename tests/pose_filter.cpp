#include "../src/pose_filter.hpp"

#include <cassert>
#include <iomanip>
#include <iostream>

using namespace pico;
using namespace std::chrono_literals;

constexpr Quat identity{0, 0, 0, 1};
constexpr float pi = 3.14159265f;
const TimePoint origin{1s};

static void verifyTiming() {
    FilterSettings opts;
    opts.position = opts.rotation = FilterKind::Raw;
    opts.rejectSpikes = false;
    opts.resample = Resample::Interpolate;
    opts.bufferMs = 12;
    PoseFilter filter;
    filter.submit({{}, identity}, origin, opts);
    const auto q = rotationQuat({0, .6f, 0});
    filter.submit({{.03f, 0, 0}, q}, origin + 20ms, opts);
    const auto middle = filter.output(origin + 22ms, opts);
    assert(std::abs(middle.p.x - .015f) < 1e-5f);
    assert(std::abs(rotationVector(middle.q).y - .30f) < 1e-5f);
    assert(filter.output(origin + 35ms, opts).p.x == .03f);
    opts.resample = Resample::Predict;
    opts.predictionMs = 8;
    auto predicted = filter.output(origin + 28ms, opts);
    assert(predicted.p.x > .03f && predicted.p.x <= .065f);
    assert(length(predicted.p - filter.output(origin + 50ms, opts).p) < 1e-6f);
    assert(length(rotationVector(multiply(predicted.q, conjugate(q)))) <= .140001f);

    opts.resample = Resample::Direct;
    opts.rejectSpikes = true;
    filter.reset();
    filter.submit({{}, identity}, origin, opts);
    filter.submit({{2, 0, 0}, identity}, origin + 20ms, opts);
    assert(filter.output(origin + 22ms, opts).p.x == 0);
    filter.submit({{.01f, 0, 0}, identity}, origin + 40ms, opts);
    assert(filter.output(origin + 42ms, opts).p.x == .01f);
    filter.submit({{2, 0, 0}, identity}, origin + 245ms, opts);
    assert(filter.output(origin + 245ms, opts).p.x == 2.f);
    filter.submit({{2, 0, 0}, {0, 0, 0, -1}}, origin + 270ms, opts);
    assert(std::abs(dot(filter.output(origin + 270ms, opts).q, identity)) > .999999f);
}

int main() {
    verifyTiming();
    constexpr int samples = 420;
    constexpr float hz = 35;
    constexpr float omega = 2 * pi * 1.2f;
    const char* names[] = {"Raw", "EMA", "One Euro", "Butterworth", "Average", "Weighted", "Median",
                          "Savitzky", "Alpha-beta", "Kalman", "Adaptive", "Spring"};
    std::cout << "Algorithm        Still RMS mm       Lag ms (1.2 Hz)   Max motion error m\n";
    std::cout << "35 Hz samples, 10 Hz cutoff/control, 5 samples, no explicit buffering or prediction.\n";
    for (int algorithm = 0; algorithm <= int(FilterKind::Spring); ++algorithm) {
        FilterSettings opts;
        opts.position = opts.rotation = FilterKind(algorithm);
        opts.rejectSpikes = false;
        opts.window = 5;
        PoseFilter still, moving;
        double variance = 0, inPhase = 0, quadrature = 0;
        float maxStep = 0;
        for (int i = 0; i < samples; ++i) {
            const float t = i / hz;
            const auto now = origin + std::chrono::microseconds(int(t * 1'000'000));
            const auto noise = .004f * std::cos(t * 2 * pi * 13) + .002f * std::sin(t * 2 * pi * 7);
            const auto angle = .7f * std::sin(t * omega);
            auto q = rotationQuat({0, angle, 0});
            if (i % 3 == 0) q = {-q.x, -q.y, -q.z, -q.w};
            still.submit({{noise, 0, 0}, rotationQuat({noise, 0, 0})}, now, opts);
            moving.submit({{.3f * std::sin(t * omega) + noise, 1, -.1f}, q}, now, opts);
            const auto a = still.output(now, opts);
            const auto b = moving.output(now, opts);
            assert(valid(a) && valid(b));
            assert(std::abs(dot(b.q, b.q) - 1) < 1e-5f);
            if (i < 70) continue;
            variance += a.p.x * a.p.x;
            inPhase += b.p.x * std::sin(t * omega);
            quadrature += b.p.x * std::cos(t * omega);
            maxStep = std::max(maxStep, length(b.p - Vec{.3f * std::sin(t * omega), 1, -.1f}));
        }
        const auto lag = -std::atan2(quadrature, inPhase) / omega;
        std::cout << std::left << std::setw(18) << names[algorithm] << std::right << std::fixed
                  << std::setprecision(2) << std::setw(12) << 1000 * std::sqrt(variance / (samples - 70))
                  << std::setw(19) << 1000 * lag << std::setw(27) << std::setprecision(3) << maxStep << '\n';
    }
}
