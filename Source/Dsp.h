#pragma once
#include <complex>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
#include "SoftTube.h"
#include "SubMono.h"

namespace bassdeamon {
constexpr double pi = 3.14159265358979323846;
inline double db(double x) noexcept { return 20.0 * std::log10(std::max(x, 1.0e-12)); }
inline double gain(double d) noexcept { return d == 0 ? 1.0 : std::pow(10.0, d / 20.0); }
inline double pole(double ms, double sr) noexcept { return ms > 0 ? std::exp(-1.0 / (0.001 * ms * sr)) : 0.0; }
inline double follow(double current, double target, double a) noexcept {
    return target + a * (current - target);
}
inline double power(const std::array<double, 2>& x, int channels) noexcept {
    return (x[0] * x[0] + (channels == 2 ? x[1] * x[1] : 0.0)) / channels;
}

inline constexpr std::array<double,9> noteBeats{.0625,.125,.25,.5,1,2,4,1.0/3,.75};
inline double noteMilliseconds(int note,double bpm) noexcept {
    const double tempo=std::isfinite(bpm)&&bpm>=20&&bpm<=400?bpm:120;
    return 60000/tempo*noteBeats[size_t(std::clamp(note,0,8))];
}
struct AgcSettings { bool enabled = false, locked = false; };
enum class UnmaskStereoMode { stereo, mid, side };
inline constexpr int maxUnmaskBands = 4;
inline constexpr double maxDuckDepthDb = 24.;
// Peak Duck mutes the bass from the kick's onset to the end of its tail and
// fades it back in afterwards. Threshold is that end, in dB below the peak of
// the same hit, so the level of the kick does not move the return. From there
// the bass rises along the rest of the tail: at once after a dry kick, slowly
// after a long one. Attack is lookahead: the fade-out completes when the
// kick reaches the (delayed) bass, never after it.
inline constexpr double peakDuckLookaheadMs = 10.;
inline constexpr double defaultPeakDuckCeilingDb = -24.;
inline constexpr double minimumPeakDuckThresholdDb = -60.;
inline constexpr double maximumPeakDuckThresholdDb = -6.;
inline constexpr double defaultPeakDuckAttackMs = 5.;
inline constexpr double defaultPeakDuckReleaseMs = 30.;
inline constexpr double defaultPeakDuckHoldMs = 10.;
// The kick detector bridges the gaps between waveform crests (half a period
// of a 30 Hz kick), so the gate never follows the kick waveform itself.
inline constexpr double peakDuckCrestBridgeMs = 17.;
inline constexpr double peakDuckMinimumReleaseMs = 10.;
// A new hit is a rise of 6 dB over the lowest level since the last one. It
// must exceed -60 dBFS and lie within 40 dB of the recent hits.
inline constexpr double peakDuckOnsetRise = 2.;
// The bass is fully back when the tail is this far below Threshold.
inline constexpr double peakDuckReturnDb = 12.;
inline constexpr double peakDuckSilence = .001;
inline constexpr double peakDuckOnsetRange = .01;
// The bass always fades out before the kick, never in one step.
inline constexpr double peakDuckMinimumAttackMs = 1.;

inline double phaseDegreesAtReference(double degrees,double fromHz,double toHz,double sr) noexcept {
    if(std::abs(degrees)<1e-9)return 0;
    fromHz=std::clamp(fromHz,30.,130.);
    toHz=std::clamp(toHz,30.,130.);
    if(fromHz==toHz)return degrees;
    const double lag=(degrees>0?360-degrees:-degrees)*pi/720;
    const double corner=std::tan(pi*fromHz/sr)/std::tan(lag);
    double result=-720/pi*std::atan(std::tan(pi*toHz/sr)/corner);
    while(result < -180)result+=360;
    while(result > 180)result-=360;
    return result;
}
struct Settings {
    bool active = true;
    bool pausePhaseLearn = false;
    bool duck = false, duckSync = false;
    int duckReleaseNote = 2;
    bool duckMultiband = false;
    bool duckPeak = false;
    double duckPeakCeilingDb = defaultPeakDuckCeilingDb;
    double duckPeakAttackMs = defaultPeakDuckAttackMs, duckPeakReleaseMs = defaultPeakDuckReleaseMs;
    double duckPeakHoldMs = defaultPeakDuckHoldMs;
    std::array<double,3> duckBands{1,.65,.35}; // Body, Punch, Click
    double duckLowHz = 0; // Zero retains the legacy three-band path.
    double duckAmountDb = 3, duckAttackMs = 1.5, duckReleaseMs = 65;
    bool subMono = false;
    double subMonoHz = 120, auditionDryDb = 0, auditionWetDb = 0;
    bool kickEqEnabled = false, matchEnabled = false, auditionDry = false;
    double kickEqFrequency = 0, kickEqCut = 1.5;
    TubeSettings tube;
    bool glue = true, glueLocked = false;
    double glueAmount = 0.35;
    int glueTiming=0,glueAttackNote=0,glueReleaseNote=2; // AUTO / MS / SYNC
    double glueAttackMs=20,glueReleaseMs=180;
    bool unmaskSync=false;int unmaskAttackNote=0,unmaskReleaseNote=2;
    bool phase = false, invert = false, rotate = false;
    double delayMs = 0.0, rotationHz = 90.0;
    double phaseAngle=0, phaseReference=60, kickReferenceHz=0;
    bool unmask = true, delta = false;
    double unmaskAmount = 0.4, outputDb = 0.0, balanceTrimDb=0;
    bool unmaskDirect=false;double unmaskAttenuationDb=6;
    int unmaskBandLimit = 0;
    std::array<AgcSettings, 3> agc{};
    UnmaskStereoMode unmaskStereoMode = UnmaskStereoMode::stereo;
    double unmaskFocusMinHz = 30, unmaskFocusMaxHz = 250;
    bool unmaskTrack = true, unmaskHold = false;
    double unmaskFrequency = 75, unmaskWidth = 0.55;
    double unmaskAttackMs = 8, unmaskReleaseMs = 120, unmaskMaxCutDb = 9;
};
constexpr size_t bandCount = 12;
inline constexpr std::array<double, bandCount> bandFrequencies{30, 38, 48, 60, 75, 94, 118, 148, 186, 234, 295, 370};
struct Meters {
    double duckReductionDb = 0, duckPeakReductionDb = 0;
    double matchGainDb = 0;
    double glueReductionDb = 0.0, unmaskReductionDb = 0.0;
    std::array<double, 3> agcDb{};
    double peak = 0.0, kickPeak = 0.0, inputRmsDb = -120, outputRmsDb = -120;
    double focusHz = 75, attackMs = 20, releaseMs = 180;
    std::array<double, bandCount> bassDb{}, kickDb{}, cutsDb{};
    double filterQ = 2, tubeAgcDb=0,tubeAddedDb=-120,unmaskAttackMs=8,unmaskReleaseMs=120;
};

// Double precision RBJ cookbook filters, transposed direct form II.
struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1 = 0, z2 = 0;
    double tick(double x) noexcept {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        if (std::abs(z1) < 1e-25) z1 = 0;
        if (std::abs(z2) < 1e-25) z2 = 0;
        return y;
    }
    void bandpass(double frequency, double q, double sr) noexcept {
        const double w = 2 * pi * frequency / sr;
        const double alpha = std::sin(w) / (2 * q), a0 = 1 + alpha;
        b0 = alpha / a0; b1 = 0; b2 = -b0;
        a1 = -2 * std::cos(w) / a0; a2 = (1 - alpha) / a0;
    }
    void peak(double frequency, double q, double cutDb, double sr) noexcept {
        if (std::abs(cutDb) < 1e-12) {
            // Explicit identity avoids recursive roundoff/FMA residue at exactly 0 dB.
            b0 = 1; b1 = b2 = a1 = a2 = z1 = z2 = 0; return;
        }
        const double w = 2 * pi * frequency / sr, A = gain(cutDb / 2);
        const double alpha = std::sin(w) / (2 * q), a0 = 1 + alpha / A;
        b0 = (1 + alpha * A) / a0; b1 = -2 * std::cos(w) / a0;
        b2 = (1 - alpha * A) / a0; a1 = b1; a2 = (1 - alpha / A) / a0;
    }
    void lowShelf(double frequency, double linearGain, double sr) noexcept {
        const double w = 2 * pi * frequency / sr, A = std::sqrt(linearGain);
        const double c = std::cos(w), beta = std::sqrt(2 * A) * std::sin(w);
        const double sum = A + 1, difference = A - 1;
        const double a0 = sum + difference * c + beta;
        b0 = A * (sum - difference * c + beta) / a0;
        b1 = 2 * A * (difference - sum * c) / a0;
        b2 = A * (sum - difference * c - beta) / a0;
        a1 = -2 * (difference + sum * c) / a0;
        a2 = (sum + difference * c - beta) / a0;
    }
    std::complex<double> transfer(std::complex<double> z) const noexcept {
        const auto z2 = z * z;
        return (b0 + b1 * z + b2 * z2) / (1.0 + a1 * z + a2 * z2);
    }
};

struct UnmaskFundamentalBand {
    void tune(double hz, double rate) noexcept {
        sections = {};
        for (auto& section : sections) section.bandpass(hz, 3.5, rate);
    }
    void clear() noexcept { for (auto& section : sections) section.z1 = section.z2 = 0; }
    double tick(double sample, double* early = nullptr) noexcept {
        const double front = sections[0].tick(sample);
        if (early) *early = front;
        return sections[1].tick(front);
    }
private:
    std::array<Biquad, 2> sections{};
};

inline double unmaskActivity(double energy, double spanDb = 30) noexcept {
    if (energy <= 3.1622776601683792e-7) return 0;
    if (energy >= 3.1622776601683794e-4) return 1;
    return std::min((10 * std::log10(energy) + 65) / spanDb, 1.);
}

inline constexpr double kickPeakHoldMs = 300.;

inline double unmaskKeySpan(double peak) noexcept {
    // A quiet key can supply full evidence above the same absolute noise floor.
    return peak >= .063095734448 ? 30. : std::clamp(54 + db(peak), 15., 30.);
}

inline double unmaskOverlapActivity(double bass, double kick, double keySpan) noexcept {
    if (bass <= kick || keySpan == 30) return unmaskActivity(std::min(bass, kick));
    const double keyActivity = unmaskActivity(kick, keySpan);
    return keyActivity > 0 ? std::min(unmaskActivity(bass), keyActivity) : 0.;
}

inline double unmaskFundamentalActivity(double bass, double kick, double fullBass, double fullKick,
                                        double kickForBalance = 0., double keySpan = 30.) noexcept {
    // Reject the skirts of a much louder harmonic in either detector.
    if (bass <= fullBass * .004 || kick <= fullKick * .004) return 0;
    const double activity = unmaskOverlapActivity(bass, kick, keySpan);
    if (activity == 0) return 0;
    // Use a soft knee over the levels left by Duck. The full setting is
    // reserved for a bass that actually dominates the kick in this band.
    const double relative = std::sqrt(bass / std::max(kick, kickForBalance));
    const double weight = std::clamp((relative - .0631) / (1.4125 - .0631), 0., 1.);
    return activity * weight * weight * (3 - 2 * weight);
}

inline bool isUnmaskUpperBand(double hz, double root) noexcept {
    return hz > (root > 0 ? root * 1.45 : 130.);
}

inline double unmaskPeakOffset(double previous, double centre, double next) noexcept {
    if (std::min(previous, next) <= 0 || std::max(previous, next) > centre) return 0;
    const double left = std::log(previous / centre), right = std::log(next / centre);
    return left + right < -1e-6 ? .5 * (left - right) / (left + right) : 0.;
}

inline double unmaskUpperCutDb(double bass, double kick, double fullBass, double fullKick) noexcept {
    const double activity = unmaskActivity(std::min(bass, kick));
    if (activity == 0) return 0;
    const double prominence = std::min(bass / std::max(fullBass, 1e-20), kick / std::max(fullKick, 1e-20));
    if (prominence < .02) return 0;
    const double balance = std::sqrt(bass / kick);
    const double weight = std::clamp((balance - .126) / (.50 - .126), 0., 1.);
    // Reserve the extra cut for a strong partial in both signals that can
    // compete with the kick at this frequency.
    const double severity = std::clamp(std::min({(balance - .63) / .37,
        (prominence - .12) / .18, (std::min(bass, kick) - .0025) / .0135}), 0., 1.);
    return activity * weight * (1.25 + 2.75 * severity);
}

inline double unmaskReferenceInRange(const Settings& settings) noexcept {
    const double hz = settings.kickReferenceHz;
    const auto limits = std::minmax(settings.unmaskFocusMinHz, settings.unmaskFocusMaxHz);
    return hz >= 30 && hz <= 130 && hz >= limits.first && hz <= limits.second ? hz : 0;
}

inline double allPassDegrees(double hz, double corner, double rate) noexcept {
    return -360 / pi * std::atan(std::tan(pi * hz / rate) / std::tan(pi * corner / rate));
}

// Instantaneous small-signal response of the UNMASK filters, before Auto Gain.
struct UnmaskResponse {
    std::array<Biquad, bandCount> distributed{};
    Biquad bell, upperBell;
    std::array<double, maxUnmaskBands> centres{};

    std::array<double, maxUnmaskBands> bandCentres() const noexcept {
        return centres[0] > 0 ? centres : std::array<double, maxUnmaskBands>{centreHz, upperCentreHz};
    }
    double wet = 0, direct = 0, activity = 0, centreHz = 0, upperCentreHz = 0;
    UnmaskStereoMode mode = UnmaskStereoMode::stereo;

    void keepStrongest(const UnmaskResponse& candidate) noexcept {
        if (candidate.activity > activity || (candidate.activity == activity && candidate.centreHz > 0))
            *this = candidate;
    }

    double bandGainDb(size_t band, double frequency, double sampleRate) const noexcept {
        if (wet <= 1e-5 || band >= maxUnmaskBands) return 0;
        const double angle = 2 * pi * frequency / sampleRate;
        const std::complex<double> z{std::cos(angle), -std::sin(angle)};
        const auto& filter = centres[0] > 0 ? distributed[band] : band == 0 ? bell : upperBell;
        return db(std::abs(1.0 + wet * (filter.transfer(z) - 1.0)));
    }

    double gainDb(double frequency, double sampleRate) const noexcept {
        const double angle = 2 * pi * frequency / sampleRate;
        return gainDbAt({std::cos(angle), -std::sin(angle)});
    }

    double gainDbAt(std::complex<double> z) const noexcept {
        if (wet <= 1e-5) return 0;
        std::complex<double> legacy{1}, single{1};
        if (direct < 1) for (const auto& band : distributed)
            if (band.b0 != 1) legacy *= band.transfer(z);
        if (direct > 0) single = bell.transfer(z) * upperBell.transfer(z);
        return db(std::abs(1.0 + wet * ((1.0 - direct) * legacy + direct * single - 1.0)));
    }
};

class AutoGain {
public:
    void prepare(double sr, double adaptationMs) noexcept {
        *this = AutoGain{};
        energyPole = pole(400, sr); adaptPole = pole(adaptationMs, sr); bypassPole = pole(20, sr);
    }
    double tick(double in, double out, AgcSettings s, double budgetDb) noexcept {
        input = follow(input, in, energyPole); output = follow(output, out, energyPole);
        if (s.enabled && !s.locked && in > 1e-10 && input > 1e-9 && output > 1e-9) {
            // The 400 ms energy ratio moves slowly: refresh its logarithm
            // every 16 samples and keep the smoothing at audio rate.
            if (targetAge == 0) target = std::clamp(10 * std::log10(input / output), -3.0, 3.0);
            targetAge = (targetAge + 1) & 15;
            compensation = follow(compensation, target, adaptPole);
        } else targetAge = 0;
        // Smooth the independent AGC switch too, while preserving its learned value.
        if (!initialised) { mix = s.enabled ? 1 : 0; initialised = true; }
        mix = follow(mix, s.enabled ? 1 : 0, bypassPole);
        if (mix < 1e-12) mix = 0;
        applied = std::clamp(compensation * mix, -3.0, std::min(3.0, budgetDb));
        // Steps below 1e-6 dB (-138 dB relative) do not need a new pow().
        if (applied == 0) { gainDb = 0; linear = 1; }
        else if (std::abs(applied - gainDb) > 1e-6) { gainDb = applied; linear = gain(applied); }
        return linear;
    }
    double appliedDb() const noexcept { return applied; }
    double learnedDb() const noexcept { return compensation; }
    void restore(double value) noexcept { compensation = std::clamp(value, -3.0, 3.0); }
private:
    double input = 0, output = 0, compensation = 0, applied = 0;
    double energyPole = 0, adaptPole = 0, bypassPole = 0, mix = 0;
    double target = 0, gainDb = 0, linear = 1;
    int targetAge = 0;
    bool initialised = false;
};

// Anti-aliased, reduced-rate copy of bass (2 channels) and kick (2 channels)
// for the detector banks. They only measure 26-300 Hz, so running dozens of
// band-pass filters at the full audio rate gains nothing.
class DetectorFeed {
public:
    using Lanes = std::array<double, 4>;
    void prepare(double sr) noexcept {
        factor = 1;
        while (factor < 32 && sr / (factor * 2) >= 7000) factor *= 2;
        detectorRate = sr / factor;
        constexpr std::array<double, 2> q{.541196100146197, 1.306562964876377};
        for (size_t stage = 0; stage < q.size(); ++stage) {
            const double w = 2 * pi * std::min(1000., sr * .2) / sr, alpha = std::sin(w) / (2 * q[stage]);
            const double c = std::cos(w), a0 = 1 + alpha;
            auto& f = stages[stage];
            f.b0 = (1 - c) / 2 / a0; f.a1 = -2 * c / a0; f.a2 = (1 - alpha) / a0;
        }
        clear();
    }
    void clear() noexcept { for (auto& f : stages) { f.z1 = {}; f.z2 = {}; } }
    double rate() const noexcept { return detectorRate; }
    int step() const noexcept { return factor; }
    // Returns true when `value` holds a new reduced-rate sample.
    bool push(const std::array<double, 2>& bass, const std::array<double, 2>& kick, int clock) noexcept {
        value = {bass[0], bass[1], kick[0], kick[1]};
        if (factor == 1) return true;
        for (auto& f : stages)
            for (size_t i = 0; i < 4; ++i) {
                const double x = f.b0 * value[i], y = x + f.z1[i];
                f.z1[i] = 2 * x - f.a1 * y + f.z2[i];
                f.z2[i] = x - f.a2 * y;
                value[i] = y;
            }
        return clock % factor == 0;
    }
    Lanes value{};
private:
    struct Stage { double b0 = 0, a1 = 0, a2 = 0; Lanes z1{}, z2{}; };
    std::array<Stage, 2> stages{};
    double detectorRate = 48000;
    int factor = 1;
};

// One band-pass measured on the four detector lanes at once.
struct DetectorBand {
    double b0 = 0, a1 = 0, a2 = 0;
    DetectorFeed::Lanes z1{}, z2{};
    void tune(double frequency, double q, double rate) noexcept {
        const double w = 2 * pi * frequency / rate, alpha = std::sin(w) / (2 * q), a0 = 1 + alpha;
        b0 = alpha / a0; a1 = -2 * std::cos(w) / a0; a2 = (1 - alpha) / a0;
        clear();
    }
    void clear() noexcept { z1 = {}; z2 = {}; }
    DetectorFeed::Lanes tick(const DetectorFeed::Lanes& input) noexcept {
        DetectorFeed::Lanes output;
        for (size_t i = 0; i < 4; ++i) {
            const double x = b0 * input[i], y = x + z1[i];
            z1[i] = z2[i] - a1 * y;
            z2[i] = -x - a2 * y;
            output[i] = y;
        }
        // Keep silence free of denormals on threads without flush-to-zero.
        for (auto* state : {&z1, &z2})
            for (auto& v : *state) v = std::abs(v) < 1e-25 ? 0. : v;
        return output;
    }
};

// All storage is allocated in prepare(), never in tick()/process().
class Delay {
public:
    void prepare(double sr) { data.assign(static_cast<size_t>(std::ceil(sr * 0.012)) + 8, 0); head = 0; }
    void push(double x) noexcept { data[head] = x; head = (head + 1) % data.size(); }
    void clear() noexcept { std::fill(data.begin(), data.end(), 0); head = 0; }
    double read(double samples) const noexcept {
        const auto whole = static_cast<size_t>(samples);
        if (samples == 0) return data[(head + data.size() - 1) % data.size()];
        const double f = samples - static_cast<double>(whole);
        const auto at = [&](size_t d) { return data[(head + data.size() - 1 - d) % data.size()]; };
        // Causal third-order Lagrange fractional delay. Exact identity at zero.
        return at(whole) * (1-f)*(2-f)*(3-f)/6
             + at(whole+1) * f*(2-f)*(3-f)/2
             - at(whole+2) * f*(1-f)*(3-f)/2
             + at(whole+3) * f*(1-f)*(2-f)/6;
    }
private:
    std::vector<double> data;
    size_t head = 0;
};

// Finite ramps reach their exact endpoint; retargeting starts from the current value.
class Ramp {
public:
    void reset(double value) noexcept { current=target=value; remaining=0; step=0; }
    void set(double value,int samples) noexcept {
        if(value==target)return;
        target=value;remaining=std::max(1,samples);step=(target-current)/remaining;
    }
    double next() noexcept { if(remaining>0){current+=step;if(--remaining==0)current=target;}return current; }
    double value() const noexcept { return current; }
    bool finished() const noexcept { return remaining==0; }
private:
    double current=0,target=0,step=0;int remaining=0;
};
enum class LearnRejection { none, insufficient, weak, ambiguous, unstable };
struct LearnResult {
    double delayMs = 0, correlation = 0; bool invert = false, valid = false;
    double separation = 0;
    bool hasReference = false;
    LearnRejection rejection = LearnRejection::insufficient;
};
class PhaseLearner {
public:
    void prepare(double sr) {
        sampleRate = sr; decimation = std::max(1, static_cast<int>(sr / 2000));
        lowPole = std::exp(-2 * pi * 250 / sr); peakDecay = pole(120, sr); history.prepare(sr); start(); active = false;
    }
    void start() noexcept {
        for(auto* a:{&cross,&bassPower,&bassSum,&firstCross,&firstBassPower,&firstBassSum})a->fill(0);
        kickPower=kickSum=firstKickPower=firstKickSum=0;count=firstCount=0;
        elapsed = 0; lowBass = lowKick = kickEnvelope = 0; active = true; result = {};
    }
    void cancel() noexcept { active = false; }
    void tick(double bass, double kick) noexcept {
        // start() resets the low-pass states, and ignores the first 20 ms (history <=5 ms).
        // No need to run the learner while it is not listening.
        if (!active) return;
        lowBass = follow(lowBass, bass, lowPole); lowKick = follow(lowKick, kick, lowPole);
        history.push(lowBass);
        const double kickMagnitude = std::abs(lowKick);
        kickEnvelope = std::max(kickMagnitude, kickEnvelope * peakDecay);
        result.hasReference |= kickMagnitude > .001;
        ++elapsed;
        if (elapsed > static_cast<int>(sampleRate * 0.02) && elapsed % decimation == 0
            && kickMagnitude > std::max(.0001, kickEnvelope*.14)) {
            for (size_t i = 0; i < cross.size(); ++i) {
                const double b = history.read(static_cast<double>(i) * 0.00025 * sampleRate);
                cross[i] += b * lowKick; bassPower[i] += b * b;
                bassSum[i]+=b;
                if(elapsed<=static_cast<int>(2*sampleRate)){
                    firstCross[i]+=b*lowKick;firstBassPower[i]+=b*b;firstBassSum[i]+=b;
                }
            }
            kickPower += lowKick * lowKick; ++count;
            kickSum+=lowKick;
            if(elapsed<=static_cast<int>(2*sampleRate)){firstKickPower+=lowKick*lowKick;firstKickSum+=lowKick;++firstCount;}
        }
        if (elapsed >= static_cast<int>(4 * sampleRate)) {
            active = false;
            const auto corr=[](double xy,double xx,double sx,double yy,double sy,int n){
                if(n<1)return 0.0;
                const double vx=std::max(0.0,xx-sx*sx/n),vy=std::max(0.0,yy-sy*sy/n);
                // DC or near-constant signals do not establish an alignment.
                if(vx<std::max(1e-12,xx*.001)||vy<std::max(1e-12,yy*.001))return 0.0;
                return std::clamp((xy-sx*sy/n)/std::sqrt(vx*vy),-1.0,1.0);
            };
            std::array<double,21> correlations{};
            double best = 0;size_t bestIndex=0;
            for (size_t i = 0; i < cross.size(); ++i) {
                const double c=corr(cross[i],bassPower[i],bassSum[i],kickPower,kickSum,count);correlations[i]=c;
                if (std::abs(c) > best) {
                    best = std::abs(c);bestIndex=i;result.delayMs=static_cast<double>(i)*.25;result.correlation=best;result.invert=c<0;
                }
            }
            double competitor=0;
            for(size_t i=0;i<correlations.size();++i){
                if(i==bestIndex)continue;
                const double peak=std::abs(correlations[i]);
                const bool rising=i==0||peak>std::abs(correlations[i-1]);
                const bool falling=i+1==correlations.size()||peak>=std::abs(correlations[i+1]);
                if(rising&&falling)competitor=std::max(competitor,peak);
            }
            result.separation=best-competitor;
            const auto halfBest=[&](bool first){
                double peak=0;int index=0;bool invert=false;
                for(size_t i=0;i<cross.size();++i){
                    const double c=first?corr(firstCross[i],firstBassPower[i],firstBassSum[i],firstKickPower,firstKickSum,firstCount)
                        :corr(cross[i]-firstCross[i],bassPower[i]-firstBassPower[i],bassSum[i]-firstBassSum[i],kickPower-firstKickPower,kickSum-firstKickSum,count-firstCount);
                    if(std::abs(c)>peak){peak=std::abs(c);index=static_cast<int>(i);invert=c<0;}
                }
                return std::array<double,3>{static_cast<double>(index),invert?1.0:0.0,peak};
            };
            const auto first=halfBest(true),second=halfBest(false);
            const bool stable=first[2]>=.45&&second[2]>=.45&&first[1]==second[1]&&std::abs(first[0]-second[0])<=2;
            result.rejection=count<180||firstCount<60||count-firstCount<60||kickPower<=1e-5?LearnRejection::insufficient
                :best<.5?LearnRejection::weak:result.separation<.08?LearnRejection::ambiguous:!stable?LearnRejection::unstable:LearnRejection::none;
            result.valid=result.rejection==LearnRejection::none;
        }
    }
    double progress() const noexcept { return std::clamp(elapsed/(4*sampleRate),0.0,1.0); }
    bool learning() const noexcept { return active; }
    LearnResult getResult() const noexcept { return result; }
private:
    std::array<double,21> cross{},bassPower{},bassSum{},firstCross{},firstBassPower{},firstBassSum{};
    double sampleRate = 48000, lowPole = 0, lowBass = 0, lowKick = 0, kickPower = 0;
    double kickEnvelope = 0, peakDecay = 0;
    double kickSum=0,firstKickPower=0,firstKickSum=0;
    int decimation = 24, elapsed = 0, count = 0,firstCount=0;
    bool active = false;
    Delay history;
    LearnResult result;
};

inline double cornerForAllPassDegrees(double degrees, double hz, double rate) noexcept {
    const double angle = std::clamp(-degrees, .001, 179.999) * pi / 360;
    return std::clamp(rate / pi * std::atan(std::tan(pi * hz / rate) / std::tan(angle)), 20., 500.);
}

struct PhaseTap { float before = 0, after = 0; };

// Complementary bands sum to the original signal, including filter history.
struct DuckBands {
    std::array<double,2> body{}, broad{};
    std::array<double,3> split(double input,int channel,double bodyPole,double punchPole) noexcept {
        body[channel]=bodyPole*body[channel]+(1-bodyPole)*input;
        broad[channel]=punchPole*broad[channel]+(1-punchPole)*input;
        return {body[channel],broad[channel]-body[channel],input-broad[channel]};
    }
};

class Engine {
public:
    void prepare(double sr, double lookaheadMs = 0.) {
        sampleRate = std::clamp(sr, 8000.0, 384000.0);
        lookaheadSamples = int(std::round(std::clamp(lookaheadMs, 0., 50.) * .001 * sampleRate));
        const size_t lookaheadSize = size_t(lookaheadSamples) + 1;
        for (auto* ring : {&lookaheadBass, &lookaheadKick})
            for (auto& channel : *ring) channel.assign(lookaheadSize, 0.f);
        lookaheadHead = 0;
        // One spare slot distinguishes a full queue from an empty one.
        peakDuckMinValue.assign(lookaheadSize + 1, 1.);
        peakDuckMinIndex.assign(lookaheadSize + 1, 0);
        for (auto& average : peakDuckAverage) average.data.assign(lookaheadSize, 1.);
        peakDuckAttackSamples = -1;
        kickEqFilters = {};
        nextKickEqFilters = {};
        kickEqRetune.reset(1);
        kickEqHz = kickEqDb = 0;
        kickEqMix.reset(0);
        duckEnvelope = duckReduction = 0;
        resetPeakDuckEnvelope();
        duckDetectorRelease = pole(12, sampleRate);
        duckBodyPole=std::exp(-2*pi*110/sampleRate);
        duckPunchPole=std::exp(-2*pi*800/sampleRate);
        duckModeInitialised = false;
        duckBassBands={};duckKickBands={};
        duckShelf = {}; deepDuckShelf = {}; duckShelfHz = 0;
        duckBandEnvelope.fill(0);duckBandReduction.fill(0);
        subMono = {}; tapSubMono = {}; subMonoMix.reset(0); subMonoCutoff = 0;
        monitorMix.reset(0);
        dryMonitorGain.reset(1);
        monitorGain.reset(1);
        wetPower = 0;
        glueSignalHoldSamples = static_cast<int>(sampleRate * 0.04);
        glueRestartSamples = static_cast<int>(sampleRate * 0.5);
        resetGlueReference();
        envelope = kickFast = kickSlow = 0;
        thresholdDb = -24; ratio = 2; attackMs = 20; releaseMs = 180;
        glueReduction = 0; onsetClock = lastOnset = 0; kickIntervalMs = 0;
        controlCounter = 0; smoothed = false; meters = {};
        directWeightDenominator = std::max(1e-12, *std::max_element(focusWeights.begin(),focusWeights.end()));
        setUnmaskFundamental(0);
        resetUnmaskUpperCut();
        adaptiveUnmask = false;
        unmaskModeKnown = false;
        unmaskFiltersIdle = unmaskDetectorsIdle = false;
        adaptiveBells = {};
        unmaskKickWeight = 0;
        unmaskBassPeakE = 0;
        unmaskKickPeak = 0;
        unmaskKeySpanDb = 30.;
        unmaskAgcSamples = 0;
        globalInitialised=globalPaused=false;globalRamp.reset(1);delayFade.reset(1);polarityRamp.reset(1);
        inputPowerMeter = outputPowerMeter = outputHeld = kickHeld = 0;
        focusHz = 75; trackedFocusHz = 75; focusCandidate=-1;focusCandidateSamples=0;focusAcquisitions=0;focusReferenceSeen=0;
        cachedRotationHz = -1; cachedAllpassA = 0;
        cutDb.fill(0); kickE.fill(0); bassE.fill(0); focusBassE.fill(0);directCutDb=0;directMix=0;directFilters={};
        allpassX.fill(0); allpassY.fill(0);
        angleX={};angleY={};angleMix=0;angleCoefficient=0;angleLag=0;angleTransition.reset(1);
        for (auto& d : delays) d.prepare(sampleRate);
        detectorFeed.prepare(sampleRate);
        detectorA = pole(15, detectorFeed.rate());
        for (size_t b = 0; b < frequencies.size(); ++b) manualDetectors[b].tune(frequencies[b], 2, detectorFeed.rate());
        manualActivity = 0;
        unmaskModeFade.reset(1);
        duckLowBand = false;
        learner.prepare(sampleRate);tube.prepare(sampleRate);tubeAgc.prepare(sampleRate,5000);
        for (size_t b = 0; b < frequencies.size(); ++b) {
            for (int c = 0; c < 2; ++c) {
                detectorsBass[b][c] = {}; detectorsKick[b][c] = {}; filters[b][c] = {};
                detectorsBass[b][c].bandpass(frequencies[b], 2, sampleRate);
                focusBassFilters[b][c] = {};
                focusBassFilters[b][c].bandpass(frequencies[b], 4, sampleRate);
                detectorsKick[b][c].bandpass(frequencies[b], 2, sampleRate);
            }
        }
        for (size_t i = 0; i < agc.size(); ++i) agc[i].prepare(sampleRate, i == 2 ? 12000 : 5000);
        energyA = pole(300, sampleRate); rmsA = pole(10, sampleRate);
        smoothA = pole(20, sampleRate); bandA = pole(15, sampleRate);
        kickFastA = pole(3, sampleRate); kickSlowA = pole(100, sampleRate);
        parameterA = pole(500, sampleRate / 32); // ratio and automatic timing adapt over 500 ms
        cutAttackA = pole(8, sampleRate); cutReleaseA = pole(120, sampleRate);
        focusA = pole(200, sampleRate / 32); peakA = pole(kickPeakHoldMs, sampleRate);
        unmaskKickPeakA = pole(1000, sampleRate);
        filterParameterA = pole(20, sampleRate / 32);
        attackA = pole(attackMs, sampleRate); releaseA = pole(releaseMs, sampleRate);
    }
    void startLearn() noexcept { learner.start(); }
    void cancelLearn() noexcept { learner.cancel(); }
    bool learning() const noexcept { return learner.learning(); }
    double learnProgress() const noexcept { return learner.progress(); }
    LearnResult learnResult() const noexcept { return learner.getResult(); }
    const Meters& getMeters() const noexcept { return meters; }
    bool hasWetOutput() const noexcept {
        return globalRamp.value() == 1 && monitorMix.value() == 0 && deltaMix < 1e-4
            && !tube.isAuditioning();
    }
    // Frozen adaptation/AGC values are part of the session state, not only UI parameters.
    using RuntimeState = std::array<double, 9>;
    RuntimeState runtimeState() const noexcept {
        return {thresholdDb, ratio, attackMs, releaseMs,
                agc[0].learnedDb(), agc[1].learnedDb(), agc[2].learnedDb(), focusHz,tubeAgc.learnedDb()};
    }
    void restoreRuntime(const RuntimeState& r) noexcept {
        thresholdDb = std::clamp(r[0], -100.0, 12.0); ratio = std::clamp(r[1], 1.0, 4.0);
        attackMs = std::clamp(r[2], 5.0, 80.0); releaseMs = std::clamp(r[3], 50.0, 500.0);
        attackA = pole(attackMs, sampleRate); releaseA = pole(releaseMs, sampleRate);
        for (size_t i = 0; i < agc.size(); ++i) agc[i].restore(r[4+i]);
        focusHz = trackedFocusHz = std::clamp(r[7], 30.0, 250.0);
        tubeAgc.restore(r[8]);
    }
    void clearHistory(bool preserveLearn=false) noexcept {
        for (auto& d : delays) d.clear();
        for (auto* bank : {&detectorsBass, &detectorsKick, &focusBassFilters})
            for (auto& band : *bank) for (auto& f : band) f.z1 = f.z2 = 0;
        filters={};cutDb.fill(0);
        allpassX.fill(0); allpassY.fill(0);
        angleX={};angleY={};angleMix=0;angleCoefficient=0;angleLag=0;angleTransition.reset(1);
        duckEnvelope = duckReduction = 0;
        resetPeakDuckEnvelope();
        meters.duckReductionDb = meters.duckPeakReductionDb = 0;
        duckModeInitialised = false;
        duckBassBands={};duckKickBands={};
        duckShelf = {}; deepDuckShelf = {}; duckShelfHz = 0;
        duckBandEnvelope.fill(0);duckBandReduction.fill(0);
        subMono.clear(); tapSubMono.clear();
        bassE.fill(0); kickE.fill(0); focusBassE.fill(0);
        setUnmaskFundamental(0);
        resetUnmaskUpperCut();
        resetManualDetectors();
        adaptiveUnmask = false;
        unmaskModeKnown = false;
        unmaskFiltersIdle = unmaskDetectorsIdle = false;
        adaptiveBells = {};
        unmaskKickWeight = 0;
        unmaskBassPeakE = 0;
        unmaskKickPeak = 0;
        unmaskKeySpanDb = 30.;
        unmaskAgcSamples = 0;
        focusCandidate=-1;focusCandidateSamples=0;
        resetGlueReference();
        envelope = glueReduction = kickFast = kickSlow = 0;
        inputPowerMeter = outputPowerMeter = outputHeld = kickHeld = 0;
        if(!preserveLearn)learner.cancel();
        tube.clear();directCutDb=0;directFilters={};
        for (auto& filter : kickEqFilters) filter.z1 = filter.z2 = 0;
        for (auto& filter : nextKickEqFilters) filter.z1 = filter.z2 = 0;
        wetPower = 0;
    }

    // Latency added by the Peak Duck lookahead. Every path, including the
    // inactive and host-bypassed ones, is delayed by the same amount.
    int latencySamples() const noexcept { return lookaheadSamples; }
    // The dry bass and kick as the engine processed them in the last call
    // (at most lookaheadChunk samples), aligned with its output.
    const float* delayedDry(int channel) const noexcept { return lookaheadDryOut[size_t(channel)].data(); }
    const float* delayedKick(int channel) const noexcept { return lookaheadKickOut[size_t(channel)].data(); }
    static constexpr int lookaheadChunk = 256;

    void process(float* const* bass, int channels, const float* const* kick, int kickChannels,
                 int samples, const Settings& s, double bpm = 0, PhaseTap* phaseTap = nullptr,
                 UnmaskResponse* unmaskPeak = nullptr, float* const* withoutUnmask = nullptr) noexcept {
        if (channels < 1 || channels > 2) return;
        if (lookaheadSamples == 0) {
            processCore(bass, channels, kick, kick, kickChannels, samples, s, bpm, phaseTap, unmaskPeak, withoutUnmask);
            return;
        }
        const int attack = peakDuckAttackFor(s);
        // The Duck meter is the gain at the end of the block, its peak the
        // deepest cut inside it.
        double peakMeter = 0;
        for (int offset = 0; offset < samples; offset += lookaheadChunk) {
            const int count = std::min(lookaheadChunk, samples - offset);
            delayChunk(bass, channels, kick, kickChannels, offset, count, attack);
            float* chunkBass[2]{};
            const float* chunkKick[2]{};
            const float* chunkDetector[2]{};
            for (int c = 0; c < channels; ++c) chunkBass[c] = bass[c] + offset;
            for (int c = 0; c < std::min(kickChannels, 2); ++c) {
                chunkKick[c] = lookaheadKickOut[size_t(c)].data();
                chunkDetector[c] = lookaheadDetector[size_t(c)].data();
            }
            const bool keyed = kick && kickChannels > 0;
            float* chunkTap[2]{};
            if (withoutUnmask) for (int c = 0; c < channels; ++c) chunkTap[c] = withoutUnmask[c] + offset;
            processCore(chunkBass, channels, keyed ? chunkKick : nullptr, keyed ? chunkDetector : nullptr,
                        kickChannels, count, s, bpm, phaseTap ? phaseTap + offset : nullptr, unmaskPeak,
                        withoutUnmask ? chunkTap : nullptr);
            peakMeter = std::max(peakMeter, meters.duckPeakReductionDb);
        }
        meters.duckPeakReductionDb = peakMeter;
    }
    // Host bypass: keep the delay lines running so the bypassed bass stays
    // aligned with the declared latency and resumes without a gap.
    void processBypassed(float* const* bass, int channels, const float* const* kick, int kickChannels,
                         int samples) noexcept {
        if (channels < 1 || channels > 2 || lookaheadSamples == 0) return;
        for (int offset = 0; offset < samples; offset += lookaheadChunk)
            delayChunk(bass, channels, kick, kickChannels, offset, std::min(lookaheadChunk, samples - offset), 0);
    }

private:
    int peakDuckAttackFor(const Settings& s) const noexcept {
        return int(std::round(std::clamp(s.duckPeakAttackMs, peakDuckMinimumAttackMs, peakDuckLookaheadMs)
                              * .001 * sampleRate));
    }
    void delayChunk(float* const* bass, int channels, const float* const* kick, int kickChannels,
                    int offset, int count, int attack) noexcept {
        const int size = lookaheadSamples + 1;
        // The detector reads the kick early by the attack time.
        const int detectorDelay = lookaheadSamples - std::clamp(attack, 0, lookaheadSamples);
        const bool keyed = kick && kickChannels > 0;
        for (int n = 0; n < count; ++n) {
            const int write = lookaheadHead;
            const int oldest = (write + 1) % size;
            const int detector = (write + size - detectorDelay) % size;
            for (int c = 0; c < channels; ++c) {
                auto& ring = lookaheadBass[size_t(c)];
                ring[size_t(write)] = bass[c][offset + n];
                bass[c][offset + n] = ring[size_t(oldest)];
                lookaheadDryOut[size_t(c)][size_t(n)] = ring[size_t(oldest)];
            }
            for (int c = 0; c < 2; ++c) {
                auto& ring = lookaheadKick[size_t(c)];
                ring[size_t(write)] = keyed && c < kickChannels ? kick[c][offset + n] : 0.f;
                lookaheadKickOut[size_t(c)][size_t(n)] = ring[size_t(oldest)];
                lookaheadDetector[size_t(c)][size_t(n)] = ring[size_t(detector)];
            }
            lookaheadHead = oldest;
        }
    }

public:
    void processCore(float* const* bass, int channels, const float* const* kick, const float* const* kickDetector,
                     int kickChannels, int samples, const Settings& s, double bpm = 0, PhaseTap* phaseTap = nullptr,
                     UnmaskResponse* unmaskPeak = nullptr, float* const* withoutUnmask = nullptr) noexcept {
        if (channels < 1 || channels > 2) return;
        tube.configure(s.tube);
        const int rampSamples=std::max(1,static_cast<int>(sampleRate*.02));
        if(!globalInitialised){globalRamp.reset(s.active?1:0);globalInitialised=true;}
        globalRamp.set(s.active?1:0,rampSamples);
        const auto passDry = [&](int first) {
            if(!globalPaused){clearHistory();globalPaused=true;}
            // Leave every finite input bit untouched, including IEEE signed zeros/subnormals.
            meters.matchGainDb=meters.kickPeak=0;
            meters.glueReductionDb=meters.unmaskReductionDb=meters.tubeAgcDb=0;meters.agcDb.fill(0);meters.cutsDb.fill(0);
            meters.tubeAddedDb=-120;
            meters.bassDb.fill(-120);meters.kickDb.fill(-120);
            if (withoutUnmask) for (int c=0;c<channels;++c) std::copy(bass[c]+first,bass[c]+samples,withoutUnmask[c]+first);
            for(int n=first;n<samples;++n){
                std::array<double,2> dry{};
                for(int c=0;c<channels;++c){if(!std::isfinite(bass[c][n]))bass[c][n]=0;dry[c]=bass[c][n];}
                inputPowerMeter=follow(inputPowerMeter,power(dry,channels),energyA);
                outputHeld*=peakA;for(int c=0;c<channels;++c)outputHeld=std::max(outputHeld,std::abs(dry[c]));
            }
            meters.peak=outputHeld;meters.inputRmsDb=meters.outputRmsDb=db(std::sqrt(inputPowerMeter));
        };
        if (!s.active && globalRamp.finished()) {
            passDry(0);
            return;
        }
        globalPaused=false;
        const double midTarget = s.unmaskStereoMode == UnmaskStereoMode::side ? 0 : 1;
        const double sideTarget = s.unmaskStereoMode == UnmaskStereoMode::mid ? 0 : 1;
        const double focusLow = std::clamp(std::min(s.unmaskFocusMinHz, s.unmaskFocusMaxHz), 30.0, 250.0);
        const double focusHigh = std::clamp(std::max(s.unmaskFocusMinHz, s.unmaskFocusMaxHz), 30.0, 250.0);
        const bool requestedAdaptive = s.unmaskTrack && s.unmaskBandLimit > 0;
        const double learnedRoot = !requestedAdaptive && s.unmaskDirect && s.unmaskTrack ? unmaskReferenceInRange(s) : 0;
        const auto switchUnmaskMode = [&] {
            adaptiveUnmask = requestedAdaptive;
            adaptiveBells = {};
            resetManualDetectors();
            setUnmaskFundamental(learnedRoot);
        };
        if (!unmaskModeKnown || !s.unmask) {
            if (learnedRoot != unmaskRootHz || requestedAdaptive != adaptiveUnmask) switchUnmaskMode();
            unmaskModeKnown = true;
            unmaskModeFade.reset(1);
        } else if (requestedAdaptive == adaptiveUnmask && learnedRoot != unmaskRootHz) switchUnmaskMode();
        // AUTO FOCUS and manual focus use different filters. Fade the running
        // set out before replacing it: dropping an active cut is a click.
        unmaskModeFade.set(requestedAdaptive == adaptiveUnmask ? 1 : 0, std::max(1, rampSamples / 2));
        const double width = std::clamp(s.unmaskWidth, 0.0, 1.0);
        const double filterQTarget = 3.5 - 2.6 * width;
        // Give adaptive bells a useful width range while preserving Q at the 55% default.
        const double directQTarget = requestedAdaptive ? 12.125 - 10 * width
                                   : s.unmaskTrack ? 8 - 2.5 * width : filterQTarget;
        if (!smoothed) {
            midMix.reset(midTarget);
            sideMix.reset(sideTarget);
            glueMix = s.glue ? 1 : 0; phaseMix = s.phase ? 1 : 0;
            unmaskMix = s.unmask ? 1 : 0; delaySamples = s.delayMs * sampleRate / 1000;
            polarity = s.invert ? -1 : 1; rotationMix = s.rotate ? 1 : 0;
            rotationHz = s.rotationHz; outputGain = gain(s.outputDb); balanceRamp.reset(gain(std::clamp(s.balanceTrimDb,-12.,12.))); smoothed = true;
            previousDelaySamples=delaySamples;delayFade.reset(1);polarityRamp.reset(polarity);
            deltaMix = s.delta && s.unmask && !(s.tube.enabled&&s.tube.audition) ? 1 : 0;
            directMix=s.unmaskDirect?1:0;
            smoothedFilterQ = filterQTarget;
            smoothedDirectQ = directQTarget;
            if (learnedRoot > 0 && !s.unmaskHold) focusHz = trackedFocusHz = learnedRoot;
        }
        meters.unmaskAttackMs=std::clamp(s.unmaskAttackMs,0.0,50.0);
        meters.unmaskReleaseMs=s.unmaskSync?noteMilliseconds(s.unmaskReleaseNote,bpm):std::clamp(s.unmaskReleaseMs,30.0,500.0);
        const double bandReplacementA = pole(8., sampleRate);
        cutAttackA = pole(meters.unmaskAttackMs, sampleRate);
        cutReleaseA = pole(meters.unmaskReleaseMs, sampleRate);
        const double trimTarget = gain(std::clamp(s.outputDb, -24.0, 12.0));
        const double delayTarget = std::clamp(s.delayMs, 0.0, 5.0)*sampleRate/1000;
        const double rotationTarget = std::clamp(s.rotationHz, 20.0, 500.0);
        const double degrees=std::clamp(s.phaseAngle,-180.,180.);
        const bool useAngle=degrees!=0;
        const double requestedLag = degrees>0 ? 360-degrees : -degrees;
        const int angleFadeSamples = std::max(1,static_cast<int>(sampleRate * .006));
        // Two first-order sections give a full circle of phase at the
        // reference while retaining unity magnitude and no lookahead.
        double angleTarget=angleCoefficient;
        if (useAngle) {
            const double lag=requestedLag*pi/720;
            const double t=std::tan(pi*std::clamp(s.phaseReference,30.,130.)/sampleRate)/
                std::tan(lag);
            angleTarget=std::clamp((t-1)/(t+1),-.999999,.999999);
            if (angleMix==0) {
                angleCoefficient=angleTarget;
                angleLag=requestedLag;
                angleX={};angleY={};angleTransition.reset(1);
            }
        }
        const double glueAmount = std::clamp(s.glueAmount, 0.0, 1.0);
        const double unmaskDepth = std::clamp(s.unmaskMaxCutDb, 3.0, 12.0)*std::clamp(s.unmaskAmount, 0.0, 1.0);
        const double directDepth = std::clamp(s.unmaskAttenuationDb, 0.0, 24.0);
        const double widthOctaves = 0.25 + 1.25 * width;
        const bool unmaskAgcAvailable = s.agc[2].enabled && s.unmask && kick && kickChannels > 0
            && (s.unmaskDirect ? directDepth : unmaskDepth) > 0;
        const int unmaskAgcHold = static_cast<int>(sampleRate * .001 *
            std::clamp(noteMilliseconds(4, bpm) * 1.25, 500.0, 1250.0));
        if (!unmaskAgcAvailable) unmaskAgcSamples = 0;
        polarityRamp.set(s.invert?-1:1,rampSamples);
        midMix.set(midTarget, rampSamples);
        sideMix.set(sideTarget, rampSamples);
        const bool eqOn = s.kickEqEnabled && s.kickEqFrequency >= 30 && s.kickEqCut > 0;
        const double eqHz = std::clamp(s.kickEqFrequency, 30.0, 130.0);
        const double eqDb = std::clamp(s.kickEqCut, 0.0, 4.0);
        if (eqOn && kickEqRetune.finished() && (eqHz != kickEqHz || eqDb != kickEqDb)) {
            kickEqHz = eqHz;
            kickEqDb = eqDb;
            const bool retune = kickEqMix.value() > 0;
            auto& filters = retune ? nextKickEqFilters : kickEqFilters;
            filters = {};
            for (auto& filter : filters)
                filter.peak(kickEqHz, 3.0, -kickEqDb, sampleRate);
            if (retune) {
                kickEqRetune.reset(0);
                kickEqRetune.set(1, rampSamples);
            }
        }
        kickEqMix.set(eqOn ? 1 : 0, rampSamples);
        const bool runEq = eqOn || !kickEqMix.finished();
        if (!runEq) {
            for (auto& filter : kickEqFilters) filter.z1 = filter.z2 = 0;
            if (!kickEqRetune.finished()) {
                kickEqFilters = nextKickEqFilters;
                for (auto& filter : kickEqFilters) filter.z1 = filter.z2 = 0;
                kickEqRetune.reset(1);
            }
        }
        balanceRamp.set(gain(std::clamp(s.balanceTrimDb,-12.,12.)),rampSamples);
        const bool normalMonitoring = !s.delta && !(s.tube.enabled && s.tube.audition);
        monitorMix.set(s.auditionDry && normalMonitoring ? 1 : 0, rampSamples);
        const bool match = s.matchEnabled && normalMonitoring;
        if (!match) {
            monitorGain.set(gain(s.auditionWetDb), rampSamples);
            wetPower = 0;
        }
        dryMonitorGain.set(gain(s.auditionDryDb), rampSamples);
        subMonoMix.set(channels == 2 && s.subMono ? 1 : 0, rampSamples);
        const bool runSubMono = channels == 2 && (s.subMono || !subMonoMix.finished());
        const double subMonoTarget = std::clamp(s.subMonoHz, 40., 250.);
        if (!runSubMono) { subMono.clear(); tapSubMono.clear(); subMonoCutoff = 0; }
        else if (subMonoCutoff == 0) subMonoCutoff = subMonoTarget;
        const bool monitor = match || !monitorMix.finished() || monitorMix.value() != 0 || !monitorGain.finished() || monitorGain.value() != 1 || !dryMonitorGain.finished();
        const bool duckHasKey = kick && kickChannels > 0;
        const bool duckEnabled = s.duck && s.active && !(s.tube.enabled && s.tube.audition) && duckHasKey;
        const double legacyShelfGain = gain(-18.);
        const double deepShelfGain = gain(-maxDuckDepthDb);
        const double peakDuckTarget = duckEnabled && s.duckPeak ? 1. : 0.;
        const double duckBandTarget = s.duckMultiband ? 1 : 0;
        if (!duckModeInitialised) {
            duckBandMix.reset(duckBandTarget);
            duckPeakMix.reset(peakDuckTarget);
            duckLowBand = s.duckLowHz > 0;
            duckModeInitialised = true;
        }
        // Zero Hz selects the older three-band path. Its filters are not
        // interchangeable with the shelves, so go through full-band first.
        if (duckBandMix.value() == 0 && duckBandMix.finished()) duckLowBand = s.duckLowHz > 0;
        duckBandMix.set(duckLowBand == (s.duckLowHz > 0) ? duckBandTarget : 0,rampSamples);
        duckPeakMix.set(peakDuckTarget,rampSamples);
        const bool runPeakDuck = peakDuckTarget > 0 || !duckPeakMix.finished();
        const double peakDuckTailEnd = runPeakDuck
            ? gain(std::clamp(s.duckPeakCeilingDb,minimumPeakDuckThresholdDb,maximumPeakDuckThresholdDb)) : 1.;
        const double peakReferenceRelease = runPeakDuck ? pole(700.,sampleRate) : 0.;
        const int peakReferenceSamples = int(std::round(1.5*sampleRate));
        const double peakDuckRelease = runPeakDuck
            ? pole(.5*std::clamp(s.duckPeakReleaseMs,peakDuckMinimumReleaseMs,350.),sampleRate) : 0.;
        const double peakDetectorRelease = runPeakDuck ? pole(peakDuckMinimumReleaseMs,sampleRate) : 0.;
        const int peakBridgeSamples = int(std::round(peakDuckCrestBridgeMs*.001*sampleRate));
        const int peakHoldSamples = runPeakDuck ? int(std::round(std::clamp(s.duckPeakHoldMs,0.,100.)*.001*sampleRate)) : 0;
        // Without lookahead the attack ramp would only delay the cut.
        const int peakAttackSamples = lookaheadSamples > 0 ? std::min(peakDuckAttackFor(s), lookaheadSamples) : 0;
        if (duckPeakMix.value()==0. || !duckHasKey) resetPeakDuckEnvelope();
        if (runPeakDuck && peakAttackSamples != peakDuckAttackSamples) resizePeakDuckAttack(peakAttackSamples);
        duckPeakHoldRemaining=std::min(duckPeakHoldRemaining,peakHoldSamples);
        const bool envelopeActive = duckEnabled && (!s.duckPeak || duckPeakMix.value() < 1.);
        const double duckDepth = envelopeActive ? std::clamp(s.duckAmountDb,0.,maxDuckDepthDb) : 0.;
        const bool requestedLowBand = s.duckLowHz > 0;
        const bool runDuck = duckDepth > 0 || duckReduction > 0
            || std::any_of(duckBandReduction.begin(),duckBandReduction.end(),[](double v){return v>0;});
        if (!runDuck) duckLowBand = requestedLowBand;
        const bool runDuckShelf = runDuck && (duckLowBand || requestedLowBand) && (s.duckMultiband || duckBandMix.value() > 0);
        const double duckShelfTarget = requestedLowBand || duckShelfHz == 0 ? std::clamp(s.duckLowHz, 60., 250.) : duckShelfHz;
        const auto tuneDuckShelves = [&] {
            for (auto& filter : duckShelf) filter.lowShelf(duckShelfHz, legacyShelfGain, sampleRate);
            for (auto& filter : deepDuckShelf) filter.lowShelf(duckShelfHz, deepShelfGain, sampleRate);
        };
        if (runDuckShelf && duckShelfHz == 0) {
            duckShelfHz = duckShelfTarget;
            tuneDuckShelves();
        } else if (!runDuckShelf && duckShelfHz != 0) {
            duckShelf = {}; deepDuckShelf = {}; duckShelfHz = 0;
        }
        const double duckAttack = runDuck ? pole(std::clamp(s.duckAttackMs,0.,20.),sampleRate) : 0.;
        const double duckReleaseMs = s.duckSync ? noteMilliseconds(s.duckReleaseNote,bpm)
                                            : std::clamp(s.duckReleaseMs,20.,350.);
        const double duckRelease = runDuck ? pole(duckDepth > 0 ? duckReleaseMs : 5.,sampleRate) : 0.;
        if (duckDepth == 0) {
            duckEnvelope=0;
            duckBandEnvelope.fill(0);
        }
        if (!runDuck) {
            duckBassBands={};duckKickBands={};
            duckBandMix.reset(duckBandTarget);
        }
        double displayedDuckReduction=0, peakDuckReduction=0;
        double displayedPeakDuckGain=1, minimumPeakDuckGain=1;
        double glueGain = 1;
        for (int n = 0; n < samples; ++n) {
            // The Power ramp blends this dry signal in: an invalid host sample
            // must not reach the output through it.
            const float dryLeft=std::isfinite(bass[0][n])?bass[0][n]:0.f;
            const float dryRight=channels==2&&std::isfinite(bass[1][n])?bass[1][n]:0.f;
            const double activeMix=globalRamp.next();
            if (activeMix==0) {
                // Finish the bypass at its exact sample, even inside a big
                // host block. Resuming must not reuse pre-bypass history.
                passDry(n);
                return;
            }
            if (adaptiveUnmask != requestedAdaptive && unmaskModeFade.finished() && unmaskModeFade.value() == 0) {
                switchUnmaskMode();
                directCutDb = 0;
                directFilters = {};
                smoothedDirectQ = directQTarget;
                unmaskModeFade.set(1, std::max(1, rampSamples / 2));
            }
            const bool adaptive = adaptiveUnmask;
            const double modeFade = unmaskModeFade.next();
            const double mid = midMix.next();
            const double side = channels == 2 ? sideMix.next() : 0;
            const bool linked = mid == 1 && (channels == 1 || side == 1);
            std::array<double, 2> x{}, k{};
            for (int c = 0; c < channels; ++c) x[c] = std::isfinite(bass[c][n]) ? bass[c][n] : 0;
            if (kick && kickChannels > 0) {
                // Detector powers are linked; opposite-polarity stereo never cancels here.
                k[0] = std::isfinite(kick[0][n]) ? kick[0][n] : 0;
                k[1] = kickChannels > 1 ? (std::isfinite(kick[1][n]) ? kick[1][n] : 0) : k[0];
            }
            double inputPower = power(x, channels);
            inputPowerMeter = follow(inputPowerMeter, inputPower, energyA);
            if (runEq) {
                const double mix = kickEqMix.next();
                if (kickEqRetune.finished()) {
                    for (int c = 0; c < channels; ++c)
                        x[c] += mix * (kickEqFilters[c].tick(x[c]) - x[c]);
                } else {
                    const double fade = kickEqRetune.next();
                    for (int c = 0; c < channels; ++c) {
                        const double old = kickEqFilters[c].tick(x[c]);
                        const double next = nextKickEqFilters[c].tick(x[c]);
                        x[c] += mix * (old + fade * (next - old) - x[c]);
                    }
                    if (kickEqRetune.finished()) kickEqFilters = nextKickEqFilters;
                }
                inputPower = power(x, channels);
            }
            const double kp = power(k, 2);
            kickHeld = std::max(std::max(std::abs(k[0]), std::abs(k[1])), kickHeld * peakA);
            // Unmask times its cut against the last hit, not a fast-decaying
            // peak that would follow a long kick tail down and keep it "loud".
            unmaskKickPeak = std::max(std::max(std::abs(k[0]), std::abs(k[1])), unmaskKickPeak * unmaskKickPeakA);
            // Keep the reference through short gaps and reacquire it on the next phrase.
            if (inputPower > 1e-8) { // -80 dBFS
                glueQuietSamples = 0;
            } else if (glueQuietSamples < glueRestartSamples && ++glueQuietSamples == glueRestartSamples) {
                resetGlueReference();
            }
            const bool updateGlueReference = glueQuietSamples < glueSignalHoldSamples;
            if (updateGlueReference) {
                bassEnergy = follow(bassEnergy, inputPower, energyA);
                glueReferenceWeight = follow(glueReferenceWeight, 1, energyA);
            }
            envelope = follow(envelope, inputPower, rmsA);
            kickFast = follow(kickFast, kp, kickFastA); kickSlow = follow(kickSlow, kp, kickSlowA);
            ++onsetClock;
            if (kickFast > 1e-7 && kickFast > kickSlow * 2.5
                && onsetClock - lastOnset > static_cast<std::uint64_t>(sampleRate * 0.12)) {
                const double interval = 1000.0 * static_cast<double>(onsetClock - lastOnset) / sampleRate;
                if (lastOnset > 0 && interval < 2000) kickIntervalMs = interval;
                lastOnset = onsetClock;
            }
            unmaskMix = follow(unmaskMix, s.unmask ? 1 : 0, smoothA);
            // After the OFF fade, stop the UNMASK audio filters. The band
            // detectors keep running for Auto Focus and the analyzer.
            if (!s.unmask && unmaskMix < 1e-6) unmaskMix = 0;
            const bool unmaskIdle = !s.unmask && unmaskMix == 0;
            // Without Auto Focus tracking nothing reads the detectors either.
            const bool unmaskFocusIdle = unmaskIdle && (!s.unmaskTrack || s.unmaskHold);
            if (unmaskIdle != unmaskFiltersIdle) {
                unmaskFiltersIdle = unmaskIdle;
                if (unmaskIdle) resetUnmaskFilters();
            }
            if (unmaskFocusIdle != unmaskDetectorsIdle) {
                unmaskDetectorsIdle = unmaskFocusIdle;
                if (unmaskFocusIdle) resetUnmaskDetectors();
            }
            if (++controlCounter == 32) {
                controlCounter = 0;
                smoothedFilterQ = follow(smoothedFilterQ, filterQTarget, filterParameterA);
                smoothedDirectQ = follow(smoothedDirectQ, directQTarget, filterParameterA);
                if (runDuckShelf && duckShelfHz != duckShelfTarget) {
                    duckShelfHz = follow(duckShelfHz, duckShelfTarget, filterParameterA);
                    if (std::abs(duckShelfHz - duckShelfTarget) < .01) duckShelfHz = duckShelfTarget;
                    tuneDuckShelves();
                }
                unmaskKeySpanDb = s.unmaskDirect ? unmaskKeySpan(kickHeld) : 30.;
                if (!s.glueLocked && updateGlueReference) {
                    // Normalise the RMS over the samples observed so far. A second
                    // average in dB would keep the threshold low during a fade-in.
                    const double referencePower = bassEnergy / glueReferenceWeight;
                    thresholdDb = db(std::sqrt(referencePower)) - 3;
                    glueReferenceReady = true;
                    const double crest = std::clamp(db(std::sqrt(std::max(envelope, 1e-20) / referencePower)), 0.0, 12.0);
                    ratio = follow(ratio, 1.5 + 2 * glueAmount, parameterA);
                    attackMs = follow(attackMs, 15 + crest, parameterA);
                    const bool validBpm = std::isfinite(bpm) && bpm >= 20 && bpm <= 400;
                    const bool recentKick = onsetClock - lastOnset < static_cast<std::uint64_t>(sampleRate * 2) && kickIntervalMs > 0;
                    const double context = recentKick ? (validBpm ? (kickIntervalMs + 60000 / bpm) / 2 : kickIntervalMs)
                                                     : (validBpm ? 60000 / bpm : 450);
                    releaseMs = follow(releaseMs, std::clamp(context * 0.4, 80.0, 300.0), parameterA);
                }
                if(s.glueTiming!=0){
                    attackMs=std::clamp(s.glueAttackMs,.1,500.0);
                    releaseMs=s.glueTiming==2?noteMilliseconds(s.glueReleaseNote,bpm):std::clamp(s.glueReleaseMs,1.0,4000.0);
                }
                attackA = pole(attackMs, sampleRate); releaseA = pole(releaseMs, sampleRate);
                if (!adaptive && s.unmaskTrack && !s.unmaskHold) {
                    updateAutoFocus(s.kickReferenceHz, focusLow, focusHigh, s.unmaskDirect);
                } else {
                    focusCandidate = -1;
                    focusCandidateSamples = 0;
                }
                double targetFocus = s.unmaskTrack ? std::clamp(trackedFocusHz, focusLow, focusHigh) : std::clamp(s.unmaskFrequency, 30.0, 250.0);
                // A nearby detector band represents the same conflict as
                // the learned frequency, even when its overlap is light.
                if (learnedRoot > 0 && std::abs(targetFocus - learnedRoot) <= learnedRoot * .15)
                    targetFocus = learnedRoot;
                if (!s.unmaskHold || !s.unmaskTrack) {
                    focusHz = std::exp(follow(std::log(focusHz), std::log(targetFocus), focusA));
                    if (s.unmaskTrack && (focusLow > 30 || focusHigh < 250))
                        focusHz = std::clamp(focusHz, focusLow, focusHigh);
                }
                double weightSum = 0;
                for (size_t b = 0; b < frequencies.size(); ++b) {
                    const double octaves = std::log2(frequencies[b] / focusHz) / widthOctaves;
                    focusWeights[b] = std::exp(-0.5 * octaves * octaves);
                    weightSum += focusWeights[b];
                }
                double commandedCutSum = 0;
                for (double value : cutDb) commandedCutSum -= value;
                const double cap = std::clamp(s.unmaskMaxCutDb, 3.0, 12.0);
                const double correction = commandedCutSum > cap ? cap / commandedCutSum : 1;
                for (size_t b = 0; b < frequencies.size(); ++b) {
                    cutDb[b] *= correction;
                    focusWeights[b] /= std::max(weightSum, 1e-9);
                    if (unmaskIdle) continue;
                    auto& left = filters[b][0]; auto& right = filters[b][1];
                    left.peak(frequencies[b], smoothedFilterQ, cutDb[b], sampleRate);
                    right.b0=left.b0; right.b1=left.b1; right.b2=left.b2; right.a1=left.a1; right.a2=left.a2;
                    if (std::abs(cutDb[b]) < 1e-12) right.z1=right.z2=0;
                }
                directWeightDenominator = std::max(1e-12, *std::max_element(focusWeights.begin(),focusWeights.end()));
            }
            glueMix = follow(glueMix, s.glue ? 1 : 0, smoothA);
            if (!s.glue && glueMix < 1e-9) glueMix = 0;
            phaseMix = follow(phaseMix, s.phase ? 1 : 0, smoothA);
            const double knee = 6, slope = 1 - 1 / ratio;
            double targetReduction = 0;
            if (glueMix == 0) {
                glueReduction = 0;
            } else if (s.glueLocked || glueReferenceReady) {
                const double over = db(std::sqrt(envelope)) - thresholdDb;
                const double desired = over <= -knee/2 ? 0 : (over >= knee/2 ? slope * over
                                        : slope * (over+knee/2)*(over+knee/2)/(2*knee));
                targetReduction = desired * glueAmount;
            }
            glueReduction = follow(glueReduction, targetReduction, targetReduction > glueReduction ? attackA : releaseA);
            double budget = 6;
            const auto compensate = [&](int module, double in, double out, double mix, bool available = true) {
                auto cfg = s.agc[static_cast<size_t>(module)];
                if (mix < 1e-6 || !available) cfg.enabled = false;
                const double g = agc[static_cast<size_t>(module)].tick(in, out, cfg, budget);
                const double applied = 1 + mix * (g - 1);
                const double appliedDb = applied == 1 ? 0 : mix == 1 ? agc[static_cast<size_t>(module)].appliedDb() : db(applied);
                budget -= std::max(0.0, appliedDb);
                meters.agcDb[static_cast<size_t>(module)] = appliedDb;
                return applied;
            };
            glueGain = glueMix == 0 || glueReduction == 0 ? 1. : 1 + glueMix * (gain(-glueReduction) - 1);
            for (auto& v : x) v *= glueGain;
            const double glueAgc = compensate(0, inputPower, power(x, channels), glueMix);
            for (auto& v : x) v *= glueAgc;

            if (learner.learning() && !s.pausePhaseLearn) {
                const double monoBass = channels == 2 ? (x[0]+x[1])*0.5 : x[0];
                learner.tick(monoBass, (k[0]+k[1])*0.5);
            }
            // Crossfade two fixed delay taps instead of sweeping delay/pitch.
            // Rapid changes are coalesced until the current finite fade completes.
            if(delayFade.finished()&&delaySamples!=delayTarget){previousDelaySamples=delaySamples;delaySamples=delayTarget;delayFade.reset(0);delayFade.set(1,rampSamples);}
            const double delayBlend=delayFade.next();
            polarity = polarityRamp.next();
            rotationMix = follow(rotationMix, s.rotate ? 1 : 0, smoothA);
            rotationHz = follow(rotationHz, rotationTarget, smoothA);
            if (rotationHz != cachedRotationHz) {
                const double t = std::tan(pi * rotationHz / sampleRate);
                cachedAllpassA = (t-1)/(t+1); cachedRotationHz = rotationHz;
            }
            const double a = cachedAllpassA;
            if (useAngle) {
                const bool crossesZero=std::abs(requestedLag-angleLag)>180.;
                angleTransition.set(crossesZero?0:1,angleFadeSamples);
                if (crossesZero && angleTransition.value()==0) {
                    // At zero the all-pass changes branches. Pass through the
                    // unrotated signal before changing its coefficient.
                    angleX={};angleY={};
                    angleCoefficient=angleTarget;
                    angleLag=requestedLag;
                } else if (!crossesZero) {
                    angleCoefficient=follow(angleCoefficient,angleTarget,smoothA);
                    angleLag=requestedLag;
                }
            }
            const double angleBlend=angleTransition.next();
            if (useAngle || angleMix>1e-9)
                angleMix=follow(angleMix,useAngle?1:0,smoothA);
            else angleMix=0;
            if (phaseTap) phaseTap[n].before = float(channels == 2 ? (x[0]+x[1])*.5 : x[0]);
            double phaseReference = 0;
            for (int c = 0; c < channels; ++c) {
                delays[c].push(x[c]);
                double d = delays[c].read(std::clamp(delaySamples, 0.0, sampleRate * 0.005));
                if(delayBlend<1){const double old=delays[c].read(previousDelaySamples);d=old+delayBlend*(d-old);}
                phaseReference += ((1-phaseMix)*x[c]*x[c] + phaseMix*d*d) / channels;
                const double rotated = a*d + allpassX[c] - a*allpassY[c];
                allpassX[c] = d; allpassY[c] = std::abs(rotated) < 1e-25 ? 0 : rotated;
                double shifted=d+rotationMix*(rotated-d);
                if (angleMix>0) {
                    double angleSample=d;
                    for (size_t stage=0;stage<angleX.size();++stage) {
                        const double result=angleCoefficient*angleSample+angleX[stage][c]-angleCoefficient*angleY[stage][c];
                        angleX[stage][c]=angleSample;
                        angleY[stage][c]=std::abs(result)<1e-25?0:result;
                        angleSample=result;
                    }
                    const double angleOutput=angleBlend==1 ? angleSample : d+angleBlend*(angleSample-d);
                    shifted+=angleMix*(angleOutput-shifted);
                }
                x[c] += phaseMix * (shifted*polarity - x[c]);
            }
            const double phaseAgc = compensate(1, phaseReference, power(x, channels), phaseMix);
            for (auto& v : x) v *= phaseAgc;
            if (phaseTap) phaseTap[n].after = float(channels == 2 ? (x[0]+x[1])*.5 : x[0]);

            // Optional parallel Soft Tube before UNMASK. No arithmetic is added
            // to x in the disabled/settled branch, preserving the 0.2.2 output.
            const double tubeInput=power(x,channels);
            tube.frame(x,channels);
            auto tubeCfg=AgcSettings{s.tube.autoGain&&!s.tube.audition,s.tube.gainLock};
            if(!tube.active())tubeCfg.enabled=false;
            const double learnedTubeGain=tubeAgc.tick(tubeInput,power(x,channels),tubeCfg,budget);
            const double tubeGain=1+tube.wetMix()*(learnedTubeGain-1);
            if(tubeGain!=1)for(auto& v:x)v*=tubeGain;
            meters.tubeAgcDb=tubeGain==1?0:db(tubeGain);budget-=std::max(0.0,meters.tubeAgcDb);
            const double peakMix = runPeakDuck ? duckPeakMix.next() : 0.;
            std::array<double,2> duckInput;
            if (peakMix > 0) duckInput = x;
            if (runDuck) {
                if (duckDepth > 0)
                    duckEnvelope = std::max(std::max(std::abs(k[0]),std::abs(k[1])),
                                            duckEnvelope*duckDetectorRelease);
                // Follow the sidechain level so a quiet kick can reach the
                // requested depth. Keep an absolute gate for very low signals.
                constexpr double duckGate = .004;
                const double fullDepthLevel = std::clamp(kickHeld * .2, .0063, .063);
                const double weight = std::clamp((duckEnvelope-duckGate)/(fullDepthLevel-duckGate),0.,1.);
                const double target = duckDepth * weight * weight * (3 - 2 * weight);
                duckReduction = follow(duckReduction,target,target>duckReduction?duckAttack:duckRelease);
                if (duckReduction < 1e-7) duckReduction = 0;
                if (duckBandMix.finished() && duckBandMix.value() == 0 && duckLowBand != requestedLowBand) {
                    duckLowBand = requestedLowBand;
                    duckBassBands={};duckKickBands={};
                    duckShelf[0].z1=duckShelf[0].z2=duckShelf[1].z1=duckShelf[1].z2=0;
                    deepDuckShelf[0].z1=deepDuckShelf[0].z2=deepDuckShelf[1].z1=deepDuckShelf[1].z2=0;
                    duckBandMix.set(duckBandTarget,rampSamples);
                }
                const bool lowBand=duckLowBand;
                const double bandMix=duckBandMix.next();
                const double duckGain=gain(-duckReduction);
                displayedDuckReduction=(lowBand?1:1-bandMix)*duckReduction;
                if (bandMix>0 && lowBand) {
                    // Preserve the existing shelf through 18 dB and blend into
                    // the deeper shelf as the envelope reaches 24 dB.
                    const double shelfMix = bandMix * std::min((1 - duckGain) / (1 - legacyShelfGain), 1.);
                    const double deepMix = bandMix * std::max((legacyShelfGain - duckGain) /
                                                                 (legacyShelfGain - deepShelfGain), 0.);
                    for (int c=0;c<channels;++c) {
                        const double filtered = duckShelf[c].tick(x[c]);
                        const double deep = deepDuckShelf[c].tick(x[c]);
                        x[c] += (1 - bandMix) * x[c] * (duckGain - 1)
                              + shelfMix * (filtered - x[c]) + deepMix * (deep - filtered);
                    }
                } else if (bandMix>0) {
                    const auto left=duckKickBands.split(k[0],0,duckBodyPole,duckPunchPole);
                    const auto right=duckKickBands.split(k[1],1,duckBodyPole,duckPunchPole);
                    std::array<double,3> bandGain{};
                    const double legacyDepthLevel = std::min(fullDepthLevel, .048);
                    for (size_t band=0;band<bandGain.size();++band) {
                        const double peak=std::max(std::abs(left[band]),std::abs(right[band]));
                        duckBandEnvelope[band]=duckDepth>0?std::max(peak,duckBandEnvelope[band]*duckDetectorRelease):0;
                        const double level=std::clamp((duckBandEnvelope[band]-.003)/(legacyDepthLevel-.003),0.,1.);
                        const double bandTarget=duckDepth*std::clamp(s.duckBands[band],0.,1.)*level*level*(3-2*level);
                        auto& reduction=duckBandReduction[band];
                        reduction=follow(reduction,bandTarget,bandTarget>reduction?duckAttack:duckRelease);
                        if (reduction<1e-7) reduction=0;
                        bandGain[band]=gain(-reduction);
                        displayedDuckReduction=std::max(displayedDuckReduction,bandMix*reduction);
                    }
                    for (int c=0;c<channels;++c) {
                        const auto bands=duckBassBands.split(x[c],c,duckBodyPole,duckPunchPole);
                        const double filtered=x[c]+bands[0]*(bandGain[0]-1)+bands[1]*(bandGain[1]-1)+bands[2]*(bandGain[2]-1);
                        x[c]+=(1-bandMix)*x[c]*(duckGain-1)+bandMix*(filtered-x[c]);
                    }
                } else {
                    duckBandReduction.fill(0);
                    for (auto& channel : x) channel*=duckGain;
                }
                peakDuckReduction=std::max(peakDuckReduction,(1.-peakMix)*displayedDuckReduction);
            }
            if (runPeakDuck) {
                displayedPeakDuckGain=1;
                if (peakMix > 0) {
                    // Stereo-linked detector on the early (lookahead) kick.
                    std::array<double,2> early{};
                    for (int c=0;c<std::min(kickChannels,2);++c)
                        early[size_t(c)] = std::isfinite(kickDetector[c][n]) ? kickDetector[c][n] : 0;
                    if (kickChannels == 1) early[1] = early[0];
                    const double crest = std::max(std::abs(early[0]),std::abs(early[1]));
                    if (crest >= duckPeakDetector) {
                        duckPeakDetector = crest;
                        duckPeakBridgeRemaining = peakBridgeSamples;
                    } else if (duckPeakBridgeRemaining > 0) {
                        --duckPeakBridgeRemaining;
                    } else {
                        duckPeakDetector = follow(duckPeakDetector, crest, peakDetectorRelease);
                    }
                    // Loudest recent hit: it separates a kick from the noise
                    // floor of its own recording.
                    if (crest >= duckPeakReference) {
                        duckPeakReference = crest;
                        duckPeakReferenceRemaining = peakReferenceSamples;
                    } else if (duckPeakReferenceRemaining > 0) --duckPeakReferenceRemaining;
                    else duckPeakReference *= peakReferenceRelease;
                    // Every hit is measured from its own peak, also when it
                    // lands on the tail of the previous one.
                    duckPeakValley=std::min(duckPeakValley,duckPeakDetector);
                    if (duckPeakDetector>=std::max({peakDuckSilence,duckPeakReference*peakDuckOnsetRange,
                                                    duckPeakValley*peakDuckOnsetRise})) {
                        duckPeakReturn=0;
                        duckPeakHit=duckPeakValley=duckPeakDetector;
                    } else if (duckPeakDetector>duckPeakHit) {
                        duckPeakHit=duckPeakValley=duckPeakDetector;
                    }
                    // The tail opens the bass, and only a new hit closes it.
                    if (duckPeakReturn<1.) {
                        const double tailEnd=duckPeakHit*peakDuckTailEnd;
                        if (duckPeakDetector<peakDuckSilence) duckPeakReturn=1.;
                        else if (duckPeakDetector<tailEnd) {
                            const double depth=std::min(db(tailEnd/duckPeakDetector)/peakDuckReturnDb,1.);
                            duckPeakReturn=std::max(duckPeakReturn,depth*depth*(3.-2.*depth));
                        }
                    }
                    const double requestedGain=duckPeakReturn;
                    // Hold, then release, the mute.
                    if (requestedGain<=duckPeakHeldGain) {
                        duckPeakHeldGain=duckPeakReleaseStage=requestedGain;
                        duckPeakHoldRemaining=peakHoldSamples;
                    } else if (duckPeakHoldRemaining>0) {
                        --duckPeakHoldRemaining;
                    } else {
                        // Two half-time stages: the return starts with zero
                        // slope, so the bass fades in without a corner.
                        duckPeakReleaseStage=follow(duckPeakReleaseStage,requestedGain,peakDuckRelease);
                        duckPeakHeldGain=follow(duckPeakHeldGain,duckPeakReleaseStage,peakDuckRelease);
                    }
                    duckPeakSmoothedGain=peakDuckAttackRamp(duckPeakHeldGain);
                    for (int c=0;c<channels;++c) {
                        const double limited=duckInput[c]*duckPeakSmoothedGain;
                        x[c] = peakMix == 1 ? limited : x[c]+peakMix*(limited-x[c]);
                    }
                    displayedPeakDuckGain=1.+peakMix*(duckPeakSmoothedGain-1.);
                    minimumPeakDuckGain=std::min(minimumPeakDuckGain,displayedPeakDuckGain);
                }
            }
            const auto beforeUnmask = x;
            const auto selectedPower = [&](const std::array<double, 2>& signal) {
                if (linked) return power(signal, channels);
                if (channels == 1) return mid * signal[0] * signal[0];
                const double centre = (signal[0] + signal[1]) * .5;
                const double difference = (signal[0] - signal[1]) * .5;
                return mid * centre * centre + side * difference * difference;
            };
            const double unmaskInputPower = selectedPower(beforeUnmask);
            const auto applySelectedChange = [&](std::array<double, 2>& signal, double left, double right) {
                if (channels == 1) {
                    signal[0] += mid * left;
                    return;
                }
                const double centre = mid * (left + right) * .5;
                const double difference = side * (left - right) * .5;
                signal[0] += centre + difference;
                signal[1] += centre - difference;
            };
            double requestedCut = 0, appliedCut = 0;
            if (adaptive) {
                if (s.unmask) measureUnmaskBands(beforeUnmask, k, selectedPower);
                if (controlCounter == 0) {
                    const double level = std::sqrt(kickFast) / std::max(unmaskKickPeak, 1e-12);
                    const double body = std::clamp((level - .0631) / (.32 - .0631), 0., 1.);
                    const double weight = s.unmask && kick ? body * body * (3 - 2 * body) : 0.;
                    selectUnmaskBands(s.unmaskBandLimit, focusLow, focusHigh, directDepth, weight);
                }
                for (auto& bell : adaptiveBells) {
                    requestedCut = std::max(requestedCut, bell.target);
                    const double release = bell.replacing ? bandReplacementA : cutReleaseA;
                    bell.cut = follow(bell.cut, bell.target, bell.target > bell.cut ? cutAttackA : release);
                    if (bell.cut < .01 && bell.target == 0) bell.cut = 0;
                    if (controlCounter == 0 && (bell.cut > 0 || bell.filters[0].b0 != 1.))
                        setUnmaskBell(bell.filters, bell.hz, smoothedDirectQ, -bell.cut);
                    if (bell.filters[0].b0 == 1.) continue;
                    appliedCut = std::max(appliedCut, bell.cut);
                    for (int c = 0; c < channels; ++c) x[c] = bell.filters[c].tick(x[c]);
                }
                for (int c = 0; c < channels; ++c) x[c] = beforeUnmask[c] + unmaskMix * modeFade * (x[c] - beforeUnmask[c]);
            } else if (unmaskFocusIdle) {
                x = beforeUnmask;
            } else {
                const double keySpan = s.unmaskDirect ? unmaskKeySpanDb : 30.;
                if (s.unmaskDirect && s.unmaskTrack) {
                    unmaskBassReference = follow(unmaskBassReference, unmaskInputPower, bandA);
                    unmaskKickReference = follow(unmaskKickReference, kp, bandA);
                }
                if (learnedRoot > 0) {
                    std::array<double, 2> lowBass{}, lowKick{}, earlyKick{};
                    for (int c = 0; c < channels; ++c) lowBass[c] = fundamentalBass[c].tick(beforeUnmask[c]);
                    for (int c = 0; c < 2; ++c) lowKick[c] = fundamentalKick[c].tick(k[c], &earlyKick[c]);
                    rootBassPower = follow(rootBassPower, selectedPower(lowBass), bandA);
                    rootKickPower = follow(rootKickPower, power(lowKick, 2), bandA);
                    earlyRootKickPower = follow(earlyRootKickPower, power(earlyKick, 2), kickFastA);
                    // The first section responds sooner at the start of a hit.
                    // Use it for balance while the narrower detector confirms overlap.
                    if (controlCounter == 0)
                        rootActivity = unmaskFundamentalActivity(rootBassPower, rootKickPower, unmaskBassReference,
                                                                  unmaskKickReference, earlyRootKickPower * .5, keySpan);
                    if (!unmaskIdle) measureUnmaskBands(beforeUnmask, k, selectedPower);
                }
                // Auto Focus and gain detection share the input of Unmask. The
                // tracker cannot chase bass energy that Duck has already removed.
                if (s.unmaskTrack) {
                    for (size_t band = 0; band < frequencies.size(); ++band) {
                        std::array<double, 2> filtered{};
                        for (int c = 0; c < channels; ++c)
                            filtered[c] = focusBassFilters[band][c].tick(beforeUnmask[c]);
                        focusBassE[band] = follow(focusBassE[band], selectedPower(filtered), bandA);
                    }
                }
                double maxCut = 0, directActivity = 0, legacyTarget = 0, bassPeakE = 0;
                size_t directBand = 0;
                auto legacy=x;
                const auto bandProminence = [&](size_t b) {
                    // The bass must be present in this band, not just the skirt
                    // of a note elsewhere: 0 at 24 dB, full 12 dB below its peak band.
                    const double ratio = std::max(bassE[b], 1e-20) / std::max(unmaskBassPeakE, 1e-20);
                    const double level = ratio >= .063095734448 ? 1. : ratio <= .003981071706 ? 0.
                                       : std::clamp((10 * std::log10(ratio) + 24) / 12, 0., 1.);
                    return level * level * (3 - 2 * level);
                };
                // Manual focus with the direct bell needs only the band levels.
                const bool manualFast = s.unmaskDirect && directMix == 1 && !s.unmaskTrack && !unmaskIdle;
                if (manualFast) {
                    if (detectorFeed.push(beforeUnmask, k, controlCounter)) {
                        double strongest = 0;
                        for (size_t b = 0; b < frequencies.size(); ++b) {
                            const auto v = manualDetectors[b].tick(detectorFeed.value);
                            bassE[b] = follow(bassE[b], selectedPower({v[0], v[1]}), detectorA);
                            kickE[b] = follow(kickE[b], .5 * (v[2] * v[2] + v[3] * v[3]), detectorA);
                            bassPeakE = std::max(bassPeakE, bassE[b]);
                            strongest = std::max(strongest, unmaskOverlapActivity(bassE[b], kickE[b], keySpan)
                                                            * bandProminence(b) * focusWeights[b]);
                        }
                        unmaskBassPeakE = bassPeakE;
                        manualActivity = strongest;
                    }
                    bassPeakE = unmaskBassPeakE;
                    directActivity = manualActivity;
                } else for (size_t b = 0; b < frequencies.size(); ++b) {
                    double be = 0, ke = 0;
                    // Auto Focus reads only the kick bands and focusBassE.
                    if (!unmaskIdle) {
                        std::array<double, 2> detectedBass{};
                        for (int c = 0; c < channels; ++c) {
                            const double v = detectorsBass[b][c].tick(beforeUnmask[c]);
                            detectedBass[c] = v;
                            if (linked) be += v*v/channels;
                        }
                        if (!linked) be = selectedPower(detectedBass);
                        bassE[b] = follow(bassE[b], be, bandA);
                    }
                    for (int c = 0; c < 2; ++c) {
                        const double v = detectorsKick[b][c].tick(k[c]); ke += v*v/2;
                    }
                    kickE[b] = follow(kickE[b], ke, bandA);
                    // Overlap requires both signals. No kick => decay to unity, never duck full-band.
                    const double overlap = std::min(bassE[b], kickE[b]);
                    const double activity = unmaskActivity(overlap);
                    const double target = -unmaskDepth * activity * focusWeights[b];
                    legacyTarget = std::max(legacyTarget, -target);
                    if (!unmaskIdle)
                        cutDb[b] = follow(cutDb[b], target, target < cutDb[b] ? cutAttackA : cutReleaseA);
                    maxCut = std::max(maxCut, -cutDb[b]);
                    bassPeakE = std::max(bassPeakE, bassE[b]);
                    const double directEvidence = (keySpan < 30 && kickE[b] < bassE[b]
                        ? unmaskOverlapActivity(bassE[b], kickE[b], keySpan) : activity)
                        * bandProminence(b);
                    const double weightedActivity = directEvidence * focusWeights[b];
                    if (weightedActivity > directActivity) {
                        directActivity = weightedActivity;
                        directBand = b;
                    }
                    if (!unmaskIdle)
                        for (int c = 0; c < channels; ++c) legacy[c] = filters[b][c].tick(legacy[c]);
                }
                unmaskBassPeakE = bassPeakE;
                const bool nearRoot = learnedRoot > 0 && std::abs(focusHz - learnedRoot) <= learnedRoot * .10;
                const bool upperFocus = s.unmaskTrack && !nearRoot && isUnmaskUpperBand(focusHz, learnedRoot);
                if (controlCounter == 0) {
                    // As the kick fades, its weak tail must not drive a stronger
                    // cut just because the bass is now louder by comparison.
                    // Manual focus compares with the last hit (1 s hold) so a long
                    // kick tail cannot keep it at full depth like a static notch.
                    const double reference = s.unmaskTrack ? kickHeld : unmaskKickPeak;
                    const double level = std::sqrt(kickFast) / std::max(reference, 1e-12);
                    const double body = std::clamp((level - .0631) / (.32 - .0631), 0., 1.);
                    unmaskKickWeight = body * body * (3 - 2 * body);
                }
                // Manual focus also follows the kick body. Otherwise any
                // audible kick tail holds the bell down as a static notch.
                const double kickWeight = unmaskKickWeight;
                double targetDepth = directDepth;
                if (s.unmaskTrack && !nearRoot) {
                    if (controlCounter == 0 && upperFocus && !unmaskIdle)
                        upperFocusLimitDb = kickWeight > 0 ? unmaskFocusedUpperCut(directBand, focusLow, focusHigh) : 0;
                    targetDepth = std::min(targetDepth, upperFocus ? upperFocusLimitDb : 6.);
                }
                const double directTarget = -targetDepth * kickWeight * (nearRoot ? rootActivity : directActivity / directWeightDenominator);
                directMix=follow(directMix,s.unmaskDirect?1:0,smoothA);
                if (unmaskIdle) {
                    // resetUnmaskFilters() left every cut at 0 dB: the output is the input.
                    x = beforeUnmask;
                } else {
                    directCutDb=follow(directCutDb,directTarget,directTarget<directCutDb?cutAttackA:cutReleaseA);
                    if (controlCounter == 0) {
                        setUnmaskBell(directFilters, focusHz, smoothedDirectQ, directCutDb);
                        updateUnmaskUpperCut(nearRoot && s.unmask ? kickWeight : 0., s.unmaskHold,
                                              focusLow, focusHigh, directDepth);
                    }
                    const double effectiveUpperTarget = nearRoot ? upperTargetDb : 0;
                    if (upperCutDb > 0 || effectiveUpperTarget > 0) {
                        const double release = !nearRoot || upperRetuning ? smoothA : cutReleaseA;
                        upperCutDb = follow(upperCutDb, effectiveUpperTarget, effectiveUpperTarget > upperCutDb ? cutAttackA : release);
                        if (upperCutDb < 1e-9) upperCutDb = 0;
                    }
                    if (controlCounter == 0 && (upperCutDb > 0 || upperFilters[0].b0 != 1))
                        setUnmaskBell(upperFilters, upperFrequency, 6., -upperCutDb);
                    const bool upperBellActive = upperFilters[0].b0 != 1;
                    for (int c = 0; c < channels; ++c){
                        const double focused = directFilters[c].tick(beforeUnmask[c]);
                        const double direct = upperBellActive ? upperFilters[c].tick(focused) : focused;
                        const double processed=directMix==0?legacy[c]:directMix==1?direct:legacy[c]+directMix*(direct-legacy[c]);
                        x[c]=beforeUnmask[c]+unmaskMix*modeFade*(processed-beforeUnmask[c]);
                    }
                    appliedCut = s.unmaskDirect ? std::max(-directCutDb, upperCutDb) : maxCut;
                    requestedCut = s.unmaskDirect ? std::max(-directTarget, effectiveUpperTarget) : legacyTarget;
                }
            }
            // Identical L/R filters commute with the M/S matrix. Project their
            // correction, keeping filter history continuous across mode changes.
            if (!linked) {
                const auto filtered = x;
                x = beforeUnmask;
                applySelectedChange(x, filtered[0] - x[0], filtered[1] - x[1]);
            }
            const auto afterUnmask = x;
            if (unmaskAgcAvailable) {
                if (requestedCut > .10) unmaskAgcSamples = unmaskAgcHold;
                else if (unmaskAgcSamples > 0) --unmaskAgcSamples;
            }
            const double unmaskAgc = compensate(2, unmaskInputPower, selectedPower(x), unmaskMix, unmaskAgcSamples > 0);
            if (linked) {
                for (int c=0;c<channels;++c) x[c] *= unmaskAgc;
            } else {
                applySelectedChange(x, x[0] * (unmaskAgc - 1), x[1] * (unmaskAgc - 1));
            }
            std::array<double, 2> uncut{};
            if (withoutUnmask) {
                // The same output with every UNMASK cut at 0 dB, for the monitor.
                uncut = beforeUnmask;
                if (linked) for (auto& v : uncut) v *= unmaskAgc;
                else applySelectedChange(uncut, uncut[0] * (unmaskAgc - 1), uncut[1] * (unmaskAgc - 1));
            }
            if (runSubMono) {
                if (controlCounter % 32 == 0 || (n == 0 && subMonoCutoff == subMonoTarget)) {
                    subMonoCutoff = follow(subMonoCutoff, subMonoTarget, filterParameterA);
                    subMono.setCutoff(subMonoCutoff, sampleRate);
                }
                const double amount = subMonoMix.next();
                const double lowSide = amount * subMono.lowSide((x[0] - x[1]) * .5);
                x[0] -= lowSide;
                x[1] += lowSide;
                if (withoutUnmask) {
                    tapSubMono.copyCutoff(subMono);
                    const double uncutSide = amount * tapSubMono.lowSide((uncut[0] - uncut[1]) * .5);
                    uncut[0] -= uncutSide;
                    uncut[1] += uncutSide;
                }
            }
            outputGain = follow(outputGain, trimTarget, smoothA);
            deltaMix = follow(deltaMix, s.delta && s.unmask && !(s.tube.enabled&&s.tube.audition) ? 1 : 0, smoothA);
            const double listenDry = monitor ? monitorMix.next() : 0;
            const double listenGain = monitor ? monitorGain.next() : 1;
            const double dryGain = monitor ? dryMonitorGain.next() : 1;
            const double finalBalance=balanceRamp.next();
            double wet = 0;
            outputHeld *= peakA;
            for (int c = 0; c < channels; ++c) {
                // Delta is removed bass BEFORE AGC/output trim; never includes kick.
                const double normal = x[c]*outputGain;
                double out = normal + deltaMix*(beforeUnmask[c]-afterUnmask[c]-normal);
                const float dry=c==0?dryLeft:dryRight;
                if (match) wet += out * out;
                if (normalMonitoring) out *= finalBalance;
                if (monitor) {
                    const double reference = std::isfinite(dry) ? dry : 0;
                    const double matched = out * listenGain;
                    const double drySignal = reference * dryGain;
                    out = listenDry == 1 ? drySignal : matched + listenDry * (drySignal - matched);
                }
                bass[c][n] = static_cast<float>(activeMix==1 ? out : static_cast<double>(dry)+activeMix*(out-dry));
                outputHeld = std::max(std::abs(static_cast<double>(bass[c][n])), outputHeld);
                if (withoutUnmask)
                    withoutUnmask[c][n] = static_cast<float>(uncut[c] * outputGain
                        * (normalMonitoring ? finalBalance : 1.) * (monitor ? listenGain : 1.));
            }
            if (match) {
                wetPower = follow(wetPower, wet / channels, energyA);
                // Use the same sample clock in live, offline and GUI renders.
                if (controlCounter==0) {
                    const double matchDb = inputPowerMeter > 1e-9 && wetPower > 1e-9
                        ? std::clamp(10 * std::log10(inputPowerMeter / wetPower), -12.0, 12.0) : 0;
                    monitorGain.set(gain(matchDb + s.auditionWetDb), rampSamples);
                }
            }
            outputPowerMeter = follow(outputPowerMeter,
                static_cast<double>(bass[0][n])*bass[0][n]/channels
                + (channels == 2 ? static_cast<double>(bass[1][n])*bass[1][n]/channels : 0), energyA);
            meters.unmaskReductionDb = appliedCut * unmaskMix * modeFade;
            // Capture the applied coefficients when they are updated. The
            // cut may already be releasing by the end of the host block.
            if (unmaskPeak && controlCounter == 0 && meters.unmaskReductionDb >= unmaskPeak->activity)
                unmaskPeak->keepStrongest(unmaskResponse(s, channels));
        }
        if (runPeakDuck) {
            displayedDuckReduction=std::max((1.-duckPeakMix.value())*displayedDuckReduction,-db(displayedPeakDuckGain));
            peakDuckReduction=std::max(peakDuckReduction,-db(minimumPeakDuckGain));
        }
        meters.duckReductionDb = displayedDuckReduction;
        meters.duckPeakReductionDb = peakDuckReduction;
        if (samples > 0) meters.glueReductionDb = -db(glueGain);
        meters.matchGainDb = match ? db(monitorGain.value()) : 0;
        meters.tubeAddedDb=db(std::sqrt(tube.addedPower()));
        meters.peak = outputHeld; meters.kickPeak = kickHeld;
        meters.inputRmsDb = db(std::sqrt(inputPowerMeter)); meters.outputRmsDb = db(std::sqrt(outputPowerMeter));
        meters.focusHz = focusHz; meters.filterQ = s.unmaskDirect ? smoothedDirectQ : smoothedFilterQ;
        meters.attackMs = attackMs; meters.releaseMs = releaseMs;
        for (size_t b = 0; b < frequencies.size(); ++b) {
            meters.bassDb[b] = db(std::sqrt(bassE[b])); meters.kickDb[b] = db(std::sqrt(kickE[b]));
            meters.cutsDb[b] = cutDb[b] * unmaskMix;
        }
    }
    UnmaskResponse unmaskResponse(const Settings& settings, int channels) const noexcept {
        UnmaskResponse response;
        if (settings.auditionDry || settings.delta || (settings.tube.enabled && settings.tube.audition))
            return response;
        response.mode = settings.unmaskStereoMode;
        const double projection = response.mode == UnmaskStereoMode::side
            ? (channels == 2 ? sideMix.value() : 0.) : midMix.value();
        response.wet = unmaskMix * unmaskModeFade.value() * globalRamp.value() * projection;
        if (adaptiveUnmask) {
            if (response.wet > 1e-5) {
                size_t count = 0;
                for (const auto& band : adaptiveBells) {
                    if (band.filters[0].b0 == 1.) continue;
                    response.centres[count] = band.hz;
                    response.distributed[count++] = band.filters[0];
                }
                response.centreHz = response.centres[0];
                response.upperCentreHz = response.centres[1];
                response.activity = meters.unmaskReductionDb * globalRamp.value() * projection;
            }
            return response;
        }
        response.direct = directMix < 1e-6 ? 0 : directMix > 1 - 1e-6 ? 1 : directMix;
        if (response.wet > 1e-5) {
            response.centreHz = focusHz;
            response.activity = meters.unmaskReductionDb * globalRamp.value() * projection;
            if (response.direct < 1)
                for (size_t band = 0; band < bandCount; ++band) response.distributed[band] = filters[band][0];
            if (response.direct > 0) {
                response.bell = directFilters[0];
                response.upperBell = upperFilters[0];
                if (response.upperBell.b0 != 1. && upperCutDb >= .05) response.upperCentreHz = upperFrequency;
            }
        }
        return response;
    }
private:
    void setUnmaskFundamental(double hz) noexcept {
        unmaskRootHz = hz;
        rootBassPower = rootKickPower = earlyRootKickPower = unmaskBassReference = unmaskKickReference = rootActivity = 0;
        upperBandCount = 0;
        if (hz > 0) {
            for (auto* bank : {&fundamentalBass, &fundamentalKick})
                for (auto& filter : *bank) filter.tune(hz, sampleRate);
        }
        if (hz > 0 || adaptiveUnmask) {
            // Extra detector bands allow a peak fit at the range edges.
            const double spacing = std::exp(upperBandStep);
            for (double frequency = (adaptiveUnmask ? 30. : hz * 1.45) / (spacing * spacing);
                 frequency < 250. * spacing * spacing * spacing && upperBandCount < upperDetectors.size();
                 frequency *= spacing) {
                auto& detector = upperDetectors[upperBandCount++];
                detector = {};
                detector.frequency = frequency;
                detector.band.tune(frequency, 9., detectorFeed.rate());
            }
        }
    }

    template<class SelectedPower>
    void measureUnmaskBands(const std::array<double, 2>& bass, const std::array<double, 2>& kick,
                            SelectedPower selectedPower) noexcept {
        if (!detectorFeed.push(bass, kick, controlCounter)) return;
        for (size_t band = 0; band < upperBandCount; ++band) {
            auto& detector = upperDetectors[band];
            const auto v = detector.band.tick(detectorFeed.value);
            detector.bassPower = follow(detector.bassPower, selectedPower({v[0], v[1]}), detectorA);
            detector.kickPower = follow(detector.kickPower, .5 * (v[2] * v[2] + v[3] * v[3]), detectorA);
        }
    }

    void selectUnmaskBands(int limit, double low, double high, double depth, double weight) noexcept {
        // Where to cut comes from the slow, narrow detectors and is kept
        // between hits. When to cut follows the kick body (weight).
        const int holdSamples = static_cast<int>(sampleRate); // potentials survive about 1 s between hits
        for (auto& bell : adaptiveBells) {
            bell.replacing = false;
            if (bell.potential > 0 && (bell.age += 32) > holdSamples) bell.potential = 0;
        }
        const auto updateTargets = [&] {
            for (auto& bell : adaptiveBells) bell.target = depth > 0 ? std::min(bell.potential, depth) * weight : 0.;
        };
        if (depth <= 0 || weight <= 0) { updateTargets(); return; }
        struct Candidate { double hz = 0, cut = 0, score = 0, energy = 0; };
        const auto nearby = [](double a, double b) { return std::abs(a - b) <= b * .08; };
        std::array<Candidate, 40> candidates{};
        const auto shared = [&](size_t i) {
            return std::min(upperDetectors[i].bassPower, upperDetectors[i].kickPower);
        };
        double kickPeak = 0;
        for (size_t i = 0; i < upperBandCount; ++i) kickPeak = std::max(kickPeak, upperDetectors[i].kickPower);
        for (size_t i = 2; i + 2 < upperBandCount; ++i) {
            const auto& band = upperDetectors[i];
            const double energy = shared(i), left = shared(i - 1), right = shared(i + 1);
            if (energy <= 3.16227766e-7 || energy < std::max(left, right)) continue;
            // The kick must have real energy here relative to its own spectrum:
            // its skirt 20 dB down is not a collision, however loud the bass.
            if (band.kickPower < kickPeak * .01) continue;
            const auto hasPeak = [&](double UpperDetector::* power) {
                const double local = std::max({upperDetectors[i-1].*power, band.*power, upperDetectors[i+1].*power});
                return local > std::max(upperDetectors[i-2].*power, upperDetectors[i+2].*power);
            };
            if (!hasPeak(&UpperDetector::kickPower) || !hasPeak(&UpperDetector::bassPower)) continue;
            const double hz = band.frequency * std::exp(upperBandStep * unmaskPeakOffset(left, energy, right));
            if (hz < low || hz > high) continue;
            // Relative balance in the band: a bass 6 dB under the kick does
            // not compete with it (e.g. after Duck); 6 dB over it gets the
            // full cut. The potential is kept, so the next hit is cut on its
            // attack even though the kick dominates at that instant.
            const double balance = std::clamp((10 * std::log10(band.bassPower / band.kickPower) + 6) / 12, 0., 1.);
            const double cut = depth * balance * balance * (3 - 2 * balance);
            if (cut < .05) continue;
            const bool alreadyActive = std::any_of(adaptiveBells.begin(), adaptiveBells.end(),
                [&](const AdaptiveBell& bell) { return bell.potential >= .05 && nearby(bell.hz, hz); });
            candidates[i] = {hz, cut, energy * (alreadyActive ? 1.30 : 1.), energy};
        }
        std::array<Candidate, maxUnmaskBands> selected{};
        for (int i = 0; i < std::clamp(limit, 1, maxUnmaskBands); ++i) {
            const auto best = std::max_element(candidates.begin(), candidates.end(),
                [](const Candidate& a, const Candidate& b) { return a.score < b.score; });
            if (best->score == 0) break;
            selected[size_t(i)] = *best;
            for (auto& candidate : candidates)
                if (nearby(candidate.hz, selected[size_t(i)].hz)) candidate.score = 0;
        }
        // Keep the filter state when the order of two peaks changes.
        for (auto& bell : adaptiveBells) {
            bool matched = false;
            for (auto& candidate : selected) {
                if (candidate.hz == 0 || !nearby(bell.hz, candidate.hz)) continue;
                bell.hz = follow(bell.hz, candidate.hz, filterParameterA);
                bell.potential = candidate.cut;
                bell.age = 0;
                bell.missed = 0;
                bell.strength = std::max(bell.strength * .9995, candidate.energy);
                candidate = {};
                matched = true;
                break;
            }
            // A note that left this band during a kick body fades out quickly.
            if (!matched && weight > .5) {
                bell.potential *= .99;
                bell.missed += 32;
            }
            if (bell.potential < .05) bell.potential = 0;
        }
        for (const auto& candidate : selected) {
            if (candidate.hz == 0) continue;
            const auto free = std::find_if(adaptiveBells.begin(), adaptiveBells.end(),
                [](const AdaptiveBell& bell) { return bell.cut == 0 && bell.potential == 0 && bell.filters[0].b0 == 1.; });
            // Let the old band release before replacing a filter slot.
            if (free == adaptiveBells.end() ||
                std::count_if(adaptiveBells.begin(), adaptiveBells.end(), [](const AdaptiveBell& bell) {
                    return bell.cut > 0 || bell.potential > 0 || bell.filters[0].b0 != 1.;
                }) >= limit) {
                // A clearly stronger conflict (+6 dB) is waiting: the weakest
                // band that lost its place gives up its slot. Otherwise two
                // weak partials, renewed on every tail, lock it out for good.
                AdaptiveBell* weakest = nullptr;
                double weakestEnergy = candidate.energy * .25;
                for (auto& bell : adaptiveBells) {
                    if (bell.potential == 0 || bell.missed <= .010 * sampleRate) continue;
                    if (std::abs(bell.hz - candidate.hz) <= candidate.hz * .25) continue;
                    // Compare with the band at its strongest, not with what the
                    // pitch sweep of the current hit leaves of it.
                    if (bell.strength < weakestEnergy) { weakestEnergy = bell.strength; weakest = &bell; }
                }
                if (weakest) weakest->potential = 0;
                for (auto& bell : adaptiveBells)
                    if (bell.potential == 0 && bell.cut > 0) bell.replacing = true;
                break;
            }
            free->hz = candidate.hz;
            free->potential = candidate.cut;
            free->age = 0;
            free->missed = 0;
            free->strength = candidate.energy;
        }
        updateTargets();
    }

    void setUnmaskBell(std::array<Biquad, 2>& pair, double frequency, double q, double cut) noexcept {
        auto& left = pair[0];
        auto& right = pair[1];
        left.peak(frequency, q, cut, sampleRate);
        right.b0 = left.b0; right.b1 = left.b1; right.b2 = left.b2;
        right.a1 = left.a1; right.a2 = left.a2;
        if (std::abs(cut) < 1e-12) right.z1 = right.z2 = 0;
    }

    // Returns the UNMASK filters to 0 dB with clear history, as prepare() does,
    // so a later ON fade starts from the input without a transient.
    void resetUnmaskFilters() noexcept {
        filters = {};
        cutDb.fill(0);
        directCutDb = 0;
        directFilters = {};
        upperFilters = {};
        upperCutDb = upperTargetDb = upperFocusLimitDb = 0;
        upperRetuning = false;
        for (auto& detector : upperDetectors) {
            detector.band.clear();
            detector.bassPower = detector.kickPower = 0;
        }
        resetManualDetectors();
        for (auto& band : detectorsBass) for (auto& filter : band) filter.z1 = filter.z2 = 0;
        bassE.fill(0);
    }

    void resetManualDetectors() noexcept {
        for (auto& band : manualDetectors) band.clear();
        manualActivity = 0;
        detectorFeed.clear();
    }

    // Clears the detectors that serve only Auto Focus, once tracking stops.
    void resetUnmaskDetectors() noexcept {
        for (auto* bank : {&detectorsKick, &focusBassFilters})
            for (auto& band : *bank) for (auto& filter : band) filter.z1 = filter.z2 = 0;
        for (auto* bank : {&fundamentalBass, &fundamentalKick})
            for (auto& band : *bank) band.clear();
        kickE.fill(0); focusBassE.fill(0);
        rootBassPower = rootKickPower = earlyRootKickPower = rootActivity = 0;
        unmaskBassReference = unmaskKickReference = 0;
    }

    void resetUnmaskUpperCut() noexcept {
        upperFilters = {};
        upperFrequency = upperTargetDb = upperCutDb = upperFocusLimitDb = 0;
        upperRetuning = false;
    }

    double unmaskFocusedUpperCut(size_t band, double low, double high) const noexcept {
        double bass = focusBassE[band], kick = kickE[band], closest = .15;
        for (size_t index = 0; index < upperBandCount; ++index) {
            const auto& detector = upperDetectors[index];
            if (detector.frequency < low || detector.frequency > high) continue;
            const double distance = std::abs(focusHz / detector.frequency - 1);
            if (distance < closest) {
                closest = distance;
                bass = detector.bassPower;
                kick = detector.kickPower;
            }
        }
        return unmaskUpperCutDb(bass, kick, unmaskBassReference, unmaskKickReference);
    }

    void updateUnmaskUpperCut(double kickWeight, bool hold, double low, double high, double depth) noexcept {
        double strongest = 0, current = 0, frequency = 0, currentFrequency = 0;
        if (kickWeight > 0 && depth > 0) {
            const auto overlap = [&](size_t band) {
                const auto& peak = upperDetectors[band];
                return std::min(peak.bassPower, peak.kickPower);
            };
            for (size_t band = 2; band + 2 < upperBandCount; ++band) {
                const double sharedPower = overlap(band);
                const double previous = overlap(band - 1), next = overlap(band + 1);
                if (sharedPower <= 3.16227766e-7 || sharedPower < std::max(previous, next)) continue;
                const auto hasPeak = [&](double UpperDetector::* power) {
                    const double local = std::max({upperDetectors[band - 1].*power,
                                                   upperDetectors[band].*power, upperDetectors[band + 1].*power});
                    return local > std::max(upperDetectors[band - 2].*power, upperDetectors[band + 2].*power);
                };
                if (!hasPeak(&UpperDetector::bassPower) || !hasPeak(&UpperDetector::kickPower)) continue;
                const auto& detector = upperDetectors[band];
                const double offset = unmaskPeakOffset(previous, sharedPower, next);
                const double hz = detector.frequency * std::exp(upperBandStep * offset);
                if (hz < std::max(low, unmaskRootHz * 1.45) || hz > high) continue;
                const bool samePeak = std::abs(hz - upperFrequency) <= upperFrequency * .06;
                if (hold && (!samePeak || upperFrequency < low || upperFrequency > high)) continue;
                const double cut = unmaskUpperCutDb(detector.bassPower, detector.kickPower,
                                                   unmaskBassReference, unmaskKickReference);
                if (samePeak && cut > current) { current = cut; currentFrequency = hz; }
                if (cut > strongest) { strongest = cut; frequency = hz; }
            }
        }
        if (current > 0 && strongest < current + .20) {
            strongest = current;
            frequency = currentFrequency;
        }
        upperTargetDb = 0;
        const bool differentPeak = std::abs(frequency - upperFrequency) > upperFrequency * .06;
        upperRetuning = frequency > 0 && differentPeak && upperCutDb > .02;
        if (frequency == 0 || upperRetuning) return;
        if (differentPeak) {
            upperFrequency = frequency;
            upperFilters = {};
        } else if (!hold) {
            upperFrequency = follow(upperFrequency, frequency, filterParameterA);
        }
        // The upper-band ceiling includes the skirt of the main bell.
        const double angle = 2 * pi * upperFrequency / sampleRate;
        const double mainCut = -db(std::abs(directFilters[0].transfer({std::cos(angle), -std::sin(angle)})));
        upperTargetDb = std::max(0., std::min(strongest, depth * .5) * kickWeight - mainCut);
    }

    void resetGlueReference() noexcept {
        bassEnergy = glueReferenceWeight = 0;
        glueQuietSamples = glueRestartSamples;
        glueReferenceReady = false;
    }

    void updateAutoFocus(double root, double low, double high, bool refine) noexcept {
        if (std::abs(root - focusReferenceSeen) > .5) {
            focusReferenceSeen = root;
            focusAcquisitions = 0;
            focusCandidate = -1;
            focusCandidateSamples = 0;
        }
        size_t best = 0, current = 0;
        double score = 0, distanceToCurrent = 1e9;
        std::array<double, bandCount> scores{}, overlaps{};
        // At around 24 dB below the recent kick peak, its tail must not
        // retune the filter as Duck releases and the bass gets louder again.
        const bool kickBody = kickFast > .004 * kickHeld * kickHeld;
        if (kickBody && unmaskRootHz > 0 && rootActivity > .025) {
            if (trackedFocusHz != unmaskRootHz) ++focusAcquisitions;
            trackedFocusHz = unmaskRootHz;
            focusCandidate = -1;
            focusCandidateSamples = 0;
            return;
        }
        for (size_t band = 0; band < frequencies.size(); ++band) {
            const double hz = frequencies[band];
            const bool inRange = hz >= low && hz <= high;
            if (!kickBody || (!inRange && !refine)) continue;
            // The bass peak must also be present in the kick. A learned root
            // favours its neighbourhood but cannot veto a stronger overlap.
            const double bass = focusBassE[band];
            const double kick = kickE[band];
            double value = std::sqrt(bass * std::min(bass, kick));
            overlaps[band] = value;
            if (root >= 30 && root <= 130) {
                const double distance = std::log2(hz / root) / .48;
                value *= .16 + .84 * std::exp(-.5 * distance * distance);
            }
            scores[band] = value;
            if (!inRange) continue;
            if (value > score) { score = value; best = band; }
            const double distance = std::abs(std::log(hz / trackedFocusHz));
            if (distance < distanceToCurrent) { distanceToCurrent = distance; current = band; }
        }
        if (score < 2e-7) {
            // Short kicks can confirm a change over several hits. Between
            // bodies, let pending evidence decay without counting the tail.
            focusCandidateSamples = std::max(0., focusCandidateSamples - 1.);
            if (focusCandidateSamples == 0) focusCandidate = -1;
            return;
        }
        const auto bandFrequency = [&](size_t band) {
            const double hz = frequencies[band];
            if (!refine || band == 0 || band + 1 == frequencies.size()) return hz;
            // The learned reference ranks bands. Use the measured overlap
            // itself for the frequency estimate so that bias cannot detune it.
            // Fit the peak between the log-spaced detectors so the narrow bell
            // can centre on the overlap even when it falls between two bands.
            const double step = .5 * std::log(frequencies[band + 1] / frequencies[band - 1]);
            const double offset = unmaskPeakOffset(overlaps[band - 1], overlaps[band], overlaps[band + 1]);
            return std::clamp(hz * std::exp(offset * step), low, high);
        };
        const bool first = focusAcquisitions == 0;
        const double margin = scores[current] * (first ? 1.08 : 1.30);
        if (best == current || score <= margin) {
            if (refine && best == current) trackedFocusHz = bandFrequency(best);
            focusCandidate = -1;
            focusCandidateSamples = 0;
            return;
        }
        if (focusCandidate < 0 || frequencies[size_t(focusCandidate)] < low || frequencies[size_t(focusCandidate)] > high
            || scores[size_t(focusCandidate)] < std::max(margin, score * .82)) {
            focusCandidate = int(best);
            focusCandidateSamples = 0;
        }
        focusCandidateSamples += 32;
        if (focusCandidateSamples >= sampleRate * (first ? .045 : .065)) {
            trackedFocusHz = bandFrequency(size_t(focusCandidate));
            ++focusAcquisitions;
            focusCandidate = -1;
            focusCandidateSamples = 0;
        }
    }

    std::array<Biquad, 2> kickEqFilters{}, nextKickEqFilters{};
    Ramp kickEqMix, kickEqRetune, monitorMix, monitorGain, balanceRamp;
    double kickEqHz = 0, kickEqDb = 0, wetPower = 0;
    static constexpr auto frequencies = bandFrequencies;
    std::array<std::array<Biquad, 2>, bandCount> detectorsBass{}, detectorsKick{}, focusBassFilters{}, filters{};
    std::array<UnmaskFundamentalBand, 2> fundamentalBass{}, fundamentalKick{};
    struct UpperDetector {
        DetectorBand band;
        double frequency = 0, bassPower = 0, kickPower = 0;
    };
    static constexpr double upperBandStep = .06931471805599453; // One tenth of an octave.
    std::array<UpperDetector, 40> upperDetectors{};
    struct AdaptiveBell {
        std::array<Biquad, 2> filters{};
        double hz = 0, cut = 0, target = 0;
        // Cut learned during kick bodies. The kick envelope times the cut,
        // so later hits are cut on the attack, not after the slow detectors.
        double potential = 0;
        double strength = 0; // strongest shared power seen while selected
        int age = 0, missed = 0;
        bool replacing = false;
    };
    std::array<AdaptiveBell, maxUnmaskBands> adaptiveBells{};
    bool adaptiveUnmask = false, unmaskModeKnown = false;
    Ramp unmaskModeFade;
    DetectorFeed detectorFeed;
    std::array<DetectorBand, bandCount> manualDetectors{};
    double detectorA = 0, manualActivity = 0;
    bool unmaskFiltersIdle = false, unmaskDetectorsIdle = false;
    size_t upperBandCount = 0;
    std::array<Biquad, 2> upperFilters{};
    double upperFrequency = 0, upperTargetDb = 0, upperCutDb = 0, upperFocusLimitDb = 0;
    bool upperRetuning = false;
    double unmaskRootHz = 0, rootBassPower = 0, rootKickPower = 0, earlyRootKickPower = 0;
    double unmaskBassReference = 0, unmaskKickReference = 0, rootActivity = 0;
    double unmaskKickWeight = 0, unmaskBassPeakE = 0, unmaskKickPeak = 0, unmaskKickPeakA = 0;
    int unmaskAgcSamples = 0;
    std::array<double, bandCount> bassE{}, kickE{}, focusBassE{}, cutDb{}, focusWeights{};
    std::array<Delay, 2> delays;
    std::array<AutoGain, 3> agc;
    PhaseLearner learner;
    SoftTube tube;AutoGain tubeAgc;
    Meters meters;
    std::array<double, 2> allpassX{}, allpassY{};
    std::array<std::array<double,2>,2> angleX{},angleY{};
    Ramp angleTransition;
    double angleMix=0,angleCoefficient=0,angleLag=0;
    double sampleRate = 48000, bassEnergy = 0, envelope = 0, kickFast = 0, kickSlow = 0;
    double glueReferenceWeight = 0;
    int glueSignalHoldSamples = 0, glueRestartSamples = 0, glueQuietSamples = 0;
    bool glueReferenceReady = false;
    double thresholdDb = -24, ratio = 2, attackMs = 20, releaseMs = 180, glueReduction = 0;
    double energyA = 0, rmsA = 0, smoothA = 0, bandA = 0, parameterA = 0;
    double kickFastA = 0, kickSlowA = 0, attackA = 0, releaseA = 0, cutAttackA = 0, cutReleaseA = 0;
    std::array<Biquad,2> directFilters{};double directCutDb=0,directMix=0;
    double glueMix = 0, phaseMix = 0, unmaskMix = 0, delaySamples = 0, polarity = 1;
    double rotationMix = 0, rotationHz = 90, outputGain = 1, kickIntervalMs = 0;
    double deltaMix = 0;
    double cachedRotationHz = -1, cachedAllpassA = 0;
    double smoothedFilterQ = 2, smoothedDirectQ = 2, filterParameterA = 0;
    double inputPowerMeter = 0, outputPowerMeter = 0, outputHeld = 0, kickHeld = 0;
    double unmaskKeySpanDb = 30.;
    int focusCandidate=-1,focusAcquisitions=0;double focusCandidateSamples=0,focusReferenceSeen=0;
    double focusHz = 75, trackedFocusHz = 75, focusA = 0, peakA = 0;
    std::uint64_t onsetClock = 0, lastOnset = 0;
    double directWeightDenominator = 1e-12;
    int controlCounter = 0;
    bool smoothed = false;
    double duckEnvelope = 0, duckReduction = 0, duckDetectorRelease = 0;
    double duckBodyPole=0,duckPunchPole=0;
    DuckBands duckBassBands,duckKickBands;
    std::array<Biquad,2> duckShelf{};
    std::array<Biquad,2> deepDuckShelf{};
    double duckShelfHz = 0;
    std::array<double,3> duckBandEnvelope{},duckBandReduction{};
    Ramp duckBandMix, duckPeakMix;
    void resetPeakDuckEnvelope() noexcept {
        duckPeakSmoothedGain=duckPeakHeldGain=duckPeakReleaseStage=1.;
        duckPeakHoldRemaining=duckPeakBridgeRemaining=0;
        duckPeakDetector=duckPeakHit=duckPeakValley=duckPeakReference=0;
        duckPeakReferenceRemaining=0;
        duckPeakReturn=1.;
        if (peakDuckAttackSamples >= 0) resizePeakDuckAttack(peakDuckAttackSamples);
    }
    // Attack over the lookahead: a sliding minimum over attack+1 samples,
    // then two moving averages of half that length. The cut fades in along
    // an S-curve, without slope corners, and is complete when the kick
    // reaches the delayed bass.
    struct MovingAverage {
        std::vector<double> data;
        int window = 1, position = 0;
        double sum = 1;
        void reset(int length, double value) noexcept {
            window = std::clamp(length, 1, int(data.size()));
            std::fill(data.begin(), data.end(), value);
            sum = value * window;
            position = 0;
        }
        double next(double input) noexcept {
            auto& slot = data[size_t(position)];
            sum += input - slot;
            slot = input;
            if (++position == window) {
                position = 0;
                // Remove accumulated rounding once per window.
                sum = 0;
                for (int i = 0; i < window; ++i) sum += data[size_t(i)];
            }
            return sum / window;
        }
    };
    void resizePeakDuckAttack(int attack) noexcept {
        if (peakDuckMinValue.empty()) return;
        peakDuckAttackSamples = std::clamp(attack, 0, int(peakDuckAverage[0].data.size()) - 1);
        peakDuckWindow = peakDuckAttackSamples + 1;
        for (auto& average : peakDuckAverage) average.reset(peakDuckAttackSamples / 2 + 1, duckPeakSmoothedGain);
        peakDuckMinFront = peakDuckMinBack = 0;
        peakDuckClock = 0;
    }
    double peakDuckAttackRamp(double input) noexcept {
        if (peakDuckWindow <= 1) return input;
        const int capacity = int(peakDuckMinValue.size());
        // Monotonic queue of (index, value) for the sliding minimum.
        while (peakDuckMinBack != peakDuckMinFront) {
            const int last = (peakDuckMinBack + capacity - 1) % capacity;
            if (peakDuckMinValue[size_t(last)] < input) break;
            peakDuckMinBack = last;
        }
        peakDuckMinValue[size_t(peakDuckMinBack)] = input;
        peakDuckMinIndex[size_t(peakDuckMinBack)] = peakDuckClock;
        peakDuckMinBack = (peakDuckMinBack + 1) % capacity;
        while (peakDuckMinIndex[size_t(peakDuckMinFront)] + std::uint64_t(peakDuckWindow) <= peakDuckClock)
            peakDuckMinFront = (peakDuckMinFront + 1) % capacity;
        ++peakDuckClock;
        const double minimum = peakDuckMinValue[size_t(peakDuckMinFront)];
        const double faded = peakDuckAverage[1].next(peakDuckAverage[0].next(minimum));
        // Settle exactly on the target, e.g. a true mute, without rounding residue.
        return std::abs(faded - minimum) < 1e-12 ? minimum : std::clamp(faded, 0., 1.);
    }
    double duckPeakSmoothedGain = 1., duckPeakHeldGain = 1., duckPeakReleaseStage = 1.;
    double duckPeakDetector = 0;
    double duckPeakReturn = 1.;
    double duckPeakHit = 0, duckPeakValley = 0, duckPeakReference = 0;
    int duckPeakReferenceRemaining = 0;
    int duckPeakHoldRemaining = 0, duckPeakBridgeRemaining = 0;
    std::vector<double> peakDuckMinValue;
    std::array<MovingAverage,2> peakDuckAverage;
    std::vector<std::uint64_t> peakDuckMinIndex;
    int peakDuckAttackSamples = -1, peakDuckWindow = 1, peakDuckMinFront = 0, peakDuckMinBack = 0;
    std::uint64_t peakDuckClock = 0;
    int lookaheadSamples = 0, lookaheadHead = 0;
    std::array<std::vector<float>,2> lookaheadBass, lookaheadKick;
    std::array<std::array<float,lookaheadChunk>,2> lookaheadDryOut{}, lookaheadKickOut{}, lookaheadDetector{};
    bool duckModeInitialised = false, duckLowBand = false;
    SubMonoFilter subMono, tapSubMono;
    Ramp subMonoMix, dryMonitorGain;
    double subMonoCutoff = 0;
    Ramp globalRamp,delayFade,polarityRamp,midMix,sideMix;
    bool globalInitialised=false,globalPaused=false;
    double previousDelaySamples=0;
};
} // namespace bassdeamon
