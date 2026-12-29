#pragma once

#include "pose_timing.hpp"

namespace pico {

struct TracePoint {
    Vec raw, output;
};

// A 2.5 second position preview. The Win32 console reads the same ring
// via a page-file backed mapping, independently of the disk status summary.
struct MotionTrace {
    struct Frame {
        uint32_t valid = 0;
        TracePoint points[3]{};
    };
    static constexpr size_t capacity = 150;
    static constexpr unsigned rate = 60;
    std::array<Frame, capacity> frames{};
    size_t count = 0, next = 0;

    void clear() {
        count = next = 0;
        scheduled = {};
    }

    bool add(const Frame& frame, TimePoint now) {
        if (now < scheduled) return false;
        const auto step = poseDuration(1. / rate);
        scheduled = (scheduled + step <= now ? now : scheduled) + step;
        frames[next] = frame;
        next = (next + 1) % capacity;
        count = std::min(count + 1, capacity);
        return true;
    }

    const Frame& operator[](size_t index) const {
        return frames[(next + capacity - count + index) % capacity];
    }
private:
    TimePoint scheduled{};
};

} // namespace pico
