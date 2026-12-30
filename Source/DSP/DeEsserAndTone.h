#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>

namespace dsp
{
    /**
        Phase 8 DSP stages:
        - Split-band De-esser (detection 5-9 kHz, attenuates high band > 5 kHz only)
        - High-shelf Tone EQ near 10 kHz (-4 to +4 dB)
        - Gentle tanh vocal saturation with 2x oversampling (unity small-signal gain)
        - Transparent safety limiter (-0.3 dBFS ceiling)

        All processing is allocation-free and lock-free.
    */
    class DeEsserAndTone final
    {
    public:
        static constexpr int   kMaxChannels = 2;
        static constexpr float kCeilingLin  = 0.96605f; // -0.3 dBFS safety ceiling

        DeEsserAndTone();

        void prepare (double sampleRate, int maxBlockSize);
        void reset() noexcept;

        int getOversamplingLatencySamples() const noexcept;

        void setParameters (bool  deEssBypass,
                            float deEssThreshDb,
                            float deEssAmountPct,
                            bool  toneBypass,
                            float airShelfDb,
                            float satAmountPct) noexcept;

        /** Stage 5: split-band de-esser (returns peak GR in dB, >= 0). */
        float processDeEsser (juce::AudioBuffer<float>& buffer) noexcept;

        /** Stage 7: 10 kHz high shelf + 2x oversampled gentle saturation. */
        void processTone (juce::AudioBuffer<float>& buffer) noexcept;

        /** Stage 8: safety limiter ceiling (returns peak GR in dB, >= 0). */
        float processSafetyLimiter (juce::AudioBuffer<float>& buffer) noexcept;

    private:
        struct Biquad
        {
            float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
            float a1 = 0.0f, a2 = 0.0f;
            float z1 = 0.0f, z2 = 0.0f;

            void reset() noexcept { z1 = 0.0f; z2 = 0.0f; }
            void setHighShelf (double sampleRate, float freqHz, float gainDb) noexcept;

            float processSample (float x) noexcept
            {
                const float y = b0 * x + z1;
                z1 = b1 * x - a1 * y + z2;
                z2 = b2 * x - a2 * y;
                return y;
            }
        };

        double sampleRate = 48000.0;

        // De-esser
        bool  deEssBypass    = false;
        float deEssThreshDb  = -22.0f;
        float deEssAmount    = 0.5f;
        float deEssEnvDb     = -96.0f;
        float deEssGrDb      = 0.0f;
        float deEssAtkCoeff  = 0.0f;
        float deEssRelCoeff  = 0.0f;

        std::array<juce::dsp::StateVariableTPTFilter<float>, kMaxChannels> sibDetector;
        std::array<juce::dsp::StateVariableTPTFilter<float>, kMaxChannels> highSplitter;

        // Tone (high shelf + 2x oversampled saturation)
        bool  toneBypass   = false;
        float airShelfDb   = 0.0f;
        float satAmount    = 0.0f;
        std::array<Biquad, kMaxChannels> airShelf;
        juce::dsp::Oversampling<float> oversampling {
            2, 1, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, false
        };

        // Safety limiter
        float limGainLinear = 1.0f;
        float limAtkCoeff   = 0.0f;
        float limRelCoeff   = 0.0f;
    };
}
