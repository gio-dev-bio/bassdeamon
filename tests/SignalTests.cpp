#include "Dsp.h"
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <tuple>

using bassdeamon::Engine;
using bassdeamon::Settings;
constexpr double pi = bassdeamon::pi;
#include "SignalFixtures.h"

namespace {
std::complex<double> noiseBin(const std::vector<float>& samples, int rate, double frequency) {
    std::complex<double> component{};
    for (int i = 0; i < rate; ++i) {
        const double angle = -2 * pi * frequency * i / rate;
        component += double(samples[rate + i]) * std::complex<double>(std::cos(angle), std::sin(angle));
    }
    return component;
}

// Peak Duck: kick envelope -> gain 1 - level*Range/Threshold, with the
// attack taken from a fixed lookahead that delays every path equally.
void verifyPeakDuck() {
    Settings defaults;
    if (defaults.duckPeakAttackMs!=5 || defaults.duckPeakReleaseMs!=60 || defaults.duckPeakHoldMs!=20 ||
        defaults.duckPeakMaxCutDb!=12 || defaults.duckPeakCeilingDb!=0 || defaults.duckPeakRangePercent!=100 ||
        defaults.duckPeakRms)
        throw std::runtime_error("Incorrect default Peak Duck settings");
    Settings base=defaults;
    base.glue=base.unmask=false;
    base.duck=base.duckPeak=true;
    // The classic Duck controls are independent of Peak Duck.
    base.duckAmountDb=0;
    base.duckMultiband=true;

    for (const int rate : {44100,48000,96000,192000}) {
        const int latency=int(std::round(bassdeamon::peakDuckLookaheadMs*.001*rate));
        const auto process=[&](Signal bass,const std::vector<float>* keyLeft,const std::vector<float>* keyRight,
                               int channels,int block,const Settings& settings) {
            Engine engine;
            engine.prepare(rate,bassdeamon::peakDuckLookaheadMs);
            if (engine.latencySamples()!=latency) throw std::runtime_error("Peak Duck reports the wrong latency");
            for (size_t start=0;start<bass.l.size();start+=size_t(block)) {
                float* output[]{bass.l.data()+start,bass.r.data()+start};
                const float* key[]{keyLeft?keyLeft->data()+start:nullptr,keyRight?keyRight->data()+start:nullptr};
                engine.process(output,channels,keyLeft?key:nullptr,keyLeft?(keyRight?2:1):0,
                    int(std::min(size_t(block),bass.l.size()-start)),settings,120);
            }
            // Compensate the declared latency, as the host does.
            for (auto* channel : {&bass.l,&bass.r}) {
                channel->erase(channel->begin(),channel->begin()+latency);
                channel->resize(channel->size()+size_t(latency),0.f);
            }
            return bass;
        };
        const auto valid=[&](size_t size){ return size-size_t(latency); };

        // Without a sidechain the bass is only delayed, bit for bit.
        for (const std::string name : {"bass_saw","multitone","white","independent"}) {
            const auto bass=makeSignal(name,rate,4096);
            const auto keys=makeSignal("kick_bass",rate,4096);
            std::vector<float> rightKey(keys.k.size());
            for (size_t i=0;i<rightKey.size();++i) rightKey[i]=-keys.k[i]*.65f;
            const auto stereo=process(bass,&keys.k,&rightKey,2,127,base);
            const auto partitioned=process(bass,&keys.k,&rightKey,2,19,base);
            const auto large=process(bass,&keys.k,&rightKey,2,1000,base);
            const auto dry=process(bass,nullptr,&rightKey,2,63,base);
            if (stereo.l!=partitioned.l || stereo.r!=partitioned.r || stereo.l!=large.l)
                throw std::runtime_error("Peak Duck depends on host block size");
            for (size_t i=0;i<valid(bass.l.size());++i)
                if (dry.l[i]!=bass.l[i] || dry.r[i]!=bass.r[i])
                    throw std::runtime_error("Peak Duck changes the bass without a sidechain");
        }

        // A constant key settles at 1 - level*Range/Threshold, clamped by Max Cut.
        const int total=rate*500/1000, hit=rate*100/1000, hitEnd=rate*130/1000;
        Signal step{std::vector<float>(size_t(total),.25f),std::vector<float>(size_t(total),-.125f),
                    std::vector<float>(size_t(total))};
        std::fill(step.k.begin()+hit,step.k.begin()+hitEnd,.5f);
        const auto gainAt=[&](const Signal& wet,int i){ return wet.l[size_t(i)]/.25; };
        for (const auto& [thresholdDb,rangePercent,maxCut,expected] : std::array<std::tuple<double,double,double,double>,4>{{
                 {0,100,60,.5},{0,50,60,.75},{-3,100,60,1-.5/bassdeamon::gain(-3)},{0,100,3,bassdeamon::gain(-3)}}}) {
            Settings settings=base;
            settings.duckPeakCeilingDb=thresholdDb;
            settings.duckPeakRangePercent=rangePercent;
            settings.duckPeakMaxCutDb=maxCut;
            const auto wet=process(step,&step.k,&step.k,2,31,settings);
            const double measured=gainAt(wet,hitEnd-1);
            if (std::abs(measured-expected)>1e-6 || std::abs(wet.r[size_t(hitEnd-1)]+.125*expected)>1e-6)
                throw std::runtime_error("Peak Duck static gain differs from 1 - level/threshold");
        }

        // Range compensates the sidechain send level.
        {
            const auto keys=makeSignal("kick_bass",rate,rate);
            auto quiet=keys.k;
            for (auto& x : quiet) x*=.25f;
            const auto bass=makeSignal("tone80",rate,rate);
            Settings loud=base, soft=base;
            soft.duckPeakRangePercent=4*base.duckPeakRangePercent*.5;
            loud.duckPeakRangePercent=base.duckPeakRangePercent*.5;
            const auto a=process(bass,&keys.k,&keys.k,2,127,loud);
            const auto b=process(bass,&quiet,&quiet,2,127,soft);
            double error=0;
            for (size_t i=0;i<valid(a.l.size());++i) error=std::max(error,double(std::abs(a.l[i]-b.l[i])));
            if (error>1e-6) throw std::runtime_error("Peak Duck Range does not compensate the sidechain level");
        }

        // Attack is lookahead: a linear ramp that completes when the kick arrives.
        for (const double attackMs : {0.,2.,5.,10.}) {
            Settings settings=base;
            settings.duckPeakAttackMs=attackMs;
            settings.duckPeakMaxCutDb=bassdeamon::unlimitedPeakDuckCutDb;
            const auto wet=process(step,&step.k,&step.k,2,31,settings);
            const int attack=int(std::round(attackMs*.001*rate));
            if (gainAt(wet,hit-attack-1)!=1. || std::abs(gainAt(wet,hit)-.5)>1e-6)
                throw std::runtime_error("Peak Duck lookahead does not complete the cut at the kick");
            for (int i=hit-attack;i<hit;++i) {
                const double expected=1-.5*double(i-hit+attack+1)/(attack+1);
                if (std::abs(gainAt(wet,i)-expected)>1e-6)
                    throw std::runtime_error("Peak Duck lookahead ramp is not linear");
            }
        }

        // Hold, then release, after the kick has gone.
        {
            Settings settings=base;
            settings.duckPeakMaxCutDb=bassdeamon::unlimitedPeakDuckCutDb;
            const auto wet=process(step,&step.k,&step.k,2,31,settings);
            const int hold=int(std::round(settings.duckPeakHoldMs*.001*rate));
            const int bridge=int(std::round(bassdeamon::peakDuckCrestBridgeMs*.001*rate));
            for (int i=hit;i<hitEnd+bridge+hold;++i)
                if (std::abs(gainAt(wet,i)-.5)>1e-6) throw std::runtime_error("Peak Duck Hold released early");
            double previous=0;
            for (int i=hitEnd+bridge+hold;i<total-latency;++i) {
                if (gainAt(wet,i)<previous-1e-9) throw std::runtime_error("Peak Duck release is not monotonic");
                previous=gainAt(wet,i);
            }
            if (previous<.95) throw std::runtime_error("Peak Duck did not release");
        }

        // The sidechain bus removed mid-cut: the bass returns without a held cut.
        {
            Engine engine;
            engine.prepare(rate,bassdeamon::peakDuckLookaheadMs);
            std::vector<float> bass(size_t(4*latency),.25f), key(bass.size(),.75f);
            float* output[]{bass.data()};
            const float* reference[]{key.data()};
            engine.process(output,1,reference,1,2*latency,base);
            float* rest[]{bass.data()+2*latency};
            engine.process(rest,1,nullptr,0,2*latency,base);
            if (bass.back()!=.25f) throw std::runtime_error("Peak Duck held reduction after removing the sidechain bus");
        }
    }
    std::cout<<"PASS Peak Duck latency, block invariance and dry path without sidechain from 44.1 to 192 kHz\n";
    std::cout<<"PASS Peak Duck static gain, Range compensation, lookahead ramp, Hold and Release\n";

    // No audio-rate gain modulation: sustained 55 Hz bass under a 60 Hz key,
    // and a 45 Hz bass under a kick with a 3 kHz click, for every timing.
    const int rate=48000;
    const auto residual=[&](const std::vector<float>& samples,double frequency,int first,int count) {
        double s=0,c=0,total=0;
        for (int n=first;n<first+count;++n) {
            const double x=samples[size_t(n)], angle=2*pi*frequency*n/rate;
            s+=x*std::sin(angle);c+=x*std::cos(angle);total+=x*x;
        }
        const double fundamental=2*(s*s+c*c)/count;
        return std::sqrt(std::max(0.,total-fundamental)/fundamental);
    };
    double worstSteady=0, worstHit=0;
    for (const double attack : {0.,5.,10.}) for (const double hold : {0.,20.,100.}) for (const double release : {0.,60.,350.})
    for (const bool rms : {false,true}) {
        Settings settings=base;
        settings.duckPeakAttackMs=attack;settings.duckPeakHoldMs=hold;settings.duckPeakReleaseMs=release;
        settings.duckPeakRms=rms;settings.duckPeakMaxCutDb=bassdeamon::unlimitedPeakDuckCutDb;
        settings.duckPeakCeilingDb=0;
        Engine engine;
        engine.prepare(rate,bassdeamon::peakDuckLookaheadMs);
        std::vector<float> steady(static_cast<size_t>(rate)), key(steady.size()), hitBass(steady.size()), kick(steady.size());
        for (int n=0;n<rate;++n) {
            const double t=double(n)/rate;
            steady[size_t(n)]=float(bassdeamon::gain(-8)*std::sin(2*pi*55*t));
            key[size_t(n)]=float(bassdeamon::gain(-12)*std::sin(2*pi*60*t));
            hitBass[size_t(n)]=float(.5*std::sin(2*pi*45*t));
            const double tk=std::fmod(t,.5), phase=2*pi*(50*tk+70*.03*(1-std::exp(-tk/.03)));
            kick[size_t(n)]=float(.5*(std::exp(-tk/.12)*std::sin(phase)+.6*std::exp(-tk/.004)*std::sin(2*pi*3000*tk)));
        }
        for (int start=0;start<rate;start+=128) {
            float* output[]{steady.data()+start};
            const float* reference[]{key.data()+start};
            engine.process(output,1,reference,1,128,settings);
        }
        worstSteady=std::max(worstSteady,residual(steady,55,rate/2,rate/2));
        Engine second;
        second.prepare(rate,bassdeamon::peakDuckLookaheadMs);
        for (int start=0;start<rate;start+=128) {
            float* output[]{hitBass.data()+start};
            const float* reference[]{kick.data()+start};
            second.process(output,1,reference,1,128,settings);
        }
        // Harmonics of the bass over the 100 ms after the second kick. A
        // smooth cut only adds sidebands close to 45 Hz, not harmonics.
        const int first=rate/2+second.latencySamples(), count=rate/10;
        const auto component=[&](double frequency) {
            std::complex<double> sum{};
            for (int n=0;n<count;++n) {
                const double window=.5-.5*std::cos(2*pi*n/(count-1)), angle=-2*pi*frequency*n/rate;
                sum+=window*double(hitBass[size_t(first+n)])*std::complex<double>(std::cos(angle),std::sin(angle));
            }
            return std::norm(sum);
        };
        double harmonics=0;
        for (int h=2;h<=8;++h) harmonics+=component(45.*h);
        worstHit=std::max(worstHit,std::sqrt(harmonics/component(45)));
    }
    if (worstSteady>.01 || worstHit>.01)
        throw std::runtime_error("Peak Duck modulates the bass at audio rate");
    std::cout<<"PASS Peak Duck distortion over all timings: sustained key "<<100*worstSteady
             <<"%, kick hit "<<100*worstHit<<"%\n";
}

void calibrateWithWhiteNoise() {
    const auto require = [](bool ok, const char* error) {
        if (!ok) throw std::runtime_error(error);
    };
    for (int rate : {44100, 48000, 96000, 192000}) {
        auto noise = makeSignal("white", rate, 2 * rate).l;
        // Repeat the same period so the second one measures the settled response.
        std::copy_n(noise.begin(), rate, noise.begin() + rate);
        std::vector<float> kick(noise.size());
        for (size_t i = 0; i < kick.size(); ++i)
            kick[i] = float(.018 * std::sin(2 * pi * 55 * double(i) / rate));
        const auto process = [&](Settings settings, const std::vector<float>* key, int block) {
            Engine engine;
            engine.prepare(rate);
            auto wet = noise;
            for (size_t i = 0; i < wet.size(); i += size_t(block)) {
                float* bass[]{wet.data() + i};
                const float* sidechain[]{key ? key->data() + i : nullptr};
                engine.process(bass, 1, key ? sidechain : nullptr, key ? 1 : 0,
                               int(std::min(size_t(block), wet.size() - i)), settings, 120);
            }
            require(std::all_of(wet.begin(), wet.end(), [](float x) { return std::isfinite(x); }),
                    "Nonfinite output on white noise");
            return wet;
        };
        const auto response = [&](const std::vector<float>& wet, double hz) {
            return bassdeamon::db(std::abs(noiseBin(wet, rate, hz) / noiseBin(noise, rate, hz)));
        };
        Settings neutral;
        neutral.glue = neutral.phase = neutral.unmask = false;
        auto duck = neutral;
        duck.duck = true;
        duck.duckAmountDb = 24;
        duck.duckAttackMs = 0;
        const auto full = process(duck, &kick, 127);
        for (int i = rate; i < 2 * rate; ++i)
            require(std::abs(full[i] - noise[i] * bassdeamon::gain(-24)) < 1e-7,
                    "Full Band Duck is not a calibrated -24 dB on broadband input");
        auto quietNoise = noise;
        for (auto& x : quietNoise) x *= .015f; // -50.5 dBFS peak, below the Duck gate.
        require(process(duck, &quietNoise, 127) == noise, "Sub-gate noise triggered Duck");
        duck.duckMultiband = true;
        duck.duckLowHz = 110;
        const auto low = process(duck, &kick, 127);
        require(low == process(duck, &kick, 1024), "Low Band response depends on buffer length");
        require(process(duck, nullptr, 127) == noise, "Low Band changed audio with no sidechain");
        const auto subDb = response(low, 25);
        const auto bassDb = response(low, 55);
        const auto cutoffDb = response(low, 110);
        const auto trebleDb = response(low, 2200);
        require(subDb < -23.5 && bassDb < -20 && std::abs(cutoffDb + 12) < .15 && std::abs(trebleDb) < .03,
                "Low Band Duck frequency response is out of calibration");

        auto eq = neutral;
        eq.kickEqEnabled = true;
        eq.kickEqFrequency = 55;
        eq.kickEqCut = 4;
        const auto eqNoise = process(eq, nullptr, 127);
        const auto eqCentreDb = response(eqNoise, 55);
        require(std::abs(eqCentreDb + 4) < .1 && std::abs(response(eqNoise, 2200)) < .03,
                "Kick EQ response varies on broadband input");

        auto phase = neutral;
        phase.phase = true;
        phase.phaseAngle = 180;
        phase.phaseReference = 75;
        const auto rotated = process(phase, nullptr, 127);
        require(std::abs(response(rotated, 75)) < .15 && std::abs(response(rotated, 2200)) < .03,
                "Phase rotation changed broadband level after settling");

        auto chain = duck;
        chain.glue = chain.phase = chain.tube.enabled = chain.unmask = chain.kickEqEnabled = true;
        chain.kickEqFrequency = 55;
        chain.kickEqCut = 4;
        chain.phaseAngle = 90;
        chain.delayMs = .25;
        chain.unmaskDirect = true;
        chain.kickReferenceHz = 55;
        chain.tube.driveDb = 18;
        chain.tube.amount = 1;
        require(process(chain, &kick, 127) == process(chain, &kick, 1024),
                "Full processing chain changed with host buffer length on white noise");

        std::cout << "White noise " << rate << " Hz: Full Band " << response(full, 55)
                  << " dB; Low Band 25/55/110/2200 Hz " << subDb << '/' << bassDb << '/'
                  << cutoffDb << '/' << trebleDb << " dB; Kick EQ " << eqCentreDb << " dB\n";
    }
}
}

Signal render(const Signal& in,int sr,int block,const std::string& mode,bool variable=false) {
    Engine e;e.prepare(sr);Settings s;
    s.glue=s.phase=s.unmask=false;
    if(mode=="glue")s.glue=true;
    if(mode=="glue_zero"){s.glue=true;s.glueAmount=0;}
    if(mode=="unmask_zero"){s.unmask=true;s.unmaskAmount=0;}
    if(mode=="phase_neutral")s.phase=true;
    if(mode=="unmask"||mode=="no_kick")s.unmask=true;
    if(mode=="phase"){s.phase=true;s.delayMs=2.125;s.rotate=true;s.invert=true;}
    if(mode=="all"||mode=="stress"||mode=="active_to_off"){
        s.glue=s.phase=s.unmask=true;s.delayMs=1.25;s.rotate=true;
        if(mode=="stress")for(auto& g:s.agc)g.enabled=true;
    }
    if(mode=="delta") {s.unmask=true;s.delta=true;}
    Signal out=in;
    int index=0;
    while(index<static_cast<int>(in.l.size())) {
        int n=std::min(variable?1+(index*13+7)%511:block,static_cast<int>(in.l.size())-index);
        // Identical sample boundary is required for transition comparisons.
        if(mode=="active_to_off"&&index<sr)n=std::min(n,sr-index);
        if(mode=="active_to_off"&&index>=sr){s.glue=s.phase=s.unmask=s.delta=false;s.outputDb=0;for(auto& g:s.agc)g.enabled=false;}
        if(mode=="stress") {
            const bool on=(index/(sr/4))%2;
            s.unmaskWidth=on?1:0;s.unmaskFrequency=on?250:30;s.unmaskTrack=false;
            s.glueAmount=on?1:0;s.unmaskAmount=on?1:0;
            s.unmaskAttackMs=on?1:50;s.unmaskReleaseMs=on?30:500;
        }
        float* output[]{out.l.data()+index,out.r.data()+index};
        const float* side[]{in.k.data()+index};
        e.process(output,2,mode=="no_kick"?nullptr:side,mode=="no_kick"?0:1,n,s,120);
        index+=n;
    }
    return out;
}
bool equalBits(float a,float b){return std::memcmp(&a,&b,sizeof(a))==0;}
int main(int argc,char** argv) {
    try {
        calibrateWithWhiteNoise();
        verifyPeakDuck();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    const std::filesystem::path root=argc>1?argv[1]:"signal-results";std::filesystem::create_directories(root);
    std::ofstream csv(root/"signals.csv");csv<<"test,signal,sample_rate,buffer,samples,nonfinite,max_error,rms_error,bit_differences,peak,post_silence_peak\n";
    csv.precision(12);int failures=0,cases=0;
    const auto record=[&](const std::string& test,const std::string& name,int sr,int block,const Signal& ref,const Signal& out,bool identity){
        double max=0,sum=0,peak=0,tail=0;size_t nonfinite=0,bits=0;
        for(size_t n=0;n<out.l.size();++n)for(int c=0;c<2;++c) {
            const float x=c?ref.r[n]:ref.l[n],y=c?out.r[n]:out.l[n];
            nonfinite+=!std::isfinite(y);bits+=!equalBits(x,y);
            const double d=static_cast<double>(y)-x;max=std::max(max,std::abs(d));sum+=d*d;peak=std::max(peak,std::abs(static_cast<double>(y)));
            if(n>=static_cast<size_t>(3*sr))tail=std::max(tail,std::abs(static_cast<double>(y)));
        }
        csv<<test<<','<<name<<','<<sr<<','<<block<<','<<out.l.size()*2<<','<<nonfinite<<','<<max<<','<<std::sqrt(sum/(out.l.size()*2))<<','<<bits<<','<<peak<<','<<tail<<'\n';
        failures+=nonfinite!=0||(identity&&max!=0);++cases;
    };
    const std::vector<std::string> names{"impulses","sweep","multitone","white","lowpass_noise","bass_saw","kick_bass","quiet","subnormal","signed_zero","near_fullscale","dc","antiphase","independent"};
    for(int sr:{44100,48000,96000})for(const auto& name:names){
        const auto in=makeSignal(name,sr,sr/3);
        for(int block:{1,17,64,127,512,2048})record("modules_off",name,sr,block,in,render(in,sr,block,"off"),true);
    }
    for(int sr:{44100,48000,96000})for(const auto& name:names){
        auto in=makeSignal(name,sr,4*sr);
        // Intentional abrupt stop stresses filter tails; source discontinuity is not counted as a plugin click.
        for(size_t n=2*sr;n<in.l.size();++n)in.l[n]=in.r[n]=in.k[n]=0;
        for(const std::string mode:{"glue","unmask","phase","all","stress","no_kick","active_to_off","glue_zero","unmask_zero","phase_neutral"}){
            const auto out=render(in,sr,127,mode);
            record(mode,name,sr,127,in,out,mode=="no_kick"||mode=="glue_zero"||mode=="unmask_zero"||mode=="phase_neutral");
            if(sr==48000&&(name=="multitone"||name=="sweep"||name=="quiet"||name=="antiphase"||name=="white")){
                std::ofstream f(root/(name+"_"+mode+".f32"),std::ios::binary);
                for(size_t n=0;n<out.l.size();++n){float row[]{in.l[n],in.r[n],out.l[n],out.r[n],in.k[n]};f.write(reinterpret_cast<char*>(row),sizeof(row));}
            }
        }
        const auto fixed=render(in,sr,64,"all");const auto varied=render(in,sr,64,"all",true);
        record("block_invariance",name,sr,0,fixed,varied,true);
    }
    for(int sr:{44100,48000,96000}){
        auto in=makeSignal("independent",sr,sr*2);std::fill(in.r.begin(),in.r.end(),0);
        auto out=render(in,sr,127,"all");
        double right=0;for(float x:out.r)right=std::max(right,std::abs(static_cast<double>(x)));
        failures+=right!=0;std::cout<<"silent_right_peak "<<sr<<' '<<right<<'\n';
        in=makeSignal("white",sr,sr*2);std::fill(in.l.begin(),in.l.end(),0);std::fill(in.r.begin(),in.r.end(),0);
        out=render(in,sr,127,"delta");record("sidechain_only_delta","silence",sr,127,in,out,true);
    }
    std::cout<<"cases "<<cases<<" failures "<<failures<<'\n';
    return failures?1:0;
}
