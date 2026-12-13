#include "PluginEditor.h"
#include <iostream>
#include <random>
#include <cstring>
#include <stdexcept>
#include <cstdlib>

namespace {
void ensure(bool v,const char* m){if(!v)throw std::runtime_error(m);}
class TestPlayHead final:public juce::AudioPlayHead {
public:
    double time=0,bpm=120,loopBeats=0;bool playing=true;
    juce::Optional<PositionInfo> getPosition() const override {
        PositionInfo info;info.setBpm(bpm);info.setTimeInSeconds(time);info.setPpqPosition(time*bpm/60);info.setIsPlaying(playing);
        if (loopBeats>0) {
            info.setIsLooping(true);
            info.setLoopPoints(LoopPoints{0,loopBeats});
        }
        return info;
    }
};
}
int interactionTests(){
    {
        constexpr int rate=44100, block=4096;
        auto processor=std::make_unique<BassDeamonProcessor>();
        auto layout=processor->getBusesLayout();
        layout.inputBuses.set(0,juce::AudioChannelSet::mono());
        layout.outputBuses.set(0,juce::AudioChannelSet::mono());
        layout.inputBuses.set(1,juce::AudioChannelSet::mono());
        ensure(processor->setBusesLayout(layout),"Duck meter test layout rejected");
        const auto set=[&](const char* id,float value) {
            auto* parameter=processor->parameters.getParameter(id);
            parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
        };
        set("glue.on",0);set("unmask.on",0);
        processor->prepareToPlay(rate,block);
        std::unique_ptr<BassDeamonEditor> gui(static_cast<BassDeamonEditor*>(processor->createEditor()));
        gui->stopTimer();
        juce::AudioBuffer<float> buffer(2,block);
        juce::MidiBuffer midi;
        auto& state=processor->parameters;
        ensure(state.getRawParameterValue("duck.peak")->load()==1 &&
               state.getRawParameterValue("duck.on")->load()==0,
               "A fresh instance must start with Peak Duck selected and Duck off");
        ensure(std::abs(state.getRawParameterValue("duck.peakAttack")->load()-5)<.0001f &&
               std::abs(state.getRawParameterValue("duck.peakRelease")->load()-60)<.0001f &&
               std::abs(state.getRawParameterValue("duck.peakHold")->load()-20)<.0001f &&
               std::abs(state.getRawParameterValue("duck.peakMaxCut")->load()-12)<.0001f &&
               std::abs(state.getRawParameterValue("duck.peakCeiling")->load())<.0001f &&
               std::abs(state.getRawParameterValue("duck.peakRange")->load()-100)<.0001f &&
               state.getRawParameterValue("duck.peakRms")->load()==0,
               "A fresh instance has incorrect Peak Duck parameter defaults");
        const int latency=int(std::round(bassdeamon::peakDuckLookaheadMs*.001*rate));
        ensure(processor->getLatencySamples()==latency,"The Peak Duck lookahead latency is not reported to the host");
        ensure(gui->control("duck.peakCeiling")->isVisible() &&
               gui->control("duck.peakHold")->isVisible() && gui->control("duck.peakMaxCut")->isVisible(),
               "A fresh instance must show Threshold, Hold and Max Cut");
        for (int n=0;n<block;++n) {buffer.setSample(0,n,.25f);buffer.setSample(1,n,.85f);}
        processor->processBlock(buffer,midi);
        for (int n=0;n<block;++n)
            ensure(buffer.getSample(0,n)==(n<latency?0.f:.25f),"A fresh instance applied Peak Duck before activation");
        std::cout<<"PASS new instance defaults to Peak Duck with Duck off and passes audio unchanged\n";
        set("duck.peak",0);set("duck.on",1);set("duck.attack",0);set("duck.release",20);
        processor->prepareToPlay(rate,block);
        gui->refreshDisplayPage();
        const auto hit=[&](float depth,double now) {
            set("duck.amount",depth);
            buffer.clear();
            for (int n=0;n<block;++n) buffer.setSample(0,n,.25f);
            buffer.setSample(1,0,.02f);
            processor->processBlock(buffer,midi);
            ensure(std::abs(buffer.getSample(0,latency)-.25*bassdeamon::gain(-depth))<1e-7 &&
                   processor->duckReduction.load()<4,"Fixture failed to peak and release within a single host block");
            gui->refreshVisuals(now);
            ensure(std::abs(gui->duckGr-depth)<.001f,"Needle missed the transient at the head of the host block");
            const auto meter=gui->face.createComponentSnapshot({470,568,200,32},true);
            double xSum=0;
            int pixels=0;
            for (int y=0;y<meter.getHeight();++y) for (int x=0;x<meter.getWidth();++x) {
                const auto colour=meter.getPixelAt(x,y);
                if (colour.getRed()==129 && colour.getGreen()==56 && colour.getBlue()==42) { xSum+=x; ++pixels; }
            }
            ensure(pixels>0,"Meter snapshot is missing the needle");
            return xSum/pixels;
        };
        const double x18=hit(18,0);
        const double x24=hit(24,50);
        ensure(x24<x18-4,"The Duck needle is still pinned at -18 dB");
        gui->refreshVisuals(350);
        ensure(gui->duckGr==0,"The Duck needle held a stale reading after audio callbacks stopped");
        processor->analysisQueue.enabled.store(false);
        hit(24,400);
        gui->refreshVisuals(417);
        ensure(gui->duckGr>0 && gui->duckGr<24,"The Duck needle did not move between other meter updates");
        processor->analysisQueue.enabled.store(true);
        buffer.setSize(2,256);
        set("duck.amount",18);
        double clock=500;
        for (const bool lowBand : {false,true}) {
            set("duck.multiband",lowBand?1:0);
            std::array<float,2> hitPeaks{},rests{};
            for (int start=0;start<rate;start+=256) {
                for (int n=0;n<256;++n) {
                    const double time=double(start+n)/rate, age=std::fmod(time,.5);
                    buffer.setSample(0,n,float(.25*std::sin(2*bassdeamon::pi*55*time)));
                    const double kick=age<.12?.5*std::exp(-age*28)*std::sin(2*bassdeamon::pi*55*age):0;
                    buffer.setSample(1,n,float(kick));
                }
                processor->processBlock(buffer,midi);
                clock+=256000./rate;
                gui->refreshVisuals(clock);
                const double time=double(start)/rate, age=std::fmod(time,.5);
                const size_t beat=size_t(time*2);
                if (age<.1) hitPeaks[beat]=std::max(hitPeaks[beat],gui->duckGr);
                if (age>.34 && age<.44) rests[beat]=std::max(rests[beat],gui->duckGr);
            }
            std::cout<<(lowBand?"Low Band":"Full Band")<<" Duck needle: peaks "<<hitPeaks[0]<<" / "<<hitPeaks[1]
                     <<" dB, rests "<<rests[0]<<" / "<<rests[1]<<" dB\n";
            ensure(hitPeaks[0]>16 && hitPeaks[1]>16 && rests[0]<1 && rests[1]<1,
                   "The Duck needle did not rise and return on each kick with fixed settings");
        }
        std::cout<<"PASS real Duck needle follows short hits independently of analyzer capture and releases when idle\n";

        for (auto* mode : {&gui->duckClassic,&gui->duckPeak})
            ensure(mode->isVisible() && gui->face.getComponentAt(mode->getBounds().getCentre())==mode,
                   "Duck mode button is unavailable or covered");
        ensure(gui->duckClassic.getToggleState() && !gui->duckPeak.getToggleState(),
               "Duck mode selector did not reflect the Classic mode");
        juce::MemoryBlock originalState;
        processor->getStateInformation(originalState);
        auto legacy=BassDeamonProcessor::getXmlFromBinary(originalState.getData(),int(originalState.getSize()));
        ensure(bool(legacy),"Could not read Duck state");
        for (auto* node=legacy->getFirstChildElement();node!=nullptr;) {
            auto* next=node->getNextElement();
            const auto id=node->getStringAttribute("id");
            if (id.startsWith("duck.peak")) legacy->removeChildElement(node,true);
            node=next;
        }
        juce::MemoryBlock legacyState;
        BassDeamonProcessor::copyXmlToBinary(*legacy,legacyState);

        gui->duckPeak.onClick();
        ensure(!gui->duckClassic.getToggleState() && gui->duckPeak.getToggleState(),
               "Peak button did not select Peak Duck");
        gui->duckClassic.onClick();
        ensure(state.getRawParameterValue("duck.peak")->load()==0 &&
               gui->duckClassic.getToggleState() && !gui->duckPeak.getToggleState() &&
               gui->control("duck.amount")->isVisible(),
               "Classic button did not select Classic Duck");
        gui->duckPeak.onClick();
        set("duck.peakCeiling",-12);
        auto* peakAttack=static_cast<BassDeamonEditor::Knob*>(gui->control("duck.peakAttack"));
        auto* peakRelease=static_cast<BassDeamonEditor::Knob*>(gui->control("duck.peakRelease"));
        ensure(processor->parameters.getRawParameterValue("duck.peak")->load()==1 &&
               gui->control("duck.peakCeiling")->isVisible() && !gui->control("duck.amount")->isVisible() &&
               peakAttack->isVisible() && peakRelease->isVisible() &&
               gui->control("duck.peakRange")->isVisible() && gui->control("duck.peakRms")->isVisible() &&
               std::abs(peakAttack->slider.getValue()-5)<.0001 && std::abs(peakRelease->slider.getValue()-60)<.0001 &&
               !gui->control("duck.attack")->isVisible() && !gui->control("duck.multiband")->isVisible(),
               "Peak Duck did not expose its threshold, range and timings");
        ensure(peakAttack->slider.getSliderStyle()==juce::Slider::RotaryHorizontalVerticalDrag &&
               peakRelease->slider.getSliderStyle()==juce::Slider::RotaryHorizontalVerticalDrag &&
               peakAttack->slider.getTextBoxPosition()==juce::Slider::TextBoxBelow &&
               peakRelease->slider.getTextBoxPosition()==juce::Slider::TextBoxBelow &&
               gui->control("duck.peakCeiling")->getRight()+10<=peakAttack->getX() &&
               peakAttack->getRight()+10<=peakRelease->getX() &&
               peakRelease->getRight()+10<=gui->control("duck.peakHold")->getX() &&
               peakRelease->getRight()+10<=gui->control("duck.peakMaxCut")->getX() &&
               gui->control("duck.peakHold")->getBottom()+24<=gui->control("duck.peakMaxCut")->getY(),
               "Peak Duck timing knobs overlap other controls or lost their numeric readouts");
        for (const char* id : {"duck.peakRange","duck.peakRms"}) {
            const auto bounds=gui->control(id)->getBounds();
            ensure(gui->face.getComponentAt(bounds.getCentre())==gui->control(id) ||
                   gui->control(id)->isParentOf(gui->face.getComponentAt(bounds.getCentre())),
                   "Peak Duck Range or RMS control is covered");
            for (auto* other : gui->face.getChildren())
                if (other!=gui->control(id) && other->isVisible() && other->getComponentID().startsWith("duck."))
                    ensure(!other->getBounds().intersects(bounds),"Peak Duck Range or RMS overlaps another Duck control");
        }

        // Real audio: the cut is 1 - kick/threshold, complete when the kick
        // reaches the delayed bass, and the meter follows the applied gain.
        set("duck.peakCeiling",0);set("duck.peakMaxCut",float(bassdeamon::unlimitedPeakDuckCutDb));
        processor->prepareToPlay(rate,256);
        const int attack=int(std::round(5*.001*rate));
        constexpr int kickStart=1024, length=4096;
        std::vector<float> output;
        for (int start=0;start<length;start+=256) {
            juce::AudioBuffer<float> chunk(2,256);
            for (int n=0;n<256;++n) {chunk.setSample(0,n,.25f);chunk.setSample(1,n,start+n>=kickStart?.5f:0.f);}
            processor->processBlock(chunk,midi);
            for (int n=0;n<256;++n) output.push_back(chunk.getSample(0,n));
        }
        ensure(output[size_t(kickStart+latency-attack-1)]==.25f && std::abs(output[size_t(kickStart+latency)]-.125f)<1e-6 &&
               std::abs(output[size_t(kickStart+latency-attack/2)]-.25f)>.01f && output[size_t(kickStart+latency-attack/2)]>.125f,
               "Peak Duck lookahead did not complete the cut when the kick reached the bass");
        ensure(std::abs(processor->duckReduction.load()-6.0206f)<.01f,"Peak Duck meter does not show the applied cut");
        gui->refreshVisuals(clock+50);
        ensure(gui->duckGr>5.9f,"Peak Duck needle did not follow the applied cut");

        // Host bypass keeps the declared latency.
        {
            constexpr int size=1024;
            juce::AudioBuffer<float> chunk(2,size);
            for (int n=0;n<size;++n) {chunk.setSample(0,n,float(n+1)/size);chunk.setSample(1,n,0);}
            processor->processBlockBypassed(chunk,midi);
            juce::AudioBuffer<float> next(2,size);next.clear();
            processor->processBlockBypassed(next,midi);
            ensure(chunk.getSample(0,latency)==1.f/size && next.getSample(0,latency-1)==1.f &&
                   next.getSample(0,0)==float(size-latency+1)/size && next.getSample(0,latency)==0.f,
                   "Host bypass does not keep the Peak Duck latency");
        }

        set("duck.peakAttack",4);set("duck.peakRelease",16);set("duck.peakHold",8);set("duck.peakMaxCut",7);
        set("duck.peakRange",150);set("duck.peakRms",1);set("duck.peakCeiling",-12);
        juce::MemoryBlock peakState;
        processor->getStateInformation(peakState);
        // A Peak preset saved before the redesign: its old timings do not carry over.
        auto previous=BassDeamonProcessor::getXmlFromBinary(peakState.getData(),int(peakState.getSize()));
        ensure(bool(previous),"Could not read Peak Duck preset");
        previous->setAttribute("schemaVersion",13);
        for (auto* node=previous->getFirstChildElement();node!=nullptr;) {
            auto* next=node->getNextElement();
            const auto id=node->getStringAttribute("id");
            if (id=="duck.peakRange" || id=="duck.peakRms") previous->removeChildElement(node,true);
            node=next;
        }
        juce::MemoryBlock previousState;
        BassDeamonProcessor::copyXmlToBinary(*previous,previousState);
        processor->setStateInformation(previousState.getData(),int(previousState.getSize()));
        const auto peakValue=[&](const char* id){ return processor->parameters.getRawParameterValue(id)->load(); };
        ensure(peakValue("duck.peak")==1 && std::abs(peakValue("duck.peakAttack")-5)<.001f &&
               std::abs(peakValue("duck.peakRelease")-60)<.001f && std::abs(peakValue("duck.peakHold")-20)<.001f &&
               std::abs(peakValue("duck.peakMaxCut")-12)<.001f && std::abs(peakValue("duck.peakCeiling"))<.001f &&
               std::abs(peakValue("duck.peakRange")-100)<.001f && peakValue("duck.peakRms")==0,
               "A Peak Duck preset from before the redesign kept its old timings");
        processor->setStateInformation(legacyState.getData(),int(legacyState.getSize()));
        gui->refreshDisplayPage();
        ensure(peakValue("duck.peak")==0 &&
               gui->control("duck.amount")->isVisible() && gui->control("duck.attack")->isVisible() &&
               !peakAttack->isVisible() && !peakRelease->isVisible(),"Old sessions inherited the Peak Duck settings");
        // Schema 11 Classic sessions reopened in Peak mode before 1.0.27.
        {
            auto schema11=BassDeamonProcessor::getXmlFromBinary(legacyState.getData(),int(legacyState.getSize()));
            schema11->setAttribute("schemaVersion",11);
            juce::MemoryBlock schema11State;
            BassDeamonProcessor::copyXmlToBinary(*schema11,schema11State);
            processor->setStateInformation(schema11State.getData(),int(schema11State.getSize()));
            ensure(peakValue("duck.peak")==0 && peakValue("duck.on")==1,"A schema 11 Classic Duck session reopened in Peak mode");
        }
        processor->setStateInformation(peakState.getData(),int(peakState.getSize()));
        ensure(peakValue("duck.peak")==1 && std::abs(peakValue("duck.peakAttack")-4)<.001f &&
               std::abs(peakValue("duck.peakRelease")-16)<.001f && std::abs(peakValue("duck.peakHold")-8)<.001f &&
               std::abs(peakValue("duck.peakMaxCut")-7)<.001f && std::abs(peakValue("duck.peakCeiling")+12)<.001f &&
               std::abs(peakValue("duck.peakRange")-150)<.001f && peakValue("duck.peakRms")==1,
               "Peak Duck state did not round trip");
        processor->setStateInformation(originalState.getData(),int(originalState.getSize()));
        ensure(state.getRawParameterValue("duck.peak")->load()==0 &&
               state.getRawParameterValue("duck.on")->load()==1 &&
               state.getRawParameterValue("duck.multiband")->load()==1,
               "An explicitly selected Classic Low Band preset was not retained");
        std::cout<<"PASS Peak Duck editor, real headroom and gain meter, and backward-compatible state\n";
    }
    {
        constexpr int rate=44100, block=441, beatSamples=rate/2;
        constexpr double reference=55;
        auto processor=std::make_unique<BassDeamonProcessor>();
        auto layout=processor->getBusesLayout();
        layout.inputBuses.set(0,juce::AudioChannelSet::mono());
        layout.outputBuses.set(0,juce::AudioChannelSet::mono());
        layout.inputBuses.set(1,juce::AudioChannelSet::mono());
        ensure(processor->setBusesLayout(layout),"Phase Check test layout rejected");
        const auto set=[&](const char* id,float value) {
            auto* parameter=processor->parameters.getParameter(id);
            parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
        };
        set("glue.on",0);set("unmask.on",0);
        set("phase.delay",2.25f);set("phase.invert",1);set("phase.angle",33);set("phase.rotate",1);
        processor->prepareToPlay(rate,block);
        processor->acceptKickReference(reference);
        TestPlayHead head;
        head.loopBeats=1;
        processor->setPlayHead(&head);
        std::unique_ptr<BassDeamonEditor> gui(static_cast<BassDeamonEditor*>(processor->createEditor()));
        gui->stopTimer();
        const auto before=processor->parameters.copyState().toXmlString();
        gui->scopeTab.onClick();
        gui->phaseCheckButton.setToggleState(true,juce::dontSendNotification);
        gui->phaseCheckButton.onClick();
        ensure(gui->phaseCheckButton.isVisible() && !gui->scopeChannel.isVisible() &&
               gui->phaseZoomButton.isVisible() &&
               gui->scopeCompareButton.isVisible() && gui->phaseReference.isVisible() &&
               gui->scopeCompareButton.getY()==gui->phaseZoomButton.getY() &&
               !gui->scopeCompareButton.getBounds().intersects(gui->phaseZoomButton.getBounds()) &&
               before==processor->parameters.copyState().toXmlString(),"Phase Check changed audio controls or layout routing");
        juce::AudioBuffer<float> buffer(2,block);
        juce::MidiBuffer midi;
        int index=0;
        const auto play=[&](bool sweptKick=false) {
            for (int b=0;b<250;++b) {
                head.time=double(index%beatSamples)/rate;
                for (int n=0;n<block;++n,++index) {
                    const double age=double(index%beatSamples)/rate;
                    const double pulse=2*bassdeamon::pi*reference*age;
                    const double glide=sweptKick?2*bassdeamon::pi*50*.014*(-std::expm1(-age/.014)):0;
                    const double bassEnvelope=sweptKick?.21*std::min(1.,age/.006):.26;
                    buffer.setSample(0,n,float(bassEnvelope*std::sin(pulse+(sweptKick?.9:50*bassdeamon::pi/180))));
                    buffer.setSample(1,n,float((sweptKick?.55:.45)*std::exp(-age*(sweptKick?16:22))*std::sin(pulse+glide)));
                }
                processor->processBlock(buffer,midi);
                if (b%6==0) gui->refreshVisuals(double(index)*1000/rate);
            }
            gui->refreshVisuals(double(index)*1000/rate);
        };
        play();
        ensure(gui->phaseCheckIsCurrent(gui->visibleScope.phaseCheck) && std::abs(gui->visibleScope.phaseCheck.degrees-50)<4,
               "Phase Check missed the real bass/kick phase offset with Phase disabled");
        const auto tracePixels=[&] {
            const auto overlay=gui->face.createComponentSnapshot({73,211,1060,204},true);
            int gold=0,green=0,blue=0;
            for (int y=0;y<overlay.getHeight();++y) for (int x=0;x<overlay.getWidth();++x) {
                const auto colour=overlay.getPixelAt(x,y);
                gold+=colour.getRed()>150 && colour.getRed()>colour.getGreen()+20 && colour.getGreen()>colour.getBlue()+20;
                green+=colour.getGreen()>150 && colour.getGreen()>colour.getRed()+25 && colour.getGreen()>colour.getBlue()+10;
                blue+=colour.getBlue()>150 && colour.getBlue()>colour.getGreen()+20 && colour.getGreen()>colour.getRed()+15;
            }
            return std::array<int,3>{gold,green,blue};
        };
        const auto [kickPixels,postPixels,hiddenPrePixels]=tracePixels();
        ensure(kickPixels>100 && postPixels>100 && hiddenPrePixels==0,
               "Phase Check did not paint its two default traces");
        gui->scopeCompareButton.onClick();
        const auto [overlaidKick,overlaidPost,overlaidPre]=tracePixels();
        ensure(overlaidKick>100 && overlaidPost>100 && overlaidPre>100,
               "Compare PRE hid the Post trace when both bass signals coincide");
        gui->scopeCompareButton.onClick();
        ensure(before==processor->parameters.copyState().toXmlString(),
               "Measuring and comparing phase changed audio parameters");
        set("phase.delay",0);set("phase.invert",0);set("phase.rotate",0);
        gui->rotationKnob->slider.setValue(-50,juce::sendNotificationSync);
        set("phase.on",1);
        play();
        const auto& post=gui->visibleScope.phaseCheck;
        const auto& pre=gui->visibleScope.phaseCheckPre;
        ensure(gui->phaseCheckIsCurrent(post) && std::abs(post.degrees)<5,
               "Phase Check did not reflect the manual rotation at the reference");
        ensure(gui->phaseCheckIsCurrent(pre) && std::abs(pre.degrees-50)<4 &&
               pre.revision==post.revision && pre.referenceHz==post.referenceHz,
               "The phase comparison lost the bass input or used a different kick reference");
        const auto settings=processor->parameters.copyState().toXmlString();
        gui->scopeCompareButton.onClick();
        const auto [comparedKick,comparedPost,comparedPre]=tracePixels();
        ensure(comparedPre>100 && comparedKick>100 && comparedPost>100 &&
               settings==processor->parameters.copyState().toXmlString(),
               "Phase Check Compare PRE did not overlay the input or changed audio parameters");
        std::cout<<"Phase Check at "<<reference<<" Hz: PRE "<<pre.degrees<<" / POST "<<post.degrees<<" degrees\n";
        if (const auto* path=std::getenv("BASSDEAMON_PHASE_CHECK_PREVIEW")) {
            gui->setSize(1200,870);
            const auto image=gui->createComponentSnapshot(gui->getLocalBounds(),true);
            auto stream=juce::File(juce::String::fromUTF8(path)).createOutputStream();
            juce::PNGImageFormat format;
            ensure(stream && stream->setPosition(0) && stream->truncate().wasOk() &&
                   format.writeImageToStream(image,*stream),"Phase Check preview could not be saved");
        }
        gui->scopeCompareButton.onClick();
        ensure(tracePixels()[2]==0,"Phase Check Compare PRE did not hide the input again");
        set("phase.on",0);
        set("duck.peak",0);set("duck.on",1);set("duck.amount",10);set("duck.attack",0);set("unmask.on",1);
        const auto sweptSettings=processor->parameters.copyState().toXmlString();
        play(true);
        ensure(gui->phaseCheckIsCurrent(gui->visibleScope.phaseCheck) &&
               std::abs(gui->visibleScope.phaseCheck.degrees)>90 &&
               sweptSettings==processor->parameters.copyState().toXmlString(),
               "Phase Check failed to measure a pitch-swept kick after Duck and Unmask");
        std::cout<<"PASS Phase Check and Compare PRE measure the real bass before and after manual rotation\n";
    }
    // Changing the display must leave every output sample and every audio
    // parameter untouched, including adaptive processors and Auto Gain.
    {
        BassDeamonProcessor a,b;
        const auto configure=[](BassDeamonProcessor& processor){
            auto l=processor.getBusesLayout();l.inputBuses.set(1,juce::AudioChannelSet::mono());ensure(processor.setBusesLayout(l),"Null test layout");
            for(const char* id:{"glue.on","phase.on","unmask.on","tube.on","glue.agc","phase.agc","unmask.agc"})processor.parameters.getParameter(id)->setValueNotifyingHost(1);
            auto* delay=processor.parameters.getParameter("phase.delay");delay->setValueNotifyingHost(delay->convertTo0to1(1.375f));processor.prepareToPlay(48000,256);
        };configure(a);configure(b);
        std::unique_ptr<BassDeamonEditor> gui(static_cast<BassDeamonEditor*>(a.createEditor()));gui->stopTimer();
        const auto before=a.parameters.copyState().toXmlString();
        juce::AudioBuffer<float> x(3,256),y(3,256);juce::MidiBuffer midi;
        for(int block=0;block<360;++block){
            if(block<120){
                if(block%2==0)gui->spectrumPre.onClick();
                else gui->spectrumPost.onClick();
            } else {
                if(block==120) {
                    gui->scopeTab.onClick();
                    gui->phaseCheckButton.setToggleState(true,juce::dontSendNotification);
                    gui->phaseCheckButton.onClick();
                }
                gui->scopeCompareButton.onClick();
            }
            if(block%30==0)gui->analyzerRefresh.setValue(3.5+(block/30)*2,juce::sendNotificationSync);
            for(int n=0;n<256;++n){const double t=(block*256+n)/48000.;const float bass=float(.3*std::sin(2*bassdeamon::pi*55*t)+.08*std::sin(2*bassdeamon::pi*110*t));
                x.setSample(0,n,bass);x.setSample(1,n,bass*.85f);x.setSample(2,n,float(.5*std::exp(-std::fmod(t,.5)*25)*std::sin(2*bassdeamon::pi*57*t)));}
            y.makeCopyOf(x);a.processBlock(x,midi);b.processBlock(y,midi);
            for(int c=0;c<2;++c)ensure(std::memcmp(x.getReadPointer(c),y.getReadPointer(c),256*sizeof(float))==0,"PRE/POST click changes actual audio");
            if(block%6==0)gui->refreshVisuals(block*256/48.);
        }
        ensure(a.parameters.copyState().toXmlString()==before,"PRE/POST modified host parameters");
        gui->phaseScopeButton.setToggleState(true,juce::dontSendNotification);
        gui->phaseScopeButton.onClick();
        ensure(gui->scopeChannel.getSelectedId()==2&&a.phaseScopeEnabled.load(),"Phase comparison must select mono");
        gui->scopeChannel.setSelectedId(1,juce::sendNotificationSync);
        ensure(gui->showScope&&!gui->phaseScopeButton.getToggleState()&&!a.phaseScopeEnabled.load(),
               "Stereo selection must return to independent L/R sums");
        const auto& scope=gui->visibleScope;
        ensure(scope.completed>0&&scope.high[bassdeamon::BeatScope::postLeft]!=scope.high[bassdeamon::BeatScope::postRight],
               "Stereo Scope failed to retain the distinct left and right audio");
        a.setAnalyzerRefreshHz(60);
        ensure(a.analyzerRefreshHz()==60,"Spectrum refresh must accept 60 fps");

        a.setRawTheme(true);
        a.setAnalyzerRefreshHz(7.5);a.setSpectrumView(0);juce::MemoryBlock state;a.getStateInformation(state);b.setStateInformation(state.getData(),int(state.getSize()));
        ensure(b.spectrumView()==0&&b.analyzerRefreshHz()==7.5,"Local visual view/rate not recalled");
        ensure(b.usesRawTheme(),"Raw theme was not recalled");
        auto oldXml=juce::AudioProcessor::getXmlFromBinary(state.getData(),int(state.getSize()));
        ensure(oldXml!=nullptr,"Saved state was invalid");
        oldXml->removeAttribute("visualAnalyzerHz");
        oldXml->removeAttribute("visualRawTheme");
        oldXml->setAttribute("visualAnalyzerRate",3);
        juce::AudioProcessor::copyXmlToBinary(*oldXml,state);
        b.setStateInformation(state.getData(),int(state.getSize()));
        ensure(b.usesRawTheme(),"States without a theme must use approved Raw default");
        ensure(b.analyzerRefreshHz()==4,"Legacy 4 fps analyzer rate did not migrate");
        a.setRawTheme(false);a.getStateInformation(state);
        b.setStateInformation(state.getData(),int(state.getSize()));
        ensure(!b.usesRawTheme(),"Explicit Classic choice must survive recall");
        std::cout<<"PASS PRE/POST null test: 184320 identical audio samples across 360 real button clicks, with active processors and AGC; host parameters unchanged\n";
    }
    BassDeamonProcessor p;auto layout=p.getBusesLayout();
    layout.inputBuses.set(0,juce::AudioChannelSet::mono());layout.outputBuses.set(0,juce::AudioChannelSet::mono());layout.inputBuses.set(1,juce::AudioChannelSet::mono());
    ensure(p.setBusesLayout(layout),"GUI test layout");p.prepareToPlay(48000,256);
    ensure(p.getSampleRate()==48000,"Prepared processor has an invalid transport sample rate");
    TestPlayHead host;p.setPlayHead(&host);
    const auto set=[&](const char* id,float value){auto* param=p.parameters.getParameter(id);param->setValueNotifyingHost(param->convertTo0to1(value));};
    const auto get=[&](const char* id){return p.parameters.getRawParameterValue(id)->load();};
    std::unique_ptr<BassDeamonEditor> editor(static_cast<BassDeamonEditor*>(p.createEditor()));editor->stopTimer();
    double visualClock=0;const auto visualTick=[&]{visualClock+=1000./30;editor->refreshVisuals(visualClock);};
    // Real JUCE gestures and APVTS undo, including intermediate drag values.
    p.refreshHistory();p.undoManager.clearUndoHistory();
    const float originalDrive=get("tube.drive");
    juce::ParameterAttachment drive(*p.parameters.getParameter("tube.drive"),[](float){},&p.undoManager);
    drive.beginGesture();
    for(float value:{3.f,8.f,13.f}){drive.setValueAsPartOfGesture(value);p.refreshHistory();}
    drive.endGesture();p.refreshHistory();visualTick();
    ensure(editor->undoButton.isEnabled(),"Undo button disabled after gesture");
    editor->undoButton.onClick();ensure(std::abs(get("tube.drive")-originalDrive)<.001,"Undo did not group entire knob gesture");
    ensure(editor->redoButton.isEnabled(),"Redo unavailable after undo");
    editor->redoButton.onClick();ensure(std::abs(get("tube.drive")-13)<.001,"Redo did not restore knob value");
    editor->undoButton.onClick();drive.setValueAsCompleteGesture(5);p.refreshHistory();
    ensure(!p.canRedo(),"New edit failed to discard redo branch");
    drive.setValueAsCompleteGesture(7);drive.setValueAsCompleteGesture(9);
    ensure(p.undoEdit()&&std::abs(get("tube.drive")-7)<.001,"Rapid consecutive gestures were merged");
    ensure(p.undoEdit()&&std::abs(get("tube.drive")-5)<.001,"Rapid gesture undo lost previous value");
    const auto beforePreset=p.parameters.copyState().toXmlString();
    p.loadStartingPoint(3);const auto afterPreset=p.parameters.copyState().toXmlString();
    ensure(beforePreset!=afterPreset&&p.undoEdit(),"Starting point not undoable");
    ensure(p.parameters.copyState().toXmlString()==beforePreset,"Undo did not restore complete preset state");
    ensure(p.redoEdit()&&p.parameters.copyState().toXmlString()==afterPreset,"Preset redo incomplete");
    p.loadStartingPoint(0);p.refreshHistory();p.undoManager.clearUndoHistory();
    juce::MemoryBlock cleanState;p.getStateInformation(cleanState);
    drive.setValueAsCompleteGesture(12);p.refreshHistory();ensure(p.canUndo(),"History lost edit");
    p.setStateInformation(cleanState.getData(),int(cleanState.getSize()));p.refreshHistory();
    ensure(!p.canUndo()&&!p.canRedo(),"State recall retained stale undo history");
    juce::AudioProcessLoadMeasurer calibration;calibration.reset(48000,480);
    for(int n=0;n<100;++n)calibration.registerRenderTime(5,480);
    ensure(std::abs(calibration.getLoadAsPercentage()-50)<.01,"CPU meter denominator/calibration wrong");
    calibration.registerRenderTime(20,480);ensure(calibration.getXRunCount()==1,"CPU over-budget count missing");
    calibration.reset();ensure(calibration.getLoadAsPercentage()==0&&calibration.getXRunCount()==0,"CPU reset failed");
    ensure(editor->attenuationKnob->isVisible()&&editor->unmaskBands->isVisible(),"Unmask attenuation or band count missing");
    editor->attenuationKnob->slider.setValue(11.7,juce::sendNotificationSync);
    ensure(std::abs(get("unmask.attenuation")-11.7f)<.001,"Typed attenuation does not reach DSP parameter");
    ensure(editor->attenuationKnob->slider.getTextFromValue(11.7).contains("-11.7"),"Attenuation readout missing minus sign");
    ensure(std::abs(editor->attenuationKnob->slider.getValueFromText("-9.3 dB")-9.3)<.001,"Negative dB typing parsed incorrectly");
    ensure(p.undoEdit()&&std::abs(get("unmask.attenuation")-6)<.001,"Attenuation undo failed");
    ensure(p.redoEdit()&&std::abs(get("unmask.attenuation")-11.7f)<.001,"Attenuation redo failed");
    ensure(!editor->compareScopePre,"Scope should default to POST only");ensure(get("view.range")==0,"Spectrum must default 0-1000");
    editor->scopeTab.onClick();
    ensure(editor->face.getComponentAt(editor->scopeCompareButton.getBounds().getCentre())==&editor->scopeCompareButton,"COMPARE PRE hit target covered");
    const auto stateBeforeScopeCompare=p.parameters.copyState().toXmlString();
    editor->scopeCompareButton.onClick();
    ensure(editor->compareScopePre&&editor->scopeCompareButton.getToggleState(),"COMPARE PRE must show the overlay");
    editor->scopeCompareButton.onClick();
    ensure(!editor->compareScopePre&&!editor->scopeCompareButton.getToggleState(),"COMPARE PRE must restore POST only");
    ensure(p.parameters.copyState().toXmlString()==stateBeforeScopeCompare,"COMPARE PRE changed audio parameters");
    editor->analyzerTab.onClick();
    ensure(editor->spectrumIsPost(),"Spectrum must default to POST");
    editor->analyzerRefresh.setValue(6.5,juce::sendNotificationAsync);
    visualTick();
    ensure(editor->analyzerRefresh.getValue()==6.5,"Timer overwrote a pending RATE edit");
    editor->analyzerRefresh.setValue(12.5,juce::sendNotificationSync);
    ensure(p.analyzerRefreshHz()==12.5,"RATE edit did not reach processor");
    p.setAnalyzerRefreshHz(8);visualTick();
    ensure(editor->analyzerRefresh.getValue()==8,"RATE recall did not update slider");
    for(auto* button:{&editor->spectrumPre,&editor->spectrumPost})
        ensure(editor->face.getComponentAt(button->getBounds().getCentre())==button,"Spectrum selector hit target covered");
    const auto inColumn=[](const juce::Component& component,int x) {
        const auto bounds=component.getBounds();
        return bounds.getX()>=x && bounds.getRight()<=x+374;
    };
    ensure(inColumn(*editor->control("glue.amount"),24)&&
           inColumn(*editor->control("duck.amount"),413)&&
           inColumn(*editor->attenuationKnob,802),"Expected GLUE / DUCK / UNMASK");
    set("duck.peak",0);
    editor->refreshDisplayPage();
    editor->duckAdvanced.onClick();
    auto* duckAttack=static_cast<BassDeamonEditor::Knob*>(editor->control("duck.attack"));
    auto* duckRelease=static_cast<BassDeamonEditor::Knob*>(editor->control("duck.release"));
    auto* duckReleaseNote=editor->control("duck.releaseNote");
    ensure(duckAttack->isVisible()&&duckRelease->isVisible()&&
           inColumn(*duckRelease,413)&&!duckReleaseNote->isVisible()&&
           editor->control("duck.lowHz")->getRight()+10<=duckAttack->getX()&&
           duckAttack->getRight()+10<=duckRelease->getX()&&
           duckAttack->slider.getSliderStyle()==juce::Slider::RotaryHorizontalVerticalDrag&&
           duckRelease->slider.getSliderStyle()==juce::Slider::RotaryHorizontalVerticalDrag,
           "Advanced Duck timing knobs are missing or outside the middle column");
    set("duck.timing",1);
    editor->refreshDisplayPage();
    ensure(duckAttack->isVisible()&&!duckRelease->isVisible()&&duckReleaseNote->isVisible()&&
           duckRelease->getBounds().contains(duckReleaseNote->getBounds()),
           "Synced Duck release should replace the release knob with the note selector");
    set("duck.timing",0);
    editor->refreshDisplayPage();
    editor->duckAdvanced.onClick();
    const auto showUnmaskAdvanced=[&](bool visible){
        editor->unmaskAdvanced.setToggleState(visible,juce::dontSendNotification);
        editor->unmaskAdvanced.onClick();
    };
    const auto unmaskPageState=p.parameters.copyState().toXmlString();
    ensure(get("unmask.agc")==1&&get("unmask.track")==1,
           "UNMASK should start with Auto Gain and Auto Focus on");
    ensure(editor->unmaskDelta->isVisible(),"DELTA is missing from the main UNMASK page");
    const auto mainDeltaBounds=editor->unmaskDelta->getBounds();
    ensure(!editor->focusMin.isVisible()&&!editor->unmaskAttackKnob->isVisible(),
           "Advanced controls should be hidden on the main UNMASK page");
    ensure(!editor->unmaskChannel->isVisible()&&!editor->frequencyKnob->isVisible(),
           "Main UNMASK page should keep channel in Advanced and hide manual frequency in Auto Focus");
    showUnmaskAdvanced(true);
    ensure(editor->unmaskDelta->isVisible()&&editor->unmaskDelta->getBounds()!=mainDeltaBounds,
           "DELTA should remain accessible on the Advanced page");
    ensure(editor->focusMin.isVisible()&&editor->focusMax.isVisible()&&editor->unmaskAttackKnob->isVisible()&&
           inColumn(editor->focusMin,802)&&inColumn(*editor->unmaskAttackKnob,802),
           "Auto Focus range and attack are missing from Advanced");
    ensure(!editor->attenuationKnob->isVisible()&&editor->unmaskChannel->isVisible(),
           "Main controls are still visible on Advanced");
    showUnmaskAdvanced(false);
    ensure(p.parameters.copyState().toXmlString()==unmaskPageState,"UNMASK page changed audio parameters");
    set("unmask.track",0);visualTick();
    ensure(editor->frequencyKnob->isVisible(),"Manual Focus frequency is missing");
    set("unmask.track",1);visualTick();
    // Arbitrary typed values, not the former fixed frequency presets.
    editor->spectrumMin.setValue(37.5,juce::sendNotificationSync);
    editor->spectrumMax.setValue(437.25,juce::sendNotificationSync);
    const auto limits=editor->spectrumLimits();
    ensure(std::abs(limits[0]-37.5)<.01&&std::abs(limits[1]-437.25)<.01,"Arbitrary spectrum limits not attached");
    editor->visualPre.fill(-120);editor->visualPost.fill(-120);editor->visualKick.fill(-120);
    const size_t overlapBin=size_t(std::round(75.*bassdeamon::RelationAnalyzer::fftSize/48000.));
    editor->visualPre[overlapBin]=editor->visualPost[overlapBin]=editor->visualKick[overlapBin]=-12;
    const auto redInSpectrum=[&]{
        const auto image=editor->face.createComponentSnapshot({72,190,1070,160});int red=0;
        for(int y=0;y<image.getHeight();++y)for(int x=0;x<image.getWidth();++x){const auto c=image.getPixelAt(x,y);
            if(c.getRed()>c.getGreen()*1.6&&c.getRed()>c.getBlue()*1.6&&c.getRed()>50)++red;
        }
        return red;
    };
    // Select via real buttons, then inject deterministic analysis levels to
    // exercise the renderer independently of its smoothing/FFT settling time.
    editor->spectrumDisplay.residualReady=true;
    editor->spectrumDisplay.paired[1][overlapBin]=-12;
    editor->spectrumDisplay.maskPost[overlapBin]=1;
    editor->spectrumPre.onClick();
    editor->visualPre[overlapBin]=editor->visualKick[overlapBin]=-12;
    ensure(!editor->spectrumIsPost()&&editor->spectrumPre.getToggleState(),"PRE selector did not switch view");
    ensure(redInSpectrum()==0,"PRE displayed a collision marker");
    editor->spectrumPost.onClick();editor->visualPost[overlapBin]=editor->visualKick[overlapBin]=-12;
    ensure(editor->spectrumIsPost()&&editor->spectrumPost.getToggleState(),"POST selector did not switch view");
    ensure(redInSpectrum()>20,"POST collision bands missing");
    const auto lower=editor->face.createComponentSnapshot({72,240,1070,27});int lowerRed=0;
    for(int y=0;y<lower.getHeight();++y)for(int x=0;x<lower.getWidth();++x){const auto colour=lower.getPixelAt(x,y);
        if(colour.getRed()>colour.getGreen()*1.6&&colour.getRed()>colour.getBlue()*1.6&&colour.getRed()>50)++lowerRed;}
    ensure(lowerRed<150,"Collision indicator filled unrelated lower spectrum");
    editor->visualPost.fill(-120);editor->spectrumDisplay.maskPost.fill(0);
    ensure(redInSpectrum()==0,"POST collision bands incorrectly use PRE");
    BassDeamonEditor::UserToggle* added=nullptr;
    for(auto& sw:editor->switches)if(sw->button.getComponentID()=="tube.audition")added=&sw->button;
    ensure(added!=nullptr,"Missing Saturation Delta GUI control");
    ensure(editor->face.getComponentAt(added->getBounds().getCentre())==added,"Saturation Delta hit target covered");
    // Merely opening the GUI must not make automation or state recall turn
    // Tube on, clear DELTA, or produce a different sound from a closed editor.
    set("tube.audition",1);
    ensure(get("tube.on")==0,"GUI notification silently enabled automated Tube");
    set("tube.audition",0);
    const auto clickAdded=[&]{added->internalClickCallback(juce::ModifierKeys{});};
    set("unmask.delta",1);p.refreshHistory();clickAdded();p.refreshHistory();
    ensure(get("tube.audition")==1,"GUI click did not set Tube audition");
    ensure(get("tube.on")==1&&get("unmask.delta")==0,"Tube audition did not enable generator and clear DELTA");
    ensure(p.undoEdit()&&get("tube.audition")==0&&get("tube.on")==0&&get("unmask.delta")==1,"Compound monitor edit did not undo together");
    ensure(p.redoEdit()&&get("tube.audition")==1&&get("tube.on")==1&&get("unmask.delta")==0,"Compound monitor redo incomplete");
    set("glue.on",0);set("unmask.on",0);set("tube.drive",18);set("tube.amount",1);
    juce::AudioBuffer<float> buffer(2,256);juce::MidiBuffer midi;double output=0;
    // End-to-end: actual processor -> SPSC -> FFT -> visible POST markers.
    // No manually assigned FFT levels/maps in this regression test.
    juce::MemoryBlock audioState;p.getStateInformation(audioState);
    set("tube.on",0);set("tube.audition",0);set("unmask.on",0);set("phase.on",0);set("glue.on",0);
    editor->analyzer.prepare(48000);bassdeamon::AnalysisFrame discarded;while(p.analysisQueue.pop(discarded)){}
    int postHits=0;bool postPainted=false;
    for(int b=0;b<240;++b){for(int n=0;n<256;++n){const double t=(b*256+n)/48000.,since=std::fmod(t,.5);
        buffer.setSample(0,n,float(.3*std::sin(2*bassdeamon::pi*75*t)+.12*std::sin(2*bassdeamon::pi*150*t)));
        const double envelope=since<.020?std::pow(std::sin(bassdeamon::pi*since/.020),2):0;
        buffer.setSample(1,n,float(.012*envelope*std::sin(2*bassdeamon::pi*75*t)));}
        host.time=b*256/48000.;p.processBlock(buffer,midi);
        if(b%6==0){visualTick();
            if(editor->analyzer.summary().regions){
                ++postHits;
                editor->spectrumPre.onClick();ensure(redInSpectrum()==0,"Real PRE trace displayed a residual");
                editor->spectrumPost.onClick();postPainted|=redInSpectrum()>10;
            }
            const auto unrelated=size_t(std::round(150.*bassdeamon::RelationAnalyzer::fftSize/48000.));
            ensure(editor->analyzer.maskPost[unrelated]<.12f,"Real GUI marks bass-only harmonic");
        }
    }
    ensure(postHits>0&&postPainted,"Real short/quiet kick has no visible POST collision");
    // After a real 20 dB Unmask reduction, both views keep their traces and
    // the residual disappears at the selected slow display rate.
    p.setAnalyzerRefreshHz(4);set("unmask.controlDb",1);set("unmask.attenuation",20);set("unmask.on",1);
    set("unmask.track",0);set("unmask.frequency",75);set("unmask.agc",0);set("output.trim",0);
    editor->analyzer.prepare(48000);editor->spectrumDisplay.reset();while(p.analysisQueue.pop(discarded)){}
    for(int b=0;b<360;++b){for(int n=0;n<256;++n){const float value=float(.4*std::sin(2*bassdeamon::pi*75*(b*256+n)/48000.));buffer.setSample(0,n,value);buffer.setSample(1,n,value);}
        host.time=b*256/48000.;p.processBlock(buffer,midi);if(b%6==0)visualTick();}
    std::cout<<"20 dB / 4 fps renderer: measured score="<<editor->analyzer.maskPost[overlapBin]
        <<" shown score="<<editor->spectrumDisplay.maskPost[overlapBin]<<'\n';
    ensure(editor->visualPre[overlapBin]>-12&&editor->spectrumDisplay.maskPost[overlapBin]<.12f,"Slow POST display ignores actual 20 dB reduction");
    editor->spectrumPost.onClick();ensure(redInSpectrum()==0,"POST still paints red after real 20 dB cut");
    ensure(std::abs(editor->unmaskDisplay.shown.gainDb(75,48000)+20)<.2,
           "POST response snapshot did not receive the applied 20 dB filter");
    ensure(!editor->unmaskPaths[0].isEmpty(),"POST does not paint the live UNMASK curve");
    editor->spectrumPre.onClick();ensure(redInSpectrum()==0,"PRE still reports a resolved collision");
    editor->spectrumHold.setToggleState(true,juce::dontSendNotification);
    set("unmask.on",0);
    for(int b=0;b<40;++b){buffer.clear();p.processBlock(buffer,midi);visualTick();}
    ensure(std::abs(editor->unmaskDisplay.shown.gainDb(75,48000)+20)<.2,
           "HOLD did not freeze the UNMASK response");
    editor->spectrumHold.setToggleState(false,juce::dontSendNotification);
    editor->spectrumHold.onClick();
    for(int b=0;b<30;++b){buffer.clear();p.processBlock(buffer,midi);visualTick();}
    ensure(std::abs(editor->unmaskDisplay.shown.gainDb(75,48000))<.05,
           "Live response did not clear after disabling UNMASK");
    // A fixed PRE overlap disappears from the POST readout when Duck alone
    // clears it. Dry audition of the same signals cannot resurrect the marker.
    editor->spectrumPost.onClick();
    set("duck.multiband",0);set("duck.amount",18);set("duck.attack",0);
    set("duck.on",0);
    int steadySample=0;
    const auto steady=[&](int blocks,float kickLevel=.4f) {
        for (int b=0;b<blocks;++b) {
            for (int n=0;n<256;++n,++steadySample) {
                const float wave=float(std::sin(2*bassdeamon::pi*75*steadySample/48000.));
                buffer.setSample(0,n,.17f*wave);buffer.setSample(1,n,kickLevel*wave);
            }
            host.time=double(steadySample)/48000.;p.processBlock(buffer,midi);
            if (b%6==0) visualTick();
        }
    };
    steady(200);
    ensure(editor->spectrumDisplay.residualReady&&editor->spectrumDisplay.maskPost[overlapBin]>.5f,
           "POST did not display shared frequencies before the Duck reduction");
    set("duck.on",1);steady(200);
    ensure(editor->visualPre[overlapBin]>-19&&editor->spectrumDisplay.residualReady&&
           editor->spectrumDisplay.maskPost[overlapBin]<.12f&&editor->analyzer.summary().regions==0,
           "POST counted the band that Duck had already cleared");
    p.compareDry.store(true);steady(128);
    ensure(!editor->spectrumDisplay.residualReady&&editor->analyzer.summary().regions==0&&redInSpectrum()==0,
           "Dry audition was measured as a processed collision");
    p.compareDry.store(false);steady(200);
    ensure(editor->spectrumDisplay.residualReady&&editor->analyzer.summary().regions==0,
           "POST measurement did not resume on the Duck output after audition");
    std::cout<<"PASS POST residual cleared by Duck alone, PRE reference and dry audition\n";
    steady(240,.02f);
    ensure(std::abs(p.duckReduction.load()-18)<.05f
           && std::abs(editor->visualPost[overlapBin]-editor->visualPre[overlapBin]+18)<.3f,
           "The POST analyzer did not reflect the Full Band Duck cut on a quiet sidechain");
    set("duck.multiband",1);set("duck.lowHz",150);
    steady(240,.02f);
    ensure(std::abs(p.duckReduction.load()-18)<.05f
           && std::abs(editor->visualPost[overlapBin]-editor->visualPre[overlapBin]+16.28)<.3f,
           "The POST analyzer did not reflect the Low Band Duck cut on a quiet sidechain");
    set("duck.multiband",0);
    std::cout<<"PASS POST analyzer measures Full Band and Low Band Duck with a quiet sidechain\n";
    // The full-band Duck brings the bass under the kick before Unmask.
    set("duck.on",1);set("duck.amount",9);set("duck.attack",1);
    set("unmask.on",1);set("unmask.track",1);set("unmask.bands",1);
    set("unmask.attenuation",24);set("unmask.attack",1);
    set("unmask.kickReferenceHz",60);set("unmask.focusMinHz",30);set("unmask.focusMaxHz",250);
    editor->spectrumPost.onClick();
    for (int b = 0; b < 420; ++b) {
        for (int n = 0; n < 256; ++n) {
            const double t = (b*256+n)/48000.;
            const double tone = std::sin(2*bassdeamon::pi*120*t);
            buffer.setSample(0,n,float(.30*tone));
            buffer.setSample(1,n,float(.22*tone));
        }
        host.time = b*256/48000.;
        p.processBlock(buffer,midi);
        if (b%6 == 0) visualTick();
    }
    ensure(editor->unmaskDisplay.shown.centreHz==0,
           "POST shows a cut after Duck already brought the bass below the kick");

    set("duck.peak",1);
    set("duck.peakCeiling",-3);
    // A light, steady Peak Duck cut (about 2 dB) keeps the bass just above
    // the kick at both deliberately close levels.
    set("duck.peakRange",30);
    set("duck.peakMaxCut",float(bassdeamon::unlimitedPeakDuckCutDb));
    set("unmask.kickReferenceHz",55);
    for (int b = 0; b < 560; ++b) {
        for (int n = 0; n < 256; ++n) {
            const double t = (b*256+n)/48000.;
            const double root = std::sin(2*bassdeamon::pi*55*t);
            const double residual = std::sin(2*bassdeamon::pi*116*t);
            buffer.setSample(0,n,float(.30*root + .32*residual));
            buffer.setSample(1,n,float(.22*root + .24*residual));
        }
        host.time = (420+b)*256/48000.;
        p.processBlock(buffer,midi);
        if (b%6 == 0) visualTick();
    }
    const auto& dualBell = editor->unmaskDisplay.shown;
    auto centres = dualBell.bandCentres();
    std::sort(centres.begin(), centres.end());
    ensure(std::abs(centres[2]-55)<1.5 && std::abs(centres[3]-116)<1.5
           && dualBell.gainDb(116,48000)<-.1,
           "POST curve did not show both applied Unmask filters after Peak Duck");
    std::cout<<"PASS POST shows the learned root and off-harmonic residual at "
             <<dualBell.centreHz<<" and "<<dualBell.upperCentreHz<<" Hz after Peak Duck\n";
    p.setStateInformation(audioState.getData(),int(audioState.getSize()));visualTick();
    for(int b=0;b<200;++b){host.time=b*256/48000.;for(int n=0;n<256;++n){buffer.setSample(0,n,float(.6*std::sin(2*bassdeamon::pi*75*(b*256+n)/48000.)));buffer.setSample(1,n,0);}
        p.processBlock(buffer,midi);if(b>100)output+=buffer.getRMSLevel(0,0,256);visualTick();}
    ensure(std::isfinite(p.cpuLoad.getLoadAsPercentage())&&p.cpuLoad.getLoadAsPercentage()>0,"Real callback CPU not measured");
    ensure(editor->cpuLabel.getText().contains("DSP CPU")&&editor->cpuLabel.getText().contains("ANALYZER"),"CPU display missing");
    ensure(output>1,"GUI audition path has no added audio");ensure(p.tubeAddedDb.load()>-50,"GUI added signal meter missing");
    editor->scopeTab.onClick();
    const auto greenInScope=[&]{
        const auto image=editor->face.createComponentSnapshot({48,editor->scopeCompareButton.getY()+32,1104,201});
        int count=0;
        for(int y=0;y<image.getHeight();++y)for(int x=0;x<image.getWidth();++x){const auto c=image.getPixelAt(x,y);
            if(c.getGreen()>c.getRed()*1.4&&c.getGreen()>c.getBlue()*1.05)++count;
        }
        return count;
    };
    ensure(greenInScope()>10,"Scope did not draw actual POST waveform by default");
    editor->scopeCompareButton.onClick();
    ensure(greenInScope()>10,"COMPARE PRE hid the POST waveform");
    editor->scopeCompareButton.onClick();
    ensure(greenInScope()>10,"POST waveform disappeared after disabling the overlay");
    editor->analyzerTab.onClick();
    editor->scopeTab.onClick();
    editor->spectrumHold.setToggleState(true,juce::dontSendNotification);
    for (int c=0;c<buffer.getNumChannels();++c)
        for (int n=0;n<buffer.getNumSamples();++n) buffer.setSample(c,n,.125f);
    p.processBlockBypassed(buffer,midi);
    const auto queued=p.analysisQueue.pending();
    p.processBlockBypassed(buffer,midi);
    ensure(p.analysisQueue.pending()==queued,"Host bypass fed the analyzer queue");
    ensure(buffer.getSample(0,255)==.125f,"Host bypass changed the bass");
    visualTick();
    ensure(editor->visualBypassed&&!editor->spectrumDisplay.ready&&editor->visibleScope.completed==0,
           "Host bypass did not clear the displays, including HOLD");
    editor->spectrumHold.setToggleState(false,juce::dontSendNotification);
    set("global.on",0);
    p.processBlock(buffer,midi);visualTick();
    ensure(editor->visualBypassed && p.analysisQueue.pending()==0,"Power off sent audio to the display");
    set("global.on",1);
    for (int b=0;b<260;++b) {
        host.time=b*256/48000.;
        for (int n=0;n<256;++n) buffer.setSample(0,n,float(.3*std::sin(2*bassdeamon::pi*60*(b*256+n)/48000.)));
        p.processBlock(buffer,midi);
        if (b%6==0) visualTick();
    }
    ensure(!editor->visualBypassed&&editor->visibleScope.completed>0,"Scope did not resume after bypass");
    editor->analyzerTab.onClick();
    const auto frozen=editor->spectrumDisplay.revision;
    editor->spectrumHold.setToggleState(true,juce::dontSendNotification);
    for(int b=0;b<70;++b){buffer.clear();p.processBlock(buffer,midi);visualTick();}
    ensure(editor->spectrumDisplay.revision==frozen,"Spectrum HOLD did not freeze the display");
    editor->spectrumHold.setToggleState(false,juce::dontSendNotification);
    editor->spectrumHold.onClick();
    clickAdded();set("tube.on",0);
    // Test real parameter attachments, not a decorative timing display.
    for(auto& choice:editor->choices)if(choice->box.getComponentID()=="glue.timing")choice->box.setSelectedId(3,juce::sendNotificationSync);
    ensure(get("glue.timing")==2,"GLUE SYNC selector attachment");
    set("glue.attackMs",17);set("unmask.timing",1);set("unmask.attack",7);
    set("glue.releaseNote",4);host.bpm=90;buffer.clear();p.processBlock(buffer,midi);visualTick();
    ensure(std::abs(p.glueRelease.load()-60000.f/90)<.01,"GLUE timing ignores host tempo");
    ensure(std::abs(p.glueAttack.load()-17)<.01&&std::abs(p.unmaskAttack.load()-7)<.01,"SYNC changed manual attack");
    showUnmaskAdvanced(true);
    ensure(editor->glueAttackSlider.isVisible()&&editor->unmaskAttackKnob->isVisible(),"SYNC hid millisecond attack controls");
    ensure(!editor->glueReleaseSlider.isVisible()&&!editor->unmaskReleaseKnob->isVisible(),"SYNC retained manual release controls");
    bool glueRelease=false,unmaskRelease=false;
    for(auto& choice:editor->choices){const auto id=choice->box.getComponentID();
        ensure(id!="glue.attackNote"&&id!="unmask.attackNote","Attack note selector still present");
        if(id=="glue.releaseNote")glueRelease=choice->box.isVisible();
        if(id=="unmask.releaseNote")unmaskRelease=choice->box.isVisible();
    }
    ensure(glueRelease&&unmaskRelease,"SYNC release note selectors missing");
    showUnmaskAdvanced(false);
    // View selection and exact limits survive save/recall.
    p.setSpectrumView(2);
    ensure(p.spectrumView()==1,"Legacy overlay view did not migrate to POST");
    editor->spectrumPre.onClick();
    set("unmask.stereoMode",2);set("unmask.focusMinHz",40);set("unmask.focusMaxHz",100);
    juce::MemoryBlock viewState;p.getStateInformation(viewState);
    p.setSpectrumView(1);set("view.maxHz",1000);set("unmask.stereoMode",0);set("unmask.focusMinHz",30);set("unmask.focusMaxHz",250);
    p.setStateInformation(viewState.getData(),int(viewState.getSize()));
    ensure(p.spectrumView()==0&&std::abs(get("view.maxHz")-437.25)<.01,"PRE state recall failed");
    ensure(get("unmask.stereoMode")==2&&get("unmask.focusMinHz")==40&&get("unmask.focusMaxHz")==100,"UNMASK mode/range state recall failed");
    set("unmask.stereoMode",0);set("unmask.focusMinHz",30);set("unmask.focusMaxHz",250);
    set("glue.timing",0);set("unmask.delta",0);
    editor->phaseAdvanced.onClick();
    ensure(editor->face.getComponentAt(editor->learn.getBounds().getCentre())==&editor->learn,"Learn hit target covered");
    {
        auto& rotation=editor->rotationKnob->slider;
        ensure(editor->rotationKnob->isVisible() && rotation.getMinimum()==-180 && rotation.getMaximum()==180,
               "Advanced rotation did not use the full signed range");
        const auto oldReference=p.phaseReferenceHz.load();
        const auto oldProcessingReference=p.phaseProcessingReferenceHz.load();
        const auto oldDetected=p.detectedKickHz.load();
        const auto oldAutoReference=p.phaseReferenceAutomatic.load();
        p.phaseReferenceAutomatic.store(true);
        p.acceptKickReference(92);
        editor->phaseAngleAttachment->sendInitialUpdate();
        const double physicalReference=p.phaseProcessingReferenceHz.load();
        const auto setDial=[&](double angle) {
            rotation.setValue(angle,juce::sendNotificationSync);
            const auto stored=bassdeamon::phaseDegreesAtReference(angle,92,physicalReference,48000.);
            ensure(std::abs(get("phase.angle")-stored)<.002 && std::abs(rotation.getValue()-angle)<.051
                   && std::abs(editor->phaseAngle.getValue()-angle)<.051,
                   "Phase dial endpoint, readout and host parameter disagree");
        };
        setDial(180);setDial(-180);setDial(-156.2);setDial(156.2);
        const auto beforeTyping=get("phase.angle");
        p.refreshHistory();
        editor->phaseAngle.setValue(editor->phaseAngle.getValueFromText("180"),juce::sendNotificationSync);
        ensure(std::abs(rotation.getValue()-180)<.051,"Typed angle did not reach the Advanced knob");
        ensure(p.undoEdit() && std::abs(get("phase.angle")-beforeTyping)<.002
               && std::abs(rotation.getValue()-156.2)<.051,"Phase knob edit did not undo");
        set("phase.rotate",1);
        editor->refreshDisplayPage();
        ensure(editor->legacyRotationKnob->isVisible() && editor->rotationKnob->isVisible(),
               "An existing legacy all-pass hid the full signed rotation");
        p.phaseReferenceHz.store(oldReference);
        p.phaseProcessingReferenceHz.store(oldProcessingReference);
        p.detectedKickHz.store(oldDetected);
        p.phaseReferenceAutomatic.store(oldAutoReference);
        editor->phaseAngleAttachment->sendInitialUpdate();
        std::cout << "PASS real Phase Rotation reaches both 180 degree endpoints, follows REF and supports Undo\n";
    }
    set("phase.angle",165);set("phase.rotate",1);p.refreshHistory();
    const float angleBeforeLearn=get("phase.angle");
    const float delayBeforeLearn=get("phase.delay"),invertBeforeLearn=get("phase.invert");
    host.playing=false;
    editor->learn.onClick();
    for(int b=0;b<800;++b){buffer.clear();p.processBlock(buffer,midi);}
    ensure(p.learnStatus.load()==7,"PHASE consumed stopped transport");
    host.playing=true;
    std::mt19937 rng(79);std::uniform_real_distribution<float> random(-.4f,.4f);
    std::vector<float> noise(4*48000+256);for(auto& v:noise)v=random(rng);
    const auto playLearnPhrase=[&] {
        for(int pos=0;pos<4*48000;pos+=256){host.time=std::fmod(pos/48000.,.25); // short Cubase-style cycle
            for(int n=0;n<256;++n){buffer.setSample(0,n,noise[size_t(pos+n)]);buffer.setSample(1,n,pos+n>=96?-noise[size_t(pos+n-96)]:0);}
            p.processBlock(buffer,midi);visualTick();}
    };
    playLearnPhrase();
    ensure(p.learnStatus.load()==5,"Learn GUI never completed across short host cycles");
    p.timerCallback();
    ensure(std::abs(get("phase.delay")-2)<.26&&get("phase.invert")==1,"Learn did not apply delay and polarity to host parameters");
    const auto rotationCleared=[&]{return std::abs(get("phase.angle"))<.0005f&&get("phase.rotate")==0;};
    ensure(get("phase.on")==1&&rotationCleared(),"Learn kept an incompatible manual rotation");
    ensure(p.undoEdit()&&std::abs(get("phase.delay")-delayBeforeLearn)<.001&&get("phase.invert")==invertBeforeLearn&&get("phase.on")==0&&
           std::abs(get("phase.angle")-angleBeforeLearn)<.001&&get("phase.rotate")==1,"Learn undo incomplete");
    ensure(p.redoEdit()&&std::abs(get("phase.delay")-2)<.26&&get("phase.invert")==1&&rotationCleared(),"Learn redo incomplete");
    {
        set("phase.angle",58);
        const float savedAngle=get("phase.angle");
        juce::MemoryBlock savedPhase;
        p.getStateInformation(savedPhase);
        const auto recall=[&] {p.setStateInformation(savedPhase.getData(),int(savedPhase.getSize()));};
        host.playing=false;
        editor->learn.onClick();
        recall();
        host.playing=true;
        buffer.clear();
        p.processBlock(buffer,midi);
        ensure(p.learnStatus.load()==0,"State recall left an old Learn request waiting");
        editor->learn.onClick();
        playLearnPhrase();
        ensure(p.learnStatus.load()==5,"Expected a Phase Learn result before recall");
        recall();
        p.timerCallback();
        ensure(p.learnStatus.load()==0 && std::abs(get("phase.angle")-savedAngle)<.001,
               "A pending Phase Learn result overwrote the recalled state");
        std::cout << "PASS state recall supersedes queued and unapplied Phase Learn\n";
    }
    host.playing=false;
    buffer.clear();p.processBlock(buffer,midi);
    editor->learn.onClick();
    editor->kickEqLearn.onClick();
    set("global.on",0);
    set("global.on",1);
    host.playing=true;
    p.processBlock(buffer,midi);
    ensure(p.learnStatus.load()==0 && p.kickEqStatus.load()==0,
           "A queued Phase or Kick EQ Learn restarted after power was switched off while stopped");
    ensure(editor->face.getComponentAt(editor->kickEqLearn.getBounds().getCentre())==&editor->kickEqLearn,
           "Kick EQ Learn hit target covered");
    const auto captureKick = [&](bool hasKick) {
        host.playing=false;
        editor->kickEqLearn.onClick();
        for(int b=0;b<800;++b){buffer.clear();p.processBlock(buffer,midi);}
        ensure(p.kickEqStatus.load()==5,"KICK EQ consumed stopped transport");
        host.playing=true;
        for (int pos=0;pos<4*48000;pos+=256) {
            host.time=std::fmod(pos/48000.,.5);
            for(int n=0;n<256;++n) {
                const double age=std::fmod((pos+n)/48000.,.5);
                buffer.setSample(0,n,0);
                buffer.setSample(1,n,hasKick?float(.6*std::exp(-age*21)*std::sin(2*bassdeamon::pi*60*age)):0);
            }
            p.processBlock(buffer,midi);
        }
        p.timerCallback();
    };
    captureKick(true);
    const float lockedHz=get("kickEq.frequency");
    ensure(std::abs(lockedHz-60)<1 && get("kickEq.on")>.5f,"Kick EQ did not apply learned centre");
    captureKick(false);
    ensure(p.kickEqStatus.load()==4 && get("kickEq.frequency")==lockedHz,"Failed learn replaced locked centre");
    juce::MemoryBlock eqState;
    p.getStateInformation(eqState);
    set("kickEq.frequency",80);
    p.setStateInformation(eqState.getData(),int(eqState.getSize()));
    ensure(get("kickEq.frequency")==lockedHz,"Kick EQ centre was not recalled");
    editor->matchCompare.onClick();editor->dryCompare.onClick();
    ensure(p.compareMatch.load()&&p.compareDry.load(),"Comparison controls did not toggle");
    editor->matchCompare.onClick();editor->dryCompare.onClick();
    editor->autoMixButton.onClick();
    ensure(editor->autoPanel.isVisible(), "Auto Mix did not open");
    editor->autoBars.setSelectedId(1,juce::dontSendNotification);
    editor->autoScan.onClick();
    host.playing=false;
    buffer.clear();p.processBlock(buffer,midi);
    ensure(p.autoMixState()==BassDeamonProcessor::AutoMixState::armed, "Auto Mix captured stopped transport");
    editor->autoCancel.onClick();
    ensure(p.autoMixState()==BassDeamonProcessor::AutoMixState::idle,
           "Cancelling an armed Auto Mix stalled without another audio callback");
    editor->autoMixButton.onClick();
    editor->autoScan.onClick();
    host.playing=true;
    p.processBlock(buffer,midi);
    ensure(p.autoMixState()==BassDeamonProcessor::AutoMixState::recording && p.autoMixProgress.load()>0,
           "Auto Mix could not start a fresh recording after cancellation");
    host.playing=false;
    editor->autoCancel.onClick();
    ensure(p.autoMixState()==BassDeamonProcessor::AutoMixState::idle,
           "Cancelling an interrupted recording stalled without an audio callback");
    editor->autoMixButton.onClick();
    editor->autoScan.onClick();
    host.playing=true;host.bpm=120;
    set("phase.on",0);set("kickEq.on",0);set("kickEq.frequency",0);set("unmask.track",1);
    for (int pos=0;pos<8*48000;pos+=256) {
        host.time=std::fmod(pos/48000.,.5);
        for (int n=0;n<256;++n) {
            const double t=(pos+n)/48000.,age=std::fmod(t,.5);
            buffer.setSample(0,n,float(.4*std::sin(2*bassdeamon::pi*60*t)));
            buffer.setSample(1,n,float(.65*std::exp(-18*age)*std::sin(2*bassdeamon::pi*60*age)));
        }
        p.processBlock(buffer,midi);
    }
    for (int i=0;i<5000 && p.autoMixState()!=BassDeamonProcessor::AutoMixState::ready;++i) {
        p.timerCallback();
        juce::Thread::sleep(2);
    }
    editor->refreshAutoMix();
    ensure(editor->autoApply.isEnabled()&&get("kickEq.on")==0&&get("duck.on")==0, "Auto Mix changed host parameters before Apply");
    if (const auto* path=std::getenv("BASSDEAMON_AUTO_MIX_PREVIEW")) {
        editor->setSize(1200,870);
        p.setRawTheme(true);editor->syncTheme();
        const auto image=editor->createComponentSnapshot(editor->getLocalBounds(),true,1.f);
        auto stream=juce::File(juce::String::fromUTF8(path)).createOutputStream();
        juce::PNGImageFormat format;
        ensure(stream && stream->setPosition(0) && stream->truncate().wasOk()
            && format.writeImageToStream(image,*stream), "Auto Mix preview could not be saved");
    }
    editor->autoDry.onClick();
    ensure(p.autoAudition.load()==1, "Auto Mix Dry audition did not select A");
    editor->autoWet.onClick();
    ensure(p.autoAudition.load()==2, "Auto Mix proposal audition did not select B");
    editor->autoApply.onClick();
    ensure(get("kickEq.on")==1&&std::abs(get("kickEq.frequency")-60)<1, "Auto Mix did not commit proposed Kick EQ");
    ensure(get("duck.on")==1&&get("duck.amount")>=1.5f, "Auto Mix did not commit proposed Duck");
    ensure(get("unmask.track")==1,"Auto Mix disabled Auto Focus on Apply");
    ensure(p.undoEdit()&&get("kickEq.on")==0&&get("kickEq.frequency")==0&&get("duck.on")==0, "Auto Mix Undo did not restore original settings");
    set("subMono.on",1);set("subMono.hz",135);
    juce::MemoryBlock subState;
    p.getStateInformation(subState);
    set("subMono.on",0);set("subMono.hz",100);
    p.setStateInformation(subState.getData(),int(subState.getSize()));
    ensure(get("subMono.on")==1&&std::abs(get("subMono.hz")-135)<.001, "Sub Mono settings did not survive recall");
    // Schema-3 sessions restore the original timing modes on an existing instance.
    auto old=p.parameters.copyState();old.setProperty("schemaVersion",3,nullptr);
    const juce::StringArray newIds{"glue.timing","glue.attackMs","glue.releaseMs","glue.attackNote","glue.releaseNote","unmask.timing","unmask.attackNote","unmask.releaseNote","view.range","view.hold","view.spectrum","view.minHz","view.maxHz"};
    for(int i=old.getNumChildren()-1;i>=0;--i)if(newIds.contains(old.getChild(i).getProperty("id").toString()))old.removeChild(i,nullptr);
    set("glue.timing",2);set("unmask.timing",1);juce::MemoryBlock bytes;auto xml=old.createXml();juce::AudioProcessor::copyXmlToBinary(*xml,bytes);
    p.setStateInformation(bytes.getData(),int(bytes.getSize()));ensure(get("glue.timing")==0&&get("unmask.timing")==0,"Old session did not reset new timing modes");
    ensure(get("unmask.controlDb")==0,"Old session silently switched attenuation algorithms");
    std::cout<<"PASS actual 20 dB PRE/POST rendering at 4 fps / undo/redo gestures, presets, recall / calibrated CPU / real PRE+POST collision pixels / real GUI attachments / Tube audition audio / host timing / Learn across short cycles / legacy timing\n";
    return 0;
}
