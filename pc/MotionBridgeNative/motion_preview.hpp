#pragma once

#include "../../src/foot_lock.hpp"
#include "../../src/motion_trace.hpp"

namespace bridge {

// The same engine used by the driver, fed a short synthetic step. Only
// regenerate when the settings change, never on the Win32 paint path.
inline pico::MotionTrace previewMotion(const pico::FilterSettings& settings) {
    using namespace pico;
    BodyMotion body;
    PoseTimeline timeline;
    MotionTrace trace;
    Packet packet{};
    packet.validMask = 7;
    const auto epoch = TimePoint{} + std::chrono::seconds(10);
    unsigned sequence = 0;
    // Warm up the contact estimator before the first visible sample.
    for (int i = -int(settings.outputHz / 2); trace.count < MotionTrace::capacity; ++i) {
        const auto t = double(i) / settings.outputHz;
        const auto now = epoch + poseDuration(t);
        while (double(sequence) / 35. <= t + .5) {
            const float at = float(sequence) / 35.f - .5f;
            const float sway = .004f * std::sin(68.f * at) + .002f * std::cos(49.f * at);
            const float drift = .042f * ramp(0, .9f, at);
            const float step = ramp(1.f, 1.42f, at);
            const float lift = .105f * std::sin(step * 3.14159265f);
            const float slide = drift + .075f * step + .025f * ramp(1.58f, 2.44f, at);
            packet.joints[0] = {{.045f*step + sway, .9f + lift * .19f, -.18f*step}, {0,0,0,1}};
            packet.joints[1] = {{slide + sway, lift + .3f*sway, -.19f*step + sway}, {0,0,0,1}};
            packet.joints[2] = {{.21f - drift - sway, .3f*sway, drift + sway}, {0,0,0,1}};
            const auto instant = epoch + poseDuration(at);
            const auto time = timeline.accept(instant, sequence, 1 + uint32_t(1e6 * sequence / 35.));
            body.submit(packet, 7, time, settings);
            ++sequence;
        }
        const auto poses = body.render(timeline.target(now, settings), settings);
        if (t < double(trace.count) / MotionTrace::rate) continue;
        auto& frame = trace.frames[trace.count++];
        frame.valid = 7;
        for (size_t j = 0; j < 3; ++j) frame.points[j] = {packet.joints[j].p, poses[j].pose.p};
    }
    return trace;
}
}
