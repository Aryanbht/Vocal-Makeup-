#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>

namespace dsp
{
    /**
        Phase 6 DSP stage:
        Two-band Dynamic EQ targeting mobile-phone vocal problems:
        - Band 1 (Mud):      200-350 Hz, max 6 dB dynamic cut
        - Band 2 (Boxiness): 350-600 Hz, max 6 dB dynamic cut

        Each band uses a stereo-linked bandpass sidechain detector with smooth
        attack/release ballistics driving a peaking EQ cut (RBJ cookbook biquad).
        All processing is allocation-free and lock-free.
    */
    class DynamicEq final
    {
    public:
        static constexpr int   kMaxChannels = 2;
        static constexpr int   kNumBands    = 2;
        static constexpr float kMaxCutCapDb = 6.0f;

        struct BandParams
        {
            float freqHz      = 275.0f;
            float q           = 1.5f;
            float thresholdDb = -24.0f;
            float maxCutDb    = 4.0f;
        };

        DynamicEq();

        void prepare (double sampleRate);
        void reset() noexcept;

        void setParameters (bool bypassed,
                            const BandParams& mudBand,
                            const BandParams& boxBand) noexcept;

        void process (juce::AudioBuffer<float>& buffer) noexcept;

        float getBandCutDb (int bandIndex) const noexcept
        {
            if (bandIndex < 0 || bandIndex >= kNumBands)
                return 0.0f;
            return bands[static_cast<size_t> (bandIndex)].currentCutDb;
        }

        float getBandFreqHz (int bandIndex) const noexcept
        {
            if (bandIndex < 0 || bandIndex >= kNumBands)
                return 0.0f;
            return bands[static_cast<size_t> (bandIndex)].params.freqHz;
        }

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

        struct BandState
        {
            BandParams params;
            std::array<juce::dsp::StateVariableTPTFilter<float>, kMaxChannels> detector;
            std::array<Biquad, kMaxChannels> eq;

            float envDb        = -96.0f;
            float currentCutDb = 0.0f; // >= 0 dB reduction
            float rmsAccum     = 0.0f;
            int   subCount     = 0;
        };

        double sampleRate   = 48000.0;
        bool   bypassed     = false;
        float  attackCoeff  = 0.0f;
        float  releaseCoeff = 0.0f;
        float  cutSmoothCoeff = 0.0f;

        std::array<BandState, kNumBands> bands;
    };
}
