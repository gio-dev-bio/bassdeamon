#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <optional>

namespace {
constexpr std::array<const char*, 81> ids{
    "glue.on", "glue.amount", "glue.lock", "phase.on", "phase.invert", "phase.delay",
    "phase.rotate", "phase.frequency", "unmask.on", "unmask.amount", "unmask.delta",
    "glue.agc", "glue.agcLock", "phase.agc", "phase.agcLock", "unmask.agc", "unmask.agcLock",
    "output.trim", "global.on", "unmask.track", "unmask.hold", "unmask.frequency",
    "unmask.width", "unmask.attack", "unmask.release", "unmask.maxCut",
    "tube.on","tube.drive","tube.amount","tube.source","tube.colour","tube.agc","tube.agcLock","tube.audition",
    "glue.timing","glue.attackMs","glue.releaseMs","glue.attackNote","glue.releaseNote",
    "unmask.timing","unmask.attackNote","unmask.releaseNote","view.range","view.hold",
    "view.spectrum","view.minHz","view.maxHz","unmask.attenuation","unmask.controlDb","unmask.stereoMode","unmask.focusMinHz","unmask.focusMaxHz","kickEq.on","kickEq.frequency","kickEq.cut","subMono.on","subMono.hz","duck.on","duck.amount","duck.attack","duck.release","duck.timing","duck.releaseNote","tube.oversampling","duck.multiband","duck.body","duck.punch","duck.click","phase.angle","duck.lowHz","balance.trim","balance.lowHz","balance.splitHz","balance.highHz","unmask.kickReferenceHz",
    "duck.peak","duck.peakCeiling","duck.peakAttack","duck.peakRelease","unmask.bands","duck.peakHold"};
}

BassDeamonProcessor::BassDeamonProcessor()
    : AudioProcessor(BusesProperties().withInput("Bass", juce::AudioChannelSet::stereo(), true)
         .withInput("Kick reference", juce::AudioChannelSet::stereo(), false)
         .withOutput("Bass output", juce::AudioChannelSet::stereo(), true)),
      parameters(*this, &undoManager, "BassDeamonState", layout()) {
    static_assert(parameterCount==ids.size());
    for (size_t i = 0; i < ids.size(); ++i) raw[i] = parameters.getRawParameterValue(ids[i]);
    const bassdeamon::Engine::RuntimeState initial{-24, 2, 20, 180, 0, 0, 0, 75,0};
    for (size_t i = 0; i < initial.size(); ++i) runtimeSnapshot[i].store(static_cast<float>(initial[i]));
    for (auto& v : spectrumBass) v.store(-120);
    for (auto& v : spectrumKick) v.store(-120);
    parameters.copyState();undoManager.clearUndoHistory();
    powerParameterIndex=parameters.getParameter("global.on")->getParameterIndex();
    constexpr std::array visualIds{"view.range","view.spectrum","view.minHz","view.maxHz"};
    for (size_t i=0;i<visualIds.size();++i)
        phaseCheckVisualParameters[i]=parameters.getParameter(visualIds[i])->getParameterIndex();
    for(auto* parameter:getParameters())parameter->addListener(this);
    startTimerHz(30);
}
BassDeamonProcessor::~BassDeamonProcessor() { stopTimer();for(auto* parameter:getParameters())parameter->removeListener(this); }

juce::AudioProcessorValueTreeState::ParameterLayout BassDeamonProcessor::layout() {
    juce::AudioProcessorValueTreeState::ParameterLayout p;
    const auto boolean = [&](const char* id, const char* name, bool initial) {
        p.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{id, 1}, name, initial));
    };
    const auto continuous = [&](const char* id, const char* name, float lo, float hi, float initial, float step=.001f) {
        auto attributes=juce::AudioParameterFloatAttributes();
        // Frequencies read with one decimal in the editor fields and the host.
        if (juce::String(name).endsWith("(Hz)"))
            attributes=attributes.withStringFromValueFunction([](float value,int){return juce::String(value,1);});
        p.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{id, 1}, name,
              juce::NormalisableRange<float>(lo, hi, step), initial, attributes));
    };
    boolean("glue.on", "GLUE active", true);
    continuous("glue.amount", "GLUE amount", 0, 1, 0.35f);
    boolean("glue.lock", "GLUE freeze adaptation", false);
    boolean("phase.on", "PHASE active", false);
    boolean("phase.invert", "PHASE invert polarity", false);
    continuous("phase.delay", "PHASE delay (ms)", 0, 5, 0);
    boolean("phase.rotate", "PHASE all-pass active", false);
    continuous("phase.frequency", "PHASE all-pass corner (Hz)", 20, 500, 90);
    boolean("unmask.on", "UNMASK active", true);
    continuous("unmask.amount", "UNMASK amount", 0, 1, 0.4f);
    boolean("unmask.delta", "UNMASK audition delta", false);
    for (const auto* module : {"glue", "phase", "unmask"}) {
        const juce::String prefix(module);
        p.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{prefix + ".agc", 1}, prefix + " auto gain", prefix == "unmask"));
        p.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{prefix + ".agcLock", 1}, prefix + " lock auto gain", false));
    }
    continuous("output.trim", "Output trim (dB)", -24, 12, 0);
    boolean("global.on", "Processing active", true);
    boolean("unmask.track", "UNMASK auto focus", true);
    boolean("unmask.hold", "UNMASK hold focus", false);
    continuous("unmask.frequency", "UNMASK manual focus (Hz)", 30, 250, 75);
    continuous("unmask.width", "UNMASK width", 0, 1, 0.55f);
    continuous("unmask.attack", "UNMASK attack (ms)", 0, 50, 8);
    continuous("unmask.release", "UNMASK release (ms)", 30, 500, 120);
    p.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"unmask.maxCut", 1},
        "UNMASK cut ceiling", juce::StringArray{"3 dB", "6 dB", "9 dB", "12 dB"}, 2));
    boolean("tube.on","Soft Tube active",false);
    continuous("tube.drive","Soft Tube drive (dB)",0,18,6);
    continuous("tube.amount","Soft Tube amount",0,1,.35f);
    continuous("tube.source","Soft Tube source low-pass (Hz)",60,500,180);
    continuous("tube.colour","Soft Tube colour",0,1,.45f);
    boolean("tube.agc","Soft Tube auto gain",false);
    boolean("tube.agcLock","Soft Tube gain lock",false);
    boolean("tube.audition","Soft Tube audition added branch",false);
    const juce::StringArray notes{"1/64","1/32","1/16","1/8","1/4","1/2","1/1","1/8 T","1/8 D"};
    const auto choice=[&](const char* id,const char* name,const juce::StringArray& values,int initial){
        p.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{id,1},name,values,initial));
    };
    choice("glue.timing","GLUE timing",{"AUTO","MS","SYNC"},0);
    continuous("glue.attackMs","GLUE manual attack (ms)",.1f,500,20);
    continuous("glue.releaseMs","GLUE manual release (ms)",1,4000,180);
    choice("glue.attackNote","GLUE attack note",notes,0);choice("glue.releaseNote","GLUE release note",notes,2);
    choice("unmask.timing","UNMASK timing",{"MS","SYNC"},0);
    choice("unmask.attackNote","UNMASK attack note",notes,0);choice("unmask.releaseNote","UNMASK release note",notes,2);
    choice("view.range","Spectrum range",{"0-1000 Hz","0-2500 Hz","0-5000 Hz"},0);
    boolean("view.hold","Scope hold",false);
    choice("view.spectrum","Spectrum signal",{"PRE","POST"},1);
    continuous("view.minHz","Spectrum from (Hz)",0,19980,0);
    continuous("view.maxHz","Spectrum to (Hz)",20,20000,1000);
    continuous("unmask.attenuation","UNMASK attenuation (dB)",0,24,6);
    boolean("unmask.controlDb","UNMASK control in dB",true);
    choice("unmask.stereoMode","UNMASK stereo mode",{"Stereo","Mid","Side"},0);
    continuous("unmask.focusMinHz","Auto Focus minimum (Hz)",30,250,30);
    continuous("unmask.focusMaxHz","Auto Focus maximum (Hz)",30,250,250);
    boolean("kickEq.on","Kick EQ enabled",false);
    continuous("kickEq.frequency","Kick EQ frequency (Hz)",0,130,0);
    continuous("kickEq.cut","Kick EQ cut (dB)",0,4,1.5f);
    boolean("subMono.on", "Sub Mono active", false);
    continuous("subMono.hz", "Sub Mono frequency (Hz)", 40, 250, 120);
    boolean("duck.on", "Duck active", false);
    continuous("duck.amount", "Duck amount (dB)", 0, bassdeamon::maxDuckDepthDb, 3);
    continuous("duck.attack", "Duck attack (ms)", 0, 20, 1.5f);
    continuous("duck.release", "Duck release (ms)", 20, 350, 65);
    choice("duck.timing","Duck release timing",{"MS","SYNC"},0);
    choice("duck.releaseNote","Duck release note",notes,2);
    choice("tube.oversampling","Saturation oversampling",{"2X","4X"},1);
    boolean("duck.multiband","Duck Low-Band",false);
    continuous("duck.body","Duck Body amount",0,1,1);
    continuous("duck.punch","Duck Punch amount",0,1,.65f);
    continuous("duck.click","Duck Click amount",0,1,.35f);
    continuous("phase.angle","Phase angle (degrees)",-180,180,0);
    continuous("duck.lowHz","Duck Low-Band cutoff (Hz)",0,250,110);
    continuous("unmask.kickReferenceHz","Auto Focus kick reference (Hz)",0,130,0);
    p.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"balance.trim",1}, "Balance trim (dB)",
        juce::NormalisableRange<float>(-12,12,1.f/1024.f), 0));
    continuous("balance.lowHz","Balance low edge (Hz)",20,100,30);
    continuous("balance.splitHz","Balance split (Hz)",40,150,70);
    continuous("balance.highHz","Balance high edge (Hz)",80,300,150);
    boolean("duck.peak", "Peak Duck", true);
    continuous("duck.peakCeiling", "Peak Duck threshold (dB below kick peak)", float(bassdeamon::minimumPeakDuckThresholdDb),
               float(bassdeamon::maximumPeakDuckThresholdDb),
               float(bassdeamon::defaultPeakDuckCeilingDb));
    continuous("duck.peakAttack", "Peak Duck attack/lookahead (ms)", 0, float(bassdeamon::peakDuckLookaheadMs),
               float(bassdeamon::defaultPeakDuckAttackMs), .01f);
    continuous("duck.peakRelease", "Peak Duck release (ms)", 0, 350, float(bassdeamon::defaultPeakDuckReleaseMs), .01f);
    choice("unmask.bands", "UNMASK simultaneous bands", {"1","2","3","4"}, 1);
    continuous("duck.peakHold", "Peak Duck hold (ms)", 0, 100, float(bassdeamon::defaultPeakDuckHoldMs), .01f);
    return p;
}

void BassDeamonProcessor::prepareToPlay(double sr, int maximumBlock) {
    // Keep the processor's transport clock consistent even when a test or
    // standalone host calls prepare directly (JUCE's initial rate is zero).
    setRateAndBufferSizeDetails(sr,maximumBlock);
    cpuLoad.reset(sr,std::max(1,maximumBlock));
    cancelAutoMix();
    engine.prepare(sr, bassdeamon::peakDuckLookaheadMs); setLatencySamples(engine.latencySamples());
    duckReduction.store(0);
    duckMeterPeak.store(0);
    invalidatePhaseCheck();
    kickEqGeneration.fetch_add(1);
    kickEqStatus.store(0);
    bassdeamon::Engine::RuntimeState r{};
    const bool restoring = restoreRequested.load();
    for (size_t i = 0; i < r.size(); ++i) r[i] = restoring ? restoredRuntime[i].load() : runtimeSnapshot[i].load();
    engine.restoreRuntime(r);
    hostBypassed.store(false,std::memory_order_release);
    wasLearning = wasPlaying = wasBypassed = false; lastTimeSeconds = -1; lastBlockSamples = 0;
    lastSamplePosition.reset();analysisInterrupted=true;
    learnStatus.store(0); phaseLearnResult.store(0);
}
bool BassDeamonProcessor::isBusesLayoutSupported(const BusesLayout& b) const {
    const auto main = b.getMainInputChannelSet();
    if (main != juce::AudioChannelSet::mono() && main != juce::AudioChannelSet::stereo()) return false;
    if (b.getMainOutputChannelSet() != main) return false;
    const auto side = b.getChannelSet(true, 1);
    return side.isDisabled() || side == juce::AudioChannelSet::mono() || side == juce::AudioChannelSet::stereo();
}
bassdeamon::Settings BassDeamonProcessor::readSettings(bool proposal) const noexcept {
    const auto value = [&](size_t i) { return proposal ? autoParameters[i].load(std::memory_order_relaxed) : raw[i]->load(std::memory_order_relaxed); };
    bassdeamon::Settings s;
    s.glue = value(0) > 0.5f; s.glueAmount = value(1); s.glueLocked = value(2) > 0.5f;
    s.phase = value(3) > 0.5f; s.invert = value(4) > 0.5f; s.delayMs = value(5);
    s.rotate = value(6) > 0.5f; s.rotationHz = value(7);
    s.phaseAngle=std::round(static_cast<double>(value(68))*1000.0)/1000.0;
    s.phaseReference=phaseProcessingReferenceHz.load(std::memory_order_relaxed); s.kickReferenceHz=value(74);
    s.unmask = value(8) > 0.5f; s.unmaskAmount = value(9); s.delta = value(10) > 0.5f;
    for (size_t i = 0; i < 3; ++i) s.agc[i] = {value(11+2*i) > 0.5f, value(12+2*i) > 0.5f};
    // Canonicalise the declared 0.001 dB grid in double: JUCE's normalised
    // float roundtrip can otherwise turn nominal 0 dB into a tiny boost.
    s.outputDb = std::round(static_cast<double>(value(17)) * 1000.0) / 1000.0;
    s.unmaskTrack = value(19) > 0.5f; s.unmaskHold = value(20) > 0.5f;
    s.unmaskFrequency = value(21); s.unmaskWidth = value(22);
    s.unmaskAttackMs = value(23); s.unmaskReleaseMs = value(24);
    s.unmaskMaxCutDb = 3 * (1 + std::clamp(static_cast<int>(value(25)), 0, 3));
    s.unmaskAttenuationDb=value(47);s.unmaskDirect=true;
    s.unmaskBandLimit=1+int(value(79));
    s.unmaskStereoMode = static_cast<bassdeamon::UnmaskStereoMode>(std::clamp(int(value(49)),0,2));
    s.unmaskFocusMinHz = value(50);
    s.unmaskFocusMaxHz = value(51);
    s.kickEqEnabled = value(52) > .5f;
    s.kickEqFrequency = value(53);
    s.kickEqCut = value(54);
    s.subMono = value(55) > .5f; s.subMonoHz = value(56);
    s.duck = value(57) > .5f; s.duckAmountDb = value(58);
    s.duckAttackMs = value(59); s.duckReleaseMs = value(60);
    s.duckSync=value(61)>.5f; s.duckReleaseNote=int(value(62));
    s.balanceTrimDb=value(70); s.duckMultiband=value(64)>.5f; s.duckLowHz=value(69); s.duckBands={value(65),value(66),value(67)};
    s.auditionDry = compareDry.load(std::memory_order_relaxed);
    s.matchEnabled = compareMatch.load(std::memory_order_relaxed);
    s.active=value(18)>.5f;
    s.duckPeak=value(75)>.5f; s.duckPeakCeilingDb=value(76);
    s.duckPeakAttackMs=value(77); s.duckPeakReleaseMs=value(78);
    s.duckPeakHoldMs=value(80);
    s.tube.enabled=value(26)>.5f;s.tube.driveDb=value(27);s.tube.amount=value(28);
    s.tube.sourceHz=value(29);s.tube.colour=value(30);s.tube.autoGain=value(31)>.5f;
    s.tube.gainLock=value(32)>.5f;s.tube.audition=value(33)>.5f; s.tube.oversampling=value(63)>.5f?4:2;
    s.glueTiming=int(value(34));s.glueAttackMs=value(35);s.glueReleaseMs=value(36);
    s.glueAttackNote=int(value(37));s.glueReleaseNote=int(value(38));s.unmaskSync=value(39)>.5f;
    s.unmaskAttackNote=int(value(40));s.unmaskReleaseNote=int(value(41));
    return s;
}
void BassDeamonProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) {
    std::optional<juce::AudioProcessLoadMeasurer::ScopedTimer> cpuTimer;
    if(buffer.getNumSamples()>0)cpuTimer.emplace(cpuLoad,buffer.getNumSamples());
    juce::ScopedNoDenormals noDenormals;
    midi.clear();
    auto bass = getBusBuffer(buffer, false, 0);
    auto side = getBusBuffer(buffer, true, 1);
    if (restoreRequested.exchange(false)) {
        bassdeamon::Engine::RuntimeState restored{};
        for (size_t i = 0; i < restored.size(); ++i) restored[i] = restoredRuntime[i].load();
        engine.restoreRuntime(restored);
        // A/B compares two settings on running audio: clearing the filters,
        // delay lines and the Duck gate there would be an audible click.
        if (restoreKeepsAudio.exchange(false)) engine.cancelLearn();
        else engine.clearHistory();
        wasLearning = false;
        analysisInterrupted=true;
        phaseLearnResult.store(0); learnStatus.store(0);
    }
    double bpm = 0,ppq=-1, beatsPerBar=4;
    bool transportAllowsLearn = true;
    if (auto* playhead = getPlayHead()) {
        if (const auto position = playhead->getPosition()) {
            if (const auto hostTempo = position->getBpm()) bpm = *hostTempo;
            if (const auto signature = position->getTimeSignature())
                if (signature->numerator > 0 && signature->denominator > 0)
                    beatsPerBar = 4. * signature->numerator / signature->denominator;
            const bool playing = position->getIsPlaying();
            transportAllowsLearn = playing;
            if(playing)if(const auto q=position->getPpqPosition())ppq=*q;
            const auto samplePosition = position->getTimeInSamples();
            const auto seconds = position->getTimeInSeconds();
            const double sampleRate = getSampleRate();
            const bool haveSampleClock = samplePosition && lastSamplePosition;
            const double jump = haveSampleClock
                ? (double(*samplePosition) - double(*lastSamplePosition) - lastBlockSamples) / sampleRate
                : seconds && lastTimeSeconds >= 0 ? *seconds - lastTimeSeconds - lastBlockSamples/sampleRate : 0;
            bool seek = playing && wasPlaying && std::abs(jump) > (haveSampleClock ? 1./sampleRate : .1);
            // A declared transport loop is contiguous playback for the DSP
            // and FFT. An unrelated jump still starts a fresh measurement.
            if (seek && jump<0 && position->getIsLooping() && bpm>=20 && bpm<=400) {
                if (const auto loop=position->getLoopPoints()) {
                    const double duration=(loop->ppqEnd-loop->ppqStart)*60/bpm;
                    const double tolerance=haveSampleClock ? 2./sampleRate : .002;
                    if (duration>0 && std::abs(jump+duration)<=tolerance) seek=false;
                }
            }
            if (samplePosition) lastSamplePosition = *samplePosition;
            else lastSamplePosition.reset();
            lastTimeSeconds = seconds ? *seconds : -1;
            if (seek || (wasPlaying && !playing)) {
                const bool keepLearn=engine.learning();
                engine.clearHistory(keepLearn);
                analysisInterrupted=true;
                invalidatePhaseCheck();
                if(!keepLearn)wasLearning=false;
            }
            wasPlaying = playing;
        }
    }
    tempo.store(float(std::isfinite(bpm)&&bpm>=20&&bpm<=400?bpm:120));
    tempoFromHost.store(std::isfinite(bpm)&&bpm>=20&&bpm<=400);
    lastBlockSamples = buffer.getNumSamples();
    if (wasBypassed) { engine.clearHistory(); wasLearning = false; learnStatus.store(0); wasBypassed = false; }
    const auto visualRevision=phaseCheckRevision();
    auto settings=readSettings();
    settings.pausePhaseLearn = !transportAllowsLearn;
    if (!settings.active || (wasLearning && activePhaseLearn!=phaseLearnGeneration.load())) {
        engine.cancelLearn();
        wasLearning=false;
    }
    if (!settings.active) {
        learnStatus.store(0);
        phaseLearnResult.store(0);
    }
    const float* kick[2]{nullptr, nullptr};
    const int sideChannels = side.getNumChannels();
    const auto phaseRequest=autoAudition.load()==0 && transportAllowsLearn ? phaseLearnRequest.exchange(0) : 0;
    if (phaseRequest!=0 && phaseRequest==phaseLearnGeneration.load() && settings.active) {
        phaseLearnResult.store(0);
        if (sideChannels > 0) {
            activePhaseLearn=phaseRequest;
            engine.startLearn(); wasLearning = true; learnStatus.store(1);
        } else {
            learnStatus.store(6);
        }
    }
    for (int c = 0; c < sideChannels; ++c) kick[c] = side.getReadPointer(c);
    auto captureState = kickEqCaptureState.load(std::memory_order_acquire);
    const auto generation = kickEqGeneration.load(std::memory_order_relaxed);
    if (captureState == CaptureState::recording &&
        (!settings.active || generation != captureGeneration)) {
        captureState = CaptureState::idle;
        kickEqCaptureState.store(captureState, std::memory_order_release);
        kickEqStatus.store(0);
    }
    if (transportAllowsLearn && captureState != CaptureState::ready && kickEqLearnRequested.exchange(false)) {
        if (settings.active && sideChannels > 0) {
            kickEqCapture.start(getSampleRate());
            captureStartFrequency = float(settings.kickEqFrequency);
            captureGeneration = generation;
            captureState = CaptureState::recording;
            kickEqCaptureState.store(captureState, std::memory_order_release);
            kickEqStatus.store(1);
        } else {
            kickEqStatus.store(4);
        }
    }
    if (transportAllowsLearn && captureState == CaptureState::recording) {
        const bool ready = kickEqCapture.push(kick, sideChannels, bass.getNumSamples());
        kickEqProgress.store(kickEqCapture.progress(), std::memory_order_relaxed);
        if (ready) kickEqCaptureState.store(CaptureState::ready, std::memory_order_release);
    }
    captureAutoMix(bass, side, transportAllowsLearn, bpm, beatsPerBar, settings);
    settings = auditionSettings(settings);
    if(balancePreviewActive.load()) {
        settings.balanceTrimDb=balancePreviewDb.load();settings.matchEnabled=false;settings.auditionDry=false;
        settings.delta=false;settings.tube.audition=false;
    }
    const bool collectVisuals=settings.active && analysisQueue.enabled.load(std::memory_order_relaxed);
    float peakDuckReduction=0;
    if(!collectVisuals){
        analysisInterrupted=true;
        engine.process(bass.getArrayOfWritePointers(),bass.getNumChannels(),
                       sideChannels>0?kick:nullptr,sideChannels,bass.getNumSamples(),settings,bpm);
        if (settings.active && bass.getNumSamples()>0)
            peakDuckReduction=float(engine.getMeters().duckPeakReductionDb);
    }else{
        if (analysisInterrupted && bass.getNumSamples()>0) {
            analysisQueue.markDiscontinuity();
            analysisInterrupted=false;
        }
        // Fixed stack workspace handles host blocks larger than the prepare hint.
        constexpr int chunkSize=256;std::array<std::array<float,chunkSize>,2> before{},uncut{};
        const int channels=bass.getNumChannels();
        std::array<bassdeamon::PhaseTap,chunkSize> phaseTap{};
        const bool phaseScope=phaseScopeEnabled.load(std::memory_order_relaxed) && settings.active && settings.phase && sideChannels>0;
        const bool normalOutput = !settings.auditionDry && !(settings.unmask && settings.delta)
            && !(settings.tube.enabled && settings.tube.audition);
        bassdeamon::UnmaskResponse unmaskPeak;
        for(int offset=0;offset<bass.getNumSamples();offset+=chunkSize){
            const int count=std::min(chunkSize,bass.getNumSamples()-offset);
            float* output[2]{};const float* reference[2]{};
            for(int c=0;c<channels;++c){output[c]=bass.getWritePointer(c)+offset;std::copy_n(output[c],count,before[size_t(c)].begin());}
            for(int c=0;c<sideChannels;++c)reference[c]=kick[c]+offset;
            float* uncutOutput[2]{uncut[0].data(),uncut[1].data()};
            const bool wetAtStart = normalOutput && engine.hasWetOutput();
            engine.process(output,channels,sideChannels>0?reference:nullptr,sideChannels,count,settings,bpm,
                           phaseScope?phaseTap.data():nullptr,normalOutput?&unmaskPeak:nullptr,uncutOutput);
            peakDuckReduction=std::max(peakDuckReduction,float(engine.getMeters().duckPeakReductionDb));
            const bool wetOutput = wetAtStart && engine.hasWetOutput();
            // PRE and kick are read after the lookahead delay, aligned with POST.
            const bool delayed=engine.latencySamples()>0;
            for(int n=0;n<count;++n){bassdeamon::AnalysisFrame frame;
                for(int c=0;c<2;++c){const int source=std::min(c,channels-1);
                    frame.pre[size_t(c)]=delayed?engine.delayedDry(source)[n]:before[size_t(source)][size_t(n)];
                    frame.post[size_t(c)]=output[source][n];
                    frame.uncut[size_t(c)]=uncut[size_t(source)][size_t(n)];
                    if(sideChannels>0){const int key=std::min(c,sideChannels-1);
                        frame.kick[size_t(c)]=delayed?engine.delayedKick(key)[n]:reference[key][n];}}
                frame.phaseValid=phaseScope;
                frame.phaseRevision=visualRevision;
                frame.wetOutput=wetOutput;
                if (phaseScope) frame.phase={phaseTap[n].before,phaseTap[n].after};
                frame.beat=ppq>=0?ppq+(offset+n)*tempo.load(std::memory_order_relaxed)/(60*getSampleRate()):-1;
                analysisQueue.push(frame);
            }
        }
        if (bass.getNumSamples()>0) pushUnmaskResponse(unmaskPeak);
    }
    // Meter the actual Duck gain independently of the scope/FFT taps.
    // Preserve attacks that finish between editor refreshes.
    auto pending=duckMeterPeak.load(std::memory_order_relaxed);
    while (peakDuckReduction>pending &&
           !duckMeterPeak.compare_exchange_weak(pending,peakDuckReduction,std::memory_order_relaxed)) {}
    if (wasLearning && !engine.learning() && activePhaseLearn==phaseLearnGeneration.load()) {
        const auto r = engine.learnResult();
        learnCorrelation.store(static_cast<float>(r.correlation));
        if (r.valid) {
            resultDelay.store(static_cast<float>(r.delayMs)); resultInvert.store(r.invert);
            phaseLearnResult.store(activePhaseLearn); learnStatus.store(5);
        } else learnStatus.store(!r.hasReference?6:r.rejection==bassdeamon::LearnRejection::ambiguous?3:r.rejection==bassdeamon::LearnRejection::unstable?4:2);
    }
    if (settings.active && !transportAllowsLearn) {
        if (phaseLearnRequest.load()!=0 || engine.learning()) learnStatus.store(7);
        if (kickEqLearnRequested.load() || captureState==CaptureState::recording) kickEqStatus.store(5);
    } else if (transportAllowsLearn) {
        if (engine.learning()) learnStatus.store(1);
        if (captureState==CaptureState::recording &&
            kickEqCaptureState.load(std::memory_order_relaxed)==CaptureState::recording)
            kickEqStatus.store(1);
    }
    learnProgress.store(float(engine.learnProgress()));
    wasLearning = engine.learning(); publishMeters();
    if (hostBypassed.load(std::memory_order_relaxed)) hostBypassed.store(false,std::memory_order_release);
}
void BassDeamonProcessor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) {
    midi.clear();
    {
        // The bypassed bass keeps the declared lookahead latency.
        auto bass = getBusBuffer(buffer, false, 0);
        auto side = getBusBuffer(buffer, true, 1);
        const float* kick[2]{};
        const int sideChannels = std::min(side.getNumChannels(), 2);
        for (int c = 0; c < sideChannels; ++c) kick[c] = side.getReadPointer(c);
        engine.processBypassed(bass.getArrayOfWritePointers(), bass.getNumChannels(),
                               sideChannels > 0 ? kick : nullptr, sideChannels, bass.getNumSamples());
    }
    if (wasBypassed) return;
    wasBypassed=true;
    analysisInterrupted=true;
    hostBypassed.store(true,std::memory_order_release);
    invalidatePhaseCheck();
    cancelAutoMix();
    discardPhaseLearn();
    discardKickEqLearn();
    if (kickEqCaptureState.load(std::memory_order_relaxed)==CaptureState::recording)
        kickEqCaptureState.store(CaptureState::idle,std::memory_order_release);
    duckReduction.store(0);
    duckMeterPeak.store(0);
    glueReduction.store(0);
    unmaskReduction.store(0);
    // Matching input/output layouts: the host-bypassed bass is bit-identical, delayed by the latency.
}
void BassDeamonProcessor::discardKickEqLearn() noexcept {
    kickEqLearnRequested.store(false);
    kickEqGeneration.fetch_add(1);
    kickEqStatus.store(0);
}
void BassDeamonProcessor::discardPhaseLearn() noexcept {
    phaseLearnGeneration.fetch_add(1);
    phaseLearnRequest.store(0);
    phaseLearnResult.store(0);
    learnStatus.store(0);
}
void BassDeamonProcessor::pushUnmaskResponse(const bassdeamon::UnmaskResponse& response) noexcept {
    auto write = responseFifo.write(1);
    write.forEach([&](int index) { responseFrames[size_t(index)] = response; });
}
bassdeamon::UnmaskResponse BassDeamonProcessor::consumeUnmaskResponse(int* blocks) noexcept {
    auto read = responseFifo.read(responseFifo.getNumReady());
    bassdeamon::UnmaskResponse strongest;
    if (blocks != nullptr) *blocks = read.blockSize1 + read.blockSize2;
    read.forEach([&](int index) {
        strongest.keepStrongest(responseFrames[size_t(index)]);
    });
    return strongest;
}
void BassDeamonProcessor::publishMeters() noexcept {
    const auto& m = engine.getMeters();
    comparisonGainDb.store(float(m.matchGainDb), std::memory_order_relaxed);
    tubeAddedDb.store(float(m.tubeAddedDb));unmaskAttack.store(float(m.unmaskAttackMs));unmaskRelease.store(float(m.unmaskReleaseMs));
    tubeGainDb.store(static_cast<float>(m.tubeAgcDb));
    duckReduction.store(static_cast<float>(m.duckReductionDb));
    glueReduction.store(static_cast<float>(m.glueReductionDb));
    unmaskReduction.store(static_cast<float>(m.unmaskReductionDb));
    outputPeak.store(static_cast<float>(m.peak));
    for (size_t i = 0; i < 3; ++i) agcMeters[i].store(static_cast<float>(m.agcDb[i]));
    kickPeak.store(static_cast<float>(m.kickPeak)); focusHz.store(static_cast<float>(m.focusHz));
    inputRmsDb.store(static_cast<float>(m.inputRmsDb)); outputRmsDb.store(static_cast<float>(m.outputRmsDb));
    glueAttack.store(static_cast<float>(m.attackMs)); glueRelease.store(static_cast<float>(m.releaseMs));
    unmaskQ.store(static_cast<float>(m.filterQ));
    for (size_t i = 0; i < bassdeamon::bandCount; ++i) {
        spectrumBass[i].store(static_cast<float>(m.bassDb[i])); spectrumKick[i].store(static_cast<float>(m.kickDb[i]));
        spectrumCut[i].store(static_cast<float>(m.cutsDb[i]));
    }
    const auto runtime = engine.runtimeState();
    for (size_t i = 0; i < runtime.size(); ++i) runtimeSnapshot[i].store(static_cast<float>(runtime[i]));
}
void BassDeamonProcessor::timerCallback() {
    refreshHistoryIfChanged();
    updateAutoMix();
    if (kickEqCaptureState.load(std::memory_order_acquire) == CaptureState::ready) {
        const double hz = kickEqCapture.frequency();
        const bool current = raw[18]->load()>.5f && captureGeneration == kickEqGeneration.load() &&
            captureStartFrequency == raw[53]->load();
        if (current && hz > 0) {
            undoManager.beginNewTransaction("Learn kick frequency");
            const auto set = [&](const char* id, float value) {
                auto* parameter = parameters.getParameter(id);
                parameter->beginChangeGesture();
                parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
                parameter->endChangeGesture();
            };
            acceptKickReference(hz);
            set("unmask.kickReferenceHz",float(hz));
            set("kickEq.frequency", float(hz));
            set("kickEq.on", 1);
            parameters.copyState();
            undoManager.beginNewTransaction();
        }
        kickEqStatus.store(current ? (hz > 0 ? 3 : kickEqCapture.hasSignal() ? 2 : 4) : 0);
        kickEqCaptureState.store(CaptureState::idle, std::memory_order_release);
    }
    const auto phaseResult=phaseLearnResult.exchange(0);
    if (phaseResult==0 || phaseResult!=phaseLearnGeneration.load() || raw[18]->load()<=.5f) return;
    undoManager.beginNewTransaction("Learn phase");
    // Host parameter notifications happen on the message thread, never in the audio callback.
    const auto set = [&](const char* id, float value) {
        auto* p = parameters.getParameter(id);
        p->beginChangeGesture(); p->setValueNotifyingHost(p->convertTo0to1(value)); p->endChangeGesture();
    };
    set("phase.delay", resultDelay.load());
    set("phase.invert", resultInvert.load() ? 1.0f : 0.0f);
    set("phase.rotate", 0.0f);
    set("phase.angle", 0.0f);
    set("phase.on", 1.0f);
    parameters.copyState();undoManager.beginNewTransaction();
}
void BassDeamonProcessor::startAutoMix(int bars) {
    if (autoMixState() != AutoMixState::idle) return;
    autoRate = getSampleRate() > 0 ? getSampleRate() : 48000.;
    autoBars = bars == 4 || bars == 16 ? bars : 8;
    // Bound memory and prepare all storage off the audio thread.
    const double initialTempo = std::clamp(double(tempo.load()),20.,400.);
    const double budget = std::clamp(autoBars * 8 * 60 / initialTempo, 16., 100.);
    autoResult = {};
    try {
        autoAudio.resize(size_t(std::min(5000000., autoRate * budget)));
    } catch (const std::exception&) {
        autoCancelled.store(false);
        autoResult.analysisFailed = true;
        autoState.store(AutoMixState::ready, std::memory_order_release);
        return;
    }
    autoCount = autoTarget = 0;
    autoLengthUnsupported = false;
    autoCancelled.store(false);
    autoMixProgress.store(0);
    autoAudition.store(0);
    autoState.store(AutoMixState::armed, std::memory_order_release);
}

void BassDeamonProcessor::cancelAutoMix() noexcept {
    balancePreviewActive.store(false);
    autoCancelled.store(true, std::memory_order_release);
    autoAudition.store(0, std::memory_order_release);
    releaseCancelledAutoMixCapture();
}

void BassDeamonProcessor::releaseCancelledAutoMixCapture() noexcept {
    auto current=autoState.load(std::memory_order_acquire);
    // The audio callback owns the buffer only while writing a block.
    // A cancelled capture can return to idle between callbacks.
    while (current==AutoMixState::armed || current==AutoMixState::recording) {
        if (autoState.compare_exchange_weak(current,AutoMixState::idle,std::memory_order_acq_rel)) return;
    }
}

void BassDeamonProcessor::captureAutoMix(const juce::AudioBuffer<float>& bass, const juce::AudioBuffer<float>& kick,
                                         bool playing, double bpm, double beatsPerBar, const bassdeamon::Settings& settings) {
    auto state = autoState.load(std::memory_order_acquire);
    if (state != AutoMixState::armed && state != AutoMixState::recording) return;
    if (!playing || !settings.active || bass.getNumChannels() == 0 || bass.getNumSamples() == 0) return;
    if (!autoState.compare_exchange_strong(state,AutoMixState::writing,std::memory_order_acq_rel)) return;
    if (autoCancelled.load(std::memory_order_acquire)) {
        autoState.store(AutoMixState::idle,std::memory_order_release);
        return;
    }
    if (state == AutoMixState::armed) {
        autoBase = settings;
        autoRuntime = engine.runtimeState();
        for (size_t i = 0; i < ids.size(); ++i) autoOriginal[i] = raw[i]->load(std::memory_order_relaxed);
        autoChannels = bass.getNumChannels();
        autoBpm = std::isfinite(bpm) && bpm >= 20 && bpm <= 400 ? bpm : 120.;
        const double samples = autoBars * beatsPerBar * 60 * autoRate / autoBpm;
        if (samples < 1 || samples > autoAudio.size() || autoRate != getSampleRate()) {
            autoLengthUnsupported = true;
            autoState.store(AutoMixState::captured, std::memory_order_release);
            return;
        }
        autoTarget = size_t(std::ceil(samples));
    }
    const int channels = kick.getNumChannels();
    const auto clean = [](float v) { return std::isfinite(v) ? v : 0.f; };
    const auto count = std::min(autoTarget - autoCount, size_t(bass.getNumSamples()));
    for (size_t n = 0; n < count; ++n) {
        const int sample = int(n);
        autoAudio[autoCount + n] = {
            clean(bass.getSample(0, sample)), clean(bass.getSample(autoChannels - 1, sample)),
            channels ? clean(kick.getSample(0, sample)) : 0.f,
            channels ? clean(kick.getSample(channels - 1, sample)) : 0.f,
            float((autoCount + n) * autoBpm / (60 * autoRate))
        };
    }
    autoCount += count;
    autoMixProgress.store(float(autoCount) / float(autoTarget), std::memory_order_relaxed);
    const auto next=autoCancelled.load(std::memory_order_acquire) ? AutoMixState::idle
        : autoCount==autoTarget ? AutoMixState::captured : AutoMixState::recording;
    autoState.store(next,std::memory_order_release);
}

void BassDeamonProcessor::updateAutoMix() {
    if (autoCancelled.load(std::memory_order_acquire)) releaseCancelledAutoMixCapture();
    const auto state = autoMixState();
    if (state == AutoMixState::idle) {
        if (!autoAudio.empty()) std::vector<bassdeamon::AutoMixFrame>().swap(autoAudio);
        return;
    }
    if ((state == AutoMixState::ready) && autoCancelled.load()) {
        autoState.store(AutoMixState::idle, std::memory_order_release);
        return;
    }
    if (state == AutoMixState::captured) {
        if (autoCancelled.load()) {
            autoState.store(AutoMixState::idle, std::memory_order_release);
            return;
        }
        if (autoLengthUnsupported) {
            autoResult.unsupportedLength = true;
            autoState.store(AutoMixState::ready, std::memory_order_release);
            return;
        }
        autoAudio.resize(autoCount);
        const std::array<double,3> balanceEdges{raw[71]->load(),raw[72]->load(),raw[73]->load()};
        try {
            autoWorker = std::async(std::launch::async,
            [audio = std::move(autoAudio), rate = autoRate, bpm = autoBpm, channels = autoChannels, settings = autoBase, runtime = autoRuntime, balanceEdges] {
                return bassdeamon::analyzeAutoMix(audio, rate, bpm, channels, settings, runtime, balanceEdges);
            });
        } catch (const std::exception&) {
            autoResult.analysisFailed = true;
            autoState.store(AutoMixState::ready, std::memory_order_release);
            return;
        }
        autoState.store(AutoMixState::analyzing, std::memory_order_release);
        return;
    }
    if (state != AutoMixState::analyzing ||
        autoWorker.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    try {
        autoResult = autoWorker.get();
    } catch (const std::exception&) {
        autoResult = {};
        autoResult.analysisFailed = true;
    }
    if (autoCancelled.load()) {
        autoState.store(AutoMixState::idle, std::memory_order_release);
        return;
    }
    if(autoResult.reliableKick)acceptKickReference(autoResult.kickRootHz);
    for (size_t i = 0; i < ids.size(); ++i) autoParameters[i].store(autoOriginal[i]);
    for (const auto& change : autoResult.changes) {
        const auto found = std::find_if(ids.begin(), ids.end(), [&](const char* id) {
            return std::strcmp(id, change.parameter) == 0;
        });
        if (found != ids.end()) autoParameters[size_t(found - ids.begin())].store(change.value);
    }
    autoDryDb.store(float(autoResult.dryGainDb));
    autoWetDb.store(float(autoResult.wetGainDb));
    autoState.store(AutoMixState::ready, std::memory_order_release);
}

void BassDeamonProcessor::auditionAutoMix(int side, bool match) noexcept {
    autoLevelMatch.store(match);
    if (autoMixState() == AutoMixState::ready && !autoCancelled.load() && !autoResult.changes.empty())
        autoAudition.store(side, std::memory_order_release);
}

bassdeamon::Settings BassDeamonProcessor::auditionSettings(bassdeamon::Settings settings) const noexcept {
    const int side = autoAudition.load(std::memory_order_acquire);
    if (autoCancelled.load(std::memory_order_relaxed) || side == 0 || !settings.active) return settings;
    if (side == 2) {
        const bool pause = settings.pausePhaseLearn;
        settings = readSettings(true);
        settings.pausePhaseLearn = pause;
    }
    settings.auditionDry = side == 1;
    settings.matchEnabled = settings.delta = settings.tube.audition = false;
    if (autoLevelMatch.load(std::memory_order_relaxed)) {
        settings.auditionDryDb = autoDryDb.load(std::memory_order_relaxed);
        settings.auditionWetDb = autoWetDb.load(std::memory_order_relaxed);
    }
    return settings;
}

void BassDeamonProcessor::applyAutoMix() {
    if (autoMixState() != AutoMixState::ready || autoCancelled.load()) return;
    cancelAutoMix();
    if (autoResult.changes.empty()) return;
    refreshHistory();
    undoManager.beginNewTransaction("Apply Auto Mix");
    for (const auto& change : autoResult.changes) {
        if (auto* parameter = parameters.getParameter(change.parameter)) {
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost(parameter->convertTo0to1(change.value));
            parameter->endChangeGesture();
        }
    }
    parameters.copyState();
    undoManager.beginNewTransaction();
}

void BassDeamonProcessor::getStateInformation(juce::MemoryBlock& dest) {
    auto state = parameters.copyState(); state.setProperty("schemaVersion", 15, nullptr);
    state.setProperty("phaseReferenceHz",phaseReferenceHz.load(),nullptr);
    state.setProperty("phaseProcessingReferenceHz",phaseProcessingReferenceHz.load(),nullptr);
    state.setProperty("phaseReferenceAutomatic",phaseReferenceAutomatic.load(),nullptr);
    state.setProperty("detectedKickHz",detectedKickHz.load(),nullptr);
    state.setProperty("balanceTargetValid",balanceTargetValid.load(),nullptr);
    state.setProperty("balanceTargetSub",balanceTargetSub.load(),nullptr);
    state.setProperty("balanceTargetBody",balanceTargetBody.load(),nullptr);
    for(size_t i=0;i<3;++i)state.setProperty("balanceTargetEdge"+juce::String(int(i)),balanceTargetEdges[i].load(),nullptr);
    state.setProperty("visualRawTheme",usesRawTheme(),nullptr);
    state.setProperty("visualSpectrumView",spectrumView(),nullptr);
    state.setProperty("visualAnalyzerHz",analyzerRefreshHz(),nullptr);
    for (size_t i = 0; i < runtimeSnapshot.size(); ++i)
        state.setProperty("runtime" + juce::String(static_cast<int>(i)), runtimeSnapshot[i].load(), nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary(*xml, dest);
}
void BassDeamonProcessor::setStateInformation(const void* data, int bytes) {
    // Consumed by the next audio block; a session recall never inherits it.
    const bool switchingAB = restoreKeepsAudio.exchange(false);
    cancelAutoMix();
    if (auto xml = getXmlFromBinary(data, bytes)) {
        if (xml->hasTagName(parameters.state.getType()) && xml->getIntAttribute("schemaVersion", 1) <= 15) {
            invalidatePhaseCheck();
            discardPhaseLearn();
            discardKickEqLearn();
            if (xml->getIntAttribute("schemaVersion", 1) < 8) {
                for (size_t i = 52; i < ids.size(); ++i) {
                    auto* parameter = parameters.getParameter(ids[i]);
                    parameter->setValueNotifyingHost(parameter->getDefaultValue());
                }
            }
            if (xml->getIntAttribute("schemaVersion", 1) < 7) {
                for (size_t i = 49; i < ids.size(); ++i) {
                    auto* parameter = parameters.getParameter(ids[i]);
                    parameter->setValueNotifyingHost(parameter->getDefaultValue());
                }
            }
            if(xml->getIntAttribute("schemaVersion",1)<5)
                for(size_t i=44;i<ids.size();++i){auto* param=parameters.getParameter(ids[i]);param->setValueNotifyingHost(param->getDefaultValue());}
            if(xml->getIntAttribute("schemaVersion",1)<4){
                for(size_t i=34;i<ids.size();++i){auto* param=parameters.getParameter(ids[i]);param->setValueNotifyingHost(param->getDefaultValue());}
            }
            // A v1 state cannot carry the added controls: reset them deterministically.
            if (xml->getIntAttribute("schemaVersion", 1) == 1) {
                for (size_t i = 18; i < ids.size(); ++i) {
                    auto* parameter = parameters.getParameter(ids[i]);
                    parameter->setValueNotifyingHost(parameter->getDefaultValue());
                }
            }
            if(xml->getIntAttribute("schemaVersion",1)<3)
                for(size_t i=26;i<ids.size();++i){auto* parameter=parameters.getParameter(ids[i]);parameter->setValueNotifyingHost(parameter->getDefaultValue());}
            // Merge known parameter values into the current schema: v0.1 sessions lack v0.2 IDs.
            if (xml->getIntAttribute("schemaVersion", 1) < 9)
                for (size_t i = 55; i < ids.size(); ++i) {
                    auto* param = parameters.getParameter(ids[i]);
                    param->setValueNotifyingHost(param->getDefaultValue());
                }
            if (xml->getIntAttribute("schemaVersion", 1) < 10)
                for (size_t i = 57; i < ids.size(); ++i) {
                    auto* param = parameters.getParameter(ids[i]);
                    param->setValueNotifyingHost(param->getDefaultValue());
                }
            const auto incoming = juce::ValueTree::fromXml(*xml);
            const bool savedPeakMode=incoming.getChildWithProperty("id","duck.peak").isValid();
            if (!savedPeakMode)
                parameters.getParameter("duck.peak")->setValueNotifyingHost(0);
            for (int i = 0; i < incoming.getNumChildren(); ++i) {
                const auto child = incoming.getChild(i);
                if (auto* parameter = parameters.getParameter(child.getProperty("id").toString())) {
                    const float value = static_cast<float>(child.getProperty("value"));
                    if (std::isfinite(value)) parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
                }
            }
            if(xml->getIntAttribute("schemaVersion",1)<11) {
                auto* cutoff=parameters.getParameter("duck.lowHz");
                const bool legacy=parameters.getRawParameterValue("duck.multiband")->load()>.5f;
                cutoff->setValueNotifyingHost(legacy?0.f:cutoff->getDefaultValue());
            }
            if(xml->getIntAttribute("schemaVersion",1)<5){
                auto* limit=parameters.getParameter("view.maxHz");
                const int oldRange=int(parameters.getRawParameterValue("view.range")->load());
                limit->setValueNotifyingHost(limit->convertTo0to1(oldRange==0?1000.f:oldRange==1?2500.f:5000.f));
            }
            if(xml->getIntAttribute("schemaVersion",1)<6){
                auto* mode=parameters.getParameter("unmask.controlDb");mode->setValueNotifyingHost(0);
                auto* amount=parameters.getParameter("unmask.attenuation");amount->setValueNotifyingHost(amount->convertTo0to1(6));
            }
            // The Duck mode was restored above: resetting it here reopened
            // Classic Duck sessions in Peak mode.
            if(xml->getIntAttribute("schemaVersion",1)<12)
                for(size_t i=70;i<ids.size();++i){
                    if(juce::String(ids[i])=="duck.peak")continue;
                    auto* p=parameters.getParameter(ids[i]);p->setValueNotifyingHost(p->getDefaultValue());}
            // Schema 14 redesigned Peak Duck (envelope detector, threshold,
            // lookahead): earlier Peak timings and limits do not carry over.
            if(xml->getIntAttribute("schemaVersion",1)<14)
                for(const char* id:{"duck.peakCeiling","duck.peakAttack","duck.peakRelease","duck.peakHold"}){
                    auto* p=parameters.getParameter(id);p->setValueNotifyingHost(p->getDefaultValue());}
            // Schema 15 measures Threshold from the peak of each kick. A level
            // in dBFS cannot be converted without knowing that peak.
            if(xml->getIntAttribute("schemaVersion",1)<15){
                auto* p=parameters.getParameter("duck.peakCeiling");p->setValueNotifyingHost(p->getDefaultValue());}
            if (xml->getIntAttribute("schemaVersion", 1) < 13) {
                auto* bands = parameters.getParameter("unmask.bands");
                bands->setValueNotifyingHost(bands->getDefaultValue());
                if (parameters.getRawParameterValue("unmask.controlDb")->load() < .5f) {
                    const float depth = parameters.getRawParameterValue("unmask.amount")->load();
                    const float budget = 3.f * (1.f + parameters.getRawParameterValue("unmask.maxCut")->load());
                    auto* attenuation = parameters.getParameter("unmask.attenuation");
                    attenuation->setValueNotifyingHost(attenuation->convertTo0to1(depth * budget));
                }
            }
            constexpr std::array<double,6> previousRates{30,15,8,4,2,1};
            const auto oldRate = size_t(std::clamp(xml->getIntAttribute("visualAnalyzerRate",2),0,5));
            const double reference=xml->getDoubleAttribute("phaseReferenceHz",60.);
            phaseReferenceHz.store(float(std::isfinite(reference)?std::clamp(reference,30.,130.):60.));
            // States predating the skin selector inherit the approved default.
            // An explicit Classic selection remains authoritative.
            const double processingRef=xml->getDoubleAttribute("phaseProcessingReferenceHz",reference);
            phaseProcessingReferenceHz.store(float(std::isfinite(processingRef)?std::clamp(processingRef,30.,130.):60.));
            phaseReferenceAutomatic.store(xml->getBoolAttribute("phaseReferenceAutomatic",reference==60.));
            detectedKickHz.store(float(std::clamp(xml->getDoubleAttribute("detectedKickHz",0),0.,130.)));
            for(size_t i=0;i<3;++i)balanceTargetEdges[i].store(float(xml->getDoubleAttribute("balanceTargetEdge"+juce::String(int(i)),std::array<double,3>{30,70,150}[i])));
            balanceTargetValid.store(xml->getBoolAttribute("balanceTargetValid",false));
            balanceTargetSub.store(float(std::clamp(xml->getDoubleAttribute("balanceTargetSub",0),-120.,120.)));
            balanceTargetBody.store(float(std::clamp(xml->getDoubleAttribute("balanceTargetBody",0),-120.,120.)));
            setRawTheme(xml->getBoolAttribute("visualRawTheme",true));
            setAnalyzerRefreshHz(xml->getDoubleAttribute("visualAnalyzerHz",previousRates[oldRate]));
            setSpectrumView(xml->getIntAttribute("visualSpectrumView",int(parameters.getRawParameterValue("view.spectrum")->load())));
            const bassdeamon::Engine::RuntimeState defaults{-24, 2, 20, 180, 0, 0, 0, 75,0};
            for (size_t i = 0; i < defaults.size(); ++i) {
                const double value = xml->getDoubleAttribute("runtime" + juce::String(static_cast<int>(i)), defaults[i]);
                restoredRuntime[i].store(static_cast<float>(std::isfinite(value) ? value : defaults[i]));
            }
            restoreKeepsAudio.store(switchingAB);
            restoreRequested.store(true);
            historyResetRequested.store(true);
        }
    }
}
juce::AudioProcessorEditor* BassDeamonProcessor::createEditor() { return new BassDeamonEditor(*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new BassDeamonProcessor(); }

void BassDeamonProcessor::selectAB(int slot) {
    jassert(juce::MessageManager::getInstance()->isThisTheMessageThread());
    slot = juce::jlimit(0, 1, slot);
    if (slot == abSlot) return;
    getStateInformation(abStates[static_cast<size_t>(abSlot)]);
    auto& target = abStates[static_cast<size_t>(slot)];
    if (target.getSize() == 0) target = abStates[static_cast<size_t>(abSlot)];
    const bool keepRawTheme = usesRawTheme();
    restoreKeepsAudio.store(true);
    setStateInformation(target.getData(), static_cast<int>(target.getSize()));
    setRawTheme(keepRawTheme);
    abSlot = slot;
}
void BassDeamonProcessor::loadStartingPoint(int preset) {
    cancelAutoMix();
    jassert(juce::MessageManager::getInstance()->isThisTheMessageThread());
    discardPhaseLearn();
    discardKickEqLearn();
    refreshHistory();undoManager.beginNewTransaction("Starting point");
    for (const auto* id : ids) {
        auto* p = parameters.getParameter(id);
        p->beginChangeGesture(); p->setValueNotifyingHost(p->getDefaultValue()); p->endChangeGesture();
    }
    const auto set = [&](const char* id, float value) {
        auto* p = parameters.getParameter(id);
        p->beginChangeGesture(); p->setValueNotifyingHost(p->convertTo0to1(value)); p->endChangeGesture();
    };
    if (preset == 1) { set("unmask.attenuation",3.5f);set("glue.amount", 0.45f); set("unmask.width", 0.7f); set("unmask.release", 180); }
    if (preset == 2) { set("unmask.attenuation",12);set("glue.amount", 0.25f); set("unmask.attack", 3); set("unmask.release", 90); }
    if (preset == 3) { set("unmask.attenuation",6);set("glue.amount", 0.2f); set("unmask.track", 0); set("unmask.frequency", 48); set("unmask.width", 0.35f); set("unmask.release", 220); }
    const bassdeamon::Engine::RuntimeState initial{-24, 2, 20, 180, 0, 0, 0, 75,0};
    for (size_t i = 0; i < initial.size(); ++i) restoredRuntime[i].store(static_cast<float>(initial[i]));
    restoreKeepsAudio.store(false);
    restoreRequested.store(true);
    parameters.copyState();undoManager.beginNewTransaction();
}

void BassDeamonProcessor::refreshHistory(){
    jassert(juce::MessageManager::getInstance()->isThisTheMessageThread());
    parameters.copyState();
    if(historyResetRequested.exchange(false))undoManager.clearUndoHistory();
}
bool BassDeamonProcessor::undoEdit(){refreshHistory();return undoManager.undo();}
bool BassDeamonProcessor::redoEdit(){refreshHistory();return undoManager.redo();}

// Copying the 81-parameter tree 60 times a second is wasted work while nothing
// moves. Two passes, because the tree adopts a new value after this listener.
void BassDeamonProcessor::refreshHistoryIfChanged(){
    if (historyResetRequested.load() || historyDirty.load(std::memory_order_acquire)>0) {
        historyDirty.fetch_sub(historyDirty.load()>0?1:0,std::memory_order_acq_rel);
        refreshHistory();
    }
}

void BassDeamonProcessor::parameterValueChanged(int index,float value) {
    historyDirty.store(2,std::memory_order_release);
    if (std::find(phaseCheckVisualParameters.begin(),phaseCheckVisualParameters.end(),index)==phaseCheckVisualParameters.end())
        invalidatePhaseCheck();
    // The host may stop invoking processBlock while the transport is idle.
    // Cancel queued analyses when Power changes, even between callbacks.
    if (index==powerParameterIndex && value<.5f) {
        discardPhaseLearn();
        discardKickEqLearn();
        cancelAutoMix();
    }
}

void BassDeamonProcessor::parameterGestureChanged(int,bool starting){
    // Flush UI gestures before another control starts a transaction, even if
    // two clicks occur inside one APVTS timer interval. Never lock audio.
    auto* messages=juce::MessageManager::getInstanceWithoutCreating();
    if(!starting&&messages!=nullptr&&messages->isThisTheMessageThread())
        refreshHistory();
}

void BassDeamonProcessor::applyBalanceTrim(float db) {
    cancelAutoMix();refreshHistory();undoManager.beginNewTransaction("Apply balance trim");
    auto* p=parameters.getParameter("balance.trim");
    p->beginChangeGesture();p->setValueNotifyingHost(p->convertTo0to1(std::clamp(db,-12.f,12.f)));p->endChangeGesture();
    parameters.copyState();undoManager.beginNewTransaction();
}

void BassDeamonProcessor::saveBalanceReference() {
    if(autoMixState()!=AutoMixState::ready||!autoResult.balanceValid)return;
    balanceTargetSub.store(float(autoResult.balanceSubDb));balanceTargetBody.store(float(autoResult.balanceBodyDb));balanceTargetValid.store(true);
    for(size_t i=0;i<3;++i)balanceTargetEdges[i].store(float(autoResult.balanceEdges[i]));
}
