#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

namespace dsp
{
    /**
        Phase 3 DSP stage:
        - Stereo-linked, feed-forward soft-knee vocal compressor
        - Gain reduction smoothed in the dB domain (attack / release ballistics)
        - Fixed 6 dB soft knee, ratio 2:1 to 4:1
        - Optional gated auto-threshold aiming for ~4.5 dB gain reduction (3-6 dB window)
        - Smoothed makeup gain

        All processing is allocation-free and lock-free.
    */
    class VocalCompressor final
    {
    public:
        static constexpr int   kMaxChannels = 2;
        static constexpr float kSoftKneeDb  = 6.0f;
        static constexpr float kTargetAutoGrDb = 4.5f;

        VocalCompressor() = default;

        void prepare (double sampleRate);
        void reset() noexcept;

        enum class DetectorMode { Peak = 0, RMS = 1, Hybrid = 2 };

        void setParameters (bool         bypassed,
                            bool         autoThreshold,
                            float        manualThresholdDb,
                            float        ratio,
                            float        attackMs,
                            float        releaseMs,
                            float        makeupGainDb,
                            DetectorMode mode = DetectorMode::Peak) noexcept;

        /** Processes buffer in-place and returns the peak gain reduction (dB, >= 0) for metering. */
        float process (juce::AudioBuffer<float>& buffer) noexcept;

        float getEffectiveThresholdDb() const noexcept { return effectiveThresholdDb; }
        float getLastInputPeakDb() const noexcept      { return lastInputPeakDb; }

    private:
        float computeGainReductionDb (float inputDb, float thresholdDb, float ratio) const noexcept;
        void  updateBallistics() noexcept;

        double sampleRate = 48000.0;

        bool  bypassed          = false;
        bool  autoThreshold     = true;
        float manualThresholdDb = -18.0f;
        float ratio             = 3.0f;
        float attackMs          = 10.0f;
        float releaseMs         = 90.0f;

        float attackCoeff  = 0.0f;
        float releaseCoeff = 0.0f;
        float autoLevelAttackCoeff  = 0.0f;
        float autoLevelReleaseCoeff = 0.0f;

        float grEnvelopeDb         = 0.0f; // >= 0 dB (amount of reduction)
        float peakHolderDb         = -96.0f;
        float peakHoldReleaseCoeff = 0.0f;
        float trackedVocalLevelDb  = -14.0f;
        float effectiveThresholdDb = -18.0f;
        float smoothedThresholdDb  = -18.0f;
        float threshSmoothCoeff    = 0.0f;
        float lastInputPeakDb      = -96.0f;
        float rmsSqEnv             = 0.0f;
        float rmsWindowCoeff       = 0.0f;
        DetectorMode detectorMode  = DetectorMode::Peak;

        juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> makeupGainLinear;
    };
}
