#include "ResonanceSuppressor.h"
#include <cmath>

namespace dsp
{
    ResonanceSuppressor::ResonanceSuppressor()
    {
        // Periodic sqrt-Hann window for 75% overlap (4x WOLA sum of Hann = 2.0 exactly).
        constexpr double twoPi = 2.0 * juce::MathConstants<double>::pi;
        for (int n = 0; n < kFftSize; ++n)
        {
            const double hann = 0.5 * (1.0 - std::cos (twoPi * static_cast<double> (n)
                                                       / static_cast<double> (kFftSize)));
            window[static_cast<size_t> (n)] = static_cast<float> (std::sqrt (hann));
        }
        binGain.fill (1.0f);
        visReductionDb.fill (0.0f);
    }

    void ResonanceSuppressor::prepare (double newSampleRate)
    {
        sampleRate = (newSampleRate > 0.0) ? newSampleRate : 48000.0;
        reset();
    }

    void ResonanceSuppressor::reset() noexcept
    {
        for (int ch = 0; ch < kMaxChannels; ++ch)
        {
            inputFifo[static_cast<size_t> (ch)].fill (0.0f);
            outputOverlap[static_cast<size_t> (ch)].fill (0.0f);
            fftBuf[static_cast<size_t> (ch)].fill (0.0f);
        }
        mag.fill (0.0f);
        binDb.fill (-96.0f);
        smoothedEnvDb.fill (-96.0f);
        binGain.fill (1.0f);
        visReductionDb.fill (0.0f);

        hopWritePos = 0;
        outReadPos  = 0;
        samplesSinceHop = 0;
        lastPeakRedDb = 0.0f;
    }

    void ResonanceSuppressor::setParameters (bool newBypassed,
                                             float amountPercent,
                                             float newMaxReductionDb) noexcept
    {
        bypassed       = newBypassed;
        amount         = juce::jlimit (0.0f, 1.0f, amountPercent * 0.01f);
        maxReductionDb = juce::jlimit (0.0f, kMaxCapDb, newMaxReductionDb);
    }

    void ResonanceSuppressor::processHop (int numChannels) noexcept
    {
        // 1. Window and forward-FFT each channel.
        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto& buf = fftBuf[static_cast<size_t> (ch)];
            const auto& in = inputFifo[static_cast<size_t> (ch)];

            for (int n = 0; n < kFftSize; ++n)
            {
                const int idx = (hopWritePos + n) % kFftSize;
                buf[static_cast<size_t> (n)] = in[static_cast<size_t> (idx)] * window[static_cast<size_t> (n)];
                buf[static_cast<size_t> (kFftSize + n)] = 0.0f;
            }

            fft.performRealOnlyForwardTransform (buf.data());
        }

        // 2. Compute stereo-linked magnitude spectrum and dB values.
        const float activeAmount = bypassed ? 0.0f : amount;
        float hopMaxRedDb = 0.0f;

        if (activeAmount > 0.001f && maxReductionDb > 0.01f)
        {
            for (int k = 0; k < kNumBins; ++k)
            {
                float maxMag = 0.0f;
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    const auto& buf = fftBuf[static_cast<size_t> (ch)];
                    const float re = buf[static_cast<size_t> (2 * k)];
                    const float im = buf[static_cast<size_t> (2 * k + 1)];
                    const float m  = std::sqrt (re * re + im * im);
                    if (m > maxMag) maxMag = m;
                }
                mag[static_cast<size_t> (k)] = maxMag;
                binDb[static_cast<size_t> (k)] = juce::Decibels::gainToDecibels (maxMag, -96.0f);
            }

            const float binHz = static_cast<float> (sampleRate) / static_cast<float> (kFftSize);
            // Focus on sharp mid/high-mid ringing (300-5500 Hz), preserving chest warmth below 300 Hz.
            const int startBin = juce::jmax (3, static_cast<int> (300.0f / binHz));
            const int endBin   = juce::jmin (kNumBins - 3, static_cast<int> (5500.0f / binHz));

            // 3. Smoothed spectral baseline.
            for (int k = startBin; k <= endBin; ++k)
            {
                const int halfW = juce::jlimit (4, 14, k / 7);
                const int lo = juce::jmax (1, k - halfW);
                const int hi = juce::jmin (kNumBins - 1, k + halfW);

                float sum = 0.0f;
                int cnt = 0;
                for (int j = lo; j <= hi; ++j)
                {
                    sum += binDb[static_cast<size_t> (j)];
                    ++cnt;
                }
                smoothedEnvDb[static_cast<size_t> (k)] = sum / static_cast<float> (juce::jmax (1, cnt));
            }

            // 4. Only catch sharp resonant spikes well above the natural harmonic baseline
            //    (9.0 dB at 0% -> 5.0 dB at 100%), so vocal richness is never hollowed out.
            const float threshDb = 9.0f - 4.0f * activeAmount;

            for (int k = 0; k < kNumBins; ++k)
            {
                float targetGain = 1.0f;

                if (k >= startBin && k <= endBin && binDb[static_cast<size_t> (k)] > -54.0f)
                {
                    const float excess = binDb[static_cast<size_t> (k)] - smoothedEnvDb[static_cast<size_t> (k)];
                    if (excess > threshDb)
                    {
                        const float cutDb = juce::jlimit (0.0f, maxReductionDb,
                                                          (excess - threshDb) * 0.65f * activeAmount);
                        targetGain = juce::Decibels::decibelsToGain (-cutDb, -100.0f);
                        hopMaxRedDb = juce::jmax (hopMaxRedDb, cutDb);
                    }
                }

                // Smooth attack/release across hops so sound never becomes watery.
                float& g = binGain[static_cast<size_t> (k)];
                const float coeff = (targetGain < g) ? 0.45f : 0.16f;
                g = g + coeff * (targetGain - g);
            }
        }
        else
        {
            // Exact unity gain when bypassed or Amount == 0 (guarantees clean null test).
            binGain.fill (1.0f);
        }

        lastPeakRedDb = hopMaxRedDb;

        // Update log-spaced visual reduction snapshot (300 Hz - 5500 Hz) for Spectrum overlay.
        const float visBinHz = static_cast<float> (sampleRate) / static_cast<float> (kFftSize);
        constexpr float kVisMinHz = 300.0f;
        constexpr float kVisMaxHz = 5500.0f;
        for (int b = 0; b < kVisBands; ++b)
        {
            const float t0 = static_cast<float> (b) / static_cast<float> (kVisBands);
            const float t1 = static_cast<float> (b + 1) / static_cast<float> (kVisBands);
            const float f0 = kVisMinHz * std::pow (kVisMaxHz / kVisMinHz, t0);
            const float f1 = kVisMinHz * std::pow (kVisMaxHz / kVisMinHz, t1);

            const int k0 = juce::jlimit (0, kNumBins - 1, static_cast<int> (std::floor (f0 / visBinHz)));
            const int k1 = juce::jlimit (k0, kNumBins - 1, static_cast<int> (std::ceil (f1 / visBinHz)));

            float minGain = 1.0f;
            for (int k = k0; k <= k1; ++k)
                minGain = juce::jmin (minGain, binGain[static_cast<size_t> (k)]);

            visReductionDb[static_cast<size_t> (b)] =
                juce::jlimit (0.0f, kMaxCapDb, -juce::Decibels::gainToDecibels (minGain, -24.0f));
        }

        // 5. Apply per-bin gains, inverse FFT, synthesis window & overlap-add.
        // For sqrt-Hann analysis * sqrt-Hann synthesis = Hann at 75% overlap (4x),
        // the overlap sum is exactly 4 * 0.5 = 2.0, so normalization is 1/2.0 = 0.5.
        constexpr float kOlaNorm = 0.5f;

        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto& buf = fftBuf[static_cast<size_t> (ch)];
            for (int k = 0; k < kNumBins; ++k)
            {
                const float g = binGain[static_cast<size_t> (k)];
                buf[static_cast<size_t> (2 * k)]     *= g;
                buf[static_cast<size_t> (2 * k + 1)] *= g;
            }

            fft.performRealOnlyInverseTransform (buf.data());

            auto& out = outputOverlap[static_cast<size_t> (ch)];
            for (int n = 0; n < kFftSize; ++n)
            {
                const int idx = (outReadPos + n) % kFftSize;
                out[static_cast<size_t> (idx)] += buf[static_cast<size_t> (n)]
                                                * window[static_cast<size_t> (n)]
                                                * kOlaNorm;
            }
        }
    }

    float ResonanceSuppressor::process (juce::AudioBuffer<float>& buffer) noexcept
    {
        const int numChannels = juce::jmin (buffer.getNumChannels(), kMaxChannels);
        const int numSamples  = buffer.getNumSamples();

        if (numChannels == 0 || numSamples == 0)
            return 0.0f;

        for (int i = 0; i < numSamples; ++i)
        {
            for (int ch = 0; ch < numChannels; ++ch)
            {
                inputFifo[static_cast<size_t> (ch)][static_cast<size_t> (hopWritePos)] = buffer.getSample (ch, i);

                const float y = outputOverlap[static_cast<size_t> (ch)][static_cast<size_t> (outReadPos)];
                outputOverlap[static_cast<size_t> (ch)][static_cast<size_t> (outReadPos)] = 0.0f;
                buffer.setSample (ch, i, y);
            }

            hopWritePos = (hopWritePos + 1) % kFftSize;
            outReadPos  = (outReadPos  + 1) % kFftSize;
            ++samplesSinceHop;

            if (samplesSinceHop >= kHopSize)
            {
                samplesSinceHop = 0;
                processHop (numChannels);
            }
        }

        return lastPeakRedDb;
    }
}
