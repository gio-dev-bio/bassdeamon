#pragma once

#include <cmath>

namespace bassdeamon {

// A complementary split in Mid/Side: subtracting this low-pass leaves a
// first-order high-pass on Side while preserving Mid exactly.
class SubMono {
public:
    void setCutoff(double frequency, double rate) noexcept {
        if (frequency == cutoff) return;
        cutoff = frequency;
        const double t = std::tan(3.14159265358979323846 * frequency / rate);
        feed = t / (1 + t);
        feedback = (t - 1) / (t + 1);
    }
    double lowSide(double side) noexcept {
        const double input = feed * side;
        const double output = input + state;
        state = input - feedback * output;
        if (std::abs(state) < 1e-25) state = 0;
        return output;
    }
    void clear() noexcept { state = 0; }
private:
    double feed = 0, feedback = 0, state = 0, cutoff = -1;
};

// SUB MONO audio path: a fourth-order Butterworth high-pass on Side, so the
// stereo content really disappears below the cutoff (-24 dB one octave down).
// Mid is untouched. lowSide() returns the part to subtract from Side.
class SubMonoFilter {
public:
    void setCutoff(double frequency, double rate) noexcept {
        if (frequency == cutoff) return;
        cutoff = frequency;
        const double w = 6.283185307179586 * frequency / rate, c = std::cos(w);
        constexpr double q[2]{.541196100146197, 1.306562964876377};
        for (int i = 0; i < 2; ++i) {
            const double alpha = std::sin(w) / (2 * q[i]), a0 = 1 + alpha;
            stages[i].b0 = (1 + c) / 2 / a0;
            stages[i].a1 = -2 * c / a0;
            stages[i].a2 = (1 - alpha) / a0;
        }
    }
    double lowSide(double side) noexcept {
        double high = side;
        for (auto& f : stages) {
            const double x = f.b0 * high, y = x + f.z1;
            f.z1 = -2 * x - f.a1 * y + f.z2;
            f.z2 = x - f.a2 * y;
            if (std::abs(f.z1) < 1e-25) f.z1 = 0;
            if (std::abs(f.z2) < 1e-25) f.z2 = 0;
            high = y;
        }
        return side - high;
    }
    void copyCutoff(const SubMonoFilter& other) noexcept {
        for (int i = 0; i < 2; ++i) {
            stages[i].b0 = other.stages[i].b0; stages[i].a1 = other.stages[i].a1; stages[i].a2 = other.stages[i].a2;
        }
    }
    void clear() noexcept { for (auto& f : stages) f.z1 = f.z2 = 0; }
private:
    struct Stage { double b0 = 1, a1 = 0, a2 = 0, z1 = 0, z2 = 0; };
    Stage stages[2];
    double cutoff = -1;
};

} // namespace bassdeamon
