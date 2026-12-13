#include <vector>
#include "Dsp.h"
#include "Analyzer.h"
#include <iostream>
#include <random>
#include <stdexcept>
using namespace bassdeamon;
void check(bool v,const char* m){if(!v)throw std::runtime_error(m);}
int main(){try{
    // Quarter-note timing must follow the host, including triplets and dotted notes.
    check(noteMilliseconds(4,120)==500,"quarter at 120");
    check(noteMilliseconds(2,60)==250,"sixteenth at 60");
    check(std::abs(noteMilliseconds(7,120)-166.6666667)<1e-5,"triplet timing");
    check(noteMilliseconds(8,120)==375,"dotted timing");
    check(noteMilliseconds(4,0)==500,"missing host tempo fallback");
    for(double sr:{44100.,48000.,96000.})for(double bpm:{60.,120.,173.}){
        BeatScope scope;scope.prepare(sr);const int period=int(std::ceil(sr*60/bpm));
        for(int i=0;i<period;++i){AnalysisFrame f;f.beat=i*bpm/(60*sr);f.pre[0]=i==50?1.f:0;scope.tick(f,bpm,false);}
        check(scope.completed==0,"scope must hold incomplete quarter");
        AnalysisFrame next;next.beat=period*bpm/(60*sr);scope.tick(next,bpm,false);
        check(scope.completed==1,"scope must publish a full quarter");
        check(*std::max_element(scope.high[0].begin(),scope.high[0].end())==1,"scope lost transient");
        const auto frozen=scope.high;
        for(int i=period+1;i<3*period;++i){AnalysisFrame f;f.beat=i*bpm/(60*sr);f.pre[0]=.3f;scope.tick(f,bpm,true);}
        check(scope.high==frozen,"scope HOLD moved");
        check(std::abs(scope.milliseconds-60000/bpm)<.001,"scope time scale wrong");
    }
    // The capture starts at the kick onset, not at the host grid: a kick off
    // the grid and a host position that jumps still draw the same picture.
    {
        BeatScope scope;scope.prepare(48000);
        const auto kickAt=[](long i){const long start=(i/24000)*24000+7000;if(i<start)return 0.f;
            const double t=(i-start)/48000.;return float(.8*std::exp(-8*t)*std::sin(2*3.14159265358979*(45*t+75./30*(1-std::exp(-30*t)))));};
        std::vector<std::array<float,BeatScope::size>> pictures;uint64_t seen=0;
        for(long i=0;i<24000*6;++i){
            AnalysisFrame f;f.kick={kickAt(i),kickAt(i)};f.post={.2f*float(std::sin(i*.0072)),0};
            f.beat=(i%5000==0)?double(i%977):i/24000.;
            scope.tick(f,120,false);
            if(scope.completed!=seen){seen=scope.completed;if(scope.triggered)pictures.push_back(scope.high[BeatScope::kickMono]);}
        }
        check(pictures.size()>=4,"kick trigger did not capture every beat");
        check(pictures.size()>=4&&pictures[2]==pictures[3],"same kick drew a different picture");
        size_t onset=0;while(onset<BeatScope::size&&std::abs(pictures.back()[onset])<.01f)++onset;
        check(onset<=3,"kick onset is not at the left edge after the 2 ms pre-trigger");
    }
    // The two channels must be folded sample by sample before the scope bins.
    BeatScope stereo;
    stereo.prepare(48000);
    for (int i=0;i<=24000;++i) {
        AnalysisFrame f;
        f.beat=i/24000.;
        f.pre={.75f,.25f};
        f.post={.5f,-.5f};
        f.kick={.125f,.125f};
        stereo.tick(f,120,false);
    }
    check(stereo.completed==1,"stereo quarter was not captured");
    check(stereo.high[BeatScope::postLeft][0]==.625f &&
          stereo.low[BeatScope::postRight][0]==-.375f,"scope lost the independent stereo sums");
    check(stereo.high[BeatScope::postMono][0]==.125f,"mono scope did not fold both sums");
    check(stereo.high[BeatScope::kickMono][0]==.125f && stereo.high[BeatScope::bassPostMono][0]==0 &&
          stereo.high[BeatScope::bassPreMono][0]==.5f,
          "Phase Check mixed the kick into the bass or skipped the mono fold");
    check(stereo.monoCheck.correlationValid && stereo.monoCheck.correlation==-1 &&
          stereo.monoCheck.foldLossDb<=-79.99,"bass mono check included the kick or missed cancellation");
    {
        enum class Profile { steady, opposite, sparse, single, silent, audition };
        const auto measurePhase=[](double rate,double reference,Profile profile) {
            BeatScope scope;
            scope.prepare(rate);
            scope.setPhaseFrequency(reference);
            scope.setPhaseCheckEnabled(true);
            const bool sparse=profile==Profile::sparse;
            for (size_t n=0;n<=size_t((sparse?4.:2.)*rate);++n) {
                const double time=double(n)/rate;
                const double hit=sparse?std::fmod(time+.87,1.):std::fmod(time,.5);
                const double offset=profile==Profile::opposite?180:50;
                const float kick=(sparse && hit>.10) || (profile==Profile::single && time>.5)
                    ?0.f:float(.44*std::exp(-hit*(profile==Profile::single?12:22))*std::sin(2*pi*reference*hit));
                float bass=float(.25*std::sin(2*pi*reference*hit+offset*pi/180));
                if (profile==Profile::silent) bass=0;
                AnalysisFrame frame;
                // Simulate a coarse host PPQ clock while walking real audio.
                frame.beat=sparse?std::floor(time*64)/32:time*2;
                frame.kick={kick,kick};
                frame.post={bass,bass};
                frame.wetOutput=profile!=Profile::audition;
                frame.phaseRevision=42;
                scope.tick(frame,120,false);
            }
            return scope.phaseCheck;
        };
        for (const double rate : {44100.,48000.,96000.}) for (const double reference : {44.,55.,80.}) {
            const auto steady=measurePhase(rate,reference,Profile::steady);
            check(steady.valid && steady.revision==42 && std::abs(steady.degrees-50)<4,
                  "Phase Check missed a signed offset");
            const auto opposite=measurePhase(rate,reference,Profile::opposite);
            check(opposite.valid && std::abs(std::abs(opposite.degrees)-180)<4,
                  "Phase Check lost the signed angle near the polarity boundary");
            const auto sparse=measurePhase(rate,reference,Profile::sparse);
            check(sparse.valid && std::abs(sparse.degrees-50)<6,
                  "Phase Check discarded hits during empty beats or coarse PPQ");
            check(measurePhase(rate,reference,Profile::single).valid,"Phase Check rejected a single valid hit");
            for (const auto profile : {Profile::silent, Profile::audition})
                check(!measurePhase(rate,reference,profile).valid,"Phase Check measured a muted signal or dry audition");
        }
        std::cout<<"PASS Phase Check separate mono signals and signed offsets across rates\n";
    }
    StereoPhaseAnalysis phaseCheck;
    phaseCheck.prepare(48000);
    for (size_t beat=0;beat<4;++beat) {
        for (int i=0;i<24000;++i) {
            constexpr double pi=3.14159265358979323846;
            const double low=.1*std::sin(2*pi*48*i/48000.);
            const double high=.4*std::sin(2*pi*960*i/48000.);
            phaseCheck.add(low+high, (beat==2?-low:low)+high);
        }
        phaseCheck.finishBeat(beat);
    }
    const auto phaseReport=phaseCheck.report();
    check(phaseReport.fullBand.affectedBeats==0,"strong upper bass incorrectly flagged");
    check(phaseReport.sub.worstBeat==2 && phaseReport.sub.affectedBeats==1,
          "phase analysis missed a single problematic sub beat");
    check(monoLossSeverity(phaseReport.sub.worst)==MonoLossSeverity::high,
          "sub phase cancellation severity incorrect");
    // The old state starts with automatic GLUE and manual UNMASK milliseconds.
    Engine e;e.prepare(48000);Settings s;s.glueTiming=2;s.glueAttackNote=3;s.glueReleaseNote=4;s.glueAttackMs=17;
    s.unmaskSync=true;s.unmaskAttackNote=2;s.unmaskReleaseNote=5;s.unmaskAttackMs=7;
    std::array<float,256> x{};float* out[]{x.data()};
    e.process(out,1,nullptr,0,256,s,120);
    check(e.getMeters().attackMs==17&&e.getMeters().releaseMs==500,"GLUE attack must remain ms in SYNC");
    check(e.getMeters().unmaskAttackMs==7&&e.getMeters().unmaskReleaseMs==1000,"UNMASK attack must remain ms in SYNC");
    e.process(out,1,nullptr,0,256,s,60);
    check(e.getMeters().releaseMs==1000&&e.getMeters().unmaskReleaseMs==2000,"tempo change ignored");
    check(e.getMeters().attackMs==17&&e.getMeters().unmaskAttackMs==7,"tempo changed attack in SYNC");
    s.glueAttackNote=8;s.unmaskAttackNote=8;
    e.process(out,1,nullptr,0,256,s,173);
    check(e.getMeters().attackMs==17&&e.getMeters().unmaskAttackMs==7,"legacy attack note affected SYNC attack");
    // A strong input spectrum cannot create a residual on silent output.
    AnalysisQueue queue;RelationAnalyzer relation;relation.prepare(48000);
    for(size_t n=0;n<RelationAnalyzer::fftSize;++n){
        AnalysisFrame f;const float tone=float(.3*std::sin(2*pi*75*n/48000.));
        f.pre={tone,-tone};f.post={0,0};f.kick={tone,tone};
        check(queue.push(f),"collision fixture queue overflow");
    }
    relation.consume(queue);const size_t bin=size_t(std::round(75.*RelationAnalyzer::fftSize/48000.));
    check(relation.pre[bin]>-12&&relation.maskPost[bin]==0,"POST detected a collision from the input spectrum");
    check(RelationAnalyzer::mask(-120,-12)==0&&RelationAnalyzer::mask(-12,-120)==0,"silence marked as collision");
    // Learn must reach its decision across short looping transport seeks.
    e.prepare(48000);e.startLearn();s=Settings{};s.glue=s.unmask=false;
    std::mt19937 rng(91);std::uniform_real_distribution<float> rnd(-.4f,.4f);
    std::vector<float> source(4*48000+256);for(auto& v:source)v=rnd(rng);
    std::array<float,256> k{};const float* side[]{k.data()};
    for(int pos=0;pos<4*48000;pos+=256){
        if(pos>0&&pos%12032==0)e.clearHistory(true);
        for(int n=0;n<256;++n){x[n]=source[size_t(pos+n)];k[n]=pos+n>=96?-source[size_t(pos+n-96)]:0;}
        e.process(out,1,side,1,256,s);
    }
    check(!e.learning()&&e.learnResult().valid&&e.learnResult().invert,"loop reset broke learner");
    check(std::abs(e.learnResult().delayMs-2)<.26,"loop learner delay wrong");
    // ADDED ONLY must remove dry, and reconstruct the normal Tube output.
    Engine wet,added;wet.prepare(48000);added.prepare(48000);
    Settings w;w.glue=w.phase=w.unmask=false;w.tube.enabled=true;w.tube.driveDb=18;w.tube.amount=1;
    auto a=w;a.tube.audition=true;
    std::array<float,256> y{};float* addOut[]{y.data()};double residual=0,error=0,dryPower=0;
    for(int pos=0;pos<48000;pos+=256){for(int n=0;n<256;++n)x[n]=y[n]=float(.6*std::sin(2*pi*75*(pos+n)/48000.));
        wet.process(out,1,nullptr,0,256,w);added.process(addOut,1,nullptr,0,256,a);
        if(pos>24000)for(int n=0;n<256;++n){const double dry=.6*std::sin(2*pi*75*(pos+n)/48000.);residual+=y[n]*y[n];dryPower+=dry*dry;error+=std::pow(x[n]-y[n]-dry,2);}
    }
    std::cout<<"tube added level relative to dry: "<<10*std::log10(residual/dryPower)<<" dB; reconstruction error "<<10*std::log10(error/dryPower)<<" dB\n";
    check(residual/dryPower>.00001,"Tube generator has no measurable effect");
    check(error/dryPower<1e-12,"Tube ADDED ONLY does not reconstruct output");
    // Measure actual frequency attenuation; Auto Gain must not hide this test.
    for(double frequency:{55.,75.,110.,220.})for(double depth:{.4,1.}){
        Engine unmask;unmask.prepare(48000);Settings u;u.glue=false;u.unmaskAmount=depth;u.unmaskTrack=false;u.unmaskFrequency=frequency;
        double input=0,output=0;
        for(int pos=0;pos<3*48000;pos+=256){for(int n=0;n<256;++n){x[n]=float(.3*std::sin(2*pi*frequency*(pos+n)/48000.));k[n]=x[n]*1.5f;}
            unmask.process(out,1,side,1,256,u,120);
            if(pos>2*48000)for(int n=0;n<256;++n){input+=k[n]*k[n]/2.25;output+=x[n]*x[n];}
        }
        const double attenuation=10*std::log10(output/input);
        std::cout<<"UNMASK "<<frequency<<" Hz depth "<<depth<<": "<<attenuation<<" dB actual output / meter "<<unmask.getMeters().unmaskReductionDb<<" dB (largest band)\n";
        check(attenuation<-.2,"UNMASK no measurable cut with overlapping signals");
    }
    std::cout<<"PASS usability / timing / quarter scope / learning across loops / Tube audition / UNMASK response\n";
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
