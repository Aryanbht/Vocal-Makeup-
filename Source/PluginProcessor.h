#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include "DSP/GainAndHighPass.h"
#include "DSP/MatchEq.h"
#include "DSP/DynamicEq.h"
#include "DSP/ResonanceSuppressor.h"
#include "DSP/DeEsserAndTone.h"
#include "DSP/VocalCompressor.h"
#include "Analysis/LockFreeAudioFifo.h"

class VocalMakeupAudioProcessor final : public juce::AudioProcessor
{
public:
    VocalMakeupAudioProcessor();
    ~VocalMakeupAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    const juce::String getName() const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int index, const juce::String& newName) override;

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    juce::AudioProcessorValueTreeState& getAPVTS() noexcept { return apvts; }
    double getCurrentSampleRate() const noexcept { return currentSampleRate; }

    float getInputPeak() const noexcept       { return inputPeak.load (std::memory_order_relaxed); }
    float getOutputPeak() const noexcept      { return outputPeak.load (std::memory_order_relaxed); }
    float getCompGrDb() const noexcept        { return compGrDb.load (std::memory_order_relaxed); }
    float getCompThresholdDb() const noexcept { return compThreshDb.load (std::memory_order_relaxed); }

    float getMudCutDb() const noexcept { return mudCutDbAtom.load (std::memory_order_relaxed); }
    float getBoxCutDb() const noexcept { return boxCutDbAtom.load (std::memory_order_relaxed); }
    float getResCutDb() const noexcept { return resCutDbAtom.load (std::memory_order_relaxed); }
    float getDeEssGrDb() const noexcept { return deEssGrDbAtom.load (std::memory_order_relaxed); }
    float getLimGrDb() const noexcept   { return limGrDbAtom.load (std::memory_order_relaxed); }

    void copyResonanceCurveDb (std::array<float, dsp::ResonanceSuppressor::kVisBands>& dest) const noexcept
    {
        resonanceSuppressor.copyReductionCurveDb (dest);
    }

    analysis::LockFreeAudioFifo& getPreFifo() noexcept   { return preFifo; }
    analysis::LockFreeAudioFifo& getPostFifo() noexcept  { return postFifo; }
    analysis::LockFreeAudioFifo& getLearnFifo() noexcept { return learnFifo; }

    void setLearningActive (bool active) noexcept { learningActive.store (active, std::memory_order_relaxed); }
    bool isLearningActive() const noexcept        { return learningActive.load (std::memory_order_relaxed); }

    std::atomic<float>& getCompInPeakHoldAtom() noexcept { return compInPeakHoldDb; }
    std::atomic<float>& getCompGrHoldAtom() noexcept     { return compGrHoldDb; }

    // Phase 9: A/B comparison slots & style presets (message thread only)
    void switchABSlot (bool toB);
    bool isSlotBActive() const noexcept { return slotBActive; }
    void applyPreset (int presetIndex); // 0=Soft Indie, 1=Pop, 2=Rap

private:
    juce::ValueTree stateA;
    juce::ValueTree stateB;
    bool slotBActive = false;

    juce::AudioProcessorValueTreeState apvts;
    dsp::GainAndHighPass     gainAndHighPass;
    dsp::MatchEq             matchEq;
    dsp::DynamicEq           dynamicEq;
    dsp::ResonanceSuppressor resonanceSuppressor;
    dsp::DeEsserAndTone      deEsserAndTone;
    dsp::VocalCompressor     compressor;
    analysis::LockFreeAudioFifo preFifo   { 16384 };
    analysis::LockFreeAudioFifo postFifo  { 16384 };
    analysis::LockFreeAudioFifo learnFifo { 65536 };
    std::atomic<bool> learningActive { false };

    std::atomic<float>* bypassParam        = nullptr;
    std::atomic<float>* amountParam        = nullptr;
    std::atomic<float>* auditionModeParam  = nullptr;
    std::atomic<float>* inGainParam        = nullptr;
    std::atomic<float>* hpBypassParam      = nullptr;
    std::atomic<float>* hpFreqParam        = nullptr;
    std::atomic<float>* hpSlopeParam       = nullptr;
    std::atomic<float>* outGainParam       = nullptr;

    std::atomic<float>* matchEqBypassParam = nullptr;
    std::array<std::atomic<float>*, dsp::MatchEq::kNumBands> matchEqGainParams {};

    std::atomic<float>* dynEqBypassParam   = nullptr;
    std::atomic<float>* mudFreqParam       = nullptr;
    std::atomic<float>* mudMaxCutParam     = nullptr;
    std::atomic<float>* mudThreshParam     = nullptr;
    std::atomic<float>* boxFreqParam       = nullptr;
    std::atomic<float>* boxMaxCutParam     = nullptr;
    std::atomic<float>* boxThreshParam     = nullptr;

    std::atomic<float>* resBypassParam     = nullptr;
    std::atomic<float>* resAmountParam     = nullptr;
    std::atomic<float>* resMaxDbParam      = nullptr;

    std::atomic<float>* deEssBypassParam   = nullptr;
    std::atomic<float>* deEssThreshParam   = nullptr;
    std::atomic<float>* deEssAmountParam   = nullptr;
    std::atomic<float>* toneBypassParam    = nullptr;
    std::atomic<float>* airShelfParam      = nullptr;
    std::atomic<float>* satAmountParam     = nullptr;

    std::atomic<float>* compBypassParam    = nullptr;
    std::atomic<float>* compModeParam      = nullptr;
    std::atomic<float>* compAutoParam      = nullptr;
    std::atomic<float>* compThreshParam    = nullptr;
    std::atomic<float>* compRatioParam     = nullptr;
    std::atomic<float>* compAttackParam    = nullptr;
    std::atomic<float>* compReleaseParam   = nullptr;
    std::atomic<float>* compMakeupParam    = nullptr;

    std::atomic<float> inputPeak    { 0.0f };
    std::atomic<float> outputPeak   { 0.0f };
    std::atomic<float> compGrDb         { 0.0f };
    std::atomic<float> compThreshDb     { -18.0f };
    std::atomic<float> compInPeakHoldDb { -96.0f };
    std::atomic<float> compGrHoldDb     { 0.0f };
    std::atomic<float> mudCutDbAtom     { 0.0f };
    std::atomic<float> boxCutDbAtom     { 0.0f };
    std::atomic<float> resCutDbAtom     { 0.0f };
    std::atomic<float> deEssGrDbAtom    { 0.0f };
    std::atomic<float> limGrDbAtom      { 0.0f };

    float dryRmsSmoothed  = 0.0f;
    float wetRmsSmoothed  = 0.0f;
    float rmsMatchCoeff   = 0.0f;
    float bypassMatchGain = 1.0f;

    juce::AudioBuffer<float> dryDelayBuffer;
    int dryDelayWritePos = 0;
    juce::AudioBuffer<float> wetScratchBuffer;

    std::array<juce::dsp::StateVariableTPTFilter<float>, 2> soloBandFilter;

    int totalLatencySamples = dsp::ResonanceSuppressor::getLatencySamples();
    double currentSampleRate = 48000.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocalMakeupAudioProcessor)
};
