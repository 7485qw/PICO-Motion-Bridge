#pragma once

#include "pose_filter.hpp"

namespace pico {

inline PoseClock::duration poseDuration(double seconds) {
    return std::chrono::duration_cast<PoseClock::duration>(std::chrono::duration<double>(seconds));
}

// One clock for the whole skeleton. Only differences between the two clocks
// matter. The absolute OpenXR timestamp is unrelated to the PC's steady clock.
class PoseTimeline {
public:
    void reset() { *this = {}; }

    TimePoint accept(TimePoint arrival, uint32_t sequence, uint32_t stamp, bool repeated = false) {
        const uint32_t count = sequence - lastSequence_;
        const float elapsed = seconds(arrival, lastArrival_);
        if (!used_ || !count || count > 24 || elapsed > .12f || elapsed < 0)
            return start(arrival, sequence, stamp);

        observeCadence(repeated, count);
        // Unsigned differences work across the ~72 minute microsecond wrap.
        const float sourceDelta = float(stamp - lastStamp_) * 1e-6f;
        const bool timed = stamp && lastStamp_ && sourceDelta >= .001f && sourceDelta <= .12f;
        const auto& oldest = history_[(next_ + history_.size() - used_) % history_.size()];
        const float observed = seconds(arrival, oldest.arrival) / float(sequence - oldest.sequence);
        const float perFrame = timed ? sourceDelta / float(count) : observed;
        if (perFrame >= .003f && perFrame <= .08f) {
            const float gain = used_ < 4 ? 1.f / float(used_) : timed ? .15f : .22f;
            interval_ += gain * (perFrame - interval_);
        }

        // Older senders have no pose timestamp. Estimate their cadence over
        // several packets rather than interpreting a burst as extreme speed.
        const float step = timed ? sourceDelta : interval_ * float(count);
        const float error = seconds(arrival, sample_) - step;
        const float correction = std::clamp(error * (timed ? .025f : .10f), -step * .12f, step * .12f);
        // The headset can change cadence abruptly when entering Steam Link.
        // Pull a lagging clock towards arrival without creating a fake gap
        // or resetting a planted foot. Drain bursts in sequence, never backwards.
        const float bound = timed ? .045f : .018f;
        const float drift = error - std::clamp(error, -bound, bound);
        const float advance = std::clamp(step + correction + drift * .65f, .0005f, .119f);
        sample_ += poseDuration(advance);
        // RFC 3550 interarrival variation, in seconds. Bound the effect of
        // one missing run so an isolated loss cannot fill the entire buffer.
        jitter_ += (std::min(.045f, std::abs(elapsed - step)) - jitter_) / 16.f;
        remember(arrival, sequence, stamp);
        return sample_;
    }

    TimePoint target(TimePoint now, const FilterSettings& settings) {
        float wanted = 0;
        const float cap = settings.bufferMs * .001f;
        if (settings.resample == Resample::Smart) {
            const auto cadence = interval_ * stride();
            const auto lead = std::min(settings.predictionMs * .001f, cadence * .60f);
            wanted = std::min(cap, cadence - lead + jitter_ * 1.35f);
        } else if (settings.resample == Resample::Interpolate || settings.resample == Resample::Cubic) {
            wanted = cap;
        }
        // A sudden delay change would move the playhead backwards. Slew it
        // at a fraction of wall time, using the same target for every role.
        if (!presented_ || settings.resample != Resample::Smart) {
            delay_ = wanted;
        } else {
            const float dt = std::max(0.f, seconds(now, rendered_));
            delay_ += std::clamp(wanted - delay_, -.065f * dt, .12f * dt);
        }
        presented_ = true;
        rendered_ = now;
        return now - poseDuration(delay_);
    }

    float jitter() const { return jitter_; }
    float delay() const { return delay_; }
    bool timestamped() const { return lastStamp_ != 0; }
    unsigned stride() const { return confidence_ >= 3 ? cycle_ : 1; }
    bool skipDuplicate() const { return repeats_ > 0 && repeats_ < stride(); }

private:
    struct Arrival { TimePoint arrival; uint32_t sequence; };

    // Some runtimes repeat each body sample for multiple display frames. Only
    // infer a lower cadence after three identical patterns of change and hold.
    // Once a hold outlasts the learned pattern, treat it as a real stop.
    void observeCadence(bool repeated, uint32_t count) {
        if (count != 1) {
            repeats_ = 0;
            return;
        }
        if (repeated) {
            repeats_ = std::min(3u, repeats_ + 1);
            if (repeats_ == 3) confidence_ = 0;
            return;
        }
        const auto period = repeats_ + 1;
        repeats_ = 0;
        if (period == cycle_) confidence_ = std::min(5u, confidence_ + 1);
        else if (confidence_ >= 3) --confidence_;
        else {
            cycle_ = period <= 3 ? period : 1;
            confidence_ = 1;
        }
    }

    void remember(TimePoint arrival, uint32_t sequence, uint32_t stamp) {
        lastSequence_ = sequence;
        lastStamp_ = stamp;
        lastArrival_ = arrival;
        history_[next_] = {arrival, sequence};
        next_ = (next_ + 1) % history_.size();
        used_ = std::min(used_ + 1, history_.size());
    }

    TimePoint start(TimePoint arrival, uint32_t sequence, uint32_t stamp) {
        reset();
        sample_ = arrival;
        remember(arrival, sequence, stamp);
        return sample_;
    }

    std::array<Arrival, 16> history_{};
    size_t next_ = 0, used_ = 0;
    TimePoint lastArrival_{}, sample_{}, rendered_{};
    uint32_t lastSequence_ = 0, lastStamp_ = 0;
    unsigned repeats_ = 0, cycle_ = 1, confidence_ = 0;
    float interval_ = 1.f / 72, jitter_ = 0, delay_ = 0;
    bool presented_ = false;
};

} // namespace pico
