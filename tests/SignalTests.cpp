#include "Dsp.h"
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>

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

void verifyPeakDuck() {
    constexpr double ceilingDb=-6;
    const double ceiling=bassdeamon::gain(ceilingDb);
    Settings settings;
    settings.glue=settings.unmask=false;
    settings.duck=settings.duckPeak=true;
    const auto newDefaults=settings;
    if (settings.duckPeakAttackMs!=3 || settings.duckPeakReleaseMs!=25 ||
        settings.duckPeakHoldMs!=12 || settings.duckPeakMaxCutDb!=4 || settings.duckPeakCeilingDb!=-3)
        throw std::runtime_error("Incorrect default Peak Duck settings");
    settings.duckPeakCeilingDb=ceilingDb;
    settings.duckPeakAttackMs=settings.duckPeakReleaseMs=settings.duckPeakHoldMs=0;
    settings.duckPeakMaxCutDb=bassdeamon::unlimitedPeakDuckCutDb;
    // The classic Duck controls are independent of the peak limit.
    settings.duckAmountDb=0;
    settings.duckMultiband=true;

    for (const int rate : {44100,48000,96000,192000}) {
        const auto process = [&](Signal bass,const auto* keyLeft,const auto* keyRight,int channels,int block) {
            Engine engine;
            engine.prepare(rate);
            for (size_t start=0;start<bass.l.size();start+=size_t(block)) {
                float* output[]{bass.l.data()+start,bass.r.data()+start};
                const float* key[]{keyLeft?keyLeft->data()+start:nullptr,keyRight?keyRight->data()+start:nullptr};
                engine.process(output,channels,keyLeft?key:nullptr,keyLeft?(keyRight?2:1):0,
                    int(std::min(size_t(block),bass.l.size()-start)),settings,120);
            }
            return bass;
        };
        for (const std::string name : {"bass_saw","multitone","white","independent"}) {
            auto bass=makeSignal(name,rate,4096);
            auto keys=makeSignal("kick_bass",rate,4096);
            for (auto& x : bass.l) x*=.55f;
            for (auto& x : bass.r) x*=.8f;
            std::vector<float> rightKey(keys.k.size());
            for (size_t i=0;i<rightKey.size();++i) rightKey[i]=-keys.k[i]*.65f;
            const auto mono=process(bass,&keys.k,&rightKey,1,127);
            const auto stereo=process(bass,&keys.k,&rightKey,2,127);
            const auto partitioned=process(bass,&keys.k,&rightKey,2,19);
            const auto dry=process(bass,static_cast<const std::vector<float>*>(nullptr),&rightKey,2,63);
            if (stereo.l!=partitioned.l || stereo.r!=partitioned.r || dry.l!=bass.l || dry.r!=bass.r)
                throw std::runtime_error("Peak Duck depends on host block size or changes the bass without a sidechain");

            for (size_t i=0;i<bass.l.size();++i) {
                const double bassLeft=std::abs(bass.l[i]),bassRight=std::abs(bass.r[i]);
                const double leftKey=std::abs(keys.k[i]),right=std::abs(rightKey[i]);
                const double allowedLeft=std::max(ceiling,bassLeft),allowedRight=std::max(ceiling,bassRight);
                const double leftRoom=std::max(0.,allowedLeft-leftKey);
                const double rightRoom=std::max(0.,allowedRight-right);
                const double leftGain=bassLeft>leftRoom?leftRoom/bassLeft:1.;
                const double rightGain=bassRight>rightRoom?rightRoom/bassRight:1.;
                const double wanted=std::min(leftGain,rightGain);
                const double expectedMono=std::copysign(std::min(bassLeft,
                    std::max(0.,allowedLeft-std::max(leftKey,right))),bass.l[i]);
                if (std::abs(stereo.l[i]-wanted*bass.l[i])>1e-7 ||
                    std::abs(stereo.r[i]-wanted*bass.r[i])>1e-7 ||
                    std::abs(mono.l[i]-expectedMono)>1e-7)
                    throw std::runtime_error("Peak Duck did not reserve the expected sample headroom");
            }
        }
        const int hitSamples=rate*20/1000;
        const int totalSamples=rate*100/1000;
        Signal step{std::vector<float>(totalSamples,.25f),
                    std::vector<float>(totalSamples,-.125f),std::vector<float>(totalSamples)};
        std::fill_n(step.k.begin(),hitSamples,.75f);
        for (const auto& [attackMs,releaseMs] : std::array<std::pair<double,double>,4>{{{0,5},{4,0},{0,16},{4,16}}}) {
            settings.duckPeakAttackMs=attackMs;
            settings.duckPeakReleaseMs=releaseMs;
            const auto wet=process(step,&step.k,&step.k,2,31);
            const auto partitioned=process(step,&step.k,&step.k,2,511);
            if (wet.l!=partitioned.l || wet.r!=partitioned.r)
                throw std::runtime_error("Timed Peak Duck depends on host block size");
            const double lastHitGain=attackMs>0 ? std::exp(-hitSamples/(.001*attackMs*rate)) : 0.;
            for (int i=0;i<totalSamples;++i) {
                const double expected=i<hitSamples
                    ? (attackMs>0 ? std::exp(-(i+1)/(.001*attackMs*rate)) : 0.)
                    : (releaseMs>0 ? 1.+(lastHitGain-1.)*std::exp(-(i-hitSamples+1)/(.001*releaseMs*rate)) : 1.);
                if (std::abs(wet.l[i]-.25*expected)>3e-8 || std::abs(wet.r[i]+.125*expected)>3e-8)
                    throw std::runtime_error("Peak Duck attack or release has the wrong sample timing");
            }
        }
        settings.duckPeakAttackMs=0;
        Engine engine;
        engine.prepare(rate);
        float bass=.25f, kick=.75f;
        float* output[]{&bass};
        const float* key[]{&kick};
        engine.process(output,1,key,1,1,settings);
        if (bass!=0) throw std::runtime_error("Peak Duck attack still ramps when set to zero");
        bass=.25f;
        engine.process(output,1,nullptr,0,1,settings);
        if (bass!=.25f) throw std::runtime_error("Peak Duck held reduction after removing the sidechain bus");
        settings.duckPeakReleaseMs=0;

        const auto old=settings;
        settings=newDefaults;
        settings.duckPeakAttackMs=0;
        const auto held=process(step,&step.k,&step.k,2,31);
        const auto heldPartitioned=process(step,&step.k,&step.k,2,511);
        if (held.l!=heldPartitioned.l || held.r!=heldPartitioned.r)
            throw std::runtime_error("Peak Duck Hold depends on host block size");
        const int holdSamples=int(std::round(settings.duckPeakHoldMs*.001*rate));
        const double cutFloor=bassdeamon::gain(-settings.duckPeakMaxCutDb);
        for (int i=0;i<totalSamples;++i) {
            const double recovered=i<hitSamples+holdSamples ? cutFloor
                : 1.+(cutFloor-1.)*std::exp(-(i-hitSamples-holdSamples+1)/(.001*settings.duckPeakReleaseMs*rate));
            if (std::abs(held.l[i]-.25*recovered)>3e-8 || std::abs(held.r[i]+.125*recovered)>3e-8)
                throw std::runtime_error("Peak Duck Hold, Max Cut or linked release differed from the expected envelope");
        }
        if (rate==44100) {
            Signal steady;
            steady.l.resize(2*rate);steady.r.resize(2*rate);steady.k.resize(2*rate);
            for (int n=0;n<2*rate;++n) {
                steady.l[n]=steady.r[n]=float(bassdeamon::gain(-8)*std::sin(2*pi*55*n/rate));
                steady.k[n]=float(bassdeamon::gain(-4)*std::sin(2*pi*60*n/rate));
            }
            settings=old;settings.duckPeakReleaseMs=5;
            const auto prior=process(steady,&steady.k,&steady.k,2,127);
            settings=newDefaults;
            const auto current=process(steady,&steady.k,&steady.k,2,127);
            const auto residual=[&](const auto& samples) {
                double s=0,c=0,total=0;
                for (int n=rate;n<2*rate;++n) {
                    const double x=samples[n], angle=2*pi*55*n/rate;
                    s+=x*std::sin(angle);c+=x*std::cos(angle);total+=x*x;
                }
                const double fundamental=2*(s*s+c*c)/rate;
                return std::sqrt(std::max(0.,total-fundamental)/fundamental);
            };
            const auto oldResidue=residual(prior.l), currentResidue=residual(current.l);
            if (oldResidue<.5 || currentResidue>.02)
                throw std::runtime_error("Peak Duck settings did not suppress the sustained-key intermodulation");
            std::cout<<"PASS Peak Duck sustained 55 / 60 Hz residual: "
                     <<100*oldResidue<<"% -> "<<100*currentResidue<<"%\n";
        }
        settings=old;
    }
    std::cout<<"PASS Peak Duck Hold and Max Cut timing from 44.1 to 192 kHz\n";
    std::cout<<"PASS Peak Duck broadband and tonal headroom, mono/stereo linking and block invariance\n";
    std::cout<<"PASS Peak Duck Attack and Release timing from 44.1 to 192 kHz, immediate bypass without sidechain\n";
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
