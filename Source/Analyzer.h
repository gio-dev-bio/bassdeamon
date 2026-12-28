#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstdint>
#include "FastFft.h"
#include "PhaseCheck.h"
#include "StereoPhaseAnalysis.h"
#include "SubMono.h"

namespace bassdeamon {
struct AnalysisFrame {
    std::array<float,2> pre{},post{},kick{};
    // The output as it would be with every UNMASK cut at 0 dB.
    std::array<float,2> uncut{};
    double beat=-1;
    uint64_t sequence=0;
    std::array<float,2> phase{};
    uint32_t phaseRevision=0;
    bool phaseValid=false, wetOutput=true;
};
// One audio-thread producer, one editor-thread consumer. Never waits for the UI.
class AnalysisQueue {
public:
    static_assert(std::atomic<uint32_t>::is_always_lock_free,"Analysis counters must be lock free");
    static constexpr uint32_t capacity=16384;
    bool push(const AnalysisFrame& frame) noexcept {
        const auto serial=produced++;
        const auto w=write.load(std::memory_order_relaxed),r=read.load(std::memory_order_acquire);
        if(w-r>=capacity){dropped.fetch_add(1,std::memory_order_relaxed);return false;}
        frames[w%capacity]=frame;frames[w%capacity].sequence=serial;write.store(w+1,std::memory_order_release);return true;
    }
    bool pop(AnalysisFrame& frame) noexcept {
        const auto r=read.load(std::memory_order_relaxed),w=write.load(std::memory_order_acquire);
        if(r==w)return false;
        frame=frames[r%capacity];read.store(r+1,std::memory_order_release);return true;
    }
    // Called by the producer when the next samples are from a different
    // transport position, processing state or sample rate.
    void markDiscontinuity() noexcept { ++produced; }
    // Consumer-side snapshot: one UI update must never chase an offline
    // producer forever. Only consume frames pending at the start of the tick.
    uint32_t pending() const noexcept {
        const auto r=read.load(std::memory_order_relaxed),w=write.load(std::memory_order_acquire);
        return w-r;
    }
    std::atomic<bool> enabled{false};std::atomic<uint32_t> dropped{0};
private:
    std::array<AnalysisFrame,capacity> frames{};
    std::atomic<uint32_t> write{0},read{0};
    uint64_t produced=0; // audio-thread only, includes dropped frames
};

// Completed quarter-note captures, aligned to host PPQ. Min/max per pixel
// retains short kick transients without a large full-rate history or aliasing
// a decimated waveform. The display never scrolls during an incomplete beat.
class BeatScope {
public:
    static constexpr size_t size=512;
    using Wave=std::array<float,size>;
    enum Stream : size_t { bassPre, bassPost, kick, preLeft, postLeft, preRight, postRight, preMono, postMono,
                           phaseOff, phaseOn, kickMono, bassPostMono, bassPreMono, streamCount };
    std::array<Wave,streamCount> low{},high{};
    MonoCompatibility monoCheck, subMonoCheck;
    bool phaseMeasured=false;
    double phaseDelta=0, measuredPhaseHz=0;
    PhaseCheckResult phaseCheck, phaseCheckPre;
    void setPhaseCheckEnabled(bool enabled) noexcept {
        if (checkEnabled==enabled) return;
        checkEnabled=enabled;
        checkAnalyzer.reset();
        preCheckAnalyzer.reset();
        phaseCheck={};
        phaseCheckPre={};
    }
    void setPhaseFrequency(double hz) noexcept {
        if (hz==phaseHz) return;
        phaseHz=hz;
        phaseMeasured=false;
        phaseSamples=0;
        phaseEnergy={};
        phaseFilters={};
        for (auto& filter : phaseFilters) filter.setFrequency(hz,rate);
        checkAnalyzer.prepare(rate,hz);
        preCheckAnalyzer.prepare(rate,hz);
        phaseCheck={};
        phaseCheckPre={};
    }
    void setSubFrequency(double hz) noexcept { for (auto& filter : subFilters) filter.setCutoff(hz,rate); }
    uint64_t completed=0;double milliseconds=500;
    // True when the published capture starts at a kick onset, false when it
    // free-ran because no kick arrived.
    bool triggered=false;
    void prepare(double sr) noexcept {
        rate=sr;
        preTrigger=std::clamp(int(std::round(sr*.002)),1,int(maxPreTrigger));
        peakDecay=float(std::exp(-1/(2*sr)));fastDecay=float(std::exp(-1/(.02*sr)));
        subFilters={};setSubFrequency(120);
        phaseHz=0;setPhaseFrequency(60);
        resetTimeline(false);
    }
    void resetTimeline(bool hold) noexcept {
        capturing=false;captureTriggered=false;written=0;historyCount=0;historyHead=0;
        kickPeak=kickFast=0;armed=true;
        for (auto& filter : subFilters) filter.clear();
        for (auto& filter : phaseFilters) filter.z1=filter.z2=0;
        checkAnalyzer.reset();
        preCheckAnalyzer.reset();
        reset();
        if (!hold) {
            low={};high={};completed=0;milliseconds=500;triggered=false;
            monoCheck={};subMonoCheck={};phaseCheck={};phaseCheckPre={};phaseMeasured=false;phaseDelta=measuredPhaseHz=0;
        }
    }
    // A capture lasts one quarter note at the current tempo. It starts at a
    // kick onset in the sidechain (with a 2 ms pre-trigger), like the edge
    // trigger of a hardware oscilloscope, so the same kick is always drawn at
    // the same place whatever the host reports as position. Without a kick
    // the scope free-runs. Samples are never averaged: each bin keeps the
    // exact minimum and maximum of the real kick + bass sum.
    void tick(const AnalysisFrame& f,double bpm,bool hold) noexcept {
        const double tempo=std::isfinite(bpm)&&bpm>=20&&bpm<=400?bpm:120;
        const float kickL=f.kick[0], kickR=f.kick[1];
        const float preL=f.pre[0]+kickL, postL=f.post[0]+kickL;
        const float preR=f.pre[1]+kickR, postR=f.post[1]+kickR;
        const float phaseKick=(kickL+kickR)*.5f;
        const float phaseBass=(f.post[0]+f.post[1])*.5f;
        const float phaseBassPre=(f.pre[0]+f.pre[1])*.5f;
        const std::array<float,streamCount> values{f.pre[0],f.post[0],kickL,
            preL,postL,preR,postR,(preL+preR)*.5f,(postL+postR)*.5f, f.phase[0]+phaseKick, f.phase[1]+phaseKick,
            phaseKick,phaseBass,phaseBassPre};

        // Trigger on the sidechain kick.
        const float level=std::max(std::abs(f.kick[0]),std::abs(f.kick[1]));
        kickPeak=std::max(level,kickPeak*peakDecay);
        kickFast=std::max(level,kickFast*fastDecay);
        const float threshold=std::max(kickPeak*.3f,1e-3f);
        if (kickFast<threshold*.5f) armed=true;
        const bool onset=armed && kickFast>=threshold;
        if (onset) armed=false;

        if (capturing && written>=windowSamples) finish(hold);
        if (onset && (!capturing || !captureTriggered)) begin(tempo,true);
        else if (!capturing) begin(tempo,false);

        if (checkEnabled) {
            checkAnalyzer.add(phaseBass,phaseKick,f.phaseRevision,f.wetOutput);
            preCheckAnalyzer.add(phaseBassPre,phaseKick,f.phaseRevision,f.wetOutput);
            if (!hold) {
                phaseCheck=checkAnalyzer.result();
                phaseCheckPre=preCheckAnalyzer.result();
            }
        }
        if (f.phaseValid) {
            const double off=phaseFilters[0].tick(f.phase[0]), on=phaseFilters[1].tick(f.phase[1]);
            const double k=phaseFilters[2].tick(phaseKick);
            phaseEnergy[0]+=off*off; phaseEnergy[1]+=on*on; phaseEnergy[2]+=k*k;
            phaseEnergy[3]+=off*k; phaseEnergy[4]+=on*k;
            ++phaseSamples;
        }
        stereoPower.add(f.post[0],f.post[1]);
        subPower.add(subFilters[0].lowSide(f.post[0]),subFilters[1].lowSide(f.post[1]));
        write(values);
        history[size_t(historyHead)]=values;
        historyHead=(historyHead+1)%int(maxPreTrigger);
        historyCount=std::min(historyCount+1,int(maxPreTrigger));
    }
private:
    using Values=std::array<float,streamCount>;
    static constexpr size_t maxPreTrigger=512;
    void reset() noexcept {
        buildingLow={};buildingHigh={};sampled.fill(false);
        stereoPower={}; subPower={}; phaseEnergy={}; phaseSamples=0;
    }
    void begin(double tempo,bool trigger) noexcept {
        reset();
        capturing=true;captureTriggered=trigger;written=0;
        captureTempo=tempo;
        windowSamples=std::max<int64_t>(int64_t(size),int64_t(std::ceil(rate*60/tempo-1e-9)));
        // The pre-trigger samples already passed: replay them in order.
        if (trigger) {
            const int count=std::min(preTrigger,historyCount);
            for (int i=count;i>0;--i)
                write(history[size_t((historyHead-i+int(maxPreTrigger))%int(maxPreTrigger))]);
        }
    }
    void finish(bool hold) noexcept {
        capturing=false;
        if (hold) return;
        for (size_t bin=0;bin<size;++bin) if (!sampled[bin]) return;
        low=buildingLow;high=buildingHigh;++completed;milliseconds=60000/captureTempo;
        triggered=captureTriggered;
        monoCheck=stereoPower.measure();
        subMonoCheck=subPower.measure();
        phaseMeasured=phaseSamples>rate*60/captureTempo*.95 && phaseEnergy[0]>1e-5 &&
            phaseEnergy[1]>1e-5 && phaseEnergy[2]>1e-5;
        if (phaseMeasured) {
            measuredPhaseHz=phaseHz;
            const double match=std::sqrt(phaseEnergy[0]/phaseEnergy[1]);
            const double common=phaseEnergy[0]+phaseEnergy[2];
            const double off=common+2*phaseEnergy[3], on=common+2*phaseEnergy[4]*match;
            phaseDelta=10*std::log10(std::max(on,common*1e-6)/std::max(off,common*1e-6));
        }
    }
    void write(const Values& values) noexcept {
        if (!capturing || written>=windowSamples) return;
        const size_t bin=size_t(std::min<int64_t>(int64_t(size)-1,written*int64_t(size)/windowSamples));
        for (size_t t=0;t<values.size();++t) {
            if (sampled[bin]) {
                buildingLow[t][bin]=std::min(buildingLow[t][bin],values[t]);
                buildingHigh[t][bin]=std::max(buildingHigh[t][bin],values[t]);
            } else buildingLow[t][bin]=buildingHigh[t][bin]=values[t];
        }
        sampled[bin]=true;
        ++written;
    }
    std::array<Wave,streamCount> buildingLow{},buildingHigh{};
    std::array<bool,size> sampled{};
    struct PhaseBand {
        double b=0,a1=0,a2=0,z1=0,z2=0;
        void setFrequency(double hz,double sr) noexcept {
            const double w=6.283185307179586*hz/sr, alpha=std::sin(w)*.25;
            b=alpha/(1+alpha); a1=-2*std::cos(w)/(1+alpha); a2=(1-alpha)/(1+alpha);
        }
        double tick(double x) noexcept {
            const double y=b*x+z1;
            z1=z2-a1*y; z2=-b*x-a2*y;
            return y;
        }
    };
    double phaseHz=0;
    size_t phaseSamples=0;
    std::array<double,5> phaseEnergy{};
    std::array<PhaseBand,3> phaseFilters{};
    PhaseCheck checkAnalyzer, preCheckAnalyzer;
    bool checkEnabled=false;
    StereoPower stereoPower, subPower;
    std::array<SubMono,2> subFilters;
    std::array<Values,maxPreTrigger> history{};
    int historyHead=0,historyCount=0,preTrigger=96;
    double rate=48000,captureTempo=120;
    int64_t written=0,windowSamples=24000;
    bool capturing=false,captureTriggered=false,armed=true;
    float kickPeak=0,kickFast=0;
    // Peak memory ~2 s, onset envelope ~20 ms.
    float peakDecay=.99999f,fastDecay=.999f;
};

// Message-thread analysis only. Stereo powers are averaged, not mono-summed:
// anti-phase stereo must not disappear from the frequency display.
class RelationAnalyzer {
public:
    static constexpr size_t fftSize=16384,bins=fftSize/2+1,waveSize=512,fastSize=8192,fastBins=fastSize/2+1;
    using Spectrum=std::array<float,bins>;
    using FastSpectrum=std::array<float,fastBins>;
    // 250 Hz at a sample rate of at least 8 kHz fits in this readout.
    static constexpr size_t readoutBins=fftSize/32+1;
    using LevelTriplet=std::array<float,3>;
    using CollisionLevels=std::array<LevelTriplet,readoutBins>;
    BeatScope scope;
    Spectrum pre{},post{},kick{},uncut{},maskPost{};
    uint64_t discontinuities=0,consumedFrames=0;
    std::array<float,waveSize> wavePre{},wavePost{},waveKick{},sumPre{},sumPost{};
    struct Frame {
        Spectrum pre{}, post{}, kick{}, uncut{}, maskPost{};
        CollisionLevels eventLevels{};
        bool hasSpectrum=false, hasResidual=false;
        uint64_t generation=0;
        double rate=48000;
        double sampleRate() const noexcept { return rate; }
        bool ready() const noexcept { return hasSpectrum; }
        bool residualReady() const noexcept { return hasResidual; }
        uint64_t streamGeneration() const noexcept { return generation; }
    };
    void copyFrame(Frame& frame) const noexcept {
        frame.pre=pre; frame.post=post; frame.kick=kick; frame.uncut=uncut;
        frame.maskPost=maskPost; frame.eventLevels=eventLevels;
        frame.hasSpectrum=ready(); frame.hasResidual=residualReady(); frame.rate=rate;
        frame.generation=generation;
    }
    static constexpr double collisionMinHz=30, collisionMaxHz=250;
    static constexpr float collisionThreshold=.12f;
    CollisionLevels eventLevels{};
    struct CollisionBand {
        size_t first=0, last=0, peak=0;
        double hz=0;
        float strength=0;
    };
    template<class Visitor>
    static void visitCollisionBands(const Spectrum& mask,const Spectrum& levels,double sampleRate,
                                    double minimum,double maximum,Visitor&& visit) noexcept {
        minimum=std::max(minimum,collisionMinHz);
        maximum=std::min(maximum,collisionMaxHz);
        if (maximum<minimum) return;
        const double binHz=sampleRate/fftSize;
        const auto firstBin=std::max(size_t(1),size_t(std::ceil(minimum/binHz)));
        const auto lastBin=std::min(bins-2,size_t(std::floor(maximum/binHz)));
        const double mergeHz=std::max(12.,3*binHz);
        if (firstBin>lastBin) return;
        size_t bin=firstBin;
        while (bin<=lastBin) {
            if (mask[bin]<collisionThreshold) { ++bin; continue; }
            CollisionBand band{bin,bin,bin,0,mask[bin]};
            // A gap narrower than the resolution of the window is still
            // one band. Measure the spacing in Hz, independent of zoom.
            while (++bin<=lastBin) {
                if ((bin-band.last)*binHz>mergeHz) break;
                if (mask[bin]<collisionThreshold) continue;
                band.last=bin;
                if (levels[bin]>levels[band.peak]) band.peak=bin;
                band.strength=std::max(band.strength,mask[bin]);
            }
            const size_t b=band.peak;
            const double a=levels[b-1],v=levels[b],c=levels[b+1],den=a-2*v+c;
            const double offset=den< -1e-12?std::clamp(.5*(a-c)/den,-.5,.5):0;
            band.hz=std::clamp((b+offset)*binHz, minimum,maximum);
            visit(band);
        }
    }
    void prepare(double sr) noexcept {
        rate=sr;scope.prepare(sr);haveSequence=false;discontinuities=0;consumedFrames=0;resetAnalysis();
        wavePre.fill(0);wavePost.fill(0);waveKick.fill(0);sumPre.fill(0);sumPost.fill(0);
        hop=std::max(size_t(256),size_t(sr*.020));
        windowSum=fastWindowSum=0;
        for(size_t i=0;i<fftSize;++i){const double w=blackmanHarris(i,fftSize);window[i]=float(w);windowSum+=w;}
        for(size_t i=0;i<fastSize;++i){const double w=blackmanHarris(i,fastSize);fastWindow[i]=float(w);fastWindowSum+=w;}
    }
    void consume(AnalysisQueue& queue,double bpm=120,bool hold=false) noexcept {
        const auto budget=queue.pending();
        AnalysisFrame f;for(uint32_t consumed=0;consumed<budget&&queue.pop(f);++consumed){
            ++consumedFrames;
            if(haveSequence&&f.sequence!=nextSequence){resetInput(hold);++discontinuities;}
            haveSequence=true;nextSequence=f.sequence+1;
            for(auto* stream:{&f.pre,&f.post,&f.kick,&f.uncut})for(auto& v:*stream)if(!std::isfinite(v))v=0;
            scope.tick(f,bpm,hold);
            const size_t slot=count%fftSize;
            const std::array<const std::array<float,2>*,streams> inputs{&f.pre,&f.post,&f.kick,&f.uncut};
            for(size_t stream=0;stream<streams;++stream)for(size_t c=0;c<2;++c)
                ring[stream][c][slot]=(*inputs[stream])[c];
            ++count;
            // Audition samples still feed the traces and scope. A residual
            // requires two FFT windows containing only the processed output.
            if (!f.wetOutput) {
                if (wetSamples>0) clearCollisionHistory();
                wetSamples=0;
                continue;
            }
            wetSamples=std::min(wetSamples+1,fftSize);
            // Fixed sample hops catch short kicks even if they finish between
            // two editor updates. Collision history is NOT a gate at the end
            // of a long FFT window.
            if(spectrumEnabled&&wetSamples>=fastSize&&count-lastFastCount>=hop){
                prepareKickGate();
                analyze(1,post,true);analyze(2,kick,true);
                updateEvents();lastFastCount=count;
            }
        }
        if(count==lastCount)return;
        lastCount=count;
        if (spectrumEnabled && ready()) {
            analyze(0,pre);analyze(1,post);analyze(2,kick);
            analyze(3,uncut);
            if (residualReady()) updateMask();
        }
        for(size_t i=0;i<waveSize;++i){
            const auto peak=[&](size_t t){return std::abs(scope.low[t][i])>std::abs(scope.high[t][i])?scope.low[t][i]:scope.high[t][i];};
            wavePre[i]=peak(0);wavePost[i]=peak(1);waveKick[i]=peak(2);sumPre[i]=peak(3);sumPost[i]=peak(4);
        }
    }
    // The spectra cost far more than the scope: skip them while the editor
    // shows another page. Sample history keeps flowing, so they are current as
    // soon as the page comes back.
    void setSpectrumEnabled(bool enabled) noexcept {
        if (spectrumEnabled && !enabled) clearCollisionHistory();
        spectrumEnabled=enabled;
    }
    void resetInput(bool holdScope) noexcept {
        resetAnalysis();
        scope.resetTimeline(holdScope);
    }
    // Significant interference with the kick, not a claim of psychoacoustic masking.
    static float mask(float bass,float reference,float=-120,float=-120) noexcept {
        const float level=std::clamp((std::min(bass,reference)+90.f)/24.f,0.f,1.f);
        const float relative=std::clamp((bass-reference+24.f)/24.f,0.f,1.f);
        return level*relative*relative*(3.f-2.f*relative);
    }
    double sampleRate() const noexcept{return rate;}
    bool ready() const noexcept{return count>=fftSize;}
    bool residualReady() const noexcept{return wetSamples>=fftSize;}
    uint64_t streamGeneration() const noexcept{return generation;}
    uint64_t streamSequence() const noexcept{return haveSequence?nextSequence:0;}
    struct Summary {int regions=0;double strongestHz=0;};
    Summary summary() const noexcept {
        Summary result;
        float loudest=-121;
        visitCollisionBands(maskPost,post,rate,collisionMinHz,collisionMaxHz,[&](const CollisionBand& band){
            ++result.regions;
            if (post[band.peak]>loudest) { loudest=post[band.peak]; result.strongestHz=band.hz; }
        });
        return result;
    }
private:
    static constexpr double pi=3.14159265358979323846;
    static double blackmanHarris(size_t n,size_t length) noexcept {
        const double phase=2*pi*double(n)/double(length-1);
        return .35875-.48829*std::cos(phase)+.14128*std::cos(2*phase)-.01168*std::cos(3*phase);
    }
    void resetAnalysis() noexcept {
        // Both FFTs read only samples written since count was reset.
        count=lastCount=lastFastCount=wetSamples=0;
        ++generation;
        pre.fill(-120);post.fill(-120);kick.fill(-120);uncut.fill(-120);
        clearCollisionHistory();
        for(auto& stream:channelLevels)for(auto& channel:stream)channel.fill(-120);
        for(auto& stream:fastLevels)for(auto& channel:stream)channel.fill(-120);
    }
    void clearCollisionHistory() noexcept {
        maskPost.fill(0);
        for (auto& channel : recentCollision) channel.fill(0);
        recentConfidence=0;
    }
    size_t collisionAnalysisEnd(size_t length) const noexcept {
        // Leave a guard band above the 250 Hz display range for peak
        // detection. The spectrum itself still uses the full FFT.
        return std::min(length/2,size_t(std::ceil(1000.*length/rate))+4);
    }
    template<size_t N> void buildSupport(const std::array<float,N>& levels,std::array<float,N>& support,size_t length) noexcept {
        support.fill(0);float maximum=-120;
        const size_t end=std::min(N-1,collisionAnalysisEnd(length));
        for(size_t b=1;b<end;++b){const double hz=double(b)*rate/length;if(hz>=20&&hz<=20000)maximum=std::max(maximum,levels[b]);}
        const float floor=std::max(-110.f,maximum-60.f);
        for(size_t p=1;p<end;++p){const double hz=double(p)*rate/length;const float level=levels[p];
            if(hz<20||hz>20000||level<=floor||level<=levels[p-1]||level<levels[p+1])continue;
            // Each real partial has its own local contour. Weak harmonics are
            // not discarded just because another partial is >18 dB louder.
            // BH sidelobes are ~92 dB below a stationary tone, outside this gate.
            const float strength=std::clamp((level-floor)/6.f,0.f,1.f),edge=level-12.f;
            size_t lo=p,hi=p;
            while(lo>1&&levels[lo-1]<=levels[lo]&&levels[lo-1]>edge)--lo;
            while(hi+1<end&&levels[hi+1]<=levels[hi]&&levels[hi+1]>edge)++hi;
            for(size_t b=lo;b<=hi;++b){const float shape=std::clamp((levels[b]-edge)/6.f,0.f,1.f);
                support[b]=std::max(support[b],shape*strength);}
        }
    }
    void updateEvents() noexcept {
        std::array<double,2> bassEnergy{}, kickEnergy{}, joint{};
        // Use concurrent output and sidechain samples from the same window.
        for (size_t c=0;c<2;++c) {
            const float* bass=latest(1,c,fastSize,scratch[0].data());
            const float* reference=latest(2,c,fastSize,scratch[1].data());
            for (size_t block=0;block<fastSize;block+=256) {
                std::array<float,8> b{},k{},j{};
                for (size_t i=0;i<256;i+=8) for (size_t lane=0;lane<8;++lane) {
                    const size_t n=block+i+lane;
                    const float gate=fastWindow[n]*kickGate[n], weight=gate*gate;
                    const float bassPower=bass[n]*bass[n], kickPower=reference[n]*reference[n];
                    b[lane]+=weight*bassPower;
                    k[lane]+=weight*kickPower;
                    j[lane]+=weight*(bassPower<kickPower?bassPower:kickPower);
                }
                for (size_t lane=0;lane<8;++lane) { bassEnergy[c]+=b[lane];kickEnergy[c]+=k[lane];joint[c]+=j[lane]; }
            }
        }
        const size_t end=collisionAnalysisEnd(fastSize);
        float confidence=0;
        for (size_t channel=0;channel<2;++channel) {
            const double base=std::min(bassEnergy[channel],kickEnergy[channel]);
            const float coincidence=base>1e-20?float(std::clamp((joint[channel]/base-.01)/.10,0.,1.)):0;
            for (size_t b=0;b<end;++b) {
                const float common=std::sqrt(fastSupport[1][channel][b]*fastSupport[2][channel][b]);
                const float event=common*coincidence*mask(fastLevels[1][channel][b],fastLevels[2][channel][b]);
                currentCollision[channel][b]=event;
                confidence=std::max(confidence,event);
            }
        }
        if (confidence>=collisionThreshold || recentConfidence<collisionThreshold) {
            recentCollision=currentCollision;
            recentConfidence=confidence;
            if (confidence>=collisionThreshold) {
                // The input spectrum provides a dB comparison for a measured
                // residual. It contributes neither bands nor detection score.
                analyze(0,pre,true);
                measuredFastLevels=fastLevels;
            }
        } else {
            // Retain one short kick as one frame across display updates.
            const float decay=float(std::exp(-double(count-lastFastCount)/(rate*.12)));
            recentConfidence*=decay;
            for (auto& channel : recentCollision)
                for (size_t b=0;b<end;++b) channel[b]*=decay;
        }
    }
    void updateMask() noexcept {
        const auto end=collisionAnalysisEnd(fftSize);
        std::array<std::array<float,2>,3> loudest{};
        for (size_t stream=1;stream<3;++stream) for (size_t channel=0;channel<2;++channel)
            loudest[stream][channel]=*std::max_element(channelLevels[stream][channel].begin()+1,
                                                       channelLevels[stream][channel].begin()+end);
        for(size_t b=0;b<end;++b){maskPost[b]=0;const double hz=double(b)*rate/fftSize;
            if(hz<20||hz>20000)continue;
            const double position=double(b)*fastSize/fftSize;const size_t lo=std::min(fastBins-1,size_t(position)),hi=std::min(fastBins-1,lo+1);
            const float fraction=float(position-double(lo));
            float score=0;
            size_t measuredChannel=0;
            for (size_t channel=0;channel<2;++channel) {
                const auto& kickLevels=channelLevels[2][channel];
                // The kick must be prominent here: its skirt 20 dB under its
                // own peak is not a collision, however loud the bass is at
                // that frequency. A weak bass partial can still mask a
                // strong kick partial, so the bass is not gated the same way.
                const float prominence=kickLevels[b]-loudest[2][channel];
                const float ramp=std::clamp((prominence+18.f)/12.f,0.f,1.f);
                const float weight=ramp*ramp*(3.f-2.f*ramp);
                const float fine=weight*std::sqrt(fineSupport[1][channel][b]*fineSupport[2][channel][b]);
                const auto& recent=recentCollision[channel];
                const float event=recent[lo]+fraction*(recent[hi]-recent[lo]);
                if (const float combined=std::min(fine,event);combined>score) {
                    score=combined;
                    measuredChannel=channel;
                }
            }
            maskPost[b]=score;
            if (score>=collisionThreshold && hz>=collisionMinHz && hz<=collisionMaxHz && b<readoutBins) {
                for (size_t signal=0;signal<3;++signal) {
                    const auto& levels=measuredFastLevels[signal][measuredChannel];
                    eventLevels[b][signal]=levels[lo]+fraction*(levels[hi]-levels[lo]);
                }
            }
        }
    }
    void prepareKickGate() noexcept {
        constexpr size_t slices=32, sliceSize=fastSize/slices;
        constexpr size_t historySlices=fftSize/sliceSize;
        std::array<double,historySlices> energy{};
        const size_t valid=std::min(count,fftSize);
        for (size_t c=0;c<2;++c) {
            const float* samples=latest(2,c,valid,scratch[0].data());
            // Slices are aligned to the newest sample.
            for (size_t slice=0;slice<historySlices;++slice) {
                const size_t first=std::max(slice*sliceSize,fftSize-valid), last=(slice+1)*sliceSize;
                if (first>=last) continue;
                const float* v=samples+(first-(fftSize-valid));
                const size_t length=last-first;
                std::array<float,8> sums{};
                size_t i=0;
                for (;i+8<=length;i+=8) for (size_t lane=0;lane<8;++lane) sums[lane]+=v[i+lane]*v[i+lane];
                double total=0;
                for (;i<length;++i) total+=double(v[i])*v[i];
                for (float sum:sums) total+=sum;
                energy[slice]+=.5*total;
            }
        }
        const size_t lookback=std::min(historySlices-slices,size_t(std::ceil(.115*rate/sliceSize)));
        std::array<double,slices> weights{};
        for (size_t i=0;i<slices;++i) {
            const size_t slice=historySlices-slices+i;
            // Refer to the preceding body of the kick even when it has left
            // the fast FFT. Otherwise a weak tail resets its own threshold.
            const size_t end=std::min(historySlices,slice+3);
            const double peak=*std::max_element(energy.begin()+slice-lookback,energy.begin()+end);
            const double weight=peak>1e-16?std::clamp((energy[slice]/peak-.035)/.12,0.,1.):0.;
            weights[i]=weight*weight*(3-2*weight);
        }
        // Interpolate between slice centres to avoid making new FFT partials
        // by abruptly switching the audio on and off in the analysis window.
        for (size_t i=0;i<fastSize;++i) {
            const double position=std::clamp(double(i)/sliceSize-.5,0.,double(slices-1));
            const size_t lo=size_t(position), hi=std::min(lo+1,slices-1);
            kickGate[i]=float(weights[lo]+(position-lo)*(weights[hi]-weights[lo]));
        }
    }
    void analyze(int stream,Spectrum& destination,bool fast=false) noexcept {
        const size_t length=fast?fastSize:fftSize, numBins=length/2+1;
        const double sum=fast?fastWindowSum:windowSum;
        const float scale=float(1/(sum*sum));
        const size_t end=collisionAnalysisEnd(length);
        // Left and right travel as the real and imaginary parts of one FFT.
        float peak=0;
        for (size_t channel=0;channel<2;++channel) {
            auto& work=channel==0?workRe:workIm;
            const float* samples=latest(size_t(stream),channel,length,scratch[0].data());
            float largest=0;
            if (fast) for (size_t i=0;i<length;++i) work[i]=samples[i]*fastWindow[i]*kickGate[i];
            else for (size_t i=0;i<length;++i) work[i]=samples[i]*window[i];
            for (size_t i=0;i<length;++i) {
                const float magnitude=std::abs(work[i]);
                largest=magnitude>largest?magnitude:largest;
            }
            peak=std::max(peak,largest);
        }
        const size_t used=fast?end:numBins;
        if (peak>0) {
            fft.transform(workRe.data(),workIm.data(),length);
            const auto split=[&](size_t b,float normalization) {
                const size_t mirror=b?length-b:0;
                const float ar=workRe[b],ai=workIm[b],cr=workRe[mirror],ci=workIm[mirror];
                const float lr=ar+cr,li=ai-ci,rr=ar-cr,ri=ai+ci;
                leftPower[b]=(lr*lr+li*li)*normalization;
                rightPower[b]=(rr*rr+ri*ri)*normalization;
            };
            split(0,.25f*scale);
            for (size_t b=1;b<used;++b) split(b,scale);
            if (used==length/2+1) split(length/2,.25f*scale);
        } else {
            std::fill_n(leftPower.begin(),used,0.f);
            std::fill_n(rightPower.begin(),used,0.f);
        }
        const auto toDb=[](const float* power,float* level,size_t bins) {
            for (size_t b=0;b<bins;++b) level[b]=powerDb(power[b]>1e-12f?power[b]:1e-12f);
        };
        const auto t=size_t(stream);
        if (fast) {
            toDb(leftPower.data(),fastLevels[t][0].data(),end);
            toDb(rightPower.data(),fastLevels[t][1].data(),end);
        } else {
            if (stream==1 || stream==2) {
                toDb(leftPower.data(),channelLevels[t][0].data(),end);
                toDb(rightPower.data(),channelLevels[t][1].data(),end);
            }
            for (size_t b=0;b<numBins;++b) leftPower[b]=.5f*(leftPower[b]+rightPower[b]);
            toDb(leftPower.data(),destination.data(),numBins);
        }
        if (stream==3) return;
        if (stream==0) return;
        for (size_t channel=0;channel<2;++channel) {
            if(fast){
                auto& levels=fastLevels[size_t(stream)][channel];auto& support=fastSupport[size_t(stream)][channel];
                buildSupport(levels,support,fastSize);
                // A short window cannot resolve a weak partial beside a loud
                // fundamental. Allow broadband temporal evidence here; the
                // long, high-resolution spectrum must ALSO contain a real peak.
                const float peak=*std::max_element(levels.begin(),levels.begin()+end);
                const float floor=std::max(-110.f,peak-60.f);
                for(size_t b=1;b+1<end;++b)
                    support[b]=std::max(support[b],std::clamp((levels[b]-floor)/12.f,0.f,1.f));
            }
            else buildSupport(channelLevels[size_t(stream)][channel],fineSupport[size_t(stream)][channel],fftSize);
        }
    }
    double rate=48000,windowSum=1,fastWindowSum=1;size_t count=0,lastCount=0,lastFastCount=0,hop=480;
    bool haveSequence=false;uint64_t nextSequence=0;
    uint64_t generation=0;
    size_t wetSamples=0;
    float recentConfidence=0;
    std::array<std::array<Spectrum,2>,3> channelLevels{},fineSupport{};
    std::array<std::array<FastSpectrum,2>,3> fastLevels{},fastSupport{},measuredFastLevels{};
    std::array<FastSpectrum,2> recentCollision{},currentCollision{};
    static constexpr size_t streams=4; // PRE, POST, kick, POST without UNMASK
    // The newest `length` samples of one channel, contiguous.
    const float* latest(size_t stream,size_t channel,size_t length,float* buffer) const noexcept {
        const auto& data=ring[stream][channel];
        const size_t start=(count-length)%fftSize;
        if (start+length<=fftSize) return data.data()+start;
        const size_t head=fftSize-start;
        std::copy_n(data.data()+start,head,buffer);
        std::copy_n(data.data(),length-head,buffer+head);
        return buffer;
    }
    std::array<std::array<std::array<float,fftSize>,2>,streams> ring{};
    std::array<std::array<float,fftSize>,2> scratch{};
    std::array<float,fftSize> window{};
    std::array<float,fastSize> fastWindow{};
    std::array<float,fastSize> kickGate{};
    std::array<float,fftSize> workRe{},workIm{};
    std::array<float,bins> leftPower{},rightPower{};
    FastFft<fftSize> fft;
    bool spectrumEnabled=true;
};
}
