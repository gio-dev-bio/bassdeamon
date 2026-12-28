#pragma once
#include "Dsp.h"
#include <algorithm>
#include <array>
#include <complex>

namespace bassdeamon {
// What UNMASK is doing to the bass right now, sampled on the columns of the
// monitor. `live` comes from the coefficients in use in the latest audio
// blocks, without smoothing. `held` keeps the depth of the last hit for a
// moment, so the eye can read it. `shown` feeds the numeric readouts.
class UnmaskDisplay {
public:
    static constexpr size_t points = 358;
    static constexpr double holdSeconds = .7, readoutSeconds = 1.;
    std::array<float, points> live{}, held{};
    UnmaskResponse shown;

    // Frequency of every column. Returns true when the axis changed.
    bool setAxis(double minimum, double maximum, double rate) noexcept {
        if (minimum == axisMinimum && maximum == axisMaximum && rate == axisRate) return false;
        axisMinimum = minimum; axisMaximum = maximum; axisRate = rate;
        const double start = std::log1p(minimum / 20), span = std::log1p(maximum / 20) - start;
        for (size_t i = 0; i < points; ++i) {
            hz[i] = 20 * std::expm1(start + span * double(i) / double(points - 1));
            const double angle = 2 * pi * hz[i] / rate;
            z[i] = {std::cos(angle), -std::sin(angle)};
        }
        held = live = {};
        trace(current);
        return true;
    }
    double frequency(size_t point) const noexcept { return hz[point]; }

    // `measured` tells a block without cuts from no block at all: a long host
    // buffer must not blink the curve between two callbacks.
    bool update(const UnmaskResponse& response, bool measured, double now) noexcept {
        if (measured) { current = response; lastBlock = now; }
        else if (now - lastBlock > .15 || now < lastBlock) current = {};
        const auto before = live;
        const auto heldBefore = held;
        trace(current);
        const double elapsed = std::clamp(now - lastUpdate, 0., .25);
        lastUpdate = now;
        const bool deeper = current.activity >= .05 && current.activity >= heldActivity - .1;
        if (deeper) { heldActivity = current.activity; holdUntil = now + holdSeconds; }
        const bool falling = now >= holdUntil;
        const float fade = falling ? float(std::exp(-elapsed / .18)) : 1.f;
        if (falling) heldActivity *= fade;
        for (size_t i = 0; i < points; ++i) {
            const float faded = held[i] * fade;
            held[i] = std::min(live[i], faded > -.03f ? 0.f : faded);
        }
        // Readouts: strongest cut of the last .5 to 1 s, from two half windows.
        // It rises at once and never jumps back between two regular hits.
        if (now >= nextWindow || now < nextWindow - readoutSeconds) {
            previous = recent;
            recent = {};
            nextWindow = now + readoutSeconds * .5;
        }
        if (current.activity >= .05) recent.keepStrongest(current);
        shown = recent.activity >= previous.activity ? recent : previous;
        return live != before || held != heldBefore;
    }
    bool clear() noexcept {
        const bool changed = shown.activity > 0 || held != std::array<float, points>{};
        current = shown = recent = previous = {};
        live = held = {};
        heldActivity = holdUntil = nextWindow = 0;
        return changed;
    }
    double deepest() const noexcept { return double(*std::min_element(live.begin(), live.end())); }

private:
    void trace(const UnmaskResponse& response) noexcept {
        if (response.activity < .02 || response.wet <= 1e-5) { live = {}; return; }
        for (size_t i = 0; i < points; ++i) live[i] = float(std::min(0., response.gainDbAt(z[i])));
    }
    UnmaskResponse current, recent, previous;
    std::array<double, points> hz{};
    std::array<std::complex<double>, points> z{};
    double axisMinimum = -1, axisMaximum = -1, axisRate = 0;
    double lastBlock = -1, lastUpdate = 0, holdUntil = 0, nextWindow = 0, heldActivity = 0;
};
}
