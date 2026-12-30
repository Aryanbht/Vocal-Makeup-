#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>
#include <vector>

namespace dsp
{
    /**
        Production De-Noise DSP:
        - STFT: 2048 @ 48 kHz (scaled with sample rate, power of 2), 75% overlap,
          sqrt-Hann analysis/synthesis windows, exact unity WOLA scaling (0.5).
        - Noise profile N[k]: median power of non-vocal frames corrected for median bias (1 / ln(2)).
          Requires >= 0.5 s silence; manual "Learn Noise" overrides.
        - Fallback when no silence: minimum statistics with reduction capped at 4 dB + warning flag.
        - Decision-directed Wiener estimator:
            post  = |Y|^2 / N_eff
            prior = 0.98 * |S_prev|^2 / N_eff + 0.02 * max(post - 1, 0)
            G     = prior / (1 + prior)
            floor = max(G, 10^(-Reduction/20))   (default 8 dB, max 15 dB)
        - Frequency smoothing across neighbours; fast open (~5 ms), slow close (~80 ms).
        - Sensitivity scales N by 0.5 to 2.0. Never updates noise profile during singing.
        - Separate narrow 50 Hz mains hum harmonic notches (max 12 dB) only if detected in silence.
        - Zero allocation in process().
    */
    class DeNoise final
    {
    public:
        static constexpr int   kMaxChannels  = 2;
        static constexpr int   kMaxHumHarms  = 8; // 50..400 Hz
        static constexpr float kDefaultRedDb = 8.0f;
        static constexpr float kMaxRedCapDb  = 15.0f;
        static constexpr float kFallbackCapDb = 4.0f;

        DeNoise() = default;

        void prepare (double sampleRate);
        void reset() noexcept;

        void setParameters (bool bypassed, float reductionDb, float sensitivityPct) noexcept;

        /** Set learned noise profile from non-vocal / silent frames (message thread). */
        void learnNoiseFromSamples (const std::vector<float>& monoSamples, double sampleRate);

        /** Processes buffer in-place and returns peak noise reduction (dB, >= 0). */
        float process (juce::AudioBuffer<float>& buffer) noexcept;

        int   getLatencySamples() const noexcept { return fftSize; }
        bool  hasLearnedProfile() const noexcept { return profileLearned; }
        bool  isUsingFallback() const noexcept   { return usingFallback; }
        bool  hasDetectedHum() const noexcept    { return humDetected; }
        float getEstimatedNoiseFloorDb() const noexcept { return noiseFloorDb; }

    private:
        struct NotchBiquad
        {
            float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
            float z1 = 0.0f, z2 = 0.0f;
            void reset() noexcept { z1 = 0.0f; z2 = 0.0f; }
            void setNotch (double sampleRate, float freqHz, float depthDb) noexcept;
            float processSample (float x) noexcept
            {
                const float y = b0 * x + z1;
                z1 = b1 * x - a1 * y + z2;
                z2 = b2 * x - a2 * y;
                return y;
            }
        };

        void processHop (int numChannels) noexcept;
        void detectHumFromProfile() noexcept;

        double sampleRate = 48000.0;
        int    fftOrder   = 11;
        int    fftSize    = 2048;
        int    hopSize    = 512;
        int    numBins    = 1025;

        std::unique_ptr<juce::dsp::FFT> fft;
        std::vector<float> window;

        std::array<std::vector<float>, kMaxChannels> inputFifo;
        std::array<std::vector<float>, kMaxChannels> outputOverlap;
        std::array<std::vector<float>, kMaxChannels> fftBuf;

        std::vector<float> noiseProfile;    // N[k] bias-corrected power
        std::vector<float> prevCleanPow;    // |S_prev[k]|^2
        std::vector<float> gainBin;         // smoothed gain G[k]
        std::vector<float> gainScratch;     // temp for frequency smoothing
        std::vector<float> minStatPow;      // minimum statistics fallback

        // 50 Hz mains hum notches
        std::array<float, kMaxHumHarms> humDepthsDb {};
        std::array<std::array<NotchBiquad, kMaxChannels>, kMaxHumHarms> humNotches;

        int   hopWritePos     = 0;
        int   outReadPos      = 0;
        int   samplesSinceHop = 0;

        bool  bypassed       = false;
        float reductionDb    = kDefaultRedDb;
        float sensitivity    = 0.5f; // 0..1 -> N scale 0.5..2.0
        bool  profileLearned = false;
        bool  usingFallback  = true;
        bool  humDetected    = false;
        float noiseFloorDb   = -96.0f;
        float openCoeff      = 0.7f;
        float closeCoeff     = 0.12f;
        float lastPeakRedDb  = 0.0f;
    };
}
