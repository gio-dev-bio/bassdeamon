#include "PluginProcessor.h"
#include <iostream>
#include "RealtimeAllocation.h"
#include <stdexcept>
#include <cstring>

void require(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
void set(BassDeamonProcessor& p, const char* id, float value) {
    auto* parameter = p.parameters.getParameter(id);
    parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
}
void guardedProcess(BassDeamonProcessor& processor, juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) {
    const auto before = allocation::count; allocation::watch = true;
    processor.processBlock(buffer, midi);
    allocation::watch = false;
    require(allocation::count == before, "C++ allocation inside plugin callback");
}
int captureGui(const juce::File&);
int captureLoopGui(const juce::File&,const juce::File&,const juce::File&,int);
int interactionTests();
void guiVisualContracts();
void revision109Tests();
int pluginSignalTests(const std::string&);
int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI init;
    if (argc > 2 && juce::String(argv[1]) == "--capture") return captureGui(juce::File(argv[2]));
    if (argc > 2 && juce::String(argv[1]) == "--signals") return pluginSignalTests(argv[2]);
    try {
        if ((argc==5||argc==6) && juce::String(argv[1])=="--real-loop")
            return captureLoopGui(juce::File(argv[2]),juce::File(argv[3]),juce::File(argv[4]),argc==6?juce::String(argv[5]).getIntValue():48000);
        guiVisualContracts();
        revision109Tests();
        interactionTests();
        BassDeamonProcessor p;
        auto layout = p.getBusesLayout();
        layout.inputBuses.set(0, juce::AudioChannelSet::mono());
        layout.outputBuses.set(0, juce::AudioChannelSet::mono());
        layout.inputBuses.set(1, juce::AudioChannelSet::disabled());
        require(p.setBusesLayout(layout), "Mono layout rejected");
        set(p, "glue.on", 0); set(p, "unmask.on", 0);
        p.prepareToPlay(48000, 1024);
        // Only the Peak Duck lookahead delay separates output and input.
        const int latency = p.getLatencySamples();
        require(latency == int(std::round(bassdeamon::peakDuckLookaheadMs * 48)), "Wrong declared latency");
        juce::AudioBuffer<float> bass(1, 1024); juce::MidiBuffer midi;
        for (int i = 0; i < 1024; ++i) bass.setSample(0, i, 0.125f);
        guardedProcess(p, bass, midi);
        for (int i = 0; i < 1024; ++i) require(bass.getSample(0,i) == (i < latency ? 0.f : 0.125f), "Plugin bypass not unity");
        set(p, "phase.delay", 2.25f); set(p, "phase.invert", 1); set(p, "unmask.agcLock", 1);
        set(p, "unmask.hold", 1); set(p, "unmask.width", 0.75f);
        set(p, "duck.amount", 18);
        set(p, "unmask.bands", 3);
        p.selectAB(1); set(p, "phase.delay", 3.5f); p.selectAB(0);
        require(std::abs(p.parameters.getRawParameterValue("phase.delay")->load()-2.25f) < 0.001f, "A/B recall failed");
        juce::MemoryBlock state; p.getStateInformation(state);
        {
            // A/B compares settings on running audio: no gap and no click.
            BassDeamonProcessor ab;
            auto stereo = ab.getBusesLayout();
            stereo.inputBuses.set(1, juce::AudioChannelSet::mono());
            require(ab.setBusesLayout(stereo), "A/B layout rejected");
            set(ab, "glue.on", 0); set(ab, "unmask.on", 0); set(ab, "tube.on", 1);
            set(ab, "phase.on", 1); set(ab, "phase.angle", 90);
            ab.prepareToPlay(48000, 128);
            ab.selectAB(1); set(ab, "output.trim", -3); ab.selectAB(0);
            juce::AudioBuffer<float> audio(3, 128);
            float last = 0, step = 0, quietest = 1;
            int position = 0;
            for (int block = 0; block < 600; ++block) {
                if (block > 100 && block % 40 == 0) ab.selectAB((block / 40) % 2);
                for (int n = 0; n < 128; ++n, ++position) {
                    const auto value = float(.5 * std::sin(2 * bassdeamon::pi * 60 * position / 48000.));
                    audio.setSample(0, n, value); audio.setSample(1, n, value); audio.setSample(2, n, 0);
                }
                ab.processBlock(audio, midi);
                float peak = 0;
                for (int n = 0; n < 128; ++n) {
                    const float value = audio.getSample(0, n);
                    if (block > 100) step = std::max(step, std::abs(value - last));
                    last = value;
                    peak = std::max(peak, std::abs(value - audio.getSample(0, 0)));
                }
                if (block > 100) quietest = std::min(quietest, peak);
            }
            // The steepest slope of the sine itself is .0039 per sample.
            std::cout << "A/B switch: largest step " << step << ", smallest block movement " << quietest << '\n';
            require(step < .0045f && quietest > .02f, "A/B switch interrupts or clicks");
        }
        BassDeamonProcessor restored; restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        require(restored.parameters.getRawParameterValue("phase.delay")->load() == 2.25f, "Delay state lost");
        require(restored.parameters.getRawParameterValue("phase.invert")->load() == 1, "Polarity state lost");
        require(restored.parameters.getRawParameterValue("unmask.agcLock")->load() == 1, "AGC lock state lost");
        require(restored.parameters.getRawParameterValue("unmask.hold")->load() == 1, "Focus HOLD state lost");
        require(restored.parameters.getRawParameterValue("unmask.bands")->load() == 3, "Unmask band count state lost");
        require(std::abs(restored.parameters.getRawParameterValue("unmask.width")->load()-0.75f) < 0.001f, "Width state lost");
        require(std::abs(restored.parameters.getRawParameterValue("duck.amount")->load()-18) < .001f,
                "Saved Duck depth changed after the range extension");
        layout = restored.getBusesLayout();
        layout.inputBuses.set(1, juce::AudioChannelSet::mono());
        require(restored.setBusesLayout(layout), "Mono sidechain rejected");
        set(restored, "glue.on", 0); set(restored, "unmask.on", 0);
        restored.prepareToPlay(48000, 256);
        juce::AudioBuffer<float> routed(3, 256); routed.clear();
        for (int i = 0; i < 256; ++i) routed.setSample(2, i, 0.5f);
        guardedProcess(restored, routed, midi);
        require(routed.getMagnitude(0,0,256) == 0 && routed.getMagnitude(1,0,256) == 0, "Sidechain leaked");
        auto legacy = p.parameters.copyState(); legacy.setProperty("schemaVersion", 1, nullptr);
        const juce::StringArray newIds{"global.on", "unmask.track", "unmask.hold", "unmask.frequency", "unmask.width", "unmask.attack", "unmask.release", "unmask.maxCut"};
        for (int i = legacy.getNumChildren()-1; i >= 0; --i)
            if (newIds.contains(legacy.getChild(i).getProperty("id").toString())) legacy.removeChild(i, nullptr);
        juce::MemoryBlock legacyBytes;
        auto legacyXml = legacy.createXml(); juce::AudioProcessor::copyXmlToBinary(*legacyXml, legacyBytes);
        restored.setStateInformation(legacyBytes.getData(), static_cast<int>(legacyBytes.getSize()));
        require(std::abs(restored.parameters.getRawParameterValue("unmask.width")->load()-0.55f) < 0.001f, "Legacy width default was not restored");
        require(restored.parameters.getRawParameterValue("unmask.hold")->load() == 0, "Legacy HOLD default was not restored");
        auto depthState = p.parameters.copyState();
        depthState.setProperty("schemaVersion", 12, nullptr);
        depthState.getChildWithProperty("id", "unmask.controlDb").setProperty("value", 0, nullptr);
        depthState.getChildWithProperty("id", "unmask.amount").setProperty("value", .5, nullptr);
        depthState.getChildWithProperty("id", "unmask.maxCut").setProperty("value", 3, nullptr);
        juce::MemoryBlock depthBytes;
        juce::AudioProcessor::copyXmlToBinary(*depthState.createXml(), depthBytes);
        restored.setStateInformation(depthBytes.getData(), int(depthBytes.getSize()));
        require(restored.parameters.getRawParameterValue("unmask.bands")->load() == 1,
                "The old Unmask preset did not inherit the two-band default");
        require(std::abs(restored.parameters.getRawParameterValue("unmask.attenuation")->load()-6.f) < .001f,
                "Legacy Depth was not mapped to the attenuation ceiling");
        // New state fields and legacy migration on an already configured instance.
        set(p,"tube.on",1);set(p,"tube.drive",9);set(p,"tube.source",210);set(p,"tube.agcLock",1);
        p.getStateInformation(state);restored.setStateInformation(state.getData(),int(state.getSize()));
        require(restored.parameters.getRawParameterValue("tube.on")->load()==1,"Tube state lost");
        require(std::abs(restored.parameters.getRawParameterValue("tube.drive")->load()-9)<.001f,"Tube Drive state lost");
        require(restored.parameters.getRawParameterValue("tube.agcLock")->load()==1,"Tube gain lock lost");
        auto v2=p.parameters.copyState();v2.setProperty("schemaVersion",2,nullptr);
        for(int i=v2.getNumChildren()-1;i>=0;--i)if(v2.getChild(i).getProperty("id").toString().startsWith("tube."))v2.removeChild(i,nullptr);
        auto xml2=v2.createXml();juce::MemoryBlock bytes2;juce::AudioProcessor::copyXmlToBinary(*xml2,bytes2);
        restored.setStateInformation(bytes2.getData(),int(bytes2.getSize()));
        require(restored.parameters.getRawParameterValue("tube.on")->load()==0,"v2 migration must disable Tube");
        // Independent, identical processors: opening the analyzer only taps the
        // actual samples. Oversized host blocks exercise bounded chunk storage.
        for(int channels:{1,2})for(int block:{17,128,511,2048}){
            BassDeamonProcessor closed,opened;
            for(auto* processor:{&closed,&opened}){
                auto l=processor->getBusesLayout();l.inputBuses.set(0,channels==1?juce::AudioChannelSet::mono():juce::AudioChannelSet::stereo());
                l.outputBuses.set(0,l.inputBuses[0]);l.inputBuses.set(1,juce::AudioChannelSet::mono());
                require(processor->setBusesLayout(l),"Analyzer layout rejected");set(*processor,"tube.on",1);set(*processor,"phase.on",1);set(*processor,"phase.delay",1.25f);
                set(*processor,"kickEq.on",1);set(*processor,"kickEq.frequency",72);
                set(*processor,"duck.on",1);set(*processor,"duck.amount",8);set(*processor,"duck.multiband",1);
                set(*processor,"subMono.on",1);set(*processor,"output.trim",-7);set(*processor,"balance.trim",-4);
                processor->compareMatch.store(true);
                processor->prepareToPlay(48000,64);
            }
            opened.analysisQueue.enabled.store(true);
            juce::AudioBuffer<float> a(channels+1,block),b(channels+1,block);
            for(int pass=0;pass<12;++pass){
                for(int c=0;c<a.getNumChannels();++c)for(int n=0;n<block;++n){const float value=float(.25*std::sin(2*bassdeamon::pi*(55+17*c)*(pass*block+n)/48000.));a.setSample(c,n,value);b.setSample(c,n,value);}
                guardedProcess(closed,a,midi);guardedProcess(opened,b,midi);
                for(int c=0;c<channels;++c)require(std::memcmp(a.getReadPointer(c),b.getReadPointer(c),size_t(block)*sizeof(float))==0,"Analyzer changes audio");
                bassdeamon::AnalysisFrame frame;int frames=0;
                while(opened.analysisQueue.pop(frame)){for(int c=0;c<2;++c)require(frame.post[size_t(c)]==b.getSample(std::min(c,channels-1),frames),"Analyzer POST differs from actual output");++frames;}
                require(frames==block,"Analyzer loses frames without pressure");
            }
        }
        struct SampleClock final : juce::AudioPlayHead {
            juce::int64 sample=0;
            bool looping=false;
            juce::Optional<PositionInfo> getPosition() const override {
                PositionInfo position;
                position.setTimeInSamples(sample);
                position.setIsPlaying(true);
                if (looping) {
                    position.setIsLooping(true);
                    position.setBpm(120.);
                    position.setLoopPoints(LoopPoints{0,512.*120/(60*44100)});
                }
                return position;
            }
        } clock;
        BassDeamonProcessor seeking;
        seeking.setPlayHead(&clock);
        seeking.prepareToPlay(44100,128);
        seeking.analysisQueue.enabled.store(true);
        juce::AudioBuffer<float> seekBuffer(2,128);
        auto analyzer=std::make_unique<bassdeamon::RelationAnalyzer>();
        analyzer->prepare(44100);
        for (auto sample : {0,128,386}) {
            clock.sample=sample;
            seekBuffer.clear();
            guardedProcess(seeking,seekBuffer,midi);
            analyzer->consume(seeking.analysisQueue);
            require(analyzer->discontinuities==(sample==386 ? 1u : 0u),
                    "Analyzer did not follow a sample-accurate transport seek");
        }
        seeking.prepareToPlay(44100,128);
        analyzer->prepare(44100);
        clock.looping=true;
        for (auto sample : {0,128,256,384,0,128,256}) {
            clock.sample=sample;
            seekBuffer.clear();
            guardedProcess(seeking,seekBuffer,midi);
            analyzer->consume(seeking.analysisQueue);
        }
        require(analyzer->discontinuities==0,"A declared short loop reset the analyzer on each pass");

        auto glue = std::make_unique<BassDeamonProcessor>();
        set(*glue, "glue.amount", 1);
        set(*glue, "unmask.on", 0);
        clock.looping = false;
        clock.sample = 0;
        glue->setPlayHead(&clock);
        glue->prepareToPlay(44100, 128);
        // Compare each output sample with the input it was delayed from.
        const int glueLatency = glue->getLatencySamples();
        std::vector<float> sentInput;
        const auto measureGlue = [&](double amplitude, int blocks) {
            double peakReduction = 0;
            std::array<float, 128> input{};
            for (int block = 0; block < blocks; ++block) {
                for (int n = 0; n < 128; ++n) {
                    const double time = (block * 128 + n) / 44100.0;
                    const float value = static_cast<float>(amplitude * std::sin(2 * bassdeamon::pi * 55 * time));
                    sentInput.push_back(value);
                    input[static_cast<size_t>(n)] = sentInput.size() > size_t(glueLatency)
                        ? sentInput[sentInput.size() - 1 - size_t(glueLatency)] : 0.f;
                    seekBuffer.setSample(0, n, value);
                    seekBuffer.setSample(1, n, -value);
                }
                guardedProcess(*glue, seekBuffer, midi);
                clock.sample += 128;
                for (int n = 0; n < 128; ++n) {
                    const float value = input[static_cast<size_t>(n)];
                    const float output = seekBuffer.getSample(0, n);
                    require(seekBuffer.getSample(1, n) == -output, "GLUE did not link stereo gain");
                    if (std::abs(value) > 1e-6f)
                        peakReduction = std::max(peakReduction, -bassdeamon::db(std::abs(double(output) / value)));
                }
                if (std::abs(input.back()) > 1e-6f) {
                    const double gain = std::abs(double(seekBuffer.getSample(0, 127)) / input.back());
                    require(std::abs(glue->glueReduction.load() + bassdeamon::db(gain)) < 1e-5,
                            "Plugin GLUE meter differs from its audio attenuation");
                }
            }
            return peakReduction;
        };
        require(measureGlue(0.8, 400) < 4 && glue->glueReduction.load() > 1, "Plugin GLUE failed on first bass phrase");
        measureGlue(0, 1040);
        require(measureGlue(0.8, 120) < 4, "Plugin GLUE crushed the first bass note after silence");
        clock.sample += 44100;
        require(measureGlue(0.8, 120) < 4, "Plugin GLUE crushed the first note after a seek");
        std::cout << "PASS plugin GLUE first phrase / silence / seek / stereo meter\n";

        BassDeamonProcessor neutral;
        neutral.prepareToPlay(44100,1024);
        set(neutral,"glue.on",0);set(neutral,"unmask.on",0);set(neutral,"phase.on",1);
        set(neutral,"phase.angle",0);
        juce::AudioBuffer<float> neutralBuffer(2,1024);neutralBuffer.clear();
        for (int n=0;n<1024;++n) neutralBuffer.setSample(0,n,float(.3*std::sin(.017*n)));
        const auto dry=neutralBuffer;
        guardedProcess(neutral,neutralBuffer,midi);
        const int neutralLatency=neutral.getLatencySamples();
        require(std::memcmp(dry.getReadPointer(0),neutralBuffer.getReadPointer(0)+neutralLatency,
                            size_t(1024-neutralLatency)*sizeof(float))==0,
                "Host rounding activated an all-pass at nominal zero degrees");
        std::cout << "PASS plugin layouts / routing / state / A-B / legacy migration\n";
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
