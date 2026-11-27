#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>

namespace bassdeamon {

struct PhaseCheckResult {
    double degrees=0, anchorDegrees=0, referenceHz=0;
    uint32_t revision=0;
    bool valid=false, stable=false;
};

// Compare the simultaneous mono signals in a narrow band around REF. The
// complex cross-power gives the signed bass angle relative to the kick.
class PhaseCheck {
public:
    void prepare(double sampleRate,double frequency) noexcept {
        rate=sampleRate;
        hz=frequency;
        step=std::polar(1.,-2*pi*hz/rate);
        smoothing=-std::expm1(-2*pi*.24*hz/rate);
        envelopeDecay=std::exp(-1/(.009*rate));
        reset();
    }

    void reset() noexcept {
        votes={};
        voteCount=0;
        resetBeat();
    }

    void add(double bass,double kick,uint32_t settingsRevision,bool wetOutput) noexcept {
        if (!started) {
            revision=settingsRevision;
            started=true;
        }
        if (!wetOutput || revision!=settingsRevision) compatible=false;
        if (!compatible) return;

        const std::array<double,2> signal{bass,kick};
        for (std::size_t i=0;i<signal.size();++i) {
            const auto mixed=signal[i]*oscillator;
            filteredOnce[i]+=smoothing*(mixed-filteredOnce[i]);
            components[i]+=smoothing*(filteredOnce[i]-components[i]);
            envelopes[i]=std::max(std::abs(signal[i]),envelopes[i]*envelopeDecay);
        }
        oscillator*=step;
        kickPeak=std::max(kickPeak,envelopes[1]);
        const double bassEnergy=std::norm(components[0]), kickEnergy=std::norm(components[1]);
        if (envelopes[0]<.001 || envelopes[1]<std::max(.003,kickPeak*.08) ||
            bassEnergy<std::max(1e-8,.01*envelopes[0]*envelopes[0]) ||
            kickEnergy<std::max(1e-6,.01*envelopes[1]*envelopes[1])) return;
        crossMagnitude+=std::sqrt(bassEnergy*kickEnergy);
        cross+=components[0]*std::conj(components[1]);
        ++overlapSamples;
    }

    PhaseCheckResult finishBeat(bool complete) noexcept {
        PhaseCheckResult result;
        result.referenceHz=hz;
        result.revision=revision;
        // Normalize by the sum of magnitudes to allow the kick and bass to
        // have different envelopes while requiring a consistent angle.
        const double confidence=crossMagnitude>0 ? std::abs(cross)/crossMagnitude : 0;
        result.valid=complete && compatible && overlapSamples*hz>=2*rate && confidence>=.8;
        if (result.valid) result.degrees=std::arg(cross)*180/pi;

        // Pitch sweeps can lower within-hit coherence even when the low-end
        // angle is repeatable. Require agreement across the valid hits.
        if (!result.valid || (voteCount>0 && votedRevision!=revision)) voteCount=0;
        if (result.valid) {
            votedRevision=revision;
            if (voteCount==votes.size()) {
                votes[0]=votes[1];
                votes[1]=votes[2];
                --voteCount;
            }
            votes[voteCount++]=cross/std::abs(cross);
            if (voteCount==votes.size()) {
                const auto consensus=votes[0]+votes[1]+votes[2];
                const double angle=std::arg(consensus);
                result.stable=std::all_of(votes.begin(),votes.end(),[angle](auto vote) {
                    return std::abs(std::remainder(std::arg(vote)-angle,2*pi))<=20*pi/180;
                });
                if (result.stable) result.anchorDegrees=angle*180/pi;
            }
        }
        resetBeat();
        return result;
    }

private:
    void resetBeat() noexcept {
        oscillator={1,0};
        filteredOnce={};
        components={};
        envelopes={};
        cross={};
        crossMagnitude=kickPeak=0;
        overlapSamples=0;
        started=false;
        compatible=true;
    }

    static constexpr double pi=3.14159265358979323846;
    double rate=48000,hz=60,smoothing=0,envelopeDecay=0;
    std::complex<double> oscillator{1},step{1},cross{};
    std::array<std::complex<double>,2> filteredOnce{},components{};
    std::array<double,2> envelopes{};
    double crossMagnitude=0,kickPeak=0;
    std::size_t overlapSamples=0,voteCount=0;
    std::array<std::complex<double>,3> votes{};
    uint32_t revision=0,votedRevision=0;
    bool started=false,compatible=true;
};
} // namespace bassdeamon
