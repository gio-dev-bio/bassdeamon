#pragma once
#include "PluginProcessor.h"
#include "ConsoleSkin.h"
#include "SpectrumDisplay.h"
#include "UnmaskDisplay.h"
#include <mutex>
#include <thread>

class BassDeamonEditor final : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit BassDeamonEditor(BassDeamonProcessor&);
    ~BassDeamonEditor() override;
    void paint(juce::Graphics& g) override {g.fillAll(console::ink);}
    void resized() override;
private:
    friend int interactionTests();
    friend int captureLoopGui(const juce::File&, const juce::File&, const juce::File&, int);
    friend int captureGui(const juce::File&);
    using State=juce::AudioProcessorValueTreeState;
    struct Face final : juce::Component {
        explicit Face(BassDeamonEditor& e):editor(e){}
        void paint(juce::Graphics& g) override {editor.paintConsole(g);}
        BassDeamonEditor& editor;
    };
    struct Knob final : juce::Component {
        Knob(State&,const char*,const char*,const char*,bool,bool);
        void resized() override;
        juce::Label label;
        juce::Slider slider;
        std::unique_ptr<State::SliderAttachment> attachment;
    };
    // Host automation/state recall also sends button notifications. Only an
    // actual GUI gesture may change other parameters to select a monitor mode.
    struct UserToggle final : juce::ToggleButton {
        bool userGesture=false;
        void internalClickCallback(const juce::ModifierKeys& modifiers) override {
            juce::ScopedValueSetter<bool> gesture(userGesture,true);
            juce::ToggleButton::internalClickCallback(modifiers);
        }
    };
    struct Switch {UserToggle button;std::unique_ptr<State::ButtonAttachment> attachment;};
    void addSwitch(const char*,const char*,juce::Rectangle<int>,const char* tooltip);
    Knob& addKnob(const char*,const char*,const char*,bool,juce::Rectangle<int>,const char*,bool attach=true);
    void addChoice(const char*,const juce::StringArray&,juce::Rectangle<int>);
    void paintConsole(juce::Graphics&);
    void rebuildConsoleBackground();
    void analyzeFrames(double clockMilliseconds);
    void clearVisualAnalysis();
    void paintSpectrum(juce::Graphics&);
    void layoutMain();
    void layoutUnmask();
    void refreshDisplayPage();
    void refreshDuckControls(bool peakDuck);
    bool phaseCheckIsCurrent(const bassdeamon::PhaseCheckResult&) const noexcept;
    juce::Component* control(const char* id);
    juce::TextButton analyzerTab{"ANALYZER"}, scopeTab{"SCOPE"};
    juce::TextButton phaseAdvanced{"ADVANCED"}, duckAdvanced{"ADVANCED"};
    juce::TextButton duckClassic{"CLASSIC"}, duckPeak{"PEAK"};
    std::unique_ptr<juce::ParameterAttachment> duckModeAttachment;
    bool showScope=false, showPhaseAdvanced=false, showDuckAdvanced=false;
    std::array<juce::Component*,7> phaseControls{};
    void bindPhaseRotation(juce::Slider&);
    void updatePhaseRotation(double);
    double phaseSampleRate() const noexcept;
    void refreshUnmaskControls();
    // Static part of the spectrum page, rendered at the physical resolution.
    struct SpectrumLayerKey {
        double minimum=0, maximum=0;
        float scale=0;
        double range=0;
        bool post=false, raw=false, showEq=false;
        bool operator==(const SpectrumLayerKey& o) const noexcept {
            return minimum==o.minimum && maximum==o.maximum && scale==o.scale && range==o.range
                && post==o.post && raw==o.raw && showEq==o.showEq;
        }
    };
    void paintSpectrumLayer(juce::Graphics&, const SpectrumLayerKey&);
    int paintSpectrumPlot(juce::Graphics&, bool post);
    void paintUnmaskLane(juce::Graphics&, bool active);
    bool kickEqTraceVisible() const;
    double unmaskLaneRange() const;
    void repaintChangedReadouts(bool slowTick);
    static juce::Rectangle<int> meterArea(int index);
    void paintWave(juce::Graphics&);
    bool spectrumIsPost() const;
    std::array<double,2> spectrumLimits() const;
    void timerCallback() override;
    void refreshVisuals(double clockMilliseconds);
    void createTexture();
    BassDeamonProcessor& processor;
    console::Skin skin;
    Face face{*this};
    juce::TooltipWindow tooltips{this,600};
    std::vector<std::unique_ptr<Knob>> knobs;
    std::vector<std::unique_ptr<Switch>> switches;
    bassdeamon::RelationAnalyzer analyzer;
    struct AnalyzerPublication {
        bassdeamon::RelationAnalyzer::Frame frame;
        bassdeamon::BeatScope scope;
        uint64_t revision=0, samples=0;
        double rate=48000, milliseconds=0;
        bool bypassed=false;
    };
    AnalyzerPublication publication;
    bassdeamon::RelationAnalyzer::Frame receivedFrame;
    std::mutex publicationMutex;
    void publishAnalysis();
    std::thread analysisThread;
    std::atomic<bool> stopAnalysis{false};
    uint64_t analysisRevision=0, displayedAnalysisRevision=0, displayedSamples=0;
    bool analysisWasBypassed=false, visualBypassed=false;
    double displaySampleRate=48000, workerAnalysisMilliseconds=0;
    juce::Image consoleBackground;
    float backgroundScale=1;
    bassdeamon::SpectrumDisplay spectrumDisplay;
    juce::Slider analyzerRefresh;
    double syncedRefreshHz = 0;
    bassdeamon::UnmaskDisplay unmaskDisplay;
    juce::Path unmaskLivePath;
    bool unmaskShown = false;
    float unmaskGr = 0;
    const juce::Rectangle<float> spectrumArea{25,164,1150,283};
    juce::Image spectrumLayer;
    SpectrumLayerKey spectrumLayerKey;
    struct MeterFace { juce::Image image; float scale=0; int fullScale=0; bool raw=false; };
    std::array<MeterFace,3> meterFaces;
    std::atomic<bool> analyzerPageVisible{true}, editorHidden{false};
    double lastSlowPaint=-1000;
    uint64_t paintedScopeCapture=0;
    int cpuLabelTick=0;
    // Last values drawn by the console, see repaintChangedReadouts().
    struct Painted {
        int glue=-1, unmask=-1, input=1, output=1, peak=1, attack=-1, release=-1, signalPath=-1, kickEq=-1, captions=-1;
        bool sidechain=false;
    } painted;
    bassdeamon::BeatScope visibleScope;
    float scopeScale=0; int scopeScaleQuiet=0, scopeScaleView=-1; uint64_t scopeScaleCapture=0;
    juce::ComboBox scopeChannel;
    juce::TextButton phaseScopeButton{"PHASE A/B"};
    juce::TextButton phaseCheckButton{"PHASE CHECK"}, phaseZoomButton{"KICK ZOOM"};
    std::atomic<bool> phaseCheckEnabled{false};
    juce::Slider phaseReference, phaseAngle;
    juce::ToggleButton phaseAutoReference{"AUTO REF"};
    std::unique_ptr<juce::ParameterAttachment> phaseAngleAttachment;
    Knob *rotationKnob=nullptr,*legacyRotationKnob=nullptr;
    double displayedPhaseRotation=0;
    bool phaseRotationDragging=false;
    juce::TextButton scopeCompareButton{"COMPARE PRE"};
    juce::TextButton spectrumPre{"PRE"},spectrumPost{"POST"},spectrumHold{"HOLD"};
    juce::TextButton kickEqLearn{"LEARN"}, dryCompare{"DRY"}, matchCompare{"LEVEL MATCH"};
    juce::Slider kickEqFrequency,kickEqCut;
    std::unique_ptr<State::SliderAttachment> kickEqFrequencyAttachment,kickEqCutAttachment;
    juce::Slider focusMin,focusMax;
    std::unique_ptr<State::SliderAttachment> focusMinAttachment,focusMaxAttachment;
    juce::Slider spectrumMin,spectrumMax;
    std::unique_ptr<State::SliderAttachment> spectrumMinAttachment,spectrumMaxAttachment;
    bool compareScopePre=false;
    struct Choice {juce::ComboBox box;std::unique_ptr<State::ComboBoxAttachment> attachment;};
    std::vector<std::unique_ptr<Choice>> choices;
    std::array<float,bassdeamon::RelationAnalyzer::bins> visualPre{},visualPost{},visualKick{};
    juce::Slider glueAttackSlider,glueReleaseSlider;
    std::unique_ptr<State::SliderAttachment> glueAttackAttachment,glueReleaseAttachment;
    Knob *unmaskAttackKnob=nullptr,*unmaskReleaseKnob=nullptr,*unmaskWidthKnob=nullptr;
    juce::TextButton unmaskAdvanced{"ADVANCED"};
    juce::Component *unmaskChannel=nullptr,*unmaskAutoFocus=nullptr,*unmaskBands=nullptr,*unmaskReleaseNote=nullptr;
    juce::Component* unmaskDelta=nullptr;
    std::array<juce::Component*,3> unmaskAdvancedControls{};
    bool showUnmaskAdvanced=false;
    juce::TextButton learn{"LEARN + APPLY"},aButton{"A"},bButton{"B"};
    juce::TextButton undoButton{"UNDO"},redoButton{"REDO"};
    juce::Label cpuLabel;
    juce::ComboBox themeSelector;
    void syncTheme();
    void refreshAutoMix();
    struct AutoMixPanel : juce::Component {
        void paint(juce::Graphics& g) override {
            g.fillAll(console::ink.withAlpha(.98f));
            g.setColour(console::copper);
            g.drawRect(getLocalBounds(), 2);
        }
    } autoPanel;
    juce::DrawableButton autoMixButton{"Auto Mix", juce::DrawableButton::ImageAboveTextLabel};
    juce::ComboBox autoBars;
    juce::Slider balanceTrim,balanceLow,balanceSplit,balanceHigh;
    juce::Label balanceCaption,balanceBandLabel;
    juce::TextButton balanceListen{"LISTEN TRIM"},balanceApply{"APPLY TRIM"},balanceSave{"SAVE TARGET"},balanceReset{"RESET TRIM"};
    std::array<std::unique_ptr<State::SliderAttachment>,3> balanceBandAttachments;
    bool balanceInitialized=false;
    juce::Label autoTitle, autoStatus;
    juce::TextEditor autoReport;
    juce::TextButton autoScan{"ANALYZE"}, autoDry{"A / DRY"}, autoWet{"B / AUTO MIX"},
        autoMatch{"LEVEL MATCH"}, autoApply{"APPLY"}, autoCancel{"CANCEL"};
    juce::Slider subMonoHz;
    std::unique_ptr<State::SliderAttachment> subMonoAttachment;
    int autoSide = 0;
    bool autoResultShown = false;
    double analyzerMilliseconds=0;
    double lastAnalysisTime=0, lastMetersPoll=-1, lastDuckMeterPoll=-1;
    bool staleAnalysis=false;
    juce::ComboBox presets,ceiling;
    std::unique_ptr<State::ComboBoxAttachment> ceilingAttachment;
    juce::Slider output;
    std::unique_ptr<State::SliderAttachment> outputAttachment;
    Knob *frequencyKnob=nullptr,*attenuationKnob=nullptr;
    juce::Image grain;
    std::array<float,bassdeamon::bandCount> bass{},kick{},cut{};
    std::array<float,3> compensation{};
    float glueGr=0, duckGr=0, focus=75,peak=-120,inputDb=-120,outputDb=-120,sidePeak=0,q=2;
    int clipFrames=0;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BassDeamonEditor)
};
