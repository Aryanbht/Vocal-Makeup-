#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <vector>

namespace dsp
{
    /**
        Production De-Click DSP (Godsill-Rayner LSAR, order-32 Burg AR):
        - 40 ms overlapping blocks (50% overlap Hann window), scaled with sample rate.
        - Residual e[n] = x[n] - pred(x[n]), robust sigma = median(|e|) / 0.6745.
        - Flag |e[n]| > K * sigma (Sensitivity 0-100 maps K: 10 -> 4).
        - >4 kHz short-spike check against surrounding 20 ms raises confidence.
        - Merge flags < 1 ms apart, pad each side by 0.2 ms.
        - Rejects: > maxClickMs (cap 5 ms), pitch-periodic vocal pulses, and voice/consonant onsets (t, k, p).
        - Repairs with banded Cholesky least-squares AR interpolation (2-pass: refit excluding flags, re-interpolate).
        - Zero allocation in process(): all buffers and matrices preallocated in prepare().
    */
    class DeClick final
    {
    public:
        static constexpr int   kMaxChannels = 2;
        static constexpr int   kArOrder     = 32;
        static constexpr float kMaxCapMs    = 5.0f;

        DeClick() = default;

        void prepare (double sampleRate);
        void reset() noexcept;

        void setParameters (bool bypassed, float sensitivityPct, float maxClickMs) noexcept;

        /** Processes buffer in-place. Returns number of click spans repaired in this block. */
        int process (juce::AudioBuffer<float>& buffer) noexcept;

        int getLatencySamples() const noexcept { return blockSize; }
        int getLastBlockRepairedClicks() const noexcept { return lastBlockClicks; }

    private:
        struct ClickSpan
        {
            int start = 0; // inclusive in block
            int end   = 0; // exclusive in block
        };

        struct ChannelState
        {
            std::vector<float> inRing;
            std::vector<float> outOverlap;
            std::vector<float> block;
            std::vector<float> work;
            std::vector<float> residual;
            std::vector<float> residualAbs;
            std::vector<float> hfSignal;
            std::vector<uint8_t> flags;
            std::vector<uint8_t> origFlags;
            std::vector<ClickSpan> spans;

            // Burg scratch buffers (preallocated)
            std::vector<float> burgF;
            std::vector<float> burgB;

            // Banded Cholesky buffers for Godsill-Rayner LSAR (size maxSpan x (kArOrder+1))
            std::vector<float> bandL;
            std::vector<float> rhs;
            std::vector<float> sol;

            std::array<float, kArOrder> arCoeffs {};
        };

        void processBlockFrame (ChannelState& ch, bool active) noexcept;
        void fitArBurg (ChannelState& ch, const float* data, int n,
                        const uint8_t* excludeFlags, std::array<float, kArOrder>& coeffs) noexcept;
        bool isPitchPeriodic (const float* data, int n, int center) const noexcept;
        void solveLsarSpan (ChannelState& ch, const std::array<float, kArOrder>& a,
                            int start, int end) noexcept;

        double sampleRate = 48000.0;
        int    blockSize  = 1920; // ~40 ms @ 48 kHz
        int    hopSize    = 960;  // 50% overlap
        int    ringSize   = 4096;

        int    writePos        = 0;
        int    readPos         = 0;
        int    samplesSinceHop = 0;

        bool   bypassed        = false;
        float  sensitivity     = 0.40f;
        float  maxClickMs      = 3.0f;
        int    maxClickSamples = 144;
        int    mergeGapSamples = 48;
        int    padSamples      = 10;
        int    hfWinSamples    = 960; // 20 ms
        int    onsetWinSamples = 480; // 10 ms
        float  hpCoeff4k       = 0.65f;
        int    lastBlockClicks = 0;

        std::vector<float> hannWindow;
        std::array<ChannelState, kMaxChannels> channels;
    };
}
