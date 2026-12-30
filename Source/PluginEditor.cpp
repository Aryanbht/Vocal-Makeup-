#include "PluginEditor.h"

namespace
{
    const juce::Colour kBgColour      { 0xFF08090D };
    const juce::Colour kCardColour    { 0xFF10131C };
    const juce::Colour kBorderColour  { 0xFF23293A };
    const juce::Colour kTextPrimary   { 0xFFF2F6FF };
    const juce::Colour kTextSecondary { 0xFF8390AD };
    const juce::Colour kAccentColour  { 0xFF00E5FF };
    const juce::Colour kMeterBg       { 0xFF0A0D14 };
    const juce::Colour kMeterGood     { 0xFF00F5A0 };
    const juce::Colour kMeterWarn     { 0xFFFFB800 };
    const juce::Colour kMeterClip     { 0xFFFF4D6D };

    constexpr int kDefaultW = 760;
    constexpr int kDefaultH = 510;

    float linearToMeterFraction (float linear) noexcept
    {
        const float db = juce::Decibels::gainToDecibels (linear, -60.0f);
        return juce::jlimit (0.0f, 1.0f, (db + 60.0f) / 60.0f);
    }

    void drawVerticalMeter (juce::Graphics& g,
                            juce::Rectangle<int> bounds,
                            float levelLinear,
                            const juce::String& title)
    {
        if (bounds.isEmpty())
            return;

        auto labelArea = bounds.removeFromBottom (16);
        g.setColour (kTextSecondary);
        g.setFont (juce::FontOptions (10.0f));
        g.drawText (title, labelArea, juce::Justification::centred, false);

        auto bar = bounds.toFloat().reduced (2.0f, 0.0f);
        g.setColour (kMeterBg);
        g.fillRoundedRectangle (bar, 4.0f);

        const float frac = linearToMeterFraction (levelLinear);
        if (frac > 0.0f)
        {
            const float fillH = bar.getHeight() * frac;
            auto fillRect = bar.withTop (bar.getBottom() - fillH);

            juce::Colour colour = kMeterGood;
            if (levelLinear >= 0.99f)
                colour = kMeterClip;
            else if (levelLinear >= 0.5f)
                colour = kMeterWarn;

            g.setColour (colour);
            g.fillRoundedRectangle (fillRect, 4.0f);
        }

        g.setColour (kBorderColour);
        g.drawRoundedRectangle (bar, 4.0f, 1.0f);
    }

    void drawGrMeter (juce::Graphics& g, juce::Rectangle<int> bounds, float grDb)
    {
        if (bounds.isEmpty())
            return;

        auto labelTop = bounds.removeFromTop (14);
        g.setColour (kTextSecondary);
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.drawText ("GR", labelTop, juce::Justification::centred, false);

        auto labelBottom = bounds.removeFromBottom (16);
        g.setColour (grDb > 0.1f ? kMeterWarn : kTextSecondary);
        g.setFont (juce::FontOptions (10.0f));
        g.drawText (juce::String (-grDb, 1) + " dB", labelBottom, juce::Justification::centred, false);

        auto bar = bounds.toFloat().reduced (4.0f, 2.0f);
        g.setColour (kMeterBg);
        g.fillRoundedRectangle (bar, 4.0f);

        const float frac = juce::jlimit (0.0f, 1.0f, grDb / 12.0f);
        if (frac > 0.0f)
        {
            const float fillH = bar.getHeight() * frac;
            auto fillRect = bar.withHeight (fillH);

            juce::Colour colour = kAccentColour;
            if (grDb >= 7.0f)
                colour = kMeterClip;
            else if (grDb >= 3.0f)
                colour = kMeterWarn;

            g.setColour (colour);
            g.fillRoundedRectangle (fillRect, 4.0f);
        }

        g.setColour (kBorderColour);
        g.drawRoundedRectangle (bar, 4.0f, 1.0f);
    }
}

VocalMakeupAudioProcessorEditor::VocalMakeupAudioProcessorEditor (VocalMakeupAudioProcessor& p)
    : AudioProcessorEditor (&p),
      audioProcessor (p),
      spectrumAnalyzer (p.getPreFifo(), p.getPostFifo()),
      compGraph (p.getCompInPeakHoldAtom(), p.getCompGrHoldAtom()),
      bypassAttachment      (audioProcessor.getAPVTS(), "bypass",           bypassButton),
      hpBypassAttachment    (audioProcessor.getAPVTS(), "hp_bypass",        hpBypassButton),
      dynEqBypassAttachment (audioProcessor.getAPVTS(), "dyneq_bypass",     dynEqBypassButton),
      resBypassAttachment   (audioProcessor.getAPVTS(), "res_bypass",       resBypassButton),
      deEssBypassAttachment (audioProcessor.getAPVTS(), "deess_bypass",     deEssBypassButton),
      toneBypassAttachment  (audioProcessor.getAPVTS(), "tone_bypass",      toneBypassButton),
      compBypassAttachment  (audioProcessor.getAPVTS(), "comp_bypass",      compBypassButton),
      compAutoAttachment    (audioProcessor.getAPVTS(), "comp_auto_thresh", compAutoButton),
      inGainAttachment      (audioProcessor.getAPVTS(), "in_gain_db",       inGainSlider),
      hpFreqAttachment      (audioProcessor.getAPVTS(), "hp_freq",          hpFreqSlider),
      outGainAttachment     (audioProcessor.getAPVTS(), "out_gain_db",      outGainSlider),
      amountAttachment      (audioProcessor.getAPVTS(), "amount",           amountSlider),
      mudFreqAttachment     (audioProcessor.getAPVTS(), "dyneq_mud_freq",   mudFreqSlider),
      mudMaxCutAttachment   (audioProcessor.getAPVTS(), "dyneq_mud_max_db", mudMaxCutSlider),
      boxFreqAttachment     (audioProcessor.getAPVTS(), "dyneq_box_freq",   boxFreqSlider),
      boxMaxCutAttachment   (audioProcessor.getAPVTS(), "dyneq_box_max_db", boxMaxCutSlider),
      resAmountAttachment   (audioProcessor.getAPVTS(), "res_amount",       resAmountSlider),
      resMaxDbAttachment    (audioProcessor.getAPVTS(), "res_max_db",       resMaxDbSlider),
      deEssThreshAttachment (audioProcessor.getAPVTS(), "deess_thresh_db",  deEssThreshSlider),
      deEssAmountAttachment (audioProcessor.getAPVTS(), "deess_amount",     deEssAmountSlider),
      airShelfAttachment    (audioProcessor.getAPVTS(), "tone_air_db",      airShelfSlider),
      satAmountAttachment   (audioProcessor.getAPVTS(), "tone_sat_pct",     satAmountSlider),
      compThreshAttachment  (audioProcessor.getAPVTS(), "comp_thresh_db",   compThreshSlider),
      compRatioAttachment   (audioProcessor.getAPVTS(), "comp_ratio",       compRatioSlider),
      compAttackAttachment  (audioProcessor.getAPVTS(), "comp_attack_ms",   compAttackSlider),
      compReleaseAttachment (audioProcessor.getAPVTS(), "comp_release_ms",  compReleaseSlider),
      compMakeupAttachment  (audioProcessor.getAPVTS(), "comp_makeup_db",   compMakeupSlider)
{
    setLookAndFeel (&neonLookAndFeel);

    auto styleToggle = [] (juce::ToggleButton& b, juce::Colour textCol)
    {
        b.setColour (juce::ToggleButton::textColourId, textCol);
        b.setColour (juce::ToggleButton::tickColourId, kAccentColour);
    };

    styleToggle (bypassButton,      kTextPrimary);
    styleToggle (hpBypassButton,    kTextSecondary);
    styleToggle (dynEqBypassButton, kTextSecondary);
    styleToggle (resBypassButton,   kTextSecondary);
    styleToggle (deEssBypassButton, kTextSecondary);
    styleToggle (toneBypassButton,  kTextSecondary);
    styleToggle (compBypassButton,  kTextSecondary);
    styleToggle (compAutoButton,    kTextPrimary);

    addAndMakeVisible (bypassButton);
    addAndMakeVisible (hpBypassButton);
    addAndMakeVisible (dynEqBypassButton);
    addAndMakeVisible (resBypassButton);
    addAndMakeVisible (deEssBypassButton);
    addAndMakeVisible (toneBypassButton);
    addAndMakeVisible (compBypassButton);
    addAndMakeVisible (compAutoButton);

    configureRotaryKnob (inGainSlider,      inGainLabel,      "INPUT",     " dB");
    configureRotaryKnob (hpFreqSlider,      hpFreqLabel,      "HPF",       " Hz");
    configureRotaryKnob (outGainSlider,     outGainLabel,     "OUTPUT",    " dB");

    configureRotaryKnob (mudFreqSlider,     mudFreqLabel,     "MUD Hz",    " Hz");
    configureRotaryKnob (mudMaxCutSlider,   mudMaxCutLabel,   "MUD CUT",   " dB");
    configureRotaryKnob (boxFreqSlider,     boxFreqLabel,     "BOX Hz",    " Hz");
    configureRotaryKnob (boxMaxCutSlider,   boxMaxCutLabel,   "BOX CUT",   " dB");
    configureRotaryKnob (resAmountSlider,   resAmountLabel,   "RES AMT",   " %");
    configureRotaryKnob (resMaxDbSlider,    resMaxDbLabel,    "RES MAX",   " dB");

    configureRotaryKnob (deEssThreshSlider, deEssThreshLabel, "DE-ESS THR"," dB");
    configureRotaryKnob (deEssAmountSlider, deEssAmountLabel, "DE-ESS AMT"," %");
    configureRotaryKnob (airShelfSlider,    airShelfLabel,    "AIR 10k",   " dB");
    configureRotaryKnob (satAmountSlider,   satAmountLabel,   "SAT",       " %");

    configureRotaryKnob (compThreshSlider,  compThreshLabel,  "THRESH",    " dB");
    configureRotaryKnob (compRatioSlider,   compRatioLabel,   "RATIO",     ":1");
    configureRotaryKnob (compAttackSlider,  compAttackLabel,  "ATTACK",    " ms");
    configureRotaryKnob (compReleaseSlider, compReleaseLabel, "RELEASE",   " ms");
    configureRotaryKnob (compMakeupSlider,  compMakeupLabel,  "MAKEUP",    " dB");

    hpSlopeLabel.setText ("SLOPE", juce::dontSendNotification);
    hpSlopeLabel.setJustificationType (juce::Justification::centred);
    hpSlopeLabel.setColour (juce::Label::textColourId, kTextSecondary);
    hpSlopeLabel.setFont (juce::FontOptions (10.0f, juce::Font::bold));
    addAndMakeVisible (hpSlopeLabel);

    hpSlopeBox.addItem ("12 dB/oct", 1);
    hpSlopeBox.addItem ("24 dB/oct", 2);
    hpSlopeBox.setColour (juce::ComboBox::backgroundColourId, kBgColour);
    hpSlopeBox.setColour (juce::ComboBox::outlineColourId, kBorderColour);
    hpSlopeBox.setColour (juce::ComboBox::textColourId, kTextPrimary);
    addAndMakeVisible (hpSlopeBox);

    // Attach AFTER populating items so the current slope syncs properly on open/reopen.
    hpSlopeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        audioProcessor.getAPVTS(), "hp_slope", hpSlopeBox);

    compModeBox.addItem ("Peak", 1);
    compModeBox.addItem ("RMS", 2);
    compModeBox.addItem ("Hybrid", 3);
    compModeBox.setColour (juce::ComboBox::backgroundColourId, kBgColour);
    compModeBox.setColour (juce::ComboBox::outlineColourId, kBorderColour);
    compModeBox.setColour (juce::ComboBox::textColourId, kTextPrimary);
    addAndMakeVisible (compModeBox);
    compModeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        audioProcessor.getAPVTS(), "comp_mode", compModeBox);

    auditionBox.addItem ("Listen: Off", 1);
    auditionBox.addItem ("Delta (All)", 2);
    auditionBox.addItem ("Solo: Mud", 3);
    auditionBox.addItem ("Solo: Box", 4);
    auditionBox.addItem ("Solo: De-ess", 5);
    auditionBox.setColour (juce::ComboBox::backgroundColourId, kCardColour);
    auditionBox.setColour (juce::ComboBox::outlineColourId, kBorderColour);
    auditionBox.setColour (juce::ComboBox::textColourId, kTextPrimary);
    addAndMakeVisible (auditionBox);
    auditionAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        audioProcessor.getAPVTS(), "audition_mode", auditionBox);

    // Phase 9: Presets & A/B buttons in header
    presetBox.setTextWhenNothingSelected ("Preset...");
    presetBox.addItem ("Soft Indie", 1);
    presetBox.addItem ("Pop", 2);
    presetBox.addItem ("Rap", 3);
    presetBox.setColour (juce::ComboBox::backgroundColourId, kCardColour);
    presetBox.setColour (juce::ComboBox::outlineColourId, kBorderColour);
    presetBox.setColour (juce::ComboBox::textColourId, kTextPrimary);
    presetBox.onChange = [this]
    {
        const int idx = presetBox.getSelectedId() - 1;
        if (idx >= 0 && idx <= 2)
        {
            audioProcessor.applyPreset (idx);
            learnStatusLabel.setColour (juce::Label::textColourId, kAccentColour);
            learnStatusLabel.setText ("Loaded preset: " + presetBox.getText(), juce::dontSendNotification);
        }
    };
    addAndMakeVisible (presetBox);

    auto setupAB = [this] (juce::TextButton& btn, bool isB)
    {
        btn.setColour (juce::TextButton::buttonColourId, kBgColour);
        btn.setColour (juce::TextButton::textColourOffId, kTextSecondary);
        btn.setColour (juce::TextButton::buttonOnColourId, kAccentColour);
        btn.setColour (juce::TextButton::textColourOnId, kBgColour);
        btn.onClick = [this, isB]
        {
            audioProcessor.switchABSlot (isB);
            abButtonA.setToggleState (! audioProcessor.isSlotBActive(), juce::dontSendNotification);
            abButtonB.setToggleState (audioProcessor.isSlotBActive(),   juce::dontSendNotification);
        };
        addAndMakeVisible (btn);
    };
    setupAB (abButtonA, false);
    setupAB (abButtonB, true);
    abButtonA.setToggleState (! audioProcessor.isSlotBActive(), juce::dontSendNotification);
    abButtonB.setToggleState (audioProcessor.isSlotBActive(),   juce::dontSendNotification);

    spectrumAnalyzer.setSampleRate (audioProcessor.getCurrentSampleRate());
    addAndMakeVisible (spectrumAnalyzer);
    addChildComponent (compGraph);

    auto setupTab = [this] (juce::TextButton& btn, bool showComp)
    {
        btn.setColour (juce::TextButton::buttonColourId, kCardColour);
        btn.setColour (juce::TextButton::textColourOffId, kTextSecondary);
        btn.setColour (juce::TextButton::buttonOnColourId, kAccentColour);
        btn.setColour (juce::TextButton::textColourOnId, kBgColour);
        btn.onClick = [this, showComp]
        {
            spectrumAnalyzer.setVisible (! showComp);
            compGraph.setVisible (showComp);
            spectrumTabBtn.setToggleState (! showComp, juce::dontSendNotification);
            compGraphTabBtn.setToggleState (showComp, juce::dontSendNotification);
        };
        addAndMakeVisible (btn);
    };

    setupTab (spectrumTabBtn,  false);
    setupTab (compGraphTabBtn, true);
    spectrumTabBtn.setToggleState (true, juce::dontSendNotification);
    compGraphTabBtn.setToggleState (false, juce::dontSendNotification);

    auto setupModuleTab = [this] (juce::TextButton& btn, int index)
    {
        btn.setColour (juce::TextButton::buttonColourId, kBgColour);
        btn.setColour (juce::TextButton::textColourOffId, kTextSecondary);
        btn.setColour (juce::TextButton::buttonOnColourId, kCardColour);
        btn.setColour (juce::TextButton::textColourOnId, kAccentColour);
        btn.onClick = [this, index] { selectTab (index); };
        addAndMakeVisible (btn);
    };
    setupModuleTab (tabGainBtn, 0);
    setupModuleTab (tabEqBtn,   1);
    setupModuleTab (tabToneBtn, 2);
    setupModuleTab (tabCompBtn, 3);

    learnButton.setColour (juce::TextButton::buttonColourId, kAccentColour);
    learnButton.setColour (juce::TextButton::textColourOffId, kBgColour);
    learnButton.onClick = [this] { toggleLearn(); };
    addAndMakeVisible (learnButton);

    reportButton.setColour (juce::TextButton::buttonColourId, kCardColour);
    reportButton.setColour (juce::TextButton::textColourOffId, kTextPrimary);
    reportButton.onClick = [this]
    {
        juce::AlertWindow::showMessageBoxAsync (
            juce::MessageBoxIconType::InfoIcon,
            "Vocal Makeup — Learn Report",
            lastReportText,
            "OK");
    };
    addAndMakeVisible (reportButton);

    learnStatusLabel.setText ("Press LEARN and play 10-30 s of the loudest section.",
                              juce::dontSendNotification);
    learnStatusLabel.setColour (juce::Label::textColourId, kTextSecondary);
    learnStatusLabel.setFont (juce::FontOptions (11.0f));
    learnStatusLabel.setMinimumHorizontalScale (0.72f);
    addAndMakeVisible (learnStatusLabel);

    amountSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    amountSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 18);
    amountSlider.setTextValueSuffix ("%");
    amountSlider.setColour (juce::Slider::trackColourId, kAccentColour);
    amountSlider.setColour (juce::Slider::thumbColourId, kTextPrimary);
    amountSlider.setColour (juce::Slider::textBoxTextColourId, kTextPrimary);
    amountSlider.setColour (juce::Slider::textBoxBackgroundColourId, kBgColour);
    amountSlider.setColour (juce::Slider::textBoxOutlineColourId, kBorderColour);
    addAndMakeVisible (amountSlider);

    setResizable (true, true);
    setResizeLimits (680, 460, 1280, 820);
    setSize (kDefaultW, kDefaultH);

    selectTab (0);
    startTimerHz (30);
}

VocalMakeupAudioProcessorEditor::~VocalMakeupAudioProcessorEditor()
{
    if (vocalAnalyzer.isCapturing())
    {
        audioProcessor.setLearningActive (false);
        vocalAnalyzer.stopWithoutApply();
    }
    stopTimer();
    setLookAndFeel (nullptr);
}

void VocalMakeupAudioProcessorEditor::selectTab (int tabIndex)
{
    activeTab = juce::jlimit (0, 3, tabIndex);

    tabGainBtn.setToggleState (activeTab == 0, juce::dontSendNotification);
    tabEqBtn.setToggleState   (activeTab == 1, juce::dontSendNotification);
    tabToneBtn.setToggleState (activeTab == 2, juce::dontSendNotification);
    tabCompBtn.setToggleState (activeTab == 3, juce::dontSendNotification);

    const bool gVis = (activeTab == 0);
    const bool eVis = (activeTab == 1);
    const bool tVis = (activeTab == 2);
    const bool cVis = (activeTab == 3);

    // Tab 0: Gain & HPF
    juce::Component* const gainComps[] = {
        &inGainSlider, &inGainLabel, &hpFreqSlider, &hpFreqLabel,
        &hpSlopeLabel, &hpSlopeBox, &hpBypassButton, &outGainSlider, &outGainLabel
    };
    for (auto* c : gainComps) c->setVisible (gVis);

    // Tab 1: Dynamic EQ & Resonance
    juce::Component* const eqComps[] = {
        &mudFreqSlider, &mudFreqLabel, &mudMaxCutSlider, &mudMaxCutLabel,
        &boxFreqSlider, &boxFreqLabel, &boxMaxCutSlider, &boxMaxCutLabel,
        &resAmountSlider, &resAmountLabel, &resMaxDbSlider, &resMaxDbLabel,
        &dynEqBypassButton, &resBypassButton
    };
    for (auto* c : eqComps) c->setVisible (eVis);

    // Tab 2: De-esser & Tone
    juce::Component* const toneComps[] = {
        &deEssThreshSlider, &deEssThreshLabel, &deEssAmountSlider, &deEssAmountLabel,
        &airShelfSlider, &airShelfLabel, &satAmountSlider, &satAmountLabel,
        &deEssBypassButton, &toneBypassButton
    };
    for (auto* c : toneComps) c->setVisible (tVis);

    // Tab 3: Compressor
    juce::Component* const compComps[] = {
        &compThreshSlider, &compThreshLabel, &compRatioSlider, &compRatioLabel,
        &compAttackSlider, &compAttackLabel, &compReleaseSlider, &compReleaseLabel,
        &compMakeupSlider, &compMakeupLabel, &compModeBox, &compAutoButton, &compBypassButton
    };
    for (auto* c : compComps) c->setVisible (cVis);

    resized();
    repaint();
}

void VocalMakeupAudioProcessorEditor::toggleLearn()
{
    if (! vocalAnalyzer.isCapturing())
    {
        audioProcessor.getLearnFifo().reset();
        vocalAnalyzer.startCapture (audioProcessor.getCurrentSampleRate());
        audioProcessor.setLearningActive (true);

        learnButton.setButtonText ("STOP & APPLY");
        learnButton.setColour (juce::TextButton::buttonColourId, kMeterWarn);
        learnStatusLabel.setColour (juce::Label::textColourId, kMeterWarn);
        learnStatusLabel.setText ("Listening... 0.0 s  (min 10 s, max 30 s)",
                                  juce::dontSendNotification);
    }
    else
    {
        audioProcessor.setLearningActive (false);
        vocalAnalyzer.pullFromFifo (audioProcessor.getLearnFifo());
        const auto result = vocalAnalyzer.finishAndAnalyze();

        learnButton.setButtonText ("LEARN");
        learnButton.setColour (juce::TextButton::buttonColourId, kAccentColour);

        if (result.valid)
        {
            lastReportText = result.reportText;
            applyAnalysisResult (result);
            learnStatusLabel.setColour (juce::Label::textColourId, kMeterGood);
        }
        else
        {
            learnStatusLabel.setColour (juce::Label::textColourId, kMeterClip);
        }
        learnStatusLabel.setText (result.message, juce::dontSendNotification);
    }
}

void VocalMakeupAudioProcessorEditor::applyAnalysisResult (const analysis::VocalAnalysisResult& result)
{
    auto& apvts = audioProcessor.getAPVTS();

    auto setParam = [&apvts] (const char* id, float denormalisedValue)
    {
        if (auto* param = apvts.getParameter (id))
        {
            const float norm = juce::jlimit (0.0f, 1.0f, param->convertTo0to1 (denormalisedValue));
            param->beginChangeGesture();
            param->setValueNotifyingHost (norm);
            param->endChangeGesture();
        }
    };

    setParam ("bypass",           0.0f);
    setParam ("amount",           70.0f); // Step 6: auto-apply with Amount = 70%
    setParam ("in_gain_db",       result.recInputGainDb);
    setParam ("hp_bypass",        0.0f);
    setParam ("hp_freq",          result.recHpFreqHz);
    setParam ("hp_slope",         static_cast<float> (result.recHpSlopeIndex));
    setParam ("match_eq_bypass",  0.0f);
    for (int i = 0; i < analysis::VocalAnalysisResult::kNumMatchBands; ++i)
        setParam (("match_eq_g" + juce::String (i)).toRawUTF8(), result.recMatchEqGainsDb[static_cast<size_t> (i)]);
    setParam ("dyneq_bypass",     0.0f);
    setParam ("dyneq_mud_freq",   result.recMudFreqHz);
    setParam ("dyneq_mud_max_db", result.recMudMaxCutDb);
    setParam ("dyneq_mud_thresh", result.recMudThreshDb);
    setParam ("dyneq_box_freq",   result.recBoxFreqHz);
    setParam ("dyneq_box_max_db", result.recBoxMaxCutDb);
    setParam ("dyneq_box_thresh", result.recBoxThreshDb);
    setParam ("res_bypass",       0.0f);
    setParam ("res_amount",       result.recResAmountPct);
    setParam ("res_max_db",       result.recResMaxDb);
    setParam ("deess_bypass",     0.0f);
    setParam ("deess_thresh_db",  result.recDeEssThreshDb);
    setParam ("deess_amount",     result.recDeEssAmountPct);
    setParam ("tone_bypass",      0.0f);
    setParam ("tone_air_db",      result.recAirShelfDb);
    setParam ("tone_sat_pct",     result.recSatAmountPct);
    setParam ("comp_bypass",      0.0f);
    setParam ("comp_mode",        static_cast<float> (result.recCompMode));
    setParam ("comp_auto_thresh", 0.0f); // Use Learn's short-term threshold directly!
    setParam ("comp_ratio",       result.recCompRatio);
    setParam ("comp_attack_ms",   result.recCompAttackMs);
    setParam ("comp_release_ms",  result.recCompReleaseMs);
    setParam ("comp_thresh_db",   result.recCompThreshDb);

    bypassButton.setToggleState      (false, juce::dontSendNotification);
    amountSlider.setValue            (70.0f, juce::dontSendNotification);
    inGainSlider.setValue            (result.recInputGainDb, juce::dontSendNotification);
    hpBypassButton.setToggleState    (false, juce::dontSendNotification);
    hpFreqSlider.setValue            (result.recHpFreqHz, juce::dontSendNotification);
    hpSlopeBox.setSelectedId         (result.recHpSlopeIndex + 1, juce::dontSendNotification);
    dynEqBypassButton.setToggleState (false, juce::dontSendNotification);
    mudFreqSlider.setValue           (result.recMudFreqHz, juce::dontSendNotification);
    mudMaxCutSlider.setValue         (result.recMudMaxCutDb, juce::dontSendNotification);
    boxFreqSlider.setValue           (result.recBoxFreqHz, juce::dontSendNotification);
    boxMaxCutSlider.setValue         (result.recBoxMaxCutDb, juce::dontSendNotification);
    resBypassButton.setToggleState   (false, juce::dontSendNotification);
    resAmountSlider.setValue         (result.recResAmountPct, juce::dontSendNotification);
    resMaxDbSlider.setValue          (result.recResMaxDb, juce::dontSendNotification);
    deEssBypassButton.setToggleState (false, juce::dontSendNotification);
    deEssThreshSlider.setValue       (result.recDeEssThreshDb, juce::dontSendNotification);
    deEssAmountSlider.setValue       (result.recDeEssAmountPct, juce::dontSendNotification);
    toneBypassButton.setToggleState  (false, juce::dontSendNotification);
    airShelfSlider.setValue          (result.recAirShelfDb, juce::dontSendNotification);
    satAmountSlider.setValue         (result.recSatAmountPct, juce::dontSendNotification);
    compBypassButton.setToggleState  (false, juce::dontSendNotification);
    compModeBox.setSelectedId        (result.recCompMode + 1, juce::dontSendNotification);
    compAutoButton.setToggleState    (false, juce::dontSendNotification);
    compRatioSlider.setValue         (result.recCompRatio, juce::dontSendNotification);
    compAttackSlider.setValue        (result.recCompAttackMs, juce::dontSendNotification);
    compReleaseSlider.setValue       (result.recCompReleaseMs, juce::dontSendNotification);
    compThreshSlider.setValue        (result.recCompThreshDb, juce::dontSendNotification);
    repaint();
}

void VocalMakeupAudioProcessorEditor::configureRotaryKnob (juce::Slider& slider,
                                                           juce::Label& label,
                                                           const juce::String& text,
                                                           const juce::String& suffix)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 64, 16);
    slider.setTextValueSuffix (suffix);
    slider.setColour (juce::Slider::rotarySliderFillColourId, kAccentColour);
    slider.setColour (juce::Slider::rotarySliderOutlineColourId, kBorderColour);
    slider.setColour (juce::Slider::thumbColourId, kTextPrimary);
    slider.setColour (juce::Slider::textBoxTextColourId, kTextPrimary);
    slider.setColour (juce::Slider::textBoxBackgroundColourId, kBgColour);
    slider.setColour (juce::Slider::textBoxOutlineColourId, kBorderColour);
    addAndMakeVisible (slider);

    label.setText (text, juce::dontSendNotification);
    label.setJustificationType (juce::Justification::centred);
    label.setColour (juce::Label::textColourId, kTextSecondary);
    label.setFont (juce::FontOptions (9.5f, juce::Font::bold));
    addAndMakeVisible (label);
}

void VocalMakeupAudioProcessorEditor::timerCallback()
{
    const float newIn  = audioProcessor.getInputPeak();
    const float newOut = audioProcessor.getOutputPeak();
    const float newGr  = audioProcessor.getCompGrDb();

    displayedInLevel  = (newIn  > displayedInLevel)  ? newIn  : displayedInLevel  * 0.88f;
    displayedOutLevel = (newOut > displayedOutLevel) ? newOut : displayedOutLevel * 0.88f;
    displayedGrDb     = (newGr  > displayedGrDb)     ? newGr  : displayedGrDb     * 0.86f;
    displayedThreshDb = audioProcessor.getCompThresholdDb();

    const float newMudCut = audioProcessor.getMudCutDb();
    const float newBoxCut = audioProcessor.getBoxCutDb();
    const float newResCut = audioProcessor.getResCutDb();
    displayedMudCutDb = (newMudCut > displayedMudCutDb) ? newMudCut : displayedMudCutDb * 0.85f;
    displayedBoxCutDb = (newBoxCut > displayedBoxCutDb) ? newBoxCut : displayedBoxCutDb * 0.85f;
    displayedResCutDb = (newResCut > displayedResCutDb) ? newResCut : displayedResCutDb * 0.84f;

    const bool autoOn = compAutoButton.getToggleState();
    compThreshSlider.setEnabled (! autoOn);
    compThreshSlider.setAlpha (autoOn ? 0.45f : 1.0f);

    auditionBox.setColour (juce::ComboBox::textColourId,
                           auditionBox.getSelectedId() > 1 ? kMeterWarn : kTextPrimary);

    const bool hpOn = ! hpBypassButton.getToggleState() && ! bypassButton.getToggleState();
    spectrumAnalyzer.setSampleRate (audioProcessor.getCurrentSampleRate());
    spectrumAnalyzer.setHighPassOverlay (hpOn,
                                         static_cast<float> (hpFreqSlider.getValue()),
                                         hpSlopeBox.getSelectedId() == 2);

    const bool dynOn = ! dynEqBypassButton.getToggleState() && ! bypassButton.getToggleState();
    spectrumAnalyzer.setDynamicEqOverlay (dynOn,
                                          static_cast<float> (mudFreqSlider.getValue()),
                                          displayedMudCutDb,
                                          static_cast<float> (boxFreqSlider.getValue()),
                                          displayedBoxCutDb);

    const bool resOn = ! resBypassButton.getToggleState() && ! bypassButton.getToggleState();
    std::array<float, ui::SpectrumAnalyzerComponent::kResBands> resCurve {};
    audioProcessor.copyResonanceCurveDb (resCurve);
    spectrumAnalyzer.setResonanceOverlay (resOn, resCurve);

    compGraph.setCompState (displayedThreshDb,
                            static_cast<float> (compRatioSlider.getValue()),
                            compBypassButton.getToggleState() || bypassButton.getToggleState());

    if (vocalAnalyzer.isCapturing())
    {
        vocalAnalyzer.pullFromFifo (audioProcessor.getLearnFifo());
        const double sec = vocalAnalyzer.getCapturedSeconds();
        learnStatusLabel.setText ("Listening... " + juce::String (sec, 1)
                                      + " s  (min 10 s, max 30 s)",
                                  juce::dontSendNotification);

        if (vocalAnalyzer.reachedMaxDuration())
            toggleLearn();
    }

    repaint (inMeterBounds);
    repaint (outMeterBounds);
    repaint (summaryStripBounds);
    if (activeTab == 3)
    {
        repaint (grMeterBounds);
        repaint (compStatusBounds);
    }
}

void VocalMakeupAudioProcessorEditor::paint (juce::Graphics& g)
{
    // Subtle cyber-studio ambient top-glow gradient
    juce::ColourGradient bgGrad (ui::NeonLookAndFeel::kBgGlow, 0.0f, 0.0f,
                                 kBgColour, 0.0f, static_cast<float> (getHeight()) * 0.72f, false);
    g.setGradientFill (bgGrad);
    g.fillAll();

    const auto bounds = getLocalBounds().reduced (12);

    // Header
    auto headerArea = bounds.withHeight (34);
    g.setColour (kTextPrimary);
    g.setFont (juce::FontOptions (19.0f, juce::Font::bold));
    g.drawText ("VOCAL MAKEUP",
                headerArea.removeFromTop (21),
                juce::Justification::centredLeft,
                false);

    g.setColour (kAccentColour.withAlpha (0.8f));
    g.setFont (juce::FontOptions (10.0f));
    g.drawText ("DIGITAL VOCAL ENGINE  //  v1.0.0  //  "
                    + juce::String (audioProcessor.getLatencySamples()) + " SMP  •  "
                    + juce::String (audioProcessor.getCurrentSampleRate(), 0) + " Hz",
                headerArea,
                juce::Justification::centredLeft,
                false);

    auto drawCard = [&] (const juce::Rectangle<int>& r)
    {
        if (r.isEmpty()) return;
        g.setColour (kCardColour);
        g.fillRoundedRectangle (r.toFloat(), 7.0f);
        g.setColour (kBorderColour);
        g.drawRoundedRectangle (r.toFloat(), 7.0f, 1.0f);
    };

    drawCard (learnBarBounds);
    drawCard (summaryStripBounds);

    g.setColour (kTextSecondary);
    g.setFont (juce::FontOptions (11.0f));
    const juce::String strip =
        "MUD -" + juce::String (displayedMudCutDb, 1) + "  |  "
        "BOX -" + juce::String (displayedBoxCutDb, 1) + "  |  "
        "RES -" + juce::String (displayedResCutDb, 1) + "  |  "
        "DE-ESS -" + juce::String (audioProcessor.getDeEssGrDb(), 1) + "  |  "
        "COMP -" + juce::String (displayedGrDb, 1) + "  |  "
        "LIM -" + juce::String (audioProcessor.getLimGrDb(), 1) + " dB";
    g.drawText (strip, summaryStripBounds, juce::Justification::centred, false);

    drawVerticalMeter (g, inMeterBounds,  displayedInLevel,  "IN");
    drawVerticalMeter (g, outMeterBounds, displayedOutLevel, "OUT");

    drawCard (tabCardBounds);

    // Subtle accent indicator above the active Chrome-style tab
    if (! tabBarBounds.isEmpty())
    {
        const juce::Rectangle<int> activeTabRect (
            tabBarBounds.getX() + activeTab * (114 + 3),
            tabBarBounds.getY(),
            114,
            2);
        g.setColour (kAccentColour);
        g.fillRect (activeTabRect);
    }

    if (activeTab == 3)
    {
        g.setColour (kTextSecondary);
        g.setFont (juce::FontOptions (10.0f));
        const juce::String threshText = (compAutoButton.getToggleState() ? "Auto: " : "Manual: ")
                                      + juce::String (displayedThreshDb, 1) + " dB";
        g.drawText (threshText, compStatusBounds, juce::Justification::centredLeft, false);

        drawGrMeter (g, grMeterBounds, displayedGrDb);
    }
}

void VocalMakeupAudioProcessorEditor::resized()
{
    auto bounds = getLocalBounds().reduced (12);

    // Header
    auto header = bounds.removeFromTop (34);
    bypassButton.setBounds (header.removeFromRight (70).withSizeKeepingCentre (66, 22));
    header.removeFromRight (6);
    auditionBox.setBounds (header.removeFromRight (114).withSizeKeepingCentre (112, 22));
    header.removeFromRight (6);
    abButtonB.setBounds (header.removeFromRight (28).withSizeKeepingCentre (26, 22));
    header.removeFromRight (2);
    abButtonA.setBounds (header.removeFromRight (28).withSizeKeepingCentre (26, 22));
    header.removeFromRight (6);
    presetBox.setBounds (header.removeFromRight (104).withSizeKeepingCentre (102, 22));

    bounds.removeFromTop (8);

    // Learn bar (with compact Report button + master Amount slider)
    learnBarBounds = bounds.removeFromTop (34);
    {
        auto lb = learnBarBounds.reduced (8, 5);
        learnButton.setBounds (lb.removeFromLeft (96));
        lb.removeFromLeft (6);
        amountSlider.setBounds (lb.removeFromRight (136));
        lb.removeFromRight (6);
        reportButton.setBounds (lb.removeFromRight (58));
        lb.removeFromRight (6);
        learnStatusLabel.setBounds (lb);
    }
    bounds.removeFromTop (8);

    // Side peak meters
    inMeterBounds  = bounds.removeFromLeft (24);
    bounds.removeFromLeft (8);
    outMeterBounds = bounds.removeFromRight (24);
    bounds.removeFromRight (8);

    const int gap = 8;
    const int stripH = 24;
    const int tabBarH = 24;
    const int tabCardH = 122;

    // Single compact Chrome-style tab bar + content card at the bottom
    tabCardBounds = bounds.removeFromBottom (tabCardH);
    tabBarBounds  = bounds.removeFromBottom (tabBarH);
    {
        auto tb = tabBarBounds;
        const int tabW = 114;
        tabGainBtn.setBounds (tb.removeFromLeft (tabW));
        tb.removeFromLeft (3);
        tabEqBtn.setBounds (tb.removeFromLeft (tabW));
        tb.removeFromLeft (3);
        tabToneBtn.setBounds (tb.removeFromLeft (tabW));
        tb.removeFromLeft (3);
        tabCompBtn.setBounds (tb.removeFromLeft (tabW));
    }
    bounds.removeFromBottom (gap);

    summaryStripBounds = bounds.removeFromBottom (stripH);
    bounds.removeFromBottom (gap);

    const auto vizBounds = bounds;
    spectrumAnalyzer.setBounds (vizBounds);
    compGraph.setBounds (vizBounds);
    spectrumTabBtn.setBounds  (vizBounds.getX() + 10, vizBounds.getY() + 6, 70, 17);
    compGraphTabBtn.setBounds (vizBounds.getX() + 84, vizBounds.getY() + 6, 82, 17);

    auto placeKnob = [] (juce::Slider& s, juce::Label& l, juce::Rectangle<int> cell)
    {
        cell.reduce (3, 0);
        l.setBounds (cell.removeFromTop (14));
        const int h = cell.getHeight();
        const int w = juce::jmin (cell.getWidth(), h + 16);
        s.setBounds (cell.withSizeKeepingCentre (w, h));
    };

    // Layout active tab inside tabCardBounds
    auto inner = tabCardBounds.reduced (14, 10);

    if (activeTab == 0)
    {
        const int colW = inner.getWidth() / 3;
        placeKnob (inGainSlider, inGainLabel, inner.removeFromLeft (colW));

        auto colHp = inner.removeFromLeft (colW);
        hpFreqLabel.setBounds (colHp.removeFromTop (14));
        const int kw = juce::jmin (104, colHp.getWidth() / 2);
        hpFreqSlider.setBounds (colHp.removeFromLeft (kw));
        colHp.removeFromLeft (8);
        auto hr = colHp.reduced (0, 6);
        hpSlopeLabel.setBounds (hr.removeFromTop (13));
        hpSlopeBox.setBounds (hr.removeFromTop (24).withWidth (juce::jmin (106, hr.getWidth())));
        hr.removeFromTop (8);
        hpBypassButton.setBounds (hr.removeFromTop (22).withWidth (juce::jmin (106, hr.getWidth())));

        placeKnob (outGainSlider, outGainLabel, inner);
    }
    else if (activeTab == 1)
    {
        auto topBar = inner.removeFromTop (18);
        resBypassButton.setBounds (topBar.removeFromRight (96));
        topBar.removeFromRight (8);
        dynEqBypassButton.setBounds (topBar.removeFromRight (110));

        inner.removeFromTop (4);
        const int colW = inner.getWidth() / 6;
        placeKnob (mudFreqSlider,   mudFreqLabel,   inner.removeFromLeft (colW));
        placeKnob (mudMaxCutSlider, mudMaxCutLabel, inner.removeFromLeft (colW));
        placeKnob (boxFreqSlider,   boxFreqLabel,   inner.removeFromLeft (colW));
        placeKnob (boxMaxCutSlider, boxMaxCutLabel, inner.removeFromLeft (colW));
        placeKnob (resAmountSlider, resAmountLabel, inner.removeFromLeft (colW));
        placeKnob (resMaxDbSlider,  resMaxDbLabel,  inner);
    }
    else if (activeTab == 2)
    {
        auto topBar = inner.removeFromTop (18);
        toneBypassButton.setBounds (topBar.removeFromRight (102));
        topBar.removeFromRight (8);
        deEssBypassButton.setBounds (topBar.removeFromRight (116));

        inner.removeFromTop (4);
        const int colW = inner.getWidth() / 4;
        placeKnob (deEssThreshSlider, deEssThreshLabel, inner.removeFromLeft (colW));
        placeKnob (deEssAmountSlider, deEssAmountLabel, inner.removeFromLeft (colW));
        placeKnob (airShelfSlider,    airShelfLabel,    inner.removeFromLeft (colW));
        placeKnob (satAmountSlider,   satAmountLabel,   inner);
    }
    else
    {
        auto topBar = inner.removeFromTop (18);
        compBypassButton.setBounds (topBar.removeFromRight (104));
        topBar.removeFromRight (8);
        compAutoButton.setBounds (topBar.removeFromRight (96));
        topBar.removeFromRight (8);
        compModeBox.setBounds (topBar.removeFromRight (78));
        compStatusBounds = topBar;

        inner.removeFromTop (4);
        grMeterBounds = inner.removeFromRight (48);
        inner.removeFromRight (10);

        const int colW = inner.getWidth() / 5;
        placeKnob (compThreshSlider,  compThreshLabel,  inner.removeFromLeft (colW));
        placeKnob (compRatioSlider,   compRatioLabel,   inner.removeFromLeft (colW));
        placeKnob (compAttackSlider,  compAttackLabel,  inner.removeFromLeft (colW));
        placeKnob (compReleaseSlider, compReleaseLabel, inner.removeFromLeft (colW));
        placeKnob (compMakeupSlider,  compMakeupLabel,  inner);
    }
}
