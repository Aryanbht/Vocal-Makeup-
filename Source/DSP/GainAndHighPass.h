#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>

namespace dsp
{
    /**
        Phase 2 DSP stage:
        - Smoothed Input Gain (dB -> linear)
        - Butterworth High-Pass Filter (12 dB/oct or 24 dB/oct, 60-150 Hz)
          using topology-preserving SVF stages for click-free frequency sweeps
        - Smoothed Output Gain (dB -> linear)

        All processing is allocation-free and lock-free.
    */
    class GainAndHighPass final
    {
    public:
        static constexpr int kMaxChannels = 2;

        GainAndHighPass();

        void prepare (double sampleRate, int maxBlockSize);
        void reset();

        void setParameters (float inputGainDb,
                            bool  hpBypassed,
                            float hpCutoffHz,
                            int   hpSlopeIndex, // 0 = 12 dB/oct, 1 = 24 dB/oct
                            float outputGainDb) noexcept;

        void process (juce::AudioBuffer<float>& buffer,
                      float& outInputPeak,
                      float& outOutputPeak) noexcept;

        /** Stage 1+2 only (Input Gain + High-Pass), returning input peak. */
        float processInputAndHighPass (juce::AudioBuffer<float>& buffer) noexcept;

        /** Stage 1 only (Input Gain), returning input peak. */
        float processInputGainOnly (juce::AudioBuffer<float>& buffer) noexcept;

        /** Stage 2 only (High-Pass Filter). */
        void processHighPassOnly (juce::AudioBuffer<float>& buffer) noexcept;

        /** Final stage (Output Gain), returning output peak. */
        float processOutputGain (juce::AudioBuffer<float>& buffer) noexcept;

    private:
        using SVF = juce::dsp::StateVariableTPTFilter<float>;

        static constexpr float kButterworth2ndQ = 0.70710678f;
        static constexpr float kButterworth4thQ1 = 0.54119610f;
        static constexpr float kButterworth4thQ2 = 1.30656296f;

        void updateFilterCoefficients (float cutoffHz, bool use24dB) noexcept;

        double sampleRate = 48000.0;
        bool   hpBypassed = false;
        int    hpSlopeIndex = 0;
        bool   lastUse24dB = false;

        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> inputGainLinear;
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> outputGainLinear;
        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Multiplicative> hpCutoffSmoothed;

        std::array<SVF, kMaxChannels> hpStage1;
        std::array<SVF, kMaxChannels> hpStage2;
    };
}
