#pragma once

#include "pose_filter.hpp"

namespace pico {

// PICO's Foot and Ankle are two points on one foot. Use their relative lift
// to transfer support along the foot. Do not assume LOCAL.y == floor height.
struct FootPoints {
    Pose foot{}, ankle{};
    unsigned available = 0;

    Vec support(float front) const { return blend(ankle.p, foot.p, front); }
    static FootPoints from(const Pose* toe, const Pose* heel) {
        if (!toe && !heel) return {};
        return {toe ? *toe : *heel, heel ? *heel : *toe, (toe ? 1u : 0u) | (heel ? 2u : 0u)};
    }
};

inline Vec horizontal(Vec v) { return {v.x, 0, v.z}; }

class FootLock {
public:
    void reset() { *this = {}; }
    bool locked() const { return planted_; }

    void observe(const FootPoints& points, const FootPoints& other, TimePoint at, unsigned percent) {
        if (!percent || !points.available) {
            reset();
            return;
        }
        const float dt = seconds(at, last_);
        const float floor = referenceHeight(points, other);
        if (points.available != lastPoints_.available || dt <= 0 || dt > .12f) {
            reset();
            floor_ = floor;
            rest_ = lastPoints_ = points;
            last_ = at;
            return;
        }
        last_ = at;
        const float strength = percent * .01f;
        // A low, slowly rising envelope rejects brief jumps. Correct the
        // reference faster when the second foot reaches a lower support.
        floor_ += std::clamp(floor - floor_, -.18f * dt, .003f * dt);
        const float gain = lowPassGain(4, dt);
        const auto rawVelocity = (points.support(.5f) - lastPoints_.support(.5f)) * (1 / dt);
        velocity_ = blend(velocity_, rawVelocity, gain);
        trend_ = blend(trend_, velocity_, gain);
        const float speed = length(horizontal(trend_));
        const float height = points.foot.p.y - floor_;
        const auto turn = rotationVector(multiply(points.foot.q, conjugate(lastPoints_.foot.q)));
        angular_ = blend(angular_, turn * (1 / dt), gain);
        const float spin = length(angular_);
        const auto jump = points.support(.5f) - lastPoints_.support(.5f);
        lastPoints_ = points;

        if (!planted_) {
            const bool grounded = height < .027f && height > -.04f && std::abs(trend_.y) < .11f;
            const bool quiet = speed < .045f + .033f * strength && spin < 1.6f;
            if (!grounded || !quiet || length(jump) > .018f) {
                still_ = 0;
                return;
            }
            if (still_ == 0) rest_ = points;
            still_ += dt;
            const float weight = dt / still_;
            rest_.foot.p = blend(rest_.foot.p, points.foot.p, weight);
            rest_.ankle.p = blend(rest_.ankle.p, points.ankle.p, weight);
            if (still_ >= .115f - .055f * strength) {
                planted_ = true;
                front_ = .5f;
                transition_ = at;
            }
            return;
        }

        const float toeRise = points.foot.p.y - rest_.foot.p.y;
        const float heelRise = points.ankle.p.y - rest_.ankle.p.y;
        const float roll = heelRise - toeRise;
        const float transfer = ramp(.005f, .030f, std::abs(roll));
        front_ += gain * (.5f + std::copysign(.5f * transfer, roll) - front_);
        const auto drift = horizontal(points.support(front_) - rest_.support(front_));
        const float pivot = length(rotationVector(multiply(points.foot.q, conjugate(rest_.foot.q))));
        const bool lifted = std::min(toeRise, heelRise) > .012f + .010f * strength ||
                            std::min(toeRise, heelRise) < -.04f ||
                            (height > .055f && heelRise > .015f);
        const bool travelling = speed > .09f + .095f * strength || length(drift) > .025f + .075f * strength;
        // A deliberate low shuffle can stay below the fast release threshold.
        // Require persistent travel away from the pin rather than one noisy delta.
        const float distance = length(drift);
        const bool sliding = distance > .005f && dot(trend_, drift) > distance * (.042f + .04f * strength);
        slidingTime_ = sliding ? slidingTime_ + dt : 0;
        const bool turning = pivot > .24f + .22f * strength || spin > 4.5f;
        const bool stepping = length(horizontal(jump)) > .012f && length(horizontal(rawVelocity)) > .43f;
        if (lifted || travelling || turning || stepping || slidingTime_ >= .055f) {
            planted_ = false;
            transition_ = at;
            still_ = 0;
            slidingTime_ = 0;
            releaseOffset_ = offset_;
            releaseSeconds_ = std::clamp(length(releaseOffset_) / 1.5f, .018f, .065f);
        }
    }

    // Feed the same XZ correction to the foot and ankle. Height, orientation,
    // leg length along the foot, and all other tracked joints stay independent.
    Vec correction(const FootPoints& rendered, TimePoint target, unsigned percent) {
        if (!percent || !rendered.available || rendered.available != lastPoints_.available) return {};
        const float elapsed = seconds(target, transition_);
        if (!planted_) {
            offset_ = releaseOffset_ * (1 - ramp(0, releaseSeconds_, elapsed));
        } else {
            const auto delta = horizontal(rest_.support(front_) - rendered.support(front_));
            offset_ = delta * (.01f * percent * ramp(0, .040f, elapsed));
        }
        return offset_;
    }

private:
    static float referenceHeight(const FootPoints& points, const FootPoints& other) {
        if (points.available & other.available & 1u) return std::min(points.foot.p.y, other.foot.p.y);
        if (points.available == 2 && (other.available & 2u)) return std::min(points.ankle.p.y, other.ankle.p.y);
        return points.foot.p.y;
    }

    FootPoints lastPoints_{}, rest_{};
    TimePoint last_{}, transition_{};
    Vec offset_{}, releaseOffset_{};
    Vec velocity_{}, trend_{}, angular_{};
    float front_ = .5f, still_ = 0, slidingTime_ = 0, floor_ = 0, releaseSeconds_ = .025f;
    bool planted_ = false;
};

class BodyMotion {
public:
    static constexpr size_t leftFoot = 1, leftAnkle = 8;
    static_assert(roles[leftFoot].joint == 10 && roles[leftFoot + 1].joint == 11 &&
                  roles[leftAnkle].joint == 7 && roles[leftAnkle + 1].joint == 8);
    using Output = std::array<RenderedPose, roleCount>;

    void unlock() {
        for (auto& foot : feet_) foot.reset();
    }

    void reset() {
        for (auto& filter : filters_) filter.reset();
        unlock();
        active_ = 0;
    }

    void submit(const Packet& packet, uint32_t rolesMask, TimePoint at, const FilterSettings& settings) {
        uint32_t wanted = rolesMask;
        if (settings.footLock) {
            constexpr uint32_t feet = (3u << leftFoot) | (3u << leftAnkle);
            if (wanted & feet) wanted |= feet;
        }
        active_ = packet.validMask & wanted;
        for (size_t i = 0; i < roleCount; ++i) {
            const auto bit = 1u << i;
            if ((active_ & bit) && valid(packet.joints[i])) {
                filters_[i].submit(packet.joints[i], at, settings);
            } else {
                active_ &= ~bit;
                filters_[i].reset();
            }
        }
        if (!settings.footLock) {
            if (locks()) unlock();
            return;
        }
        FootPoints samples[2]{};
        for (size_t side = 0; side < 2; ++side) {
            const auto get = [&](size_t first) -> const Pose* {
                const auto& filter = filters_[first + side];
                return filter.ready() ? &filter.raw() : nullptr;
            };
            samples[side] = FootPoints::from(get(leftFoot), get(leftAnkle));
        }
        for (size_t side = 0; side < 2; ++side) {
            const auto outputMask = (1u << (leftFoot + side)) | (1u << (leftAnkle + side));
            if (rolesMask & active_ & outputMask)
                feet_[side].observe(samples[side], samples[1 - side], at, settings.footLock);
            else feet_[side].reset();
        }
    }

    Output render(TimePoint target, const FilterSettings& settings) {
        Output result{};
        for (size_t i = 0; i < roleCount; ++i) {
            if (active_ & (1u << i)) result[i] = filters_[i].render(target, settings);
        }
        if (!settings.footLock) return result;
        for (size_t side = 0; side < 2; ++side) {
            const auto get = [&](size_t first) -> Pose* {
                const auto i = first + side;
                return active_ & (1u << i) ? &result[i].pose : nullptr;
            };
            auto* toe = get(leftFoot);
            auto* ankle = get(leftAnkle);
            const auto points = FootPoints::from(toe, ankle);
            const auto correction = feet_[side].correction(points, target, settings.footLock);
            if (toe) toe->p = toe->p + correction;
            if (ankle) ankle->p = ankle->p + correction;
        }
        return result;
    }

    uint32_t active() const { return active_; }
    unsigned locks() const { return unsigned(feet_[0].locked()) | (unsigned(feet_[1].locked()) << 1); }

private:
    std::array<PoseFilter, roleCount> filters_{};
    std::array<FootLock, 2> feet_{};
    uint32_t active_ = 0;
};

} // namespace pico
