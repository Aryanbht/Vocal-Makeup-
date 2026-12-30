#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>

namespace dsp
{
    /**
        5-band broad Match EQ stage placed directly after the High-Pass Filter.
        - Fixed broad vocal centres: 220, 550, 1400, 3500, 8500 Hz (Q = 0.85)
        - Boost limit: +3.0 dB, Cut limit: -5.0 dB
        - Scaled smoothly by master Amount (exact unity bypass at 0%).
        - Zero allocation, zero locks in process().
    */
    class MatchEq final
    {
    public:
        static constexpr int   kMaxChannels = 2;
        static constexpr int   kNumBands    = 5;
        static constexpr float kMinGainDb   = -5.0f;
        static constexpr float kMaxGainDb   =  3.0f;
        static constexpr float kBandQ       =  0.85f;

        static constexpr std::array<float, kNumBands> kBandFreqsHz {
            220.0f, 550.0f, 1400.0f, 3500.0f, 8500.0f
        };

        MatchEq();

        void prepare (double sampleRate);
        void reset() noexcept;

        void setParameters (bool bypassed,
                            const std::array<float, kNumBands>& bandGainsDb) noexcept;

        void process (juce::AudioBuffer<float>& buffer) noexcept;

        /** Evaluates the combined Match EQ magnitude response (dB) at a given frequency. */
        static float evaluateCombinedDb (const std::array<float, kNumBands>& bandGainsDb,
                                         float freqHz) noexcept;

    private:
        struct Biquad
        {
            float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
            float a1 = 0.0f, a2 = 0.0f;
            float z1 = 0.0f, z2 = 0.0f;

            void reset() noexcept { z1 = 0.0f; z2 = 0.0f; }
            void setPeaking (double sampleRate, float freqHz, float q, float gainDb) noexcept;

            float processSample (float x) noexcept
            {
                const float y = b0 * x + z1;
                z1 = b1 * x - a1 * y + z2;
                z2 = b2 * x - a2 * y;
                return y;
            }
        };

        double sampleRate = 48000.0;
        bool   bypassed   = false;
        std::array<float, kNumBands> currentGainsDb {};
        std::array<std::array<Biquad, kMaxChannels>, kNumBands> filters;
    };
}
