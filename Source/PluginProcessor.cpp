#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
    constexpr const char* kStateTag = "VocalMakeupState";
}

VocalMakeupAudioProcessor::VocalMakeupAudioProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, kStateTag, createParameterLayout())
{
    bypassParam       = apvts.getRawParameterValue ("bypass");
    amountParam       = apvts.getRawParameterValue ("amount");
    auditionModeParam = apvts.getRawParameterValue ("audition_mode");
    inGainParam        = apvts.getRawParameterValue ("in_gain_db");
    hpBypassParam    = apvts.getRawParameterValue ("hp_bypass");
    hpFreqParam      = apvts.getRawParameterValue ("hp_freq");
    hpSlopeParam     = apvts.getRawParameterValue ("hp_slope");
    outGainParam     = apvts.getRawParameterValue ("out_gain_db");

    matchEqBypassParam = apvts.getRawParameterValue ("match_eq_bypass");
    for (size_t i = 0; i < dsp::MatchEq::kNumBands; ++i)
        matchEqGainParams[i] = apvts.getRawParameterValue ("match_eq_g" + juce::String (static_cast<int> (i)));

    dynEqBypassParam = apvts.getRawParameterValue ("dyneq_bypass");
    mudFreqParam     = apvts.getRawParameterValue ("dyneq_mud_freq");
    mudMaxCutParam   = apvts.getRawParameterValue ("dyneq_mud_max_db");
    mudThreshParam   = apvts.getRawParameterValue ("dyneq_mud_thresh");
    boxFreqParam     = apvts.getRawParameterValue ("dyneq_box_freq");
    boxMaxCutParam   = apvts.getRawParameterValue ("dyneq_box_max_db");
    boxThreshParam   = apvts.getRawParameterValue ("dyneq_box_thresh");

    resBypassParam   = apvts.getRawParameterValue ("res_bypass");
    resAmountParam   = apvts.getRawParameterValue ("res_amount");
    resMaxDbParam    = apvts.getRawParameterValue ("res_max_db");

    deEssBypassParam = apvts.getRawParameterValue ("deess_bypass");
    deEssThreshParam = apvts.getRawParameterValue ("deess_thresh_db");
    deEssAmountParam = apvts.getRawParameterValue ("deess_amount");
    toneBypassParam  = apvts.getRawParameterValue ("tone_bypass");
    airShelfParam    = apvts.getRawParameterValue ("tone_air_db");
    satAmountParam   = apvts.getRawParameterValue ("tone_sat_pct");

    compBypassParam  = apvts.getRawParameterValue ("comp_bypass");
    compModeParam    = apvts.getRawParameterValue ("comp_mode");
    compAutoParam    = apvts.getRawParameterValue ("comp_auto_thresh");
    compThreshParam  = apvts.getRawParameterValue ("comp_thresh_db");
    compRatioParam   = apvts.getRawParameterValue ("comp_ratio");
    compAttackParam  = apvts.getRawParameterValue ("comp_attack_ms");
    compReleaseParam = apvts.getRawParameterValue ("comp_release_ms");
    compMakeupParam  = apvts.getRawParameterValue ("comp_makeup_db");
}

VocalMakeupAudioProcessor::~VocalMakeupAudioProcessor() = default;

juce::AudioProcessorValueTreeState::ParameterLayout VocalMakeupAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "bypass", 1 },
        "Bypass",
        false));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "amount", 1 },
        "Amount",
        juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f),
        100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    // Pro-Q style Delta / Band Solo audition mode
    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "audition_mode", 1 },
        "Listen Mode",
        juce::StringArray { "Off", "Delta (All)", "Solo: Mud", "Solo: Box", "Solo: De-ess" },
        0));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "in_gain_db", 1 },
        "Input Gain",
        juce::NormalisableRange<float> (-24.0f, 24.0f, 0.1f),
        0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "hp_bypass", 1 },
        "HPF Bypass",
        false));

    juce::NormalisableRange<float> hpFreqRange (60.0f, 150.0f, 0.5f);
    hpFreqRange.setSkewForCentre (95.0f);
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "hp_freq", 1 },
        "High-Pass Freq",
        hpFreqRange,
        80.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "hp_slope", 1 },
        "High-Pass Slope",
        juce::StringArray { "12 dB/oct", "24 dB/oct" },
        0));

    // Match EQ parameters (Step 2: 5 broad bands, +3 dB / -5 dB limits)
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "match_eq_bypass", 1 },
        "Match EQ Bypass",
        false));

    for (size_t i = 0; i < dsp::MatchEq::kNumBands; ++i)
    {
        layout.add (std::make_unique<juce::AudioParameterFloat> (
            juce::ParameterID { "match_eq_g" + juce::String (static_cast<int> (i)), 1 },
            "Match EQ " + juce::String (static_cast<int> (dsp::MatchEq::kBandFreqsHz[i])) + " Hz",
            juce::NormalisableRange<float> (dsp::MatchEq::kMinGainDb, dsp::MatchEq::kMaxGainDb, 0.1f),
            0.0f,
            juce::AudioParameterFloatAttributes().withLabel ("dB")));
    }

    // Dynamic EQ parameters (Phase 6: Mud 200-350 Hz, Boxiness 350-600 Hz, max 6 dB)
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "dyneq_bypass", 1 },
        "DynEQ Bypass",
        false));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "dyneq_mud_freq", 1 },
        "Mud Freq",
        juce::NormalisableRange<float> (200.0f, 350.0f, 1.0f),
        275.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "dyneq_mud_max_db", 1 },
        "Mud Max Cut",
        juce::NormalisableRange<float> (0.0f, 6.0f, 0.1f),
        2.5f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "dyneq_mud_thresh", 1 },
        "Mud Threshold",
        juce::NormalisableRange<float> (-45.0f, -6.0f, 0.5f),
        -18.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "dyneq_box_freq", 1 },
        "Box Freq",
        juce::NormalisableRange<float> (350.0f, 600.0f, 1.0f),
        460.0f,
        juce::AudioParameterFloatAttributes().withLabel ("Hz")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "dyneq_box_max_db", 1 },
        "Box Max Cut",
        juce::NormalisableRange<float> (0.0f, 6.0f, 0.1f),
        2.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "dyneq_box_thresh", 1 },
        "Box Threshold",
        juce::NormalisableRange<float> (-45.0f, -6.0f, 0.5f),
        -18.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    // Resonance Suppressor parameters (Phase 7: STFT 2048, 75% overlap, max 6 dB)
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "res_bypass", 1 },
        "Resonance Bypass",
        false));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "res_amount", 1 },
        "Resonance Amount",
        juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f),
        35.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "res_max_db", 1 },
        "Resonance Max Cut",
        juce::NormalisableRange<float> (0.0f, 6.0f, 0.1f),
        3.5f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    // De-esser & Tone parameters (Phase 8)
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "deess_bypass", 1 },
        "De-esser Bypass",
        false));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "deess_thresh_db", 1 },
        "De-esser Threshold",
        juce::NormalisableRange<float> (-48.0f, -6.0f, 0.5f),
        -30.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "deess_amount", 1 },
        "De-esser Amount",
        juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f),
        65.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "tone_bypass", 1 },
        "Tone Bypass",
        false));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "tone_air_db", 1 },
        "Air Shelf 10k",
        juce::NormalisableRange<float> (-4.0f, 4.0f, 0.1f),
        1.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "tone_sat_pct", 1 },
        "Saturation",
        juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f),
        20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    // Compressor parameters (Phase 3)
    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "comp_bypass", 1 },
        "Comp Bypass",
        false));

    layout.add (std::make_unique<juce::AudioParameterChoice> (
        juce::ParameterID { "comp_mode", 1 },
        "Comp Mode",
        juce::StringArray { "Peak", "RMS", "Hybrid" },
        2)); // Hybrid default until Learn chooses Peak / RMS / Hybrid

    layout.add (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { "comp_auto_thresh", 1 },
        "Comp Auto Threshold",
        true));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "comp_thresh_db", 1 },
        "Comp Threshold",
        juce::NormalisableRange<float> (-40.0f, 0.0f, 0.1f),
        -18.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "comp_ratio", 1 },
        "Comp Ratio",
        juce::NormalisableRange<float> (2.0f, 4.0f, 0.1f),
        3.0f,
        juce::AudioParameterFloatAttributes().withLabel (":1")));

    juce::NormalisableRange<float> attackRange (1.0f, 50.0f, 0.5f);
    attackRange.setSkewForCentre (12.0f);
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "comp_attack_ms", 1 },
        "Comp Attack",
        attackRange,
        10.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")));

    juce::NormalisableRange<float> releaseRange (30.0f, 300.0f, 1.0f);
    releaseRange.setSkewForCentre (100.0f);
    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "comp_release_ms", 1 },
        "Comp Release",
        releaseRange,
        90.0f,
        juce::AudioParameterFloatAttributes().withLabel ("ms")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "comp_makeup_db", 1 },
        "Comp Makeup",
        juce::NormalisableRange<float> (0.0f, 12.0f, 0.1f),
        0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    layout.add (std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { "out_gain_db", 1 },
        "Output Gain",
        juce::NormalisableRange<float> (-24.0f, 24.0f, 0.1f),
        0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("dB")));

    return layout;
}

const juce::String VocalMakeupAudioProcessor::getName() const
{
    return JucePlugin_Name;
}

bool VocalMakeupAudioProcessor::acceptsMidi() const      { return false; }
bool VocalMakeupAudioProcessor::producesMidi() const     { return false; }
bool VocalMakeupAudioProcessor::isMidiEffect() const     { return false; }
double VocalMakeupAudioProcessor::getTailLengthSeconds() const { return 0.0; }

int VocalMakeupAudioProcessor::getNumPrograms()          { return 1; }
int VocalMakeupAudioProcessor::getCurrentProgram()       { return 0; }
void VocalMakeupAudioProcessor::setCurrentProgram (int)  {}
const juce::String VocalMakeupAudioProcessor::getProgramName (int) { return {}; }
void VocalMakeupAudioProcessor::changeProgramName (int, const juce::String&) {}

void VocalMakeupAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = (sampleRate > 0.0) ? sampleRate : 48000.0;
    gainAndHighPass.prepare (currentSampleRate, samplesPerBlock);
    matchEq.prepare (currentSampleRate);
    dynamicEq.prepare (currentSampleRate);
    resonanceSuppressor.prepare (currentSampleRate);
    deEsserAndTone.prepare (currentSampleRate, samplesPerBlock);
    compressor.prepare (currentSampleRate);

    totalLatencySamples = dsp::ResonanceSuppressor::getLatencySamples()
                        + deEsserAndTone.getOversamplingLatencySamples();

    dryDelayBuffer.setSize (2, totalLatencySamples + juce::jmax (1, samplesPerBlock), false, true, false);
    dryDelayBuffer.clear();
    dryDelayWritePos = 0;

    wetScratchBuffer.setSize (2, juce::jmax (1, samplesPerBlock), false, true, false);
    wetScratchBuffer.clear();

    dryRmsSmoothed  = 0.0f;
    wetRmsSmoothed  = 0.0f;
    bypassMatchGain = 1.0f;
    rmsMatchCoeff   = std::exp (-1.0f / (0.300f * static_cast<float> (currentSampleRate)));

    juce::dsp::ProcessSpec soloSpec;
    soloSpec.sampleRate = currentSampleRate;
    soloSpec.maximumBlockSize = static_cast<juce::uint32> (juce::jmax (1, samplesPerBlock));
    soloSpec.numChannels = 1;
    for (int ch = 0; ch < 2; ++ch)
    {
        soloBandFilter[static_cast<size_t> (ch)].setType (juce::dsp::StateVariableTPTFilterType::bandpass);
        soloBandFilter[static_cast<size_t> (ch)].prepare (soloSpec);
        soloBandFilter[static_cast<size_t> (ch)].reset();
    }

    preFifo.reset();
    postFifo.reset();
    learnFifo.reset();
    setLatencySamples (totalLatencySamples);
}

void VocalMakeupAudioProcessor::releaseResources()
{
    gainAndHighPass.reset();
    matchEq.reset();
    dynamicEq.reset();
    resonanceSuppressor.reset();
    deEsserAndTone.reset();
    compressor.reset();
}

bool VocalMakeupAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto mainOut = layouts.getMainOutputChannelSet();
    const auto mainIn  = layouts.getMainInputChannelSet();

    if (mainOut != juce::AudioChannelSet::mono() && mainOut != juce::AudioChannelSet::stereo())
        return false;

    if (mainOut != mainIn)
        return false;

    return true;
}

void VocalMakeupAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                              juce::MidiBuffer& /*midiMessages*/)
{
    juce::ScopedNoDenormals noDenormals;

    const auto totalNumInputChannels  = getTotalNumInputChannels();
    const auto totalNumOutputChannels = getTotalNumOutputChannels();

    for (auto ch = totalNumInputChannels; ch < totalNumOutputChannels; ++ch)
        buffer.clear (ch, 0, buffer.getNumSamples());

    // Feed BEFORE spectrum FIFO (lock-free, zero allocation).
    preFifo.pushMonoSum (buffer);

    if (learningActive.load (std::memory_order_relaxed))
        learnFifo.pushMonoSum (buffer);

    const bool  isBypassed = (bypassParam != nullptr) && (bypassParam->load (std::memory_order_relaxed) >= 0.5f);
    const float amountPct  = (amountParam != nullptr) ? amountParam->load (std::memory_order_relaxed) : 100.0f;
    const float amount01   = juce::jlimit (0.0f, 1.0f, amountPct * 0.01f);

    const int numCh      = juce::jmin (buffer.getNumChannels(), dsp::GainAndHighPass::kMaxChannels);
    const int numSamples = buffer.getNumSamples();
    const int delayLen   = dryDelayBuffer.getNumSamples();
    const int lat        = totalLatencySamples;

    // Always run STFT latency-aligned dry copy for exact null at Amount 0 & loudness-matched bypass.
    // Guard with delayLen > lat + numSamples so variable oversized blocks in hosts/pluginval stay safe.
    const bool delayValid = (delayLen > lat + numSamples) && numSamples > 0 && numCh > 0;
    if (delayValid)
    {
        int wPos = dryDelayWritePos;
        for (int i = 0; i < numSamples; ++i)
        {
            for (int ch = 0; ch < numCh; ++ch)
                dryDelayBuffer.setSample (ch, wPos, buffer.getSample (ch, i));
            wPos = (wPos + 1) % delayLen;
        }
    }

    if (isBypassed || amount01 <= 0.0001f)
    {
        // Keep STFT + oversampling delay lines synchronized so host PDC stays exact and Amount 0 nulls cleanly.
        resonanceSuppressor.setParameters (true, 0.0f, 0.0f);
        resonanceSuppressor.process (buffer);
        deEsserAndTone.setParameters (true, -30.0f, 0.0f, true, 0.0f, 0.0f);
        deEsserAndTone.processTone (buffer);

        // Apply gentle loudness match ONLY on Bypass (never at Amount == 0%, which must stay strictly unity!).
        if (isBypassed && bypassMatchGain != 1.0f)
            buffer.applyGain (bypassMatchGain);

        float peak = 0.0f;
        for (int ch = 0; ch < numCh; ++ch)
            peak = juce::jmax (peak, buffer.getMagnitude (ch, 0, numSamples));

        if (delayLen > lat && numSamples > 0)
            dryDelayWritePos = (dryDelayWritePos + numSamples) % delayLen;

        postFifo.pushMonoSum (buffer);
        inputPeak.store (peak, std::memory_order_relaxed);
        outputPeak.store (peak, std::memory_order_relaxed);
        compGrDb.store (0.0f, std::memory_order_relaxed);
        mudCutDbAtom.store (0.0f, std::memory_order_relaxed);
        boxCutDbAtom.store (0.0f, std::memory_order_relaxed);
        resCutDbAtom.store (0.0f, std::memory_order_relaxed);
        deEssGrDbAtom.store (0.0f, std::memory_order_relaxed);
        limGrDbAtom.store (0.0f, std::memory_order_relaxed);
        return;
    }

    // Scale every module cleanly by master Amount (0..1)
    const float inGainDb  = inGainParam->load (std::memory_order_relaxed) * amount01;
    const bool  hpBypass  = hpBypassParam->load (std::memory_order_relaxed) >= 0.5f;
    const float hpFreq    = hpFreqParam->load (std::memory_order_relaxed);
    const int   hpSlope   = static_cast<int> (hpSlopeParam->load (std::memory_order_relaxed) + 0.5f);
    const float outGainDb = outGainParam->load (std::memory_order_relaxed) * amount01;

    gainAndHighPass.setParameters (inGainDb, hpBypass, hpFreq, hpSlope, outGainDb);

    // 1. Input Gain + 2. High-Pass
    const float inPeak = gainAndHighPass.processInputAndHighPass (buffer);

    // 2b. 5-band Match EQ (Step 2, scaled by Amount)
    const bool matchBypass = matchEqBypassParam->load (std::memory_order_relaxed) >= 0.5f;
    std::array<float, dsp::MatchEq::kNumBands> matchGains {};
    for (size_t i = 0; i < dsp::MatchEq::kNumBands; ++i)
        matchGains[i] = matchEqGainParams[i]->load (std::memory_order_relaxed) * amount01;
    matchEq.setParameters (matchBypass, matchGains);
    matchEq.process (buffer);

    // 3. Dynamic EQ (Mud 200-350 Hz & Boxiness 350-600 Hz, before compressor!)
    const bool eqBypass = dynEqBypassParam->load (std::memory_order_relaxed) >= 0.5f;
    dsp::DynamicEq::BandParams mudParams;
    mudParams.freqHz      = mudFreqParam->load (std::memory_order_relaxed);
    mudParams.q           = 1.8f;
    mudParams.thresholdDb = mudThreshParam->load (std::memory_order_relaxed);
    mudParams.maxCutDb    = mudMaxCutParam->load (std::memory_order_relaxed) * amount01;

    dsp::DynamicEq::BandParams boxParams;
    boxParams.freqHz      = boxFreqParam->load (std::memory_order_relaxed);
    boxParams.q           = 2.0f;
    boxParams.thresholdDb = boxThreshParam->load (std::memory_order_relaxed);
    boxParams.maxCutDb    = boxMaxCutParam->load (std::memory_order_relaxed) * amount01;

    dynamicEq.setParameters (eqBypass, mudParams, boxParams);
    dynamicEq.process (buffer);

    // 4. Resonance Suppressor (STFT 2048, 75% overlap, max 6 dB reduction)
    const bool  resBypass = resBypassParam->load (std::memory_order_relaxed) >= 0.5f;
    const float resAmount = resAmountParam->load (std::memory_order_relaxed) * amount01;
    const float resMaxDb  = resMaxDbParam->load (std::memory_order_relaxed) * amount01;
    resonanceSuppressor.setParameters (resBypass, resAmount, resMaxDb);
    const float resCutDb = resonanceSuppressor.process (buffer);

    // 5. Split-band De-esser (5-9 kHz detection)
    const bool  deEssBypass = deEssBypassParam->load (std::memory_order_relaxed) >= 0.5f;
    const float deEssThresh = deEssThreshParam->load (std::memory_order_relaxed);
    const float deEssAmt    = deEssAmountParam->load (std::memory_order_relaxed) * amount01;
    const bool  toneBypass  = toneBypassParam->load (std::memory_order_relaxed) >= 0.5f;
    const float airDb       = airShelfParam->load (std::memory_order_relaxed) * amount01;
    const float satPct      = satAmountParam->load (std::memory_order_relaxed) * amount01;
    deEsserAndTone.setParameters (deEssBypass, deEssThresh, deEssAmt, toneBypass, airDb, satPct);
    const float deEssGr = deEsserAndTone.processDeEsser (buffer);

    // 6. Soft-Knee Vocal Compressor (Peak / RMS / Hybrid)
    const bool  compBypass = compBypassParam->load (std::memory_order_relaxed) >= 0.5f;
    const int   compModeI  = static_cast<int> (compModeParam->load (std::memory_order_relaxed) + 0.5f);
    const bool  compAuto   = compAutoParam->load (std::memory_order_relaxed) >= 0.5f;
    const float compThresh = compThreshParam->load (std::memory_order_relaxed);
    const float compRatio  = 1.0f + (compRatioParam->load (std::memory_order_relaxed) - 1.0f) * amount01;
    const float compAttack = compAttackParam->load (std::memory_order_relaxed);
    const float compRel    = compReleaseParam->load (std::memory_order_relaxed);
    const float compMakeup = compMakeupParam->load (std::memory_order_relaxed) * amount01;

    compressor.setParameters (compBypass, compAuto, compThresh, juce::jlimit (2.0f, 4.0f, compRatio),
                              compAttack, compRel, compMakeup,
                              static_cast<dsp::VocalCompressor::DetectorMode> (juce::jlimit (0, 2, compModeI)));
    const float grDb = compressor.process (buffer);

    // 7. Tone (10 kHz air shelf + 2x oversampled gentle saturation)
    deEsserAndTone.processTone (buffer);

    // 8. Output Gain + Safety Limiter (-0.3 dBFS ceiling)
    gainAndHighPass.processOutputGain (buffer);
    const float limGr = deEsserAndTone.processSafetyLimiter (buffer);
    float outPeak = 0.0f;
    for (int ch = 0; ch < numCh; ++ch)
        outPeak = juce::jmax (outPeak, buffer.getMagnitude (ch, 0, numSamples));

    // Update loudness-matching RMS tracker (dry delayed vs processed) for Bypass comparison.
    if (delayValid)
    {
        double drySq = 0.0, wetSq = 0.0;
        for (int i = 0; i < numSamples; ++i)
        {
            const int rPos = (dryDelayWritePos + i + delayLen - lat) % delayLen;
            for (int ch = 0; ch < numCh; ++ch)
            {
                const float d = dryDelayBuffer.getSample (ch, rPos);
                const float w = buffer.getSample (ch, i);
                drySq += static_cast<double> (d) * static_cast<double> (d);
                wetSq += static_cast<double> (w) * static_cast<double> (w);
            }
        }
        const float denom = static_cast<float> (numSamples * numCh);
        const float dRms = std::sqrt (static_cast<float> (drySq) / denom);
        const float wRms = std::sqrt (static_cast<float> (wetSq) / denom);

        if (dRms > 0.005f && wRms > 0.005f)
        {
            const float blockCoeff = std::pow (rmsMatchCoeff, static_cast<float> (numSamples));
            dryRmsSmoothed = blockCoeff * dryRmsSmoothed + (1.0f - blockCoeff) * dRms;
            wetRmsSmoothed = blockCoeff * wetRmsSmoothed + (1.0f - blockCoeff) * wRms;
            if (dryRmsSmoothed > 0.005f)
                bypassMatchGain = juce::jlimit (0.25f, 4.0f, wetRmsSmoothed / dryRmsSmoothed);
        }

        dryDelayWritePos = (dryDelayWritePos + numSamples) % delayLen;
    }

    // Pro-Q style Delta / Band Solo audition (0=Off, 1=Delta, 2=Mud, 3=Box, 4=De-ess)
    const int auditionMode = (auditionModeParam != nullptr)
                           ? static_cast<int> (auditionModeParam->load (std::memory_order_relaxed) + 0.5f)
                           : 0;
    if (auditionMode == 1 && delayValid)
    {
        // True latency-aligned Delta: processed - dry (hear ONLY what the plugin changed!)
        const int startRead = (dryDelayWritePos + delayLen - numSamples - lat) % delayLen;
        for (int i = 0; i < numSamples; ++i)
        {
            const int rPos = (startRead + i) % delayLen;
            for (int ch = 0; ch < numCh; ++ch)
                buffer.setSample (ch, i, buffer.getSample (ch, i) - dryDelayBuffer.getSample (ch, rPos));
        }
    }
    else if (auditionMode >= 2 && auditionMode <= 4)
    {
        float soloFreq = 275.0f;
        float soloQ    = 1.8f;
        if (auditionMode == 2)      { soloFreq = mudFreqParam->load (std::memory_order_relaxed); soloQ = 1.8f; }
        else if (auditionMode == 3) { soloFreq = boxFreqParam->load (std::memory_order_relaxed); soloQ = 2.0f; }
        else                        { soloFreq = 7000.0f; soloQ = 1.4f; }

        soloFreq = juce::jlimit (40.0f, static_cast<float> (currentSampleRate * 0.45), soloFreq);
        for (int ch = 0; ch < numCh; ++ch)
        {
            auto& f = soloBandFilter[static_cast<size_t> (ch)];
            f.setCutoffFrequency (soloFreq);
            f.setResonance (soloQ);
            float* d = buffer.getWritePointer (ch);
            for (int i = 0; i < numSamples; ++i)
                d[i] = f.processSample (0, d[i]);
        }
    }

    // Feed AFTER spectrum FIFO (lock-free, zero allocation).
    postFifo.pushMonoSum (buffer);

    inputPeak.store (inPeak, std::memory_order_relaxed);
    outputPeak.store (outPeak, std::memory_order_relaxed);
    compGrDb.store (grDb, std::memory_order_relaxed);
    compThreshDb.store (compressor.getEffectiveThresholdDb(), std::memory_order_relaxed);
    mudCutDbAtom.store (dynamicEq.getBandCutDb (0), std::memory_order_relaxed);
    boxCutDbAtom.store (dynamicEq.getBandCutDb (1), std::memory_order_relaxed);
    resCutDbAtom.store (resCutDb, std::memory_order_relaxed);
    deEssGrDbAtom.store (deEssGr, std::memory_order_relaxed);
    limGrDbAtom.store (limGr, std::memory_order_relaxed);

    // Lock-free max-hold for Comp Graph so fast peaks between UI frames are never missed.
    const float blockInDb = compressor.getLastInputPeakDb();
    if (blockInDb > compInPeakHoldDb.load (std::memory_order_relaxed))
        compInPeakHoldDb.store (blockInDb, std::memory_order_relaxed);
    if (grDb > compGrHoldDb.load (std::memory_order_relaxed))
        compGrHoldDb.store (grDb, std::memory_order_relaxed);
}

bool VocalMakeupAudioProcessor::hasEditor() const { return true; }

juce::AudioProcessorEditor* VocalMakeupAudioProcessor::createEditor()
{
    return new VocalMakeupAudioProcessorEditor (*this);
}

void VocalMakeupAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    const auto state = apvts.copyState();
    if (const auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void VocalMakeupAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (const auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new VocalMakeupAudioProcessor();
}

void VocalMakeupAudioProcessor::switchABSlot (bool toB)
{
    if (toB == slotBActive)
        return;

    // Ensure both slots are initialized on first toggle.
    if (! stateA.isValid()) stateA = apvts.copyState();
    if (! stateB.isValid()) stateB = apvts.copyState();

    if (slotBActive)
        stateB = apvts.copyState();
    else
        stateA = apvts.copyState();

    slotBActive = toB;
    const auto& target = slotBActive ? stateB : stateA;
    if (target.isValid())
        apvts.replaceState (target.createCopy());
}

void VocalMakeupAudioProcessor::applyPreset (int presetIndex)
{
    auto setParam = [this] (const char* id, float denormalised)
    {
        if (auto* p = apvts.getParameter (id))
        {
            const float norm = juce::jlimit (0.0f, 1.0f, p->convertTo0to1 (denormalised));
            p->beginChangeGesture();
            p->setValueNotifyingHost (norm);
            p->endChangeGesture();
        }
    };

    setParam ("bypass", 0.0f);
    setParam ("audition_mode", 0.0f);

    if (presetIndex == 0) // Soft Indie
    {
        setParam ("amount",           65.0f);
        setParam ("hp_freq",          75.0f);
        setParam ("hp_slope",         0.0f);
        setParam ("dyneq_mud_max_db", 1.5f);
        setParam ("dyneq_box_max_db", 1.5f);
        setParam ("res_amount",       25.0f);
        setParam ("res_max_db",       2.5f);
        setParam ("deess_amount",     50.0f);
        setParam ("deess_thresh_db", -28.0f);
        setParam ("tone_air_db",      0.8f);
        setParam ("tone_sat_pct",     15.0f);
        setParam ("comp_mode",        1.0f); // RMS
        setParam ("comp_ratio",       2.2f);
        setParam ("comp_attack_ms",   18.0f);
        setParam ("comp_release_ms",  130.0f);
    }
    else if (presetIndex == 1) // Pop
    {
        setParam ("amount",           80.0f);
        setParam ("hp_freq",          90.0f);
        setParam ("hp_slope",         0.0f);
        setParam ("dyneq_mud_max_db", 2.5f);
        setParam ("dyneq_box_max_db", 2.0f);
        setParam ("res_amount",       35.0f);
        setParam ("res_max_db",       3.5f);
        setParam ("deess_amount",     65.0f);
        setParam ("deess_thresh_db", -30.0f);
        setParam ("tone_air_db",      2.0f);
        setParam ("tone_sat_pct",     25.0f);
        setParam ("comp_mode",        2.0f); // Hybrid
        setParam ("comp_ratio",       2.8f);
        setParam ("comp_attack_ms",   12.0f);
        setParam ("comp_release_ms",  95.0f);
    }
    else if (presetIndex == 2) // Rap
    {
        setParam ("amount",           85.0f);
        setParam ("hp_freq",          95.0f);
        setParam ("hp_slope",         1.0f); // 24 dB/oct
        setParam ("dyneq_mud_max_db", 3.0f);
        setParam ("dyneq_box_max_db", 2.5f);
        setParam ("res_amount",       40.0f);
        setParam ("res_max_db",       4.0f);
        setParam ("deess_amount",     75.0f);
        setParam ("deess_thresh_db", -32.0f);
        setParam ("tone_air_db",      1.5f);
        setParam ("tone_sat_pct",     35.0f);
        setParam ("comp_mode",        0.0f); // Peak
        setParam ("comp_ratio",       3.0f);
        setParam ("comp_attack_ms",   10.0f);
        setParam ("comp_release_ms",  85.0f);
    }
}
