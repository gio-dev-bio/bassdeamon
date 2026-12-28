// Regressions fixed in 1.0.29: clicks when a switch moves during playback,
// invalid input during a Power ramp, an Unmask band kept busy by a finished
// sound, Sub Mono depth, and the live Unmask monitor.
#include "Dsp.h"
#include "UnmaskDisplay.h"
#include <cmath>
#include <functional>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>
using namespace bassdeamon;

namespace {
constexpr double rate = 48000;
void require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }

float bassAt(int n) {
    const double t = n / rate;
    return float(.3 * std::sin(2 * pi * 55 * t) + .1 * std::sin(2 * pi * 110 * t));
}
double kickAt(double t, double root, double level, double decay) {
    const double age = std::fmod(t, .5);
    return level * std::sin(2 * pi * (root * age + (180 - root) * .025 * (1 - std::exp(-age / .025))))
        * std::exp(-age / decay) * std::min(1., age / .0015);
}
Settings playing() {
    Settings s;
    s.unmaskDirect = true;
    s.unmaskBandLimit = 2;
    s.duckPeak = true;
    s.agc[2].enabled = true;
    return s;
}

// Strongest output above 4 kHz while `change` runs five times a second. The
// music stays below 300 Hz: anything up there is a click.
double clickDb(const std::function<void(Settings&, int)>& change) {
    Engine engine;
    engine.prepare(rate);
    auto settings = playing();
    Biquad highpass[2];
    const double w = 2 * pi * 4000 / rate, alpha = std::sin(w) / std::sqrt(2.), c = std::cos(w), a0 = 1 + alpha;
    for (auto& f : highpass) {
        f.b0 = f.b2 = (1 + c) / 2 / a0; f.b1 = -(1 + c) / a0;
        f.a1 = -2 * c / a0; f.a2 = (1 - alpha) / a0;
    }
    double worst = 0;
    for (int block = 0; block < 2000; ++block) {
        if (block % 75 == 0) change(settings, block / 75);
        std::array<float, 128> bass{}, kick{};
        for (int n = 0; n < 128; ++n) {
            bass[size_t(n)] = bassAt(block * 128 + n);
            kick[size_t(n)] = float(kickAt((block * 128 + n) / rate, 52, .8, .08));
        }
        float* output[]{bass.data()};
        const float* side[]{kick.data()};
        engine.process(output, 1, side, 1, 128, settings, 120);
        for (float value : bass) {
            const double high = highpass[1].tick(highpass[0].tick(value));
            if (block > 40) worst = std::max(worst, std::abs(high));
        }
    }
    return db(worst);
}

void clicks() {
    const double focus = clickDb([](Settings& s, int i) { s.unmaskTrack = i & 1; s.unmaskFrequency = 55; });
    const double low = clickDb([](Settings& s, int i) {
        s.duckPeak = false; s.duck = s.duckMultiband = true; s.duckAmountDb = 24; s.duckLowHz = i & 1 ? 0 : 110;
    });
    std::cout << "Auto/Manual focus " << focus << " dB, Low Band split " << low << " dB above 4 kHz\n";
    require(focus < -60, "Auto Focus switch clicks");
    require(low < -55, "Low Band split at 0 Hz clicks");
}

void invalidInput() {
    Engine engine;
    engine.prepare(rate);
    auto settings = playing();
    for (int block = 0; block < 200; ++block) {
        std::array<float, 256> bass{}, kick{};
        for (int n = 0; n < 256; ++n) bass[size_t(n)] = bassAt(block * 256 + n);
        settings.active = (block / 20) % 2 == 0;
        if (block % 20 < 8) bass[5] = block & 1 ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
        float* output[]{bass.data()};
        const float* side[]{kick.data()};
        engine.process(output, 1, side, 1, 256, settings, 120);
        for (float value : bass) require(std::isfinite(value), "Invalid input reached the output around Power");
    }
}

// The same hit must get the same cut every time. A band parked on an old
// frequency used to halve every other hit of this loop.
void steadyHits() {
    Engine engine;
    engine.prepare(44100);
    Settings s;
    s.glue = s.duckPeak = false;
    s.unmaskDirect = true;
    s.unmaskBandLimit = 2;
    double weakest = 1e9, deepest = 0, hit = 0;
    int beat = 0;
    for (int o = 0; o < 44100 * 8; o += 64) {
        std::array<float, 64> bass{}, kick{};
        for (int n = 0; n < 64; ++n) {
            const double t = (o + n) / 44100., phase = 2 * pi * 55 * t;
            bass[size_t(n)] = float(.3 * (std::sin(phase) + .25 * std::sin(2 * phase) + .1 * std::sin(3 * phase)));
            kick[size_t(n)] = float(kickAt(t, 52, .41, .05));
        }
        float* output[]{bass.data()};
        const float* side[]{kick.data()};
        engine.process(output, 1, side, 1, 64, s, 120);
        if (int((o + 64) / 22050) != beat) {
            if (beat >= 4) { weakest = std::min(weakest, hit); deepest = std::max(deepest, hit); }
            ++beat;
            hit = 0;
        }
        hit = std::max(hit, engine.getMeters().unmaskReductionDb);
    }
    std::cout << "Identical hits are cut between " << weakest << " and " << deepest << " dB\n";
    require(weakest > 4 && deepest - weakest < .5, "Identical hits receive different Unmask cuts");
}

void subMono() {
    const auto sideLevel = [](double hz) {
        Engine engine;
        engine.prepare(rate);
        Settings s;
        s.glue = s.unmask = false;
        s.subMono = true;
        s.subMonoHz = 120;
        double peak = 0;
        for (int block = 0; block < 400; ++block) {
            std::array<float, 128> left{}, right{};
            for (int n = 0; n < 128; ++n) {
                left[size_t(n)] = float(.25 * std::sin(2 * pi * hz * (block * 128 + n) / rate));
                right[size_t(n)] = -left[size_t(n)];
            }
            float* output[]{left.data(), right.data()};
            engine.process(output, 2, nullptr, 0, 128, s, 120);
            if (block > 200) for (float value : left) peak = std::max(peak, std::abs(double(value)));
        }
        return db(peak / .25);
    };
    const double octaveBelow = sideLevel(60), cutoff = sideLevel(120), above = sideLevel(480);
    std::cout << "Sub Mono 120 Hz: side " << octaveBelow << " dB at 60 Hz, " << cutoff << " at 120, " << above << " at 480\n";
    require(octaveBelow < -23.5 && std::abs(cutoff + 3) < .2 && above > -.05, "Sub Mono slope is not 24 dB per octave");
}

// The tap behind the monitor is the same output with the Unmask cuts at 0 dB.
void uncutTap() {
    Engine processed, reference;
    processed.prepare(rate);
    reference.prepare(rate);
    Settings s;
    s.glue = false;
    s.unmaskDirect = true;
    s.unmaskTrack = false;
    s.unmaskFrequency = 55;
    s.unmaskAttenuationDb = 12;
    auto off = s;
    off.unmask = false;
    double error = 0, cut = 0;
    for (int block = 0; block < 400; ++block) {
        std::array<float, 128> bass{}, plain{}, tap{}, kick{};
        for (int n = 0; n < 128; ++n) {
            bass[size_t(n)] = plain[size_t(n)] = bassAt(block * 128 + n);
            kick[size_t(n)] = float(kickAt((block * 128 + n) / rate, 52, .8, .08));
        }
        float* output[]{bass.data()};
        float* outputPlain[]{plain.data()};
        float* outputTap[]{tap.data(), tap.data()};
        const float* side[]{kick.data()};
        processed.process(output, 1, side, 1, 128, s, 120, nullptr, nullptr, outputTap);
        reference.process(outputPlain, 1, side, 1, 128, off, 120);
        if (block > 100) for (size_t n = 0; n < 128; ++n) {
            error = std::max(error, std::abs(double(tap[n] - plain[n])));
            cut = std::max(cut, std::abs(double(tap[n] - bass[n])));
        }
    }
    require(cut > .1 && error < 1e-5, "The monitor's reference is not the bass before Unmask");
}

void monitor() {
    UnmaskResponse hit;
    hit.wet = hit.direct = 1;
    hit.centreHz = 60;
    hit.activity = 6;
    hit.bell.peak(60, .7, -6, rate);
    UnmaskDisplay display;
    require(display.setAxis(0, 1000, rate) && !display.setAxis(0, 1000, rate), "Axis change not reported");
    size_t column = 0;
    while (display.frequency(column) < 60) ++column;
    // The live curve follows the audio in the very next frame, both ways.
    require(display.update(hit, true, 1.), "A new cut did not ask for a repaint");
    require(std::abs(display.live[column] + 6) < .1 && std::abs(display.live[column] - hit.gainDb(display.frequency(column), rate)) < 1e-4,
            "The live curve is not the filter in use");
    require(!display.update({}, false, 1.03) && display.live[column] < -5.9f, "A long host block blinks the live curve");
    require(display.update({}, true, 1.06) && display.live[column] > -.01f, "The live curve lags behind the released cut");
    // The outline and the numbers stay long enough to be read, then clear.
    require(display.held[column] < -5.9f && display.shown.centreHz == 60, "The depth of the hit cannot be read");
    double now = 1.06;
    while (now < 1.45) display.update({}, true, now += 1. / 30);
    require(display.shown.centreHz == 60 && display.held[column] < -5.9f, "The depth of the hit vanished too early");
    while (now < 3.4) display.update({}, true, now += 1. / 30);
    require(display.shown.activity == 0 && display.held[column] == 0, "The monitor retained an expired cut");
    // Stopped transport: no audio blocks arrive any more.
    display.update(hit, true, 4.);
    display.update({}, false, 4.2);
    require(display.live[column] == 0, "The live curve froze when the host stopped");
    require(display.clear() && !display.clear(), "Clear must report a change once");
}
}

int main() {
    try {
        clicks();
        invalidInput();
        steadyHits();
        subMono();
        uncutTap();
        monitor();
        std::cout << "PASS 1.0.29 regressions\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL " << error.what() << '\n';
        return 1;
    }
}
