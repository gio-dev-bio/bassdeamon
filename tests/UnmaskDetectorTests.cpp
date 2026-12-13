// Realistic kick/bass contracts for the Unmask detector and the Analyzer
// collision map: a pitch-swept kick with a decaying body, four on the floor.
#include "Analyzer.h"
#include "Dsp.h"
#include <cmath>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <vector>
using namespace bassdeamon;

namespace {
void require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }

// Exponential pitch sweep 180 Hz -> root Hz, 1.5 ms attack, decaying body.
double kickSample(double t, double rootHz, double amplitude, double decay) {
    const double age = std::fmod(t, .5);
    const double phase = 2 * pi * (rootHz * age + (180 - rootHz) * .025 * (1 - std::exp(-age / .025)));
    return amplitude * std::sin(phase) * std::exp(-age / decay) * std::min(1., age / .0015);
}

double bassSample(double t, double hz) {
    const double phase = 2 * pi * hz * t;
    return .3 * (std::sin(phase) + .25 * std::sin(2 * phase) + .1 * std::sin(3 * phase));
}

// Unmask reduction sampled every 25 ms over the beat starting at 4 s.
std::vector<double> beatResponse(double sr, Settings settings, double kickAmplitude, double decay) {
    Engine engine;
    engine.prepare(sr);
    const int block = int(sr / 1000);
    std::vector<float> bass(static_cast<size_t>(block)), kick(static_cast<size_t>(block));
    float* output[]{bass.data()};
    const float* side[]{kick.data()};
    std::vector<double> response;
    for (int b = 0; b < int(4.5 * 1000); ++b) {
        for (int n = 0; n < block; ++n) {
            const double t = (double(b) * block + n) / sr;
            bass[size_t(n)] = float(bassSample(t, 55));
            kick[size_t(n)] = float(kickSample(t, 52, kickAmplitude, decay));
        }
        engine.process(output, 1, side, 1, block, settings, 120);
        if (b >= 4000 && (b - 4000) % 25 == 0) response.push_back(engine.getMeters().unmaskReductionDb);
    }
    return response;
}

Settings unmaskOnly() {
    Settings s;
    s.glue = false;
    s.duckPeak = false;
    s.unmask = s.unmaskDirect = true;
    s.unmaskAttenuationDb = 6;
    s.unmaskBandLimit = 2;
    return s;
}
} // namespace

int main() {
    try {
        for (double sr : {44100., 48000., 96000.}) {
            // Auto: a loud or quiet kick gets the cut on its body, and the
            // bass recovers before the next hit instead of being cut on the tail.
            for (double amplitude : {.8, .2}) {
                const auto r = beatResponse(sr, unmaskOnly(), amplitude, .06);
                double peak = 0;
                for (size_t i = 0; i < 3; ++i) peak = std::max(peak, r[i]);
                require(peak > 3.5, "Unmask Auto did not cut the bass on the kick body");
                require(r[16] < .6, "Unmask Auto held or deepened the cut on the kick tail");
            }
            // Manual focus follows the kick too: it is not a static notch.
            auto manual = unmaskOnly();
            manual.unmaskTrack = false;
            manual.unmaskFrequency = 55;
            const auto m = beatResponse(sr, manual, .8, .06);
            require(m[2] > 5, "Manual Unmask did not reach its depth on the kick body");
            require(m[16] < 1, "Manual Unmask stayed down as a static notch between kicks");
        }
        std::puts("PASS Unmask cuts on the kick body at any kick level and releases before the next hit");

        // A kick at 120 Hz does not collide with a bass at 55 Hz, however
        // loud the bass is under the kick's spectral skirt.
        for (double sr : {44100., 48000.}) {
            auto queue = std::make_unique<AnalysisQueue>();
            auto analyzer = std::make_unique<RelationAnalyzer>();
            analyzer->prepare(sr);
            int flagged = 0, measured = 0;
            for (size_t n = 0; n < size_t(4 * sr); ++n) {
                const double t = double(n) / sr;
                AnalysisFrame f;
                const float bass = float(.3 * std::sin(2 * pi * 55 * t));
                const float kick = float(kickSample(t, 120, .8, .05));
                f.pre = f.post = {bass, bass};
                f.kick = {kick, kick};
                f.beat = t * 2;
                require(queue->push(f), "Analyzer fixture lost samples");
                if (n % 1600 == 1599) {
                    analyzer->consume(*queue);
                    if (!analyzer->residualReady()) continue;
                    ++measured;
                    const auto bin = size_t(std::round(55 * RelationAnalyzer::fftSize / sr));
                    flagged += analyzer->maskPost[bin] >= RelationAnalyzer::collisionThreshold;
                }
            }
            require(measured > 50 && flagged == 0, "Analyzer reported a collision under the kick's skirt");
        }
        std::puts("PASS Analyzer ignores the kick skirt below its own spectrum");
        return 0;
    } catch (const std::exception& e) {
        std::printf("FAIL: %s\n", e.what());
        return 1;
    }
}
