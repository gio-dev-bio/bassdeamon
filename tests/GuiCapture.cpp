#include "PluginEditor.h"
#include <juce_graphics/juce_graphics.h>
#include <iostream>
#include <cstring>
#include <stdexcept>

int captureGui(const juce::File& output){
    BassDeamonProcessor p;
    auto layout=p.getBusesLayout();layout.inputBuses.set(1,juce::AudioChannelSet::mono());
    if(!p.setBusesLayout(layout))return 1;
    p.prepareToPlay(48000,256);juce::AudioBuffer<float> buffer(3,256);juce::MidiBuffer midi;
    std::unique_ptr<juce::AudioProcessorEditor> editor(p.createEditor());editor->setSize(1200,870);
    auto* timedGui=static_cast<BassDeamonEditor*>(editor.get());timedGui->stopTimer();double visualClock=0;
    const auto visualTick=[&]{visualClock+=1000./30;timedGui->refreshVisuals(visualClock);};
    auto* tube=p.parameters.getParameter("tube.on");tube->setValueNotifyingHost(1);
    // Known synthetic test signals exercise the REAL graph and metering, not decorative traces.
    for(int block=0;block<800;++block){
        for(int n=0;n<256;++n){const double t=(block*256+n)/48000.0,beat=std::fmod(t,0.5);
            const float bass=static_cast<float>(0.32*std::sin(2*bassdeamon::pi*75*t)+0.07*std::sin(2*bassdeamon::pi*150*t));
            buffer.setSample(0,n,bass);buffer.setSample(1,n,bass*0.95f);
            buffer.setSample(2,n,static_cast<float>(0.7*std::exp(-beat*22)*std::sin(2*bassdeamon::pi*60*t)));
        }
        p.processBlock(buffer,midi);
        // Deterministic capture also works when nested JUCE message loops are
        // disabled. Run the REAL editor analysis, not decorative test traces.
        if(block%16==0)visualTick();
        #if JUCE_MODAL_LOOPS_PERMITTED
        if(block%16==0)juce::MessageManager::getInstance()->runDispatchLoopUntil(35);
        #endif
    }
    #if JUCE_MODAL_LOOPS_PERMITTED
    juce::MessageManager::getInstance()->runDispatchLoopUntil(40);
    #endif
    visualTick();
    const auto& spectrum=static_cast<BassDeamonEditor*>(editor.get())->analyzer.pre;
    if(*std::max_element(spectrum.begin(),spectrum.end()) < -80){
        std::cerr<<"GUI capture has no real analyzer data\n";return 1;
    }
    if(static_cast<BassDeamonEditor*>(editor.get())->analyzer.scope.completed<1){std::cerr<<"Missing full quarter-note scope capture\n";return 1;}
    const auto save=[&](const juce::File& file){
        const auto image=editor->createComponentSnapshot(editor->getLocalBounds(),true,1.0f);
        auto stream=file.createOutputStream();juce::PNGImageFormat format;
        if(!stream||!stream->setPosition(0)||stream->truncate().failed())return false;
        return format.writeImageToStream(image,*stream);
    };
    auto* eq=p.parameters.getParameter("kickEq.frequency");
    eq->setValueNotifyingHost(eq->convertTo0to1(60));
    p.parameters.getParameter("kickEq.on")->setValueNotifyingHost(1);
    p.setRawTheme(false);
    timedGui->syncTheme();
    if(!save(output))return 1;
    p.setRawTheme(true);
    timedGui->syncTheme();
    if(!save(output.getSiblingFile("GUI-Raw.png")))return 1;
    const auto setPhase=[&](const char* id,float value) {
        auto* parameter=p.parameters.getParameter(id);
        parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
    };
    setPhase("duck.peak",0);
    timedGui->refreshDisplayPage();
    timedGui->duckAdvanced.onClick();
    timedGui->unmaskAdvanced.setToggleState(true,juce::dontSendNotification);
    timedGui->unmaskAdvanced.onClick();
    if(!save(output.getSiblingFile("GUI-Raw-Advanced.png")))return 1;
    setPhase("duck.timing",1);
    timedGui->refreshDisplayPage();
    editor->setSize(840,609);
    if (!save(output.getSiblingFile("GUI-Raw-Sync-Min.png"))) return 1;
    editor->setSize(1200,870);
    setPhase("duck.timing",0);
    timedGui->refreshDisplayPage();
    timedGui->duckAdvanced.onClick();
    timedGui->unmaskAdvanced.setToggleState(false,juce::dontSendNotification);
    timedGui->unmaskAdvanced.onClick();
    setPhase("duck.on",1);
    for (int block=0; block<8; ++block) {
        for (int n=0; n<256; ++n) {
            const double t=(block*256+n)/48000.;
            const float bass=float(.32*std::sin(2*bassdeamon::pi*75*t));
            buffer.setSample(0,n,bass);
            buffer.setSample(1,n,bass*.95f);
            buffer.setSample(2,n,float(.7*std::exp(-t*22)*std::sin(2*bassdeamon::pi*60*t)));
        }
        p.processBlock(buffer,midi);
        visualTick();
    }
    if (p.duckReduction.load()<1.f || !save(output.getSiblingFile("GUI-Duck-Raw.png"))) return 1;
    setPhase("duck.peak",1);
    timedGui->refreshDisplayPage();
    if (!save(output.getSiblingFile("GUI-Raw-Peak-Duck.png"))) return 1;
    editor->setSize(840,609);
    if (!save(output.getSiblingFile("GUI-Raw-Peak-Min.png"))) return 1;
    editor->setSize(1200,870);
    setPhase("duck.peak",0);
    setPhase("duck.on",0);
    setPhase("phase.on",1);
    setPhase("phase.rotate",1);
    setPhase("phase.frequency",float(bassdeamon::cornerForAllPassDegrees(-45,60,48000)));
    timedGui->phaseScopeButton.setToggleState(true,juce::dontSendNotification);
    timedGui->phaseScopeButton.onClick();
    for(int block=0;block<360;++block) {
        for(int n=0;n<256;++n) {
            const double t=(800*256+block*256+n)/48000.;
            const float bass=float(.32*std::sin(2*bassdeamon::pi*60*t));
            buffer.setSample(0,n,bass);buffer.setSample(1,n,bass);
            buffer.setSample(2,n,float(-.55*std::exp(-std::fmod(t,.5)*5)*std::sin(2*bassdeamon::pi*60*t)));
        }
        p.processBlock(buffer,midi);
        if(block%6==0)visualTick();
    }
    visualTick();
    if(!timedGui->visibleScope.phaseMeasured || !save(output.getSiblingFile("GUI-Phase-AB.png")))return 1;
    timedGui->phaseScopeButton.setToggleState(false,juce::dontSendNotification);
    timedGui->phaseScopeButton.onClick();
    setPhase("phase.on",0);
    setPhase("phase.rotate",0);
    setPhase("phase.frequency",90);
    p.setRawTheme(false);
    timedGui->syncTheme();
    p.parameters.getParameter("kickEq.on")->setValueNotifyingHost(0);
    auto* gui=static_cast<BassDeamonEditor*>(editor.get());
    // Freeze one real audio frame for paired pictures. Rendering a full PNG
    // may take >500 ms in Debug: do not run the no-audio expiry between shots.
    // Real button callbacks are exercised separately by interactionTests.
    const auto selectViewForCapture=[&](bool post){
        p.setSpectrumView(post?1:0);
        gui->spectrumPre.setToggleState(!post,juce::dontSendNotification);
        gui->spectrumPost.setToggleState(post,juce::dontSendNotification);
    };
    gui->analyzerTab.onClick();
    selectViewForCapture(false);
    if(!save(output.getSiblingFile("GUI-Pre.png")))return 1;
    selectViewForCapture(true);
    gui->scopeTab.onClick();
    gui->scopeCompareButton.onClick();
    if(!gui->compareScopePre||!gui->scopeCompareButton.getToggleState())return 1;
    if(!save(output.getSiblingFile("GUI-ScopeComparePre.png")))return 1;
    gui->scopeCompareButton.onClick();
    gui->analyzerTab.onClick();
    for(const char* id:{"glue.timing","unmask.timing"}){
        auto* parameter=p.parameters.getParameter(id);
        parameter->setValueNotifyingHost(1);
    }
    // Metered milliseconds update in the audio callback, like the real host.
    // Feed a fresh block after changing timing so this preview shows SYNC's
    // effective values, rather than the last values from AUTO/MS mode.
    for(int n=0;n<256;++n){
        const double t=(800*256+n)/48000.0;
        const float bass=float(.32*std::sin(2*bassdeamon::pi*75*t));
        buffer.setSample(0,n,bass);buffer.setSample(1,n,bass*.95f);
        buffer.setSample(2,n,float(.7*std::exp(-std::fmod(t,.5)*22)*std::sin(2*bassdeamon::pi*60*t)));
    }
    p.processBlock(buffer,midi);
    visualTick();
    if(!save(output.getSiblingFile("GUI-Sync.png")))return 1;
    // A single shared 75 Hz partial; the bass-only 150 Hz partial must not
    // acquire a red area. Capture both actual PRE and actual POST displays.
    for(int block=0;block<160;++block){for(int n=0;n<256;++n){const double t=(801*256+block*256+n)/48000.0;
        const float bass=float(.3*std::sin(2*bassdeamon::pi*75*t)+.12*std::sin(2*bassdeamon::pi*150*t));
        buffer.setSample(0,n,bass);buffer.setSample(1,n,bass);
        buffer.setSample(2,n,float(.4*std::sin(2*bassdeamon::pi*75*t)));}
        p.processBlock(buffer,midi);if(block%8==0)visualTick();}
    visualTick();
    if(!save(output.getSiblingFile("GUI-Overlap.png")))return 1;
    selectViewForCapture(false);
    if(!save(output.getSiblingFile("GUI-Overlap-Pre.png")))return 1;
    selectViewForCapture(true);
    // Freeze a genuine 20 ms kick hit at -28 dB relative to the bass, with
    // red derived exclusively from processor samples and the real analyzer.
    for(const char* id:{"tube.on","tube.audition","glue.on","phase.on","unmask.on"})
        p.parameters.getParameter(id)->setValueNotifyingHost(0);
    gui->analyzer.prepare(48000);bassdeamon::AnalysisFrame discarded;
    while(p.analysisQueue.pop(discarded)){}
    bool captured=false;
    for(int block=0;block<240&&!captured;++block){for(int n=0;n<256;++n){const double t=(block*256+n)/48000.,since=std::fmod(t,.5);
        const float bass=float(.3*std::sin(2*bassdeamon::pi*75*t)+.12*std::sin(2*bassdeamon::pi*150*t));
        buffer.setSample(0,n,bass);buffer.setSample(1,n,bass);
        const double envelope=since<.020?std::pow(std::sin(bassdeamon::pi*since/.020),2):0;
        buffer.setSample(2,n,float(.012*envelope*std::sin(2*bassdeamon::pi*75*t)));}
        p.processBlock(buffer,midi);
        if(block%6==0){visualTick();const auto& mask=gui->spectrumDisplay.maskPost;
        if(*std::max_element(mask.begin(),mask.end())>=.12f){
            selectViewForCapture(true);if(!save(output.getSiblingFile("GUI-ShortKick-Post.png")))return 1;
            selectViewForCapture(false);if(!save(output.getSiblingFile("GUI-ShortKick-Pre.png")))return 1;captured=true;
        }}
    }
    if(!captured){std::cerr<<"No real short-kick collision for capture\n";return 1;}
    // Actual processed PRE/POST comparison at the slowest selected rate.
    const auto setValue=[&](const char* id,float value){auto* parameter=p.parameters.getParameter(id);parameter->setValueNotifyingHost(parameter->convertTo0to1(value));};
    p.setAnalyzerRefreshHz(4);setValue("unmask.controlDb",1);setValue("unmask.attenuation",20);setValue("unmask.on",1);
    setValue("unmask.track",0);setValue("unmask.frequency",75);setValue("unmask.agc",0);setValue("output.trim",0);
    for(int block=0;block<360;++block){for(int n=0;n<256;++n){const float v=float(.4*std::sin(2*bassdeamon::pi*75*(block*256+n)/48000.));
        buffer.setSample(0,n,v);buffer.setSample(1,n,v);buffer.setSample(2,n,v);}
        p.processBlock(buffer,midi);if(block%6==0)visualTick();}
    const auto& mask=gui->spectrumDisplay.maskPost;
    if(*std::max_element(mask.begin(),mask.end())>=.12f){std::cerr<<"POST retains red after 20 dB attenuation\n";return 1;}
    selectViewForCapture(true);if(!save(output.getSiblingFile("GUI-Post-20dB.png")))return 1;
    selectViewForCapture(false);if(!save(output.getSiblingFile("GUI-Pre-20dB.png")))return 1;
    // Capture the approved four-band example from the plugin's real audio.
    p.setRawTheme(true);
    gui->syncTheme();
    p.setAnalyzerRefreshHz(30);
    setValue("kickEq.on",0);
    setValue("duck.on",0);
    setValue("unmask.track",1);
    setValue("unmask.bands",3);
    setValue("unmask.attenuation",12);
    setValue("view.maxHz",300);
    selectViewForCapture(true);
    for (int block=0; block<640; ++block) {
        for (int n=0; n<256; ++n) {
            const double t=(block*256+n)/48000.;
            double partials=0;
            for (double hz : {55.,97.,150.,226.}) partials+=std::sin(2*bassdeamon::pi*hz*t);
            buffer.setSample(0,n,float(.18*partials));
            buffer.setSample(1,n,float(.18*partials));
            buffer.setSample(2,n,float(.075*partials));
        }
        p.processBlock(buffer,midi);
        if (block%6==0) visualTick();
    }
    const auto centres=gui->unmaskDisplay.shown.bandCentres();
    if (std::count_if(centres.begin(),centres.end(),[](double hz){return hz>0;})!=4 ||
        !gui->unmaskBands->isVisible()) {
        std::cerr<<"The RAW POST capture is missing active Unmask bands or the selector" << '\n';
        return 1;
    }
    if (!save(output.getSiblingFile("GUI-Raw-Unmask-4-Bands.png"))) return 1;
    if (gui->unmaskTotalPath.isEmpty()) {
        std::cerr << "The RAW POST capture is missing the combined Unmask curve" << '\n';
        return 1;
    }
    std::cout<<"PASS RAW capture shows four simultaneous Unmask bands"<<'\n';
    std::cout<<output.getFullPathName()<<'\n';return 0;
}

// Local QA: two stereo sample-rate matched interleaved float exports, never bundled with CI.
int captureLoopGui(const juce::File& bassFile, const juce::File& kickFile, const juce::File& output, int sampleRate) {
    if(sampleRate<8000||sampleRate>192000)return 1;
    const auto load=[](const juce::File& file){
        juce::MemoryBlock bytes;
        if(!file.loadFileAsData(bytes) || bytes.getSize()<8 || bytes.getSize()%8!=0)
            throw std::runtime_error("Expected a stereo interleaved float export");
        std::vector<std::array<float,2>> samples(bytes.getSize()/8);
        std::memcpy(samples.data(),bytes.getData(),bytes.getSize());
        return samples;
    };
    const auto bass=load(bassFile),kick=load(kickFile);
    BassDeamonProcessor processor;
    auto layout=processor.getBusesLayout();
    layout.inputBuses.set(1,juce::AudioChannelSet::stereo());
    if(!processor.setBusesLayout(layout))return 1;
    processor.prepareToPlay(sampleRate,256);
    class LoopTransport final : public juce::AudioPlayHead {
    public:
        bool playing=false;
        double seconds=0;
        juce::Optional<PositionInfo> getPosition() const override {
            PositionInfo position;
            position.setIsPlaying(playing);
            position.setBpm(120);
            position.setTimeInSeconds(seconds);
            position.setPpqPosition(seconds*2);
            return position;
        }
    } transport;
    processor.setPlayHead(&transport);
    std::unique_ptr<BassDeamonEditor> editor(static_cast<BassDeamonEditor*>(processor.createEditor()));
    editor->setSize(1200,870);
    editor->stopTimer();
    juce::AudioBuffer<float> buffer(4,256);
    juce::MidiBuffer midi;
    int pos=0;
    const auto renderBlock=[&](bool knownOffset){
        for(int n=0;n<256;++n){
            const auto k=transport.playing?kick[size_t(pos+n)%kick.size()]:std::array<float,2>{};
            const auto b=!transport.playing?std::array<float,2>{}
                :knownOffset?kick[(size_t(pos+n+int(std::round(sampleRate*.002))))%kick.size()]:bass[size_t(pos+n)%bass.size()];
            for(int c=0;c<2;++c){
                buffer.setSample(c,n,knownOffset?-b[c]:b[c]);
                buffer.setSample(c+2,n,k[c]);
            }
        }
        transport.seconds=std::fmod(double(pos)/sampleRate,.5);
        processor.processBlock(buffer,midi);
        if(transport.playing)pos+=256;
    };
    const int captureBlocks=(4*sampleRate+255)/256;
    processor.analysisQueue.enabled.store(false);
    editor->kickEqLearn.onClick();
    editor->learn.onClick();
    for(int block=0;block<900;++block)renderBlock(false);
    if(processor.learnStatus.load()!=7||processor.kickEqStatus.load()!=5)return 1;
    transport.playing=true;
    for(int block=0;block<captureBlocks/2;++block)renderBlock(false);
    transport.playing=false;
    for(int block=0;block<900;++block)renderBlock(false);
    if(processor.learnStatus.load()!=7||processor.kickEqStatus.load()!=5)return 1;
    transport.playing=true;
    for(int block=0;block<captureBlocks-captureBlocks/2;++block)renderBlock(false);
    processor.timerCallback();
    const auto hz=processor.parameters.getRawParameterValue("kickEq.frequency")->load();
    std::cout<<"Actual loop KICK EQ "<<hz<<" Hz / phase status "<<processor.learnStatus.load()
             <<" / r "<<processor.learnCorrelation.load()<<'\n';
    juce::MemoryBlock originalSettings;
    processor.getStateInformation(originalSettings);
    processor.parameters.getParameter("kickEq.on")->setValueNotifyingHost(0);
    processor.parameters.getParameter("glue.on")->setValueNotifyingHost(0);
    editor->learn.onClick();
    for(int block=0;block<captureBlocks;++block)renderBlock(true);
    processor.timerCallback();
    const auto delay=processor.parameters.getRawParameterValue("phase.delay")->load();
    const auto inverted=processor.parameters.getRawParameterValue("phase.invert")->load();
    std::cout<<"Actual kick with known offset: phase status "<<processor.learnStatus.load()
             <<" / delay "<<delay<<" ms / inverted "<<inverted<<'\n';
    processor.setStateInformation(originalSettings.getData(),int(originalSettings.getSize()));
    processor.analysisQueue.enabled.store(true);
    editor->learn.onClick();
    auto* maxParam=processor.parameters.getParameter("view.maxHz");
    maxParam->setValueNotifyingHost(maxParam->convertTo0to1(250));
    processor.setAnalyzerRefreshHz(1);
    double clock=0;
    const auto initialRevision=editor->spectrumDisplay.revision;
    for(int block=0;block<1100;++block){
        renderBlock(false);
        if(block%6==0){
            clock+=6000.0*256/sampleRate;
            editor->refreshVisuals(clock);
        }
    }
    processor.timerCallback();
    const auto slowFrames=editor->spectrumDisplay.revision-initialRevision;
    std::cout<<"1 fps: "<<slowFrames<<" spectrum frames in "<<clock/1000<<" s\n";
    if(hz<=0||std::abs(delay-2)>.26||inverted<.5f||slowFrames<4||slowFrames>8)return 1;
    const auto set=[&](const char* id,float value){
        auto* parameter=processor.parameters.getParameter(id);
        parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
    };
    processor.setAnalyzerRefreshHz(7.5);
    set("unmask.attenuation",12);
    set("unmask.attack",1);
    editor->spectrumPost.onClick();
    juce::Image snapshot;
    double strongest=0;
    for(int block=0;block<440;++block) {
        renderBlock(false);
        if(block%3!=0)continue;
        clock+=3000.0*256/sampleRate;
        editor->refreshVisuals(clock);
        const auto& response=editor->unmaskDisplay.shown;
        const double cut=response.gainDb(response.centreHz,sampleRate);
        if(cut<strongest) {
            strongest=cut;
            snapshot=editor->face.createComponentSnapshot({20,124,1160,328},true,1.f);
        }
    }
    std::cout<<"Actual loop / 7.5 fps / visible UNMASK at focus "<<strongest<<" dB\n";
    if(!snapshot.isValid()||strongest>-.5)return 1;
    auto stream=output.createOutputStream();
    juce::PNGImageFormat png;
    return stream&&stream->setPosition(0)&&stream->truncate().wasOk()&&png.writeImageToStream(snapshot,*stream)?0:1;
}
