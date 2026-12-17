#pragma once

#include "protocol.hpp"

namespace pico {

// Locate both head poses in their respective rooms while the user holds still.
// Keep the resulting rigid transform fixed during ordinary head movement.
class Alignment {
public:
    bool ready() const { return ready_; }
    Pose transform(Pose pose) const { return compose(offset_, pose); }
    void reset() { *this = {}; }

    void sample(Pose xr, Pose steam) {
        xr.q = normal(xr.q);
        steam.q = normal(steam.q);
        const bool still = havePrevious_ &&
            length(xr.p - lastXr_.p) < 0.004f && length(steam.p - lastSteam_.p) < 0.004f &&
            std::abs(dot(xr.q, lastXr_.q)) > 0.99998f &&
            std::abs(dot(steam.q, lastSteam_.q)) > 0.99998f;
        lastXr_ = xr;
        lastSteam_ = steam;
        havePrevious_ = true;
        if (!still) {
            samples_ = discrepancies_ = 0;
            return;
        }
        if (ready_) {
            const auto prediction = transform(xr);
            if (length(prediction.p - steam.p) > 0.18f ||
                std::abs(dot(prediction.q, steam.q)) < 0.992f) {
                if (++discrepancies_ >= 45) {
                    ready_ = false;
                    samples_ = discrepancies_ = 0;
                }
            } else {
                discrepancies_ = 0;
            }
            return;
        }
        const auto candidate = compose(steam, inverse(xr));
        if (samples_ && (length(candidate.p - average_.p) > 0.035f ||
                         std::abs(dot(candidate.q, average_.q)) < 0.9994f)) samples_ = 0;
        if (!samples_) {
            average_ = candidate;
        } else {
            const auto weight = 1.f / (samples_ + 1);
            average_.p = average_.p + (candidate.p - average_.p) * weight;
            average_.q = mix(average_.q, candidate.q, weight);
        }
        if (++samples_ >= 24) {
            offset_ = average_;
            ready_ = true;
        }
    }

private:
    Pose offset_{}, average_{}, lastXr_{}, lastSteam_{};
    unsigned samples_ = 0, discrepancies_ = 0;
    bool ready_ = false, havePrevious_ = false;
};

} // namespace pico
