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
enum class FilterKind { Raw, Ema, OneEuro, Butterworth, Average, Weighted, Median, Savitzky, AlphaBeta, Kalman };
enum class Resample { Direct, Interpolate, Predict };

struct FilterSettings {
    FilterKind position = FilterKind::OneEuro, rotation = FilterKind::OneEuro;
    Resample resample = Resample::Direct;
    float positionHz = 10, rotationHz = 12, positionBeta = 3, rotationBeta = .7f;
    unsigned window = 3, bufferMs = 28, predictionMs = 8;
    bool rejectSpikes = true;

    bool operator==(const FilterSettings& o) const {
        return position == o.position && rotation == o.rotation && resample == o.resample &&
            positionHz == o.positionHz && rotationHz == o.rotationHz &&
            positionBeta == o.positionBeta && rotationBeta == o.rotationBeta &&
            window == o.window && bufferMs == o.bufferMs && predictionMs == o.predictionMs &&
            rejectSpikes == o.rejectSpikes;
    }
};

inline bool loadFilterSettings(const std::filesystem::path& path, FilterSettings& out) {
    std::ifstream file(path);
    file.imbue(std::locale::classic());
    unsigned version, p, r, t, spike;
    FilterSettings value;
    if (!(file >> version >> p >> r >> t >> value.positionHz >> value.rotationHz
               >> value.positionBeta >> value.rotationBeta >> value.window >> value.bufferMs
               >> value.predictionMs >> spike) || version != 1 ||
        p > unsigned(FilterKind::Kalman) || r > unsigned(FilterKind::Kalman) ||
        t > unsigned(Resample::Predict) || spike > 1 ||
        !(value.positionHz >= 1 && value.positionHz <= 24 &&
          value.rotationHz >= 1 && value.rotationHz <= 24 &&
          value.positionBeta >= 0 && value.positionBeta <= 20 &&
          value.rotationBeta >= 0 && value.rotationBeta <= 20) ||
        value.window < 3 || value.window > 7 || value.window % 2 == 0 ||
        value.bufferMs > 40 || value.predictionMs > 16) return false;
    value.position = FilterKind(p);
    value.rotation = FilterKind(r);
    value.resample = Resample(t);
    value.rejectSpikes = spike == 1;
    out = value;
    return true;
}

inline float seconds(TimePoint a, TimePoint b) {
    return std::chrono::duration<float>(a - b).count();
}
inline Vec blend(Vec a, Vec b, float weight) { return a + (b - a) * weight; }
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

    // Keep angular histories in a moving tangent coordinate about the latest rotation.
    void shift(Vec delta) {
        value_ = value_ - delta;
        previousOutput_ = previousOutput_ - delta;
        raw_ = raw_ - delta;
        previousRaw_ = previousRaw_ - delta;
        for (size_t i = 0; i < used_; ++i) history_[i].value = history_[i].value - delta;
    }

    Vec step(Vec sample, TimePoint at, float dt, FilterKind kind, float hz, float beta, unsigned window) {
        push(sample, at, window);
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
        }
        previousOutput_ = value_;
        previousRaw_ = raw_;
        value_ = value;
        raw_ = sample;
        return value;
    }

private:
    struct Sample { Vec value; TimePoint at; };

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
        // Fit a quadratic over actual arrival times and evaluate at the newest sample.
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

class PoseFilter {
public:
    void reset() { used_ = 0; skipped_ = false; }

    void submit(Pose raw, TimePoint at, const FilterSettings& settings) {
        if (used_ && at <= lastInput_) return;
        lastInput_ = at;
        raw.q = normal(raw.q);
        const auto dt = used_ ? seconds(at, samples_[0].at) : 0;
        if (!used_ || dt > .12f) {
            seed(raw, at);
            return;
        }
        const auto dq = rotationVector(multiply(raw.q, conjugate(lastRaw_.q)));
        const bool spike = settings.rejectSpikes &&
            (length(raw.p - lastRaw_.p) > .05f + 12 * dt || length(dq) > .4f + 25 * dt);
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
        Pose value;
        value.p = linear_.step(raw.p, at, step, settings.position, settings.positionHz,
                               settings.positionBeta, settings.window);
        rotation_.shift(dq);
        const auto correction = rotation_.step({}, at, step, settings.rotation, settings.rotationHz,
                                               settings.rotationBeta, settings.window);
        value.q = normal(multiply(rotationQuat(limit(correction, 1.2f)), raw.q));
        const auto prev = samples_[0].pose;
        const auto gain = lowPassGain(13, step);
        velocity_ = blend(velocity_, (value.p - prev.p) * (1 / step), gain);
        angular_ = blend(angular_, rotationVector(multiply(value.q, conjugate(prev.q))) * (1 / step), gain);
        lastRaw_ = raw;
        push(value, at);
    }

    Pose output(TimePoint now, const FilterSettings& s) const {
        const auto& newer = samples_[0];
        if (s.resample == Resample::Interpolate && used_ >= 2) {
            const auto target = now - std::chrono::milliseconds(s.bufferMs);
            if (target >= newer.at) return newer.pose;
            for (size_t i = 1; i < used_; ++i) {
                const auto& a = samples_[i];
                const auto& b = samples_[i - 1];
                if (target >= a.at) {
                    const auto f = seconds(target, a.at) / seconds(b.at, a.at);
                    return {blend(a.pose.p, b.pose.p, f), spherical(a.pose.q, b.pose.q, f)};
                }
            }
            return samples_[used_ - 1].pose;
        } else if (s.resample == Resample::Predict && used_ >= 2) {
            const auto t = std::clamp(seconds(now, newer.at), 0.f, float(s.predictionMs) / 1000);
            return {newer.pose.p + limit(velocity_ * t, .035f),
                    normal(multiply(rotationQuat(limit(angular_ * t, .14f)), newer.pose.q))};
        }
        return newer.pose;
    }

private:
    struct Sample { Pose pose; TimePoint at; };
    void seed(Pose raw, TimePoint at) {
        used_ = 0;
        skipped_ = false;
        velocity_ = angular_ = {};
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

    std::array<Sample, 16> samples_{};
    size_t used_ = 0;
    bool skipped_ = false;
    TimePoint lastInput_{};
    Pose lastRaw_{};
    Vec velocity_{}, angular_{};
    SignalFilter linear_, rotation_;
};
} // namespace pico
