#pragma once

#include "protocol.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <filesystem>
#include <locale>

namespace pico {

using PoseClock = std::chrono::steady_clock;
using TimePoint = PoseClock::time_point;
enum class FilterKind {
    Raw, Ema, OneEuro, Butterworth, Average, Weighted, Median, Savitzky, AlphaBeta, Kalman,
    Adaptive, Spring
};
enum class Resample { Direct, Interpolate, Predict, Cubic, Smart };
inline constexpr unsigned outputRates[] = {90, 120, 144, 180, 240};
inline constexpr wchar_t filterSettingsFile[] = L"filters-v2.txt";
inline constexpr wchar_t compareEventName[] = L"Local\\PicoMotionBridgeRawPreview";

struct FilterSettings {
    FilterKind position = FilterKind::OneEuro, rotation = FilterKind::OneEuro;
    Resample resample = Resample::Direct;
    float positionHz = 10, rotationHz = 12, positionBeta = 3, rotationBeta = .7f;
    unsigned window = 3, bufferMs = 28, predictionMs = 8;
    bool rejectSpikes = true;
    unsigned stability = 55;
    unsigned footLock = 0;
    unsigned outputHz = 180;

    bool operator==(const FilterSettings& o) const {
        return position == o.position && rotation == o.rotation && resample == o.resample &&
            positionHz == o.positionHz && rotationHz == o.rotationHz &&
            positionBeta == o.positionBeta && rotationBeta == o.rotationBeta &&
            window == o.window && bufferMs == o.bufferMs && predictionMs == o.predictionMs &&
            rejectSpikes == o.rejectSpikes && stability == o.stability &&
            footLock == o.footLock && outputHz == o.outputHz;
    }
};

constexpr FilterSettings smartTracking(unsigned stability = 55, unsigned buffer = 28,
                                       unsigned prediction = 16, unsigned lock = 80) {
    FilterSettings value;
    value.position = value.rotation = FilterKind::Adaptive;
    value.resample = Resample::Smart;
    value.stability = stability;
    value.bufferMs = buffer;
    value.predictionMs = prediction;
    value.footLock = lock;
    return value;
}

inline constexpr auto everyday = smartTracking();
inline constexpr auto rawTracking = [] {
    FilterSettings value;
    value.position = value.rotation = FilterKind::Raw;
    value.rejectSpikes = false;
    return value;
}();
inline constexpr auto dance = smartTracking(28, 12, 21, 38);
inline constexpr auto planted = smartTracking(86, 36, 6, 100);
inline constexpr auto recording = [] {
    auto settings = smartTracking(65, 34, 0);
    settings.resample = Resample::Cubic;
    return settings;
}();
inline constexpr auto unevenLan = smartTracking(54, 48, 4);

inline bool loadFilterSettings(const std::filesystem::path& path, FilterSettings& out) {
    std::ifstream file(path);
    file.imbue(std::locale::classic());
    unsigned version, p, r, t, spike;
    FilterSettings value;
    if (!(file >> version >> p >> r >> t >> value.positionHz >> value.rotationHz
               >> value.positionBeta >> value.rotationBeta >> value.window >> value.bufferMs
               >> value.predictionMs >> spike) || (version != 1 && version != 2) ||
        p > unsigned(FilterKind::Spring) || r > unsigned(FilterKind::Spring) ||
        t > unsigned(Resample::Smart) || spike > 1 ||
        !(value.positionHz >= 1 && value.positionHz <= 24 &&
          value.rotationHz >= 1 && value.rotationHz <= 24 &&
          value.positionBeta >= 0 && value.positionBeta <= 20 &&
          value.rotationBeta >= 0 && value.rotationBeta <= 20) ||
        value.window < 3 || value.window > 7 || value.window % 2 == 0 ||
        value.bufferMs > 55 || value.predictionMs > 24) return false;
    if (version == 1) {
        if (p > unsigned(FilterKind::Kalman) || r > unsigned(FilterKind::Kalman) ||
            t > unsigned(Resample::Predict) || value.bufferMs > 40 || value.predictionMs > 16) return false;
    } else {
        if (!(file >> value.stability >> value.footLock >> value.outputHz) ||
            value.stability > 100 || value.footLock > 100 ||
            std::find(std::begin(outputRates), std::end(outputRates), value.outputHz) == std::end(outputRates))
            return false;
    }
    value.position = FilterKind(p);
    value.rotation = FilterKind(r);
    value.resample = Resample(t);
    value.rejectSpikes = spike == 1;
    out = value;
    return true;
}

inline bool readFilters(const std::filesystem::path& root, FilterSettings& settings) {
    const auto path = root / filterSettingsFile;
    std::error_code error;
    if (std::filesystem::exists(path, error)) return loadFilterSettings(path, settings);
    return !error && loadFilterSettings(root / L"filters.txt", settings);
}

inline float seconds(TimePoint a, TimePoint b) {
    return std::chrono::duration<float>(a - b).count();
}
inline Vec blend(Vec a, Vec b, float weight) { return a + (b - a) * weight; }
inline float dot(Vec a, Vec b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
inline float ramp(float lower, float upper, float x) {
    const float t = std::clamp((x - lower) / (upper - lower), 0.f, 1.f);
    return t*t*(3 - 2*t);
}
inline float lowPassGain(float hz, float dt) {
    const auto x = 6.283185307f * hz * dt;
    return x / (1 + x);
}
inline Vec limit(Vec v, float maxLength) {
    const auto n = length(v);
    return n > maxLength ? v * (maxLength / n) : v;
}

inline Vec rotationVector(Quat q) {
    if (q.w < 0) q = {-q.x, -q.y, -q.z, -q.w};
    const Vec vector{q.x, q.y, q.z};
    const auto n = length(vector);
    return vector * (n > 1e-6f ? 2 * std::atan2(n, q.w) / n : 2);
}
inline Quat rotationQuat(Vec v) {
    const auto angle = length(v);
    const auto factor = angle > 1e-6f ? std::sin(angle * .5f) / angle : .5f;
    return {v.x * factor, v.y * factor, v.z * factor, std::cos(angle * .5f)};
}
inline Quat spherical(Quat a, Quat b, float f) {
    const auto delta = rotationVector(multiply(b, conjugate(a)));
    return normal(multiply(rotationQuat(delta * f), a));
}

class SignalFilter {
public:
    void reset(Vec sample, TimePoint at) {
        *this = {};
        value_ = previousOutput_ = raw_ = previousRaw_ = sample;
        push(sample, at, 7);
    }

    // Re-express the orientation history about the new sample. Rotation
    // vectors cannot simply be subtracted when the axis of motion changes.
    void rebase(Quat inverseDelta, FilterKind kind) {
        const auto move = [&](Vec v) { return rotationVector(multiply(rotationQuat(v), inverseDelta)); };
        value_ = move(value_);
        previousOutput_ = move(previousOutput_);
        raw_ = rotationVector(inverseDelta);
        previousRaw_ = move(previousRaw_);
        if (kind >= FilterKind::Average && kind <= FilterKind::Savitzky) {
            for (size_t i = 0; i < used_; ++i) history_[i].value = move(history_[i].value);
        }
    }

    Vec step(Vec sample, TimePoint at, float dt, FilterKind kind, float hz, float beta,
             unsigned window, unsigned stability, bool angular) {
        if (kind >= FilterKind::Average && kind <= FilterKind::Savitzky) push(sample, at, window);
        Vec value = sample;
        switch (kind) {
        case FilterKind::Raw: break;
        case FilterKind::Ema:
            value = blend(value_, sample, lowPassGain(hz, dt));
            break;
        case FilterKind::OneEuro:
            derivative_ = blend(derivative_, (sample - raw_) * (1 / dt), lowPassGain(4, dt));
            value = blend(value_, sample, lowPassGain(hz + beta * length(derivative_), dt));
            break;
        case FilterKind::Butterworth:
            value = butterworth(sample, hz, dt);
            break;
        case FilterKind::Average:
        case FilterKind::Weighted:
            value = average(kind == FilterKind::Weighted);
            break;
        case FilterKind::Median:
            if (used_ >= 3) value = median();
            break;
        case FilterKind::Savitzky:
            if (used_ >= 5) value = endpointPolynomial(sample);
            break;
        case FilterKind::AlphaBeta:
        case FilterKind::Kalman:
            value = estimate(sample, hz, dt, kind == FilterKind::Kalman);
            break;
        case FilterKind::Adaptive:
            value = adaptive(sample, dt, float(stability) * .01f, angular);
            break;
        case FilterKind::Spring:
            value = spring(sample, dt, hz);
            break;
        }
        previousOutput_ = value_;
        previousRaw_ = raw_;
        value_ = value;
        raw_ = sample;
        return value;
    }

private:
    struct Sample { Vec value; TimePoint at; };

    Vec adaptive(Vec sample, float dt, float strength, bool angular) {
        // Small deviations around a pose see a slow, non-zero gain. Measure
        // both coherent speed and displacement so fast starts escape in one
        // sample, but alternating noise does not keep the filter wide open.
        const float radius = angular ? .008f + .042f * strength : .0015f + .009f * strength;
        const auto change = sample - raw_;
        const auto prior = derivative_;
        const bool reversing = dot(change, derivative_) < 0 && length(change) > 2.5f * radius;
        derivative_ = blend(derivative_, change * (1 / dt), lowPassGain(5, dt));
        if (strength <= 0) return sample;
        const auto residual = sample - value_;
        const float distance = length(residual) / radius;
        const float speed = length(derivative_) / radius;
        const float moving = std::max(ramp(.95f, 2.8f, distance), ramp(27, 57, speed));
        const float restHz = .65f + 8.f * (1 - strength) * (1 - strength);
        const float slow = lowPassGain(restHz, dt);
        const float response = (32.f + 87.f * (1 - strength) * (1 - strength)) * (reversing ? 2.35f : 1.f);
        const float fast = 1.f - std::exp(-response * dt);
        // Let a deliberate start or turn escape even at maximum smoothing.
        const float pulse = ramp(1.8f, 4.5f, length(change - prior * dt) / radius);
        const float alpha = std::max(slow + (fast - slow) * moving, pulse * .9f);
        // Recover lag only when recent velocity agrees with the measurement.
        const Vec predicted = limit(prior * dt, length(residual));
        const auto alignment = dot(residual, predicted) / (length(predicted) * length(residual) + 1e-9f);
        const float confidence = ramp(0.f, .7f, alignment) * ramp(.6f, 2.f, distance);
        return value_ + residual * alpha + predicted * ((1 - alpha) * confidence * moving * .83f);
    }

    Vec spring(Vec sample, float dt, float hz) {
        // Exact critically damped response to a held target for this interval.
        const float omega = 6.283185307f * hz;
        const float decay = std::exp(-omega * dt);
        const Vec offset = value_ - sample;
        const Vec slope = velocity_ + offset * omega;
        velocity_ = (velocity_ - slope * (omega * dt)) * decay;
        return sample + (offset + slope * dt) * decay;
    }

    void push(Vec value, TimePoint at, unsigned window) {
        used_ = std::min<unsigned>(used_ + 1, window);
        for (size_t i = used_ - 1; i > 0; --i) history_[i] = history_[i - 1];
        history_[0] = {value, at};
    }

    Vec butterworth(Vec sample, float hz, float dt) {
        // Limit coefficient movement under irregular packet arrival.
        nominalDt_ = nominalDt_ > 0 ? nominalDt_ + .08f * (dt - nominalDt_) : dt;
        const auto angle = 6.283185307f * std::min(hz * nominalDt_, .40f);
        const auto c = std::cos(angle);
        const auto a = std::sin(angle) * .707106781f;
        const auto b = (1 - c) * .5f;
        return ((sample + raw_ * 2 + previousRaw_) * b + value_ * (2 * c) -
                previousOutput_ * (1 - a)) * (1 / (1 + a));
    }

    Vec average(bool weighted) const {
        Vec result{};
        float total = 0;
        for (size_t i = 0; i < used_; ++i) {
            const auto weight = weighted ? float(used_ - i) : 1.f;
            result = result + history_[i].value * weight;
            total += weight;
        }
        return result * (1 / total);
    }

    Vec median() const {
        std::array<float, 7> x{}, y{}, z{};
        for (size_t i = 0; i < used_; ++i) {
            const auto v = history_[i].value;
            x[i] = v.x; y[i] = v.y; z[i] = v.z;
        }
        const auto middle = [&](auto& axis) {
            std::sort(axis.begin(), axis.begin() + used_);
            return (axis[used_ / 2] + axis[(used_ - 1) / 2]) * .5f;
        };
        return {middle(x), middle(y), middle(z)};
    }

    Vec endpointPolynomial(Vec latest) const {
        // Fit a quadratic over actual sample times and evaluate at the newest sample.
        const auto span = seconds(history_[0].at, history_[used_ - 1].at);
        if (span < .005f) return latest;
        float moments[5]{};
        Vec rhs[3]{};
        for (size_t i = 0; i < used_; ++i) {
            const auto x = seconds(history_[i].at, history_[0].at) / span;
            float weight = 1;
            for (size_t power = 0; power < 5; ++power) {
                moments[power] += weight;
                if (power < 3) rhs[power] = rhs[power] + history_[i].value * weight;
                weight *= x;
            }
        }
        const auto m0 = moments[0], m1 = moments[1], m2 = moments[2], m3 = moments[3], m4 = moments[4];
        const auto a = m2 * m4 - m3 * m3, b = m2 * m3 - m1 * m4, c = m1 * m3 - m2 * m2;
        const auto det = m0 * a + m1 * b + m2 * c;
        if (det < 1e-4f) return latest;
        const auto fit = (rhs[0] * a + rhs[1] * b + rhs[2] * c) * (1 / det);
        return latest + limit(fit - latest, 1.25f * length(history_[1].value - latest));
    }

    Vec estimate(Vec sample, float hz, float dt, bool kalman) {
        const auto g = 1 - std::exp(-6.283185307f * hz * dt);
        float a = g, b = .5f * g * g / dt;
        if (kalman) {
            // Constant velocity with continuous white acceleration. Measurement variance is normalized.
            const auto scale = 6.283185307f * hz * .45f;
            const auto noise = scale * scale * scale;
            const auto dt2 = dt * dt;
            const auto p00 = covariance00_ + 2 * dt * covariance01_ + dt2 * covariance11_ + noise * dt2 * dt / 3;
            const auto p01 = covariance01_ + dt * covariance11_ + noise * dt2 / 2;
            const auto p11 = covariance11_ + noise * dt;
            a = p00 / (p00 + 1);
            b = p01 / (p00 + 1);
            covariance00_ = a;
            covariance01_ = (1 - a) * p01;
            covariance11_ = std::max(p11 - b * p01, 0.f);
        }
        const auto prediction = value_ + velocity_ * dt;
        const auto residual = sample - prediction;
        velocity_ = velocity_ + residual * b;
        return prediction + residual * a;
    }

    std::array<Sample, 7> history_{};
    unsigned used_ = 0;
    Vec value_{}, previousOutput_{}, raw_{}, previousRaw_{}, derivative_{}, velocity_{};
    float nominalDt_ = 0, covariance00_ = 1, covariance01_ = 0, covariance11_ = 4;
};

// Nonuniform monotone Hermite interpolation. Harmonic-mean slopes flatten at
// a reversal and the one-sided endpoint is limited to the active segment.
struct PoseCurve {
    float before, span, after, fraction;

    static float slope(float a, float b, float ha, float hb) {
        if (a * b <= 0) return 0;
        const float w1 = 2*hb + ha, w2 = hb + 2*ha;
        return (w1 + w2) / (w1/a + w2/b);
    }

    static float endpoint(float d, float other, float h, float next) {
        const float tangent = d + (d - other) * (h / (h + next));
        if (tangent * d <= 0) return 0;
        return std::copysign(std::min(std::abs(tangent), 3 * std::abs(d)), d);
    }

    float offset(float previous, float delta, float following) const {
        if (std::abs(delta) < 1e-8f) return fraction * delta;
        const float d = delta / span;
        const float a = before > 0 ? previous / before : d;
        const float b = after > 0 ? following / after : d;
        const float start = before > 0 ? slope(a, d, before, span) : endpoint(d, b, span, after);
        const float end = after > 0 ? slope(d, b, span, after) : endpoint(d, a, span, before);
        const float t = fraction, u = 1 - t;
        return delta * t*t*(3 - 2*t) + span * t*u * (start*u - end*t);
    }

    Pose between(Pose previous, Pose a, Pose b, Pose following) const {
        const auto p = a.p - previous.p, d = b.p - a.p, n = following.p - b.p;
        const Vec change{offset(p.x, d.x, n.x), offset(p.y, d.y, n.y), offset(p.z, d.z, n.z)};
        // Ease progress along the shortest arc, using neighboring angular
        // speeds projected onto that arc. Never interpolate quaternion components.
        const auto arc = rotationVector(multiply(b.q, conjugate(a.q)));
        const float angle = length(arc);
        float f = fraction;
        if (angle > 1e-5f) {
            const auto axis = arc * (1 / angle);
            const auto incoming = rotationVector(multiply(a.q, conjugate(previous.q)));
            const auto outgoing = rotationVector(multiply(following.q, conjugate(b.q)));
            f = std::clamp(offset(dot(incoming, axis), angle, dot(outgoing, axis)) / angle, 0.f, 1.f);
        }
        return {a.p + change, normal(multiply(rotationQuat(arc * f), a.q))};
    }
};

enum class PoseSource { Sample, Interpolated, Predicted, Held };
struct RenderedPose {
    Pose pose;
    PoseSource source;
};

class PoseFilter {
public:
    void reset() { used_ = 0; skipped_ = false; }
    bool ready() const { return used_ != 0; }
    const Pose& raw() const { return lastRaw_; }

    void submit(Pose raw, TimePoint at, const FilterSettings& settings) {
        if (used_ && at <= lastInput_) return;
        lastInput_ = at;
        raw.q = normal(raw.q);
        const auto dt = used_ ? seconds(at, samples_[0].at) : 0;
        if (!used_ || dt > .12f) {
            seed(raw, at);
            return;
        }
        const auto delta = multiply(raw.q, conjugate(lastRaw_.q));
        const auto distance = length(raw.p - lastRaw_.p);
        const auto turn = length(rotationVector(delta));
        const bool spike = settings.rejectSpikes &&
            (distance > .05f + 12 * dt || turn > .4f + 25 * dt ||
             suspectJump(settings, dt, distance, turn));
        if (spike) {
            if (skipped_) seed(raw, at);
            else {
                skipped_ = true;
                velocity_ = angular_ = {};
            }
            return;
        }
        skipped_ = false;
        const auto step = std::max(.001f, dt);
        speeds_[rateIndex_] = distance / step;
        turns_[rateIndex_] = turn / step;
        rateIndex_ = (rateIndex_ + 1) % speeds_.size();
        Pose value;
        value.p = linear_.step(raw.p, at, step, settings.position, settings.positionHz,
                               settings.positionBeta, settings.window, settings.stability, false);
        rotation_.rebase(conjugate(delta), settings.rotation);
        const auto correction = rotation_.step({}, at, step, settings.rotation, settings.rotationHz,
                                               settings.rotationBeta, settings.window, settings.stability, true);
        value.q = normal(multiply(rotationQuat(limit(correction, 1.2f)), raw.q));
        const auto prev = samples_[0].pose;
        const auto gain = lowPassGain(13, step);
        velocity_ = blend(velocity_, (value.p - prev.p) * (1 / step), gain);
        angular_ = blend(angular_, rotationVector(multiply(value.q, conjugate(prev.q))) * (1 / step), gain);
        lastRaw_ = raw;
        push(value, at);
    }

    RenderedPose render(TimePoint target, const FilterSettings& s) {
        auto result = evaluate(target, s);
        const float dt = seconds(target, lastRendered_);
        // Reconcile the difference between a prediction and the next real
        // packet at the output rate. Skip the blend after a missed deadline.
        if (s.resample == Resample::Smart && rendered_ && s.stability > 0 &&
            dt > 0 && dt * s.outputHz < 2.25f) {
            const float tau = .00013f * s.stability;
            const float gain = 1 - std::exp(-dt / tau);
            if (s.position == FilterKind::Adaptive)
                result.pose.p = blend(renderedPose_.p, result.pose.p, gain);
            if (s.rotation == FilterKind::Adaptive)
                result.pose.q = spherical(renderedPose_.q, result.pose.q, gain);
        }
        lastRendered_ = target;
        rendered_ = true;
        renderedPose_ = result.pose;
        return result;
    }

    Pose output(TimePoint now, const FilterSettings& s) const {
        const bool buffered = s.resample == Resample::Interpolate || s.resample == Resample::Cubic;
        return evaluate(buffered ? now - std::chrono::milliseconds(s.bufferMs) : now, s).pose;
    }

private:
    RenderedPose evaluate(TimePoint target, const FilterSettings& s) const {
        const auto& newer = samples_[0];
        if (s.resample == Resample::Direct || used_ < 2) return {newer.pose, PoseSource::Sample};
        if (target < newer.at && s.resample != Resample::Predict) {
            for (size_t i = 1; i < used_; ++i) {
                const auto& a = samples_[i];
                const auto& b = samples_[i - 1];
                if (target < a.at) continue;
                const auto span = seconds(b.at, a.at);
                const auto f = seconds(target, a.at) / span;
                if (s.resample == Resample::Interpolate) {
                    return {{blend(a.pose.p, b.pose.p, f), spherical(a.pose.q, b.pose.q, f)},
                            PoseSource::Interpolated};
                }
                const auto& p = i + 1 < used_ ? samples_[i + 1] : a;
                const auto& n = i >= 2 ? samples_[i - 2] : b;
                const PoseCurve curve{seconds(a.at, p.at), span, seconds(n.at, b.at), f};
                return {curve.between(p.pose, a.pose, b.pose, n.pose), PoseSource::Interpolated};
            }
            return {samples_[used_ - 1].pose, PoseSource::Held};
        }
        if (target == newer.at) return {newer.pose, PoseSource::Sample};
        if ((s.resample == Resample::Predict || s.resample == Resample::Smart) &&
            !skipped_ && s.predictionMs && target > newer.at) {
            const float age = seconds(target, newer.at);
            const float t = std::min(age, float(s.predictionMs) * .001f);
            Vec v = velocity_, w = angular_;
            if (s.resample == Resample::Smart) {
                v = trend(false);
                w = trend(true);
            }
            const bool moving = dot(v, v) + dot(w, w) > 1e-8f;
            const auto source = moving && age <= t ? PoseSource::Predicted : PoseSource::Held;
            return {{newer.pose.p + limit(v * t, .035f),
                    normal(multiply(rotationQuat(limit(w * t, .14f)), newer.pose.q))}, source};
        }
        return {newer.pose, PoseSource::Held};
    }

    struct Sample { Pose pose; TimePoint at; };

    bool suspectJump(const FilterSettings& s, float dt, float distance, float turn) const {
        if (used_ < 4 || skipped_ || dt > .045f) return false;
        // A rigid tracker that has been nearly still should not jump several
        // centimetres in one frame. A rolling median handles a noisy sample
        // without raising the threshold for the rest of the movement.
        const auto isolated = [this, dt](const std::array<float, 3>& rates, float delta, float floor, float speed) {
            auto sorted = rates;
            std::sort(sorted.begin(), sorted.end());
            const auto last = rates[(rateIndex_ + rates.size() - 1) % rates.size()];
            return delta > floor + dt * (speed + std::max(1.5f * last, 2.8f * sorted[1]));
        };
        if (s.position == FilterKind::Adaptive && distance > .04f &&
            isolated(speeds_, distance, .025f, 2.0f)) return true;
        return s.rotation == FilterKind::Adaptive && turn > .32f &&
            isolated(turns_, turn, .20f, 10.f);
    }

    Vec trend(bool angular) const {
        if (used_ < 3) return {};
        const auto rate = [&](size_t i) {
            const auto& a = samples_[i + 1];
            const auto& b = samples_[i];
            const Vec delta = angular ? rotationVector(multiply(b.pose.q, conjugate(a.pose.q))) : b.pose.p - a.pose.p;
            return delta * (1 / std::max(.001f, seconds(b.at, a.at)));
        };
        const Vec current = rate(0), previous = rate(1);
        const float speed = length(current);
        const float prior = length(previous);
        if (speed < 1e-5f || prior < 1e-5f) return {};
        // Inconsistent directions and hard braking cancel the prediction.
        const float agreement = ramp(.05f, .80f, dot(current, previous) / (speed * prior));
        const float braking = ramp(.08f, .55f, speed / prior);
        const float motion = angular ? ramp(.035f, .35f, speed) : ramp(.009f, .09f, speed);
        const Vec recent = blend(previous, current, .82f);
        return limit(recent, speed) * (agreement * braking * motion);
    }

    void seed(Pose raw, TimePoint at) {
        used_ = 0;
        skipped_ = false;
        speeds_.fill(0);
        turns_.fill(0);
        velocity_ = angular_ = {};
        rendered_ = false;
        lastRaw_ = raw;
        linear_.reset(raw.p, at);
        rotation_.reset({}, at);
        push(raw, at);
    }
    void push(Pose pose, TimePoint at) {
        used_ = std::min<size_t>(used_ + 1, samples_.size());
        for (size_t i = used_ - 1; i > 0; --i) samples_[i] = samples_[i - 1];
        samples_[0] = {pose, at};
    }

    std::array<Sample, 24> samples_{};
    size_t used_ = 0;
    bool skipped_ = false;
    TimePoint lastInput_{}, lastRendered_{};
    bool rendered_ = false;
    Pose lastRaw_{}, renderedPose_{};
    Vec velocity_{}, angular_{};
    std::array<float, 3> speeds_{}, turns_{};
    size_t rateIndex_ = 0;
    SignalFilter linear_, rotation_;
};
} // namespace pico
