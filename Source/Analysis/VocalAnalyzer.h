#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>
#include <vector>
#include "LockFreeAudioFifo.h"

namespace analysis
{
    struct ResonantPeak
    {
        float freqHz         = 0.0f;
        float excessDb       = 0.0f;
        float persistencePct = 0.0f; // % of voiced frames where peak exceeded +6 dB
    };

    struct VocalAnalysisResult
    {
        static constexpr int kNumThirdOctBands = 21;
        static constexpr int kNumMatchBands    = 5;

        bool         valid        = false;
        juce::String message;
        juce::String reportText;  // Step 6: detailed human-readable report of every move & why

        double       durationSec       = 0.0;
        double       voicedDurationSec = 0.0;
        int          voicedFrameCount  = 0;

        float        peakDb            = -96.0f;
        float        rmsDb             = -96.0f;
        float        voicedRmsDb       = -96.0f;
        float        noiseFloorDb      = -96.0f;
        float        crestFactorDb     = 0.0f;

        float        lowestPitchHz     = 0.0f;
        float        sibilanceRatioDb  = -40.0f;

        // 1/3-octave median power density across voiced frames (normalized to -18 dBFS RMS)
        std::array<float, kNumThirdOctBands> bandDensityDb {};

        std::vector<ResonantPeak> resonantPeaks;

        // Recommended parameter values (only applied when valid == true)
        float recInputGainDb  = 0.0f;
        float recHpFreqHz     = 80.0f;
        int   recHpSlopeIndex = 0;

        // Step 2: Match EQ (5 broad bands: 220, 550, 1400, 3500, 8500 Hz)
        std::array<float, kNumMatchBands> recMatchEqGainsDb {};

        // Step 3: Remaining problems AFTER tone correction
        float recMudFreqHz    = 275.0f;
        float recMudMaxCutDb  = 0.0f;
        float recMudThreshDb  = -24.0f;
        float recMudP70RelDb  = 0.0f;
        float recBoxFreqHz    = 460.0f;
        float recBoxMaxCutDb  = 0.0f;
        float recBoxThreshDb  = -24.0f;
        float recResAmountPct = 0.0f;
        float recResMaxDb     = 0.0f;

        // Step 4: Compressor (mode chosen from vocal crest factor, short-term levels aiming for 3-4 dB GR)
        int   recCompMode      = 0;     // 0 = Peak, 1 = RMS, 2 = Hybrid
        float recCompRatio     = 2.5f;
        float recCompAttackMs  = 14.0f;
        float recCompReleaseMs = 110.0f;
        float recCompThreshDb  = -18.0f;

        // Step 5: Safety check results
        float safetyScale      = 1.0f;
        float safetySibRiseDb  = 0.0f;
        float safetyNoiseRiseDb = 0.0f;

        // De-esser & Tone recommendations (Phase 8)
        float recDeEssThreshDb = -30.0f;
        float recDeEssAmountPct = 60.0f;
        float recAirShelfDb    = 1.0f;
        float recSatAmountPct  = 20.0f;
    };

    /**
        Off-thread vocal analyzer for Learn mode (Steps 1-4):
        1. Captures 10-30 s mono audio via lock-free FIFO (resets completely every run).
        2. Normalizes analysis copy to -18 dBFS RMS so results don't depend on input volume.
        3. Measures 1/3-octave median power density across voiced frames only (YIN).
        4. Fits 5-band broad Match EQ against editable tilt target (flat 150-500 Hz, -4.5 dB/oct above).
        5. Re-analyzes AFTER Match EQ for persistent resonances (>6 dB in >40% frames, max 4, <=4 dB)
           and mud dynamic EQ (70th percentile relative level, max 3 dB, combined cut <= 6 dB).
        6. Sets compressor ratio (2-3:1), attack (10-20 ms), release (80-150 ms) and threshold from short-term levels.
        7. Writes a full diagnostic log per Learn run (message thread only).
    */
    class VocalAnalyzer final
    {
    public:
        static constexpr int   kFftOrder    = 11; // 2048 samples
        static constexpr int   kFftSize     = 1 << kFftOrder;
        static constexpr int   kHopSize     = 512;
        static constexpr int   kNumBins     = kFftSize / 2;
        static constexpr float kMinLearnSec = 10.0f;
        static constexpr float kMaxLearnSec = 30.0f;
        static constexpr float kNormRmsDb   = -18.0f;

        static constexpr std::array<float, VocalAnalysisResult::kNumThirdOctBands> kThirdOctCentresHz {
            100.0f, 125.0f, 160.0f, 200.0f, 250.0f, 315.0f, 400.0f,
            500.0f, 630.0f, 800.0f, 1000.0f, 1250.0f, 1600.0f, 2000.0f,
            2500.0f, 3150.0f, 4000.0f, 5000.0f, 6300.0f, 8000.0f, 10000.0f
        };

        VocalAnalyzer() = default;

        void startCapture (double sampleRate);
        void pullFromFifo (LockFreeAudioFifo& fifo);
        void stopWithoutApply() noexcept { capturing = false; }

        /** Direct buffer injection helper for offline automated tests. */
        VocalAnalysisResult analyzeSamples (const std::vector<float>& samples,
                                            double sampleRate,
                                            bool writeLogFile = false);

        bool   isCapturing() const noexcept { return capturing; }
        double getCapturedSeconds() const noexcept;
        bool   reachedMaxDuration() const noexcept { return getCapturedSeconds() >= kMaxLearnSec; }
        const std::vector<float>& getCaptureBuffer() const noexcept { return captureBuffer; }

        VocalAnalysisResult finishAndAnalyze (bool writeLogFile = true);

    private:
        float estimatePitchYin (const float* frame, float& outMinCmnd) const noexcept;
        static float computeMedian (std::vector<float>& values) noexcept;
        static float computePercentile (std::vector<float>& values, float p01) noexcept;
        void writeLearnLog (const VocalAnalysisResult& res) const;

        juce::dsp::FFT forwardFFT { kFftOrder };
        juce::dsp::WindowingFunction<float> window { kFftSize, juce::dsp::WindowingFunction<float>::hann };

        double sampleRate = 48000.0;
        bool   capturing  = false;
        size_t maxSamples = 0;

        std::vector<float> captureBuffer;
        std::vector<float> pullScratch;

        mutable std::array<float, kFftSize / 2> yinDiff {};
        mutable std::array<float, kFftSize / 2> yinCmnd {};
    };
}
