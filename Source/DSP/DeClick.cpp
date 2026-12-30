#include "DeClick.h"
#include <algorithm>
#include <cmath>

namespace dsp
{
    void DeClick::prepare (double newSampleRate)
    {
        sampleRate = (newSampleRate > 0.0) ? newSampleRate : 48000.0;

        // ~40 ms block, forced even for exact 50% overlap Hann reconstruction
        blockSize = juce::jmax (512, (static_cast<int> (std::round (0.040 * sampleRate)) / 2) * 2);
        hopSize   = blockSize / 2;
        ringSize  = blockSize * 2;

        mergeGapSamples = juce::jmax (2, static_cast<int> (std::round (0.001 * sampleRate)));
        padSamples      = juce::jmax (1, static_cast<int> (std::round (0.0002 * sampleRate)));
        hfWinSamples    = juce::jmax (32, static_cast<int> (std::round (0.020 * sampleRate)));
        onsetWinSamples = juce::jmax (32, static_cast<int> (std::round (0.010 * sampleRate)));

        const float rc = 1.0f / (2.0f * juce::MathConstants<float>::pi * 4000.0f);
        const float dt = 1.0f / static_cast<float> (sampleRate);
        hpCoeff4k = rc / (rc + dt);

        hannWindow.resize (static_cast<size_t> (blockSize));
        constexpr double twoPi = 2.0 * juce::MathConstants<double>::pi;
        for (int n = 0; n < blockSize; ++n)
            hannWindow[static_cast<size_t> (n)] = static_cast<float> (
                0.5 * (1.0 - std::cos (twoPi * static_cast<double> (n) / static_cast<double> (blockSize))));

        const int hardMaxClick = juce::jmax (8, static_cast<int> (std::round (0.005 * sampleRate)) + padSamples * 4 + 8);
        const int maxSpanAlloc = hardMaxClick + 16;

        for (auto& ch : channels)
        {
            ch.inRing.assign (static_cast<size_t> (ringSize), 0.0f);
            ch.outOverlap.assign (static_cast<size_t> (ringSize), 0.0f);
            ch.block.assign (static_cast<size_t> (blockSize), 0.0f);
            ch.work.assign (static_cast<size_t> (blockSize), 0.0f);
            ch.residual.assign (static_cast<size_t> (blockSize), 0.0f);
            ch.residualAbs.assign (static_cast<size_t> (blockSize), 0.0f);
            ch.hfSignal.assign (static_cast<size_t> (blockSize), 0.0f);
            ch.flags.assign (static_cast<size_t> (blockSize), 0);
            ch.origFlags.assign (static_cast<size_t> (blockSize), 0);
            ch.spans.reserve (64);

            ch.burgF.assign (static_cast<size_t> (blockSize), 0.0f);
            ch.burgB.assign (static_cast<size_t> (blockSize), 0.0f);

            ch.bandL.assign (static_cast<size_t> (maxSpanAlloc * (kArOrder + 1)), 0.0f);
            ch.rhs.assign (static_cast<size_t> (maxSpanAlloc), 0.0f);
            ch.sol.assign (static_cast<size_t> (maxSpanAlloc), 0.0f);
        }

        setParameters (bypassed, sensitivity * 100.0f, maxClickMs);
        reset();
    }

    void DeClick::reset() noexcept
    {
        for (auto& ch : channels)
        {
            std::fill (ch.inRing.begin(), ch.inRing.end(), 0.0f);
            std::fill (ch.outOverlap.begin(), ch.outOverlap.end(), 0.0f);
            std::fill (ch.block.begin(), ch.block.end(), 0.0f);
            std::fill (ch.work.begin(), ch.work.end(), 0.0f);
            std::fill (ch.residual.begin(), ch.residual.end(), 0.0f);
            std::fill (ch.residualAbs.begin(), ch.residualAbs.end(), 0.0f);
            std::fill (ch.hfSignal.begin(), ch.hfSignal.end(), 0.0f);
            std::fill (ch.flags.begin(), ch.flags.end(), static_cast<uint8_t> (0));
            std::fill (ch.origFlags.begin(), ch.origFlags.end(), static_cast<uint8_t> (0));
            ch.spans.clear();
            ch.arCoeffs.fill (0.0f);
        }
        writePos = 0;
        readPos  = 0;
        samplesSinceHop = 0;
        lastBlockClicks = 0;
    }

    void DeClick::setParameters (bool newBypassed, float sensitivityPct, float newMaxClickMs) noexcept
    {
        bypassed    = newBypassed;
        sensitivity = juce::jlimit (0.0f, 1.0f, sensitivityPct * 0.01f);
        maxClickMs  = juce::jlimit (0.5f, kMaxCapMs, newMaxClickMs);
        maxClickSamples = juce::jmax (4, static_cast<int> (std::round (maxClickMs * 0.001f * sampleRate)));
    }

    void DeClick::fitArBurg (ChannelState& ch, const float* data, int n,
                             const uint8_t* excludeFlags,
                             std::array<float, kArOrder>& coeffs) noexcept
    {
        coeffs.fill (0.0f);
        if (n <= kArOrder + 4)
            return;

        for (int i = 0; i < n; ++i)
        {
            const float v = data[i];
            ch.burgF[static_cast<size_t> (i)] = v;
            ch.burgB[static_cast<size_t> (i)] = v;
        }

        std::array<float, kArOrder> a {};
        std::array<float, kArOrder> aPrev {};

        for (int m = 1; m <= kArOrder; ++m)
        {
            float num = 0.0f;
            float den = 0.0f;

            for (int i = m; i < n; ++i)
            {
                if (excludeFlags != nullptr && (excludeFlags[i] || excludeFlags[i - m]))
                    continue;
                const float fi = ch.burgF[static_cast<size_t> (i)];
                const float bi = ch.burgB[static_cast<size_t> (i - 1)];
                num += fi * bi;
                den += fi * fi + bi * bi;
            }

            if (den <= 1.0e-10f)
                break;

            const float k = juce::jlimit (-0.985f, 0.985f, 2.0f * num / den);
            a[static_cast<size_t> (m - 1)] = k;

            for (int j = 0; j < m - 1; ++j)
                a[static_cast<size_t> (j)] = aPrev[static_cast<size_t> (j)]
                                           - k * aPrev[static_cast<size_t> (m - 2 - j)];

            // Update forward & backward prediction errors in-place (reverse i for b[])
            for (int i = n - 1; i >= m; --i)
            {
                const float fi = ch.burgF[static_cast<size_t> (i)];
                const float bi = ch.burgB[static_cast<size_t> (i - 1)];
                ch.burgF[static_cast<size_t> (i)] = fi - k * bi;
                ch.burgB[static_cast<size_t> (i)] = bi - k * fi;
            }

            aPrev = a;
        }

        coeffs = a;
    }

    bool DeClick::isPitchPeriodic (const float* data, int n, int center) const noexcept
    {
        // Check if spike repeats at vocal pitch period (70 - 500 Hz)
        const int minLag = juce::jmax (16, static_cast<int> (sampleRate / 500.0));
        const int maxLag = juce::jmin (n / 2 - 4, static_cast<int> (sampleRate / 70.0));
        if (maxLag <= minLag)
            return false;

        const float centerVal = std::abs (data[center]);
        if (centerVal < 1.0e-5f)
            return false;

        int repeatHits = 0;
        for (int sign : { -1, 1 })
        {
            for (int lag = minLag; lag <= maxLag; lag += 2)
            {
                const int idx = center + sign * lag;
                if (idx >= 0 && idx < n && std::abs (data[idx]) > centerVal * 0.55f)
                {
                    ++repeatHits;
                    break;
                }
            }
        }
        return (repeatHits == 2);
    }

    void DeClick::solveLsarSpan (ChannelState& ch, const std::array<float, kArOrder>& a,
                                 int start, int end) noexcept
    {
        const int L = end - start;
        const int N = blockSize;
        if (L <= 0 || start < kArOrder || end + kArOrder > N)
            return;

        // Prediction-error filter h = [1, -a[0], -a[1], ..., -a[p-1]]
        std::array<float, kArOrder + 1> h {};
        h[0] = 1.0f;
        for (int k = 0; k < kArOrder; ++k)
            h[static_cast<size_t> (k + 1)] = -a[static_cast<size_t> (k)];

        // Build symmetric positive-definite banded normal equations:
        //   (A^T A) x_u = - A^T b
        // where residuals r_i = sum_{m=0..p} h[m] * x[i - m] involve unknown x[start..end-1].
        const int bw = kArOrder + 1;
        std::fill (ch.bandL.begin(), ch.bandL.begin() + static_cast<ptrdiff_t> (L * bw), 0.0f);
        std::fill (ch.rhs.begin(), ch.rhs.begin() + static_cast<ptrdiff_t> (L), 0.0f);

        // Residual row indices i affected by unknowns [start .. end-1]: i in [start .. end - 1 + p]
        const int iMin = start;
        const int iMax = juce::jmin (N - 1, end - 1 + kArOrder);

        for (int i = iMin; i <= iMax; ++i)
        {
            // Known contribution b_i
            float bi = 0.0f;
            for (int m = 0; m <= kArOrder; ++m)
            {
                const int idx = i - m;
                if (idx >= 0 && idx < N && (idx < start || idx >= end))
                    bi += h[static_cast<size_t> (m)] * ch.work[static_cast<size_t> (idx)];
            }

            // Accumulate unknown contributions into banded lower triangle and RHS
            for (int m1 = 0; m1 <= kArOrder; ++m1)
            {
                const int u1 = i - m1;
                if (u1 < start || u1 >= end) continue;
                const int row = u1 - start;
                const float h1 = h[static_cast<size_t> (m1)];

                ch.rhs[static_cast<size_t> (row)] -= h1 * bi;

                for (int m2 = 0; m2 <= kArOrder; ++m2)
                {
                    const int u2 = i - m2;
                    if (u2 < start || u2 > u1) continue;
                    const int col = u2 - start;
                    const int diff = row - col; // 0..kArOrder
                    ch.bandL[static_cast<size_t> (row * bw + diff)] += h1 * h[static_cast<size_t> (m2)];
                }
            }
        }

        // Tiny Tikhonov diagonal loading guarantees strict positive definiteness
        for (int row = 0; row < L; ++row)
            ch.bandL[static_cast<size_t> (row * bw)] += 1.0e-5f;

        // Banded Cholesky factorization: A^T A = L L^T
        for (int i = 0; i < L; ++i)
        {
            for (int j = juce::jmax (0, i - kArOrder); j <= i; ++j)
            {
                double sum = static_cast<double> (ch.bandL[static_cast<size_t> (i * bw + (i - j))]);
                const int kStart = juce::jmax (0, i - kArOrder);
                for (int k = kStart; k < j; ++k)
                {
                    sum -= static_cast<double> (ch.bandL[static_cast<size_t> (i * bw + (i - k))])
                         * static_cast<double> (ch.bandL[static_cast<size_t> (j * bw + (j - k))]);
                }

                if (i == j)
                    ch.bandL[static_cast<size_t> (i * bw)] = static_cast<float> (std::sqrt (juce::jmax (1.0e-12, sum)));
                else
                    ch.bandL[static_cast<size_t> (i * bw + (i - j))] = static_cast<float> (sum / ch.bandL[static_cast<size_t> (j * bw)]);
            }
        }

        // Forward substitution: L y = rhs
        for (int i = 0; i < L; ++i)
        {
            double sum = static_cast<double> (ch.rhs[static_cast<size_t> (i)]);
            for (int k = juce::jmax (0, i - kArOrder); k < i; ++k)
                sum -= static_cast<double> (ch.bandL[static_cast<size_t> (i * bw + (i - k))])
                     * static_cast<double> (ch.sol[static_cast<size_t> (k)]);
            ch.sol[static_cast<size_t> (i)] = static_cast<float> (sum / ch.bandL[static_cast<size_t> (i * bw)]);
        }

        // Backward substitution: L^T x = y
        for (int i = L - 1; i >= 0; --i)
        {
            double sum = static_cast<double> (ch.sol[static_cast<size_t> (i)]);
            for (int k = i + 1; k < juce::jmin (L, i + kArOrder + 1); ++k)
                sum -= static_cast<double> (ch.bandL[static_cast<size_t> (k * bw + (k - i))])
                     * static_cast<double> (ch.sol[static_cast<size_t> (k)]);
            ch.sol[static_cast<size_t> (i)] = static_cast<float> (sum / ch.bandL[static_cast<size_t> (i * bw)]);
        }

        // Safe peak guard from surrounding clean context
        float ctxPeak = 0.0f;
        for (int i = juce::jmax (0, start - 32); i < start; ++i)
            ctxPeak = juce::jmax (ctxPeak, std::abs (ch.work[static_cast<size_t> (i)]));
        for (int i = end; i < juce::jmin (N, end + 32); ++i)
            ctxPeak = juce::jmax (ctxPeak, std::abs (ch.work[static_cast<size_t> (i)]));
        const float clampLim = juce::jmax (0.01f, ctxPeak * 1.25f);

        for (int i = 0; i < L; ++i)
            ch.work[static_cast<size_t> (start + i)] = juce::jlimit (-clampLim, clampLim, ch.sol[static_cast<size_t> (i)]);
    }

    void DeClick::processBlockFrame (ChannelState& ch, bool active) noexcept
    {
        const int N = blockSize;

        // Copy latest 40 ms block ending at writePos from circular input ring
        const int readStart = (writePos - N + ringSize) % ringSize;
        for (int n = 0; n < N; ++n)
        {
            const int idx = (readStart + n) % ringSize;
            ch.block[static_cast<size_t> (n)] = ch.inRing[static_cast<size_t> (idx)];
            ch.work[static_cast<size_t> (n)]  = ch.block[static_cast<size_t> (n)];
        }

        int repairedInFrame = 0;

        if (active)
        {
            // Fast silence check: skip AR modeling on silent/near-silent frames
            float blockPeak = 0.0f;
            for (int n = 0; n < N; ++n)
                blockPeak = juce::jmax (blockPeak, std::abs (ch.block[static_cast<size_t> (n)]));

            if (blockPeak < 0.004f)
            {
                active = false;
            }
        }

        if (active)
        {
            // 1. Fit order-32 Burg AR model on a centered 512-sample sub-window (~3.5x faster,
            //    still covers multiple full vocal pitch cycles for stable AR estimation).
            const int fitLen   = juce::jmin (N, 512);
            const int fitStart = (N - fitLen) / 2;
            fitArBurg (ch, ch.block.data() + fitStart, fitLen, nullptr, ch.arCoeffs);

            // 2. Compute LP residual e[n] = x[n] - pred(x[n]) and >4 kHz signal
            float prevX = ch.block[0], prevHp = 0.0f;
            int resCount = 0;
            for (int n = 0; n < N; ++n)
            {
                const float x = ch.block[static_cast<size_t> (n)];
                const float hp = hpCoeff4k * (prevHp + x - prevX);
                prevX = x; prevHp = hp;
                ch.hfSignal[static_cast<size_t> (n)] = hp;

                if (n >= kArOrder)
                {
                    float pred = 0.0f;
                    for (int k = 0; k < kArOrder; ++k)
                        pred += ch.arCoeffs[static_cast<size_t> (k)] * ch.block[static_cast<size_t> (n - 1 - k)];
                    const float e = x - pred;
                    ch.residual[static_cast<size_t> (n)] = e;
                    ch.residualAbs[static_cast<size_t> (resCount++)] = std::abs (e);
                }
                else
                {
                    ch.residual[static_cast<size_t> (n)] = 0.0f;
                }
            }

            // 3. Robust noise scale: sigma = median(|e|) / 0.6745
            float sigma = 0.0f;
            if (resCount > 0)
            {
                const int mid = resCount / 2;
                std::nth_element (ch.residualAbs.begin(), ch.residualAbs.begin() + mid,
                                  ch.residualAbs.begin() + resCount);
                sigma = ch.residualAbs[static_cast<size_t> (mid)] / 0.6745f;
            }

            if (sigma > 1.0e-5f)
            {
                // Sensitivity 0-100 maps K from 10.0 to 4.0
                const float K = 10.0f - 6.0f * sensitivity;
                const float thresh = K * sigma;

                std::fill (ch.flags.begin(), ch.flags.end(), static_cast<uint8_t> (0));

                // 4. Flag |e[n]| > K * sigma with >4 kHz 20 ms confidence boost
                for (int n = kArOrder + 2; n < N - kArOrder - 2; ++n)
                {
                    const float absE = std::abs (ch.residual[static_cast<size_t> (n)]);
                    if (absE > thresh && absE > 0.004f)
                    {
                        const int hStart = juce::jmax (0, n - hfWinSamples / 2);
                        const int hEnd   = juce::jmin (N, n + hfWinSamples / 2);
                        double hfSq = 0.0;
                        for (int j = hStart; j < hEnd; ++j)
                            hfSq += static_cast<double> (ch.hfSignal[static_cast<size_t> (j)]) * ch.hfSignal[static_cast<size_t> (j)];
                        const float hfRms = std::sqrt (static_cast<float> (hfSq / juce::jmax (1, hEnd - hStart)));
                        const float hfPeak = std::abs (ch.hfSignal[static_cast<size_t> (n)]);

                        // Strong residual spike OR HF spike raises confidence
                        if (absE > thresh * 1.25f || hfPeak > hfRms * 3.0f)
                            ch.flags[static_cast<size_t> (n)] = 1;
                    }
                }

                // 5. Merge flags < 1 ms apart, pad each side by 0.2 ms, filter false clicks
                ch.spans.clear();
                int i = kArOrder + 2;
                while (i < N - kArOrder - 2)
                {
                    if (! ch.flags[static_cast<size_t> (i)]) { ++i; continue; }
                    int s = i;
                    int e = i + 1;
                    while (e < N - kArOrder - 2)
                    {
                        if (ch.flags[static_cast<size_t> (e)]) { ++e; continue; }
                        int gapEnd = e;
                        while (gapEnd < N - kArOrder - 2 && ! ch.flags[static_cast<size_t> (gapEnd)] && (gapEnd - e) <= mergeGapSamples)
                            ++gapEnd;
                        if (gapEnd < N - kArOrder - 2 && ch.flags[static_cast<size_t> (gapEnd)] && (gapEnd - e) <= mergeGapSamples)
                            e = gapEnd + 1;
                        else
                            break;
                    }

                    const int ps = juce::jmax (kArOrder, s - padSamples);
                    const int pe = juce::jmin (N - kArOrder, e + padSamples);
                    const int len = pe - ps;

                    // Reject false clicks:
                    //  a) longer than maxClickSamples (cap 5 ms)
                    bool reject = (len <= 0 || len > maxClickSamples);

                    //  b) peaks repeating at pitch period (vocal cord pulses)
                    if (! reject && isPitchPeriodic (ch.residual.data(), N, (s + e) / 2))
                        reject = true;

                    //  c) onsets followed by sustained voice/consonant (t, k, p, word starts)
                    if (! reject)
                    {
                        const int pre0 = juce::jmax (0, ps - onsetWinSamples);
                        const int post1 = juce::jmin (N, pe + onsetWinSamples);
                        double preSq = 0.0, postSq = 0.0;
                        for (int j = pre0; j < ps; ++j) preSq += ch.block[static_cast<size_t> (j)] * ch.block[static_cast<size_t> (j)];
                        for (int j = pe; j < post1; ++j) postSq += ch.block[static_cast<size_t> (j)] * ch.block[static_cast<size_t> (j)];
                        const float preRms = std::sqrt (static_cast<float> (preSq / juce::jmax (1, ps - pre0)));
                        const float postRms = std::sqrt (static_cast<float> (postSq / juce::jmax (1, post1 - pe)));
                        if (postRms > preRms * 3.5f && postRms > 0.015f)
                            reject = true;
                    }

                    if (! reject && ch.spans.size() < 8)
                        ch.spans.push_back ({ ps, pe });

                    i = e;
                }

                // 6. Pass 1: LSAR interpolation on accepted click spans
                if (! ch.spans.empty())
                {
                    std::fill (ch.origFlags.begin(), ch.origFlags.end(), static_cast<uint8_t> (0));
                    for (const auto& sp : ch.spans)
                    {
                        for (int j = sp.start; j < sp.end; ++j)
                            ch.origFlags[static_cast<size_t> (j)] = 1;
                        solveLsarSpan (ch, ch.arCoeffs, sp.start, sp.end);
                    }

                    // 7. Pass 2: Refit AR model on centered sub-window excluding flagged samples, then interpolate again
                    fitArBurg (ch, ch.work.data() + fitStart, fitLen, ch.origFlags.data() + fitStart, ch.arCoeffs);
                    for (const auto& sp : ch.spans)
                        solveLsarSpan (ch, ch.arCoeffs, sp.start, sp.end);

                    repairedInFrame = static_cast<int> (ch.spans.size());
                }
            }
        }

        lastBlockClicks = repairedInFrame;

        // Overlap-add repaired 40 ms block with 50% Hann window (sum = 1.0 exact unity!)
        for (int n = 0; n < N; ++n)
        {
            const int idx = (readPos + n) % ringSize;
            ch.outOverlap[static_cast<size_t> (idx)] += ch.work[static_cast<size_t> (n)]
                                                      * hannWindow[static_cast<size_t> (n)];
        }
    }

    int DeClick::process (juce::AudioBuffer<float>& buffer) noexcept
    {
        const int numChannels = juce::jmin (buffer.getNumChannels(), kMaxChannels);
        const int numSamples  = buffer.getNumSamples();
        if (numChannels == 0 || numSamples == 0)
            return 0;

        const bool active = (! bypassed) && (sensitivity > 0.005f);
        int totalRepaired = 0;

        for (int i = 0; i < numSamples; ++i)
        {
            for (int chIdx = 0; chIdx < numChannels; ++chIdx)
            {
                auto& ch = channels[static_cast<size_t> (chIdx)];
                ch.inRing[static_cast<size_t> (writePos)] = buffer.getSample (chIdx, i);

                const float y = ch.outOverlap[static_cast<size_t> (readPos)];
                ch.outOverlap[static_cast<size_t> (readPos)] = 0.0f;
                buffer.setSample (chIdx, i, y);
            }

            writePos = (writePos + 1) % ringSize;
            readPos  = (readPos  + 1) % ringSize;
            ++samplesSinceHop;

            if (samplesSinceHop >= hopSize)
            {
                samplesSinceHop = 0;
                for (int chIdx = 0; chIdx < numChannels; ++chIdx)
                {
                    processBlockFrame (channels[static_cast<size_t> (chIdx)], active);
                    totalRepaired += lastBlockClicks;
                }
            }
        }

        lastBlockClicks = totalRepaired;
        return totalRepaired;
    }
}
