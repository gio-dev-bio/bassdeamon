#include "SpectrumDisplay.h"
#include "UnmaskDisplay.h"
#include "Dsp.h"
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>
using namespace bassdeamon;
void require(bool v,const char* m){if(!v)throw std::runtime_error(m);}
float near(const RelationAnalyzer::Spectrum& a,double hz,double sr){float result=0;for(size_t b=1;b<a.size();++b)if(std::abs(double(b)*sr/RelationAnalyzer::fftSize-hz)<8)result=std::max(result,a[b]);return result;}
int main(){try{
    int cases=0;
    for(double sr:{44100.,48000.,96000.})for(double reduction:{0.,6.,12.,20.,24.})for(int mode=0;mode<4;++mode){
        auto a=std::make_unique<RelationAnalyzer>();auto q=std::make_unique<AnalysisQueue>();auto display=std::make_unique<SpectrumDisplay>();a->prepare(sr);
        Engine engine;engine.prepare(sr);Settings s;s.glue=s.phase=false;s.unmaskDirect=true;s.unmaskAttenuationDb=reduction;s.unmaskTrack=false;s.unmaskFrequency=75;s.unmaskAttackMs=1;
        std::array<float,128> dry{},wet{},kick{};float* out[]{wet.data()};const float* side[]{kick.data()};double next=sr/30;uint64_t last=0;
        for(int pos=0;pos<int(sr*1.7);pos+=128){for(int n=0;n<128;++n)dry[size_t(n)]=wet[size_t(n)]=kick[size_t(n)]=float(.4*std::sin(2*pi*75*(pos+n)/sr));
            engine.process(out,1,side,1,128,s);
            for(int n=0;n<128;++n){AnalysisFrame f;f.pre={dry[size_t(n)],dry[size_t(n)]};f.post={wet[size_t(n)],wet[size_t(n)]};f.kick={kick[size_t(n)],kick[size_t(n)]};require(q->push(f),"Response queue overflow");}
            if(pos+128>=next){a->consume(*q);display->push(*a,a->consumedFrames-last,(pos+128)/sr,mode);last=a->consumedFrames;next+=sr/30;}
        }
        a->consume(*q);display->push(*a,a->consumedFrames-last,1.7,mode);
        const float post=near(display->maskPost,75,sr);
        // Policy: relative levels 0/-6/-12/-20/-24 dB map to
        // significant overlap scores 1/.844/.5/.074/0, independently of PRE normalisation.
        const float expected=reduction==0?1.f:reduction==6?.84375f:reduction==12?.5f:reduction==20?.074074f:0.f;
        if(std::abs(post-expected)>.025f){std::cerr<<sr<<" mode "<<mode<<" cut "<<reduction<<" scores "<<post<<" expected "<<expected<<'\n';return 1;}
        if(reduction>=20)require(post<.12f,"20+ dB actual cut still displays same red collision");
        const size_t peakBin=size_t(std::round(75*RelationAnalyzer::fftSize/sr));
        const auto& paired=display->paired;
        require(std::abs(paired[0][peakBin]-paired[2][peakBin])<.01,"BASS - KICK readout not calibrated");
        require(std::abs(paired[1][peakBin]-paired[0][peakBin]+reduction)<.3,"POST - PRE readout not calibrated");
        if (post>=RelationAnalyzer::collisionThreshold) {
            const auto [input,output,kick]=display->eventLevels[peakBin];
            require(std::abs(input-kick)<.01 && std::abs(output-input+reduction)<.3,
                    "Residual marker did not read levels from the same interval");
        }
        ++cases;
    }
    // The plotted curve must match the audio transfer at and away from focus.
    for (double sampleRate : {44100.,48000.}) for (bool direct : {false,true}) {
        Engine engine;
        engine.prepare(sampleRate);
        Settings s;
        s.glue=s.phase=false;
        s.unmask=true;
        s.unmaskDirect=direct;
        s.unmaskAttenuationDb=20;
        s.unmaskAmount=1;
        s.unmaskTrack=false;
        s.unmaskFrequency=75;
        s.unmaskAttackMs=1;
        std::array<float,128> bass{},kick{};
        float* out[]{bass.data()};
        const float* reference[]{kick.data()};
        int position=0;
        const auto render=[&](double tone, double kickLevel, int blocks) {
            double inputPower=0,outputPower=0;
            for(int b=0;b<blocks;++b) {
                for(size_t n=0;n<bass.size();++n,++position) {
                    bass[n]=float(.35*std::sin(2*pi*tone*position/sampleRate));
                    kick[n]=float(kickLevel*std::sin(2*pi*75*position/sampleRate));
                    if (b>=blocks-100) inputPower+=bass[n]*bass[n];
                }
                engine.process(out,1,reference,1,int(bass.size()),s);
                if (b>=blocks-100) for (float value:bass) outputPower+=value*value;
            }
            return 10*std::log10(outputPower/inputPower);
        };
        for (double frequency : {75.,155.}) {
            const double measured=render(frequency,.4,600);
            const auto curve=engine.unmaskResponse(s,1);
            require(std::abs(curve.gainDb(frequency,sampleRate)-measured)<.2,
                    "Plotted UNMASK transfer differs from rendered audio");
            require(curve.gainDb(75,sampleRate)<curve.gainDb(300,sampleRate)-.1,
                    "UNMASK curve is missing its localized cut");
        }
        render(75,0,950);
        require(std::abs(engine.unmaskResponse(s,1).gainDb(75,sampleRate))<.05,
                "UNMASK graph failed to return to unity after kick release");
        s.active=false;
        render(75,.4,100);
        require(engine.unmaskResponse(s,1).gainDb(75,sampleRate)==0,
                "Bypassed DSP still plots UNMASK");
    }
    // A cut must survive both a long host buffer and a quieter snapshot
    // at a different focus before the editor next updates the display.
    {
        constexpr double rate = 44100, frequency = 75;
        constexpr int length = 22050;
        Settings settings;
        settings.glue = settings.phase = settings.unmaskTrack = false;
        settings.unmaskDirect = true;
        settings.unmaskFrequency = frequency;
        settings.unmaskAttenuationDb = 24;
        settings.unmaskAttackMs = 0;
        settings.unmaskReleaseMs = 30;
        const auto capture = [&](int blockSize) {
            Engine engine;
            engine.prepare(rate);
            std::vector<float> bass(length), kick(length);
            for (int n = 0; n < length; ++n) {
                const float tone = float(.4 * std::sin(2 * pi * frequency * n / rate));
                bass[n] = tone;
                if (n < rate * .08) kick[n] = tone;
            }
            UnmaskResponse peak;
            for (int offset = 0; offset < length; offset += blockSize) {
                float* output[]{bass.data() + offset};
                const float* sidechain[]{kick.data() + offset};
                engine.process(output, 1, sidechain, 1, std::min(blockSize, length - offset),
                               settings, 120, nullptr, &peak);
            }
            require(engine.unmaskResponse(settings, 1).gainDb(frequency, rate) > -.05,
                    "Peak fixture still has an end-of-buffer cut");
            return peak;
        };
        auto peak = capture(length);
        const auto partitioned = capture(127);
        require(peak.gainDb(frequency, rate) < -23.9, "Display missed the cut during a large host block");
        require(std::abs(peak.gainDb(frequency, rate) - partitioned.gainDb(frequency, rate)) < 1e-8,
                "Displayed peak depends on host block size");
        UnmaskResponse weaker;
        weaker.centreHz = 53;
        weaker.activity = 1;
        peak.keepStrongest(weaker);
        require(std::abs(peak.centreHz - frequency) < .01 && peak.gainDb(frequency, rate) < -23.9,
                "A focus change replaced a stronger display snapshot");
    }
    {
        UnmaskResponse twoBands;
        twoBands.centres = {60, 72};
        twoBands.centreHz = 60;
        twoBands.wet = 1;
        twoBands.activity = 6;
        for (size_t band=0; band<2; ++band)
            twoBands.distributed[band].peak(twoBands.centres[band],2.,-6.,48000.);
        require(std::abs(twoBands.bandGainDb(0,60,48000)+6.)<1e-8 && twoBands.gainDb(60,48000)<-9.,
                "A band readout included the dip from a neighbouring filter");

        UnmaskDisplay display;
        require(display.update(twoBands,0,60) && display.shown.centreHz==60, "Missing first Unmask cut");
        UnmaskResponse second = twoBands;
        second.centreHz = 85;
        second.activity = 3;
        require(!display.update(second,.07,60) && !display.update({},.23,60) && display.shown.centreHz==60,
                "Unmask changed inside the 250 ms display interval");
        require(display.update({},.25,60) && display.shown.centreHz==85,
                "Faster spectrum refresh erased a short Unmask event");
        require(display.update({},.50,60) && display.shown.activity==0,
                "Unmask retained an expired peak");
    }
    // Knob says 12 dB, final trim restores all 12 dB: POST must still flag.
    {
        Engine e;e.prepare(48000);Settings s;s.glue=s.phase=false;s.unmaskDirect=true;s.unmaskAttenuationDb=12;s.outputDb=12;s.unmaskTrack=false;s.unmaskFrequency=75;s.unmaskAttackMs=1;
        auto a=std::make_unique<RelationAnalyzer>();auto q=std::make_unique<AnalysisQueue>();a->prepare(48000);std::array<float,128>x{},k{};float* out[]{x.data()};const float* side[]{k.data()};
        for(int b=0;b<700;++b){for(int n=0;n<128;++n)x[size_t(n)]=k[size_t(n)]=float(.1*std::sin(2*pi*75*(b*128+n)/48000.));e.process(out,1,side,1,128,s);
            for(int n=0;n<128;++n){AnalysisFrame f;f.pre={k[size_t(n)],k[size_t(n)]};f.post={x[size_t(n)],x[size_t(n)]};f.kick=f.pre;q->push(f);}if(b%12==0)a->consume(*q);}
        a->consume(*q);require(near(a->maskPost,75,48000)>.8,"Detector trusts knob instead of actual output");
    }
    for(double refreshHz : {1.,2.,4.,7.5,8.,12.5,15.,24.3,30.,48.,60.}){auto a=std::make_unique<RelationAnalyzer>();auto q=std::make_unique<AnalysisQueue>();auto d=std::make_unique<SpectrumDisplay>();a->prepare(48000);
        uint64_t last=0;int lastTick=0;bool pulseSeen=false;size_t revisionsAfterReady=0;
        for(int n=0;n<4*48000;++n){double t=n/48000.;const double since=t-.6;
            const float bass=float(.4*std::sin(2*pi*75*t));const float kick=since>=0&&since<.02?float(.4*std::sin(pi*since/.02)*std::sin(2*pi*75*t)):0;
            AnalysisFrame f;f.pre={bass,bass};f.post=f.pre;f.kick={kick,kick};if(t>1.6){f.kick=f.pre;f.post={bass*.1f,bass*.1f};}
            require(q->push(f),"Rate fixture queue overflow");
            if(n/800>lastTick){lastTick=n/800;a->consume(*q);const auto oldRevision=d->revision;const auto old=d->shown[0];d->pushAtRate(*a,a->consumedFrames-last,t,refreshHz);last=a->consumedFrames;
                if(d->revision==oldRevision)require(old==d->shown[0],"Visible frame changed between selected refreshes");
                if(t>.6&&t<1.6&&near(d->maskPost,75,48000)>=.12)pulseSeen=true;
                if(t>3.45)require(near(d->maskPost,75,48000)<.12,"Slow display retains old POST collision after actual attenuation");
                revisionsAfterReady=d->revision;
            }
        }
        require(pulseSeen,"Slow rate lost 20 ms collision event");
        const double expected=(4.-double(RelationAnalyzer::fftSize)/48000)*refreshHz;
        if(std::abs(double(revisionsAfterReady)-expected)>=3){std::cerr<<"Rate "<<refreshHz<<" actual frames "<<revisionsAfterReady<<" expected "<<expected<<"\n";return 1;}
    }
    // A kick tail must not start a new event when its initial energy has
    // left the fast FFT. The processed bass returns after the kick body.
    for (double sr:{44100.,48000.,96000.}) for (bool attenuate : {false,true}) {
        auto analyzer=std::make_unique<RelationAnalyzer>();
        auto queue=std::make_unique<AnalysisQueue>();
        analyzer->prepare(sr);
        float bodyPeak=0, tailPeak=0;
        for(int n=0;n<int(1.5*sr);++n) {
            const double time=n/sr, age=std::fmod(time,.5);
            const float bass=float(.3*std::sin(2*pi*75*time));
            const float kick=float(.4*std::exp(-age/.035)*std::sin(2*pi*75*age));
            const float wet=attenuate ? bass*float(.01+.99*std::clamp((age-.075)/.025,0.,1.)) : bass;
            AnalysisFrame frame;
            frame.pre={bass,bass};frame.post={wet,wet};frame.kick={kick,kick};
            require(queue->push(frame),"Decaying kick queue overflow");
            if(n%int(sr*.025)==0) {
                analyzer->consume(*queue);
                if(time>.5&&age<.2)bodyPeak=std::max(bodyPeak,near(analyzer->maskPost,75,sr));
                if(time>.5&&age>.24)tailPeak=std::max(tailPeak,near(analyzer->maskPost,75,sr));
            }
        }
        if (attenuate) require(tailPeak<.12,"Kick tail reopened a resolved POST conflict");
        else require(bodyPeak>=.12,"Kick body was lost while excluding its tail");
    }
    // Musical use case: repeated short kicks, a sustained bass plus harmonic,
    // real attack/release and slow display. The 20 dB target is not assumed to
    // equal 20 dB throughout the transient: inspect actual processed spectra.
    for (bool unmask : {false,true}) {
        Engine e;e.prepare(48000);Settings s;s.glue=s.phase=false;s.unmask=unmask;s.unmaskDirect=true;s.unmaskAttenuationDb=20;s.unmaskTrack=false;s.unmaskFrequency=75;s.unmaskAttackMs=1;s.unmaskReleaseMs=500;
        auto a=std::make_unique<RelationAnalyzer>();auto q=std::make_unique<AnalysisQueue>();auto d=std::make_unique<SpectrumDisplay>();a->prepare(48000);
        std::array<float,128> dry{},wet{},kick{};float* out[]{wet.data()};const float* side[]{kick.data()};uint64_t last=0;float worstPost=0;
        for(int b=0;b<1500;++b){for(int n=0;n<128;++n){const double t=(b*128+n)/48000.,phase=std::fmod(t,.5);
            dry[size_t(n)]=wet[size_t(n)]=float(.4*std::sin(2*pi*75*t)+.08*std::sin(2*pi*150*t));
            kick[size_t(n)]=phase<.02?float(.4*std::sin(pi*phase/.02)*std::sin(2*pi*75*t)):0;}
            e.process(out,1,side,1,128,s);for(int n=0;n<128;++n){AnalysisFrame f;f.pre={dry[size_t(n)],dry[size_t(n)]};f.post={wet[size_t(n)],wet[size_t(n)]};f.kick={kick[size_t(n)],kick[size_t(n)]};q->push(f);}
            if(b%12==0){a->consume(*q);d->push(*a,a->consumedFrames-last,(b+1)*128/48000.,3);last=a->consumedFrames;
                if(b>750)worstPost=std::max(worstPost,near(d->maskPost,75,48000));}
        }
        if (unmask) require(worstPost<.95f,"Real Unmask did not reduce repeated short kick overlap");
        else require(worstPost>.8f,"Actual overlap missing in flat pass");
        std::cout<<"Repeated 20 ms kicks / 4 fps / Unmask "<<unmask<<": worst steady POST "<<worstPost<<'\n';
    }
    std::cout<<"PASS "<<cases<<" real output severity cases at four rates; 20 ms events retained; old markers expire; output-trim cancellation detected\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
