#pragma once

#include <juce_dsp/juce_dsp.h>
#include <array>

namespace dsp
{
    /**
        Phase 7 DSP stage:
        STFT Resonance Suppressor (2048 samples, 75% overlap / hop 512).
        - Uses sqrt-Hann analysis/synthesis windows for constant-gain overlap-add (WOLA).
        - Stereo-linked magnitude detection against a smoothed spectral baseline (220-5500 Hz).
        - Smooth temporal attack/release per bin to avoid watery/phaser artifacts.
        - Hard-capped at <= 6.0 dB maximum reduction.
        - Constant latency: kFftSize - kHopSize = 1536 samples (reported to host for PDC).

        All processing is allocation-free and lock-free.
    */
    class ResonanceSuppressor final
    {
    public:
        static constexpr int   kMaxChannels  = 2;
        static constexpr int   kFftOrder     = 11;                   // 2048 samples
        static constexpr int   kFftSize      = 1 << kFftOrder;
        static constexpr int   kHopSize      = kFftSize / 4;         // 512 samples (75% overlap)
        static constexpr int   kNumBins      = kFftSize / 2 + 1;
        static constexpr int   kLatency      = kFftSize;             // exact circular WOLA delay = 2048 samples
        static constexpr int   kVisBands     = 64;                   // for live spectrum overlay
        static constexpr float kMaxCapDb     = 6.0f;

        ResonanceSuppressor();

        void prepare (double sampleRate);
        void reset() noexcept;

        void setParameters (bool bypassed, float amountPercent, float maxReductionDb) noexcept;

        /** Processes buffer in-place and returns peak resonance reduction (dB, >= 0). */
        float process (juce::AudioBuffer<float>& buffer) noexcept;

        static constexpr int getLatencySamples() noexcept { return kLatency; }

        /** Returns live per-band resonance reduction (dB, >= 0) across 300-5500 Hz (log-spaced). */
        void copyReductionCurveDb (std::array<float, kVisBands>& dest) const noexcept
        {
            dest = visReductionDb;
        }

    private:
        void processHop (int numChannels) noexcept;

        juce::dsp::FFT fft { kFftOrder };
        std::array<float, kFftSize> window {};

        // Per-channel circular input/output ring buffers for WOLA framing
        std::array<std::array<float, kFftSize>, kMaxChannels> inputFifo {};
        std::array<std::array<float, kFftSize>, kMaxChannels> outputOverlap {};
        std::array<std::array<float, kFftSize * 2>, kMaxChannels> fftBuf {};

        // Spectral working buffers (fixed-size, zero heap allocation)
        std::array<float, kNumBins> mag {};
        std::array<float, kNumBins> smoothedEnvDb {};
        std::array<float, kNumBins> binDb {};
        std::array<float, kNumBins> binGain {}; // smoothed linear gain [0.5 .. 1.0]
        std::array<float, kVisBands> visReductionDb {};

        int    hopWritePos = 0;
        int    outReadPos  = 0;
        int    samplesSinceHop = 0;
        double sampleRate  = 48000.0;

        bool   bypassed       = false;
        float  amount         = 0.6f; // 0..1
        float  maxReductionDb = 6.0f; // 0..6
        float  lastPeakRedDb  = 0.0f;
    };
}
