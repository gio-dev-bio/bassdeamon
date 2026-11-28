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
        quietGap=static_cast<std::size_t>(std::ceil(rate*std::max(.012,.65/hz)));
        hitLimit=static_cast<std::size_t>(std::ceil(rate*.22));
        reset();
    }

    void reset() noexcept {
        voteCount=0;
        samples=lastReading=0;
        measurement={};
        oscillator={1,0};
        filteredOnce={};
        components={};
        envelopes={};
        kickPeak=0;
        streaming=false;
        resetHit();
    }

    void add(double bass,double kick,uint32_t settingsRevision,bool wetOutput) noexcept {
        if (!wetOutput) {
            if (streaming) reset();
            return;
        }
        if (!streaming || revision!=settingsRevision) {
            reset();
            revision=settingsRevision;
            streaming=true;
        }
        ++samples;
        if (measurement.valid && samples-lastReading>rate*2.) measurement={};

        const std::array<double,2> signal{bass,kick};
        for (std::size_t i=0;i<signal.size();++i) {
            const auto mixed=signal[i]*oscillator;
            filteredOnce[i]+=smoothing*(mixed-filteredOnce[i]);
            components[i]+=smoothing*(filteredOnce[i]-components[i]);
            envelopes[i]=std::max(std::abs(signal[i]),envelopes[i]*envelopeDecay);
        }
        oscillator*=step;
        kickPeak=std::max(kickPeak,envelopes[1]);
        // Count actual kick events. PPQ boundaries belong to the waveform
        // display and can split a hit or contain no kick at all.
        if (envelopes[1]<std::max(.003,kickPeak*.08)) {
            if (hitSamples>0 && ++quietSamples>=quietGap) {
                if (hitSamples<hitLimit) finishHit();
                resetHit();
            }
            if (hitSamples==0 && envelopes[1]<.003) kickPeak=0;
            return;
        }
        quietSamples=0;
        if (hitSamples==hitLimit) return;
        if (hitSamples==0) kickPeak=envelopes[1];
        ++hitSamples;
        const double bassEnergy=std::norm(components[0]), kickEnergy=std::norm(components[1]);
        if (envelopes[0]>=.001 && bassEnergy>=std::max(1e-8,.01*envelopes[0]*envelopes[0]) &&
            kickEnergy>=std::max(1e-6,.01*envelopes[1]*envelopes[1])) {
            crossMagnitude+=std::sqrt(bassEnergy*kickEnergy);
            cross+=components[0]*std::conj(components[1]);
            ++overlapSamples;
        }
        if (hitSamples==hitLimit) finishHit();
    }

    const PhaseCheckResult& result() const noexcept { return measurement; }

private:
    void finishHit() noexcept {
        // Normalize by the sum of magnitudes to allow the kick and bass to
        // have different envelopes while requiring a consistent angle.
        const double confidence=crossMagnitude>0 ? std::abs(cross)/crossMagnitude : 0;
        if (overlapSamples*hz<2*rate || confidence<.8) return;
        measurement={};
        measurement.referenceHz=hz;
        measurement.revision=revision;
        measurement.valid=true;
        measurement.degrees=std::arg(cross)*180/pi;
        lastReading=samples;
        if (voteCount==votes.size()) {
            votes[0]=votes[1];
            votes[1]=votes[2];
            --voteCount;
        }
        votes[voteCount++]={cross/std::abs(cross),samples};
        if (voteCount<votes.size() || samples-votes.front().sample>rate*8.) return;
        const double angle=std::arg(votes[0].direction+votes[1].direction+votes[2].direction);
        measurement.stable=std::all_of(votes.begin(),votes.end(),[angle](const auto& vote) {
            return std::abs(std::remainder(std::arg(vote.direction)-angle,2*pi))<=20*pi/180;
        });
        if (measurement.stable) measurement.anchorDegrees=angle*180/pi;
    }

    void resetHit() noexcept {
        cross={};
        crossMagnitude=0;
        overlapSamples=hitSamples=quietSamples=0;
    }

    static constexpr double pi=3.14159265358979323846;
    double rate=48000,hz=60,smoothing=0,envelopeDecay=0;
    std::complex<double> oscillator{1},step{1},cross{};
    std::array<std::complex<double>,2> filteredOnce{},components{};
    std::array<double,2> envelopes{};
    struct Vote { std::complex<double> direction; uint64_t sample=0; };
    std::array<Vote,3> votes{};
    PhaseCheckResult measurement;
    double crossMagnitude=0,kickPeak=0;
    std::size_t overlapSamples=0,voteCount=0,hitSamples=0,quietSamples=0,quietGap=0,hitLimit=0;
    uint64_t samples=0,lastReading=0;
    uint32_t revision=0;
    bool streaming=false;
};
} // namespace bassdeamon
