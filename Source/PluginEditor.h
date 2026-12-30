#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <memory>
#include "PluginProcessor.h"
#include "UI/SpectrumAnalyzerComponent.h"
#include "UI/CompGraphComponent.h"
#include "UI/NeonLookAndFeel.h"
#include "Analysis/VocalAnalyzer.h"

class VocalMakeupAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                              private juce::Timer
{
public:
    explicit VocalMakeupAudioProcessorEditor (VocalMakeupAudioProcessor&);
    ~VocalMakeupAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void configureRotaryKnob (juce::Slider& slider, juce::Label& label,
                              const juce::String& text, const juce::String& suffix);
    void toggleLearn();
    void selectTab (int tabIndex);
    void applyAnalysisResult (const analysis::VocalAnalysisResult& result);

    VocalMakeupAudioProcessor&    audioProcessor;
    ui::NeonLookAndFeel           neonLookAndFeel;
    analysis::VocalAnalyzer       vocalAnalyzer;
    ui::SpectrumAnalyzerComponent spectrumAnalyzer;
    ui::CompGraphComponent        compGraph;

    juce::TextButton learnButton     { "LEARN" };
    juce::TextButton reportButton    { "Report" };
    juce::Label      learnStatusLabel;
    juce::String     lastReportText  { "Run LEARN first to generate a full report of each EQ, resonance, safety check, and compressor decision." };
    juce::TextButton spectrumTabBtn  { "Spectrum" };
    juce::TextButton compGraphTabBtn { "Comp Graph" };

    // Chrome-style module tabs
    juce::TextButton tabGainBtn      { "Gain & HPF" };
    juce::TextButton tabEqBtn        { "EQ & Res" };
    juce::TextButton tabToneBtn      { "De-ess & Tone" };
    juce::TextButton tabCompBtn      { "Compressor" };

    juce::ToggleButton bypassButton      { "Bypass" };
    juce::ToggleButton hpBypassButton    { "HPF Bypass" };
    juce::ToggleButton dynEqBypassButton { "DynEQ Bypass" };
    juce::ToggleButton resBypassButton   { "Res Bypass" };
    juce::ToggleButton deEssBypassButton { "De-ess Bypass" };
    juce::ToggleButton toneBypassButton  { "Tone Bypass" };
    juce::ToggleButton compBypassButton  { "Comp Bypass" };
    juce::ToggleButton compAutoButton    { "Auto Thresh" };

    juce::Slider inGainSlider, hpFreqSlider, outGainSlider;
    juce::Slider amountSlider;
    juce::Slider mudFreqSlider, mudMaxCutSlider, boxFreqSlider, boxMaxCutSlider;
    juce::Slider resAmountSlider, resMaxDbSlider;
    juce::Slider deEssThreshSlider, deEssAmountSlider, airShelfSlider, satAmountSlider;
    juce::Slider compThreshSlider, compRatioSlider, compAttackSlider, compReleaseSlider, compMakeupSlider;

    juce::Label inGainLabel, hpFreqLabel, outGainLabel, hpSlopeLabel;
    juce::Label mudFreqLabel, mudMaxCutLabel, boxFreqLabel, boxMaxCutLabel;
    juce::Label resAmountLabel, resMaxDbLabel;
    juce::Label deEssThreshLabel, deEssAmountLabel, airShelfLabel, satAmountLabel;
    juce::Label compThreshLabel, compRatioLabel, compAttackLabel, compReleaseLabel, compMakeupLabel;

    juce::ComboBox hpSlopeBox;
    juce::ComboBox compModeBox;
    juce::ComboBox auditionBox;
    juce::ComboBox presetBox;

    juce::TextButton abButtonA { "A" };
    juce::TextButton abButtonB { "B" };

    juce::AudioProcessorValueTreeState::ButtonAttachment bypassAttachment;
    juce::AudioProcessorValueTreeState::ButtonAttachment hpBypassAttachment;
    juce::AudioProcessorValueTreeState::ButtonAttachment dynEqBypassAttachment;
    juce::AudioProcessorValueTreeState::ButtonAttachment resBypassAttachment;
    juce::AudioProcessorValueTreeState::ButtonAttachment deEssBypassAttachment;
    juce::AudioProcessorValueTreeState::ButtonAttachment toneBypassAttachment;
    juce::AudioProcessorValueTreeState::ButtonAttachment compBypassAttachment;
    juce::AudioProcessorValueTreeState::ButtonAttachment compAutoAttachment;

    juce::AudioProcessorValueTreeState::SliderAttachment inGainAttachment;
    juce::AudioProcessorValueTreeState::SliderAttachment hpFreqAttachment;
    juce::AudioProcessorValueTreeState::SliderAttachment outGainAttachment;
    juce::AudioProcessorValueTreeState::SliderAttachment amountAttachment;

    juce::AudioProcessorValueTreeState::SliderAttachment mudFreqAttachment;
    juce::AudioProcessorValueTreeState::SliderAttachment mudMaxCutAttachment;
    juce::AudioProcessorValueTreeState::SliderAttachment boxFreqAttachment;
    juce::AudioProcessorValueTreeState::SliderAttachment boxMaxCutAttachment;

    juce::AudioProcessorValueTreeState::SliderAttachment resAmountAttachment;
    juce::AudioProcessorValueTreeState::SliderAttachment resMaxDbAttachment;

    juce::AudioProcessorValueTreeState::SliderAttachment deEssThreshAttachment;
    juce::AudioProcessorValueTreeState::SliderAttachment deEssAmountAttachment;
    juce::AudioProcessorValueTreeState::SliderAttachment airShelfAttachment;
    juce::AudioProcessorValueTreeState::SliderAttachment satAmountAttachment;

    juce::AudioProcessorValueTreeState::SliderAttachment compThreshAttachment;
    juce::AudioProcessorValueTreeState::SliderAttachment compRatioAttachment;
    juce::AudioProcessorValueTreeState::SliderAttachment compAttackAttachment;
    juce::AudioProcessorValueTreeState::SliderAttachment compReleaseAttachment;
    juce::AudioProcessorValueTreeState::SliderAttachment compMakeupAttachment;

    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> hpSlopeAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> compModeAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> auditionAttachment;

    int   activeTab         = 0; // 0=Gain/HPF, 1=EQ/Res, 2=De-ess/Tone, 3=Compressor
    float displayedInLevel  = 0.0f;
    float displayedOutLevel = 0.0f;
    float displayedGrDb     = 0.0f;
    float displayedThreshDb = -18.0f;
    float displayedMudCutDb = 0.0f;
    float displayedBoxCutDb = 0.0f;
    float displayedResCutDb = 0.0f;

    juce::Rectangle<int> learnBarBounds;
    juce::Rectangle<int> summaryStripBounds;
    juce::Rectangle<int> inMeterBounds;
    juce::Rectangle<int> outMeterBounds;
    juce::Rectangle<int> grMeterBounds;
    juce::Rectangle<int> tabBarBounds;
    juce::Rectangle<int> tabCardBounds;
    juce::Rectangle<int> compStatusBounds;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocalMakeupAudioProcessorEditor)
};
