#include "DeNoise.h"
#include <algorithm>
#include <cmath>

namespace dsp
{
    void DeNoise::NotchBiquad::setNotch (double sampleRate, float freqHz, float depthDb) noexcept
    {
        if (depthDb < 0.2f || freqHz <= 20.0f || freqHz >= sampleRate * 0.45)
        {
            b0 = 1.0f; b1 = 0.0f; b2 = 0.0f; a1 = 0.0f; a2 = 0.0f;
            return;
        }

        // Narrow peaking cut (Q = 18) capped at -12 dB
        const float cutDb  = -juce::jlimit (0.0f, 12.0f, depthDb);
        const double A     = std::pow (10.0, static_cast<double> (cutDb) / 40.0);
        const double omega = 2.0 * juce::MathConstants<double>::pi * static_cast<double> (freqHz) / sampleRate;
        const double sn    = std::sin (omega);
        const double cs    = std::cos (omega);
        const double alpha = sn / (2.0 * 18.0);

        const double a0 = 1.0 + alpha / A;
        b0 = static_cast<float> ((1.0 + alpha * A) / a0);
        b1 = static_cast<float> ((-2.0 * cs) / a0);
        b2 = static_cast<float> ((1.0 - alpha * A) / a0);
        a1 = static_cast<float> ((-2.0 * cs) / a0);
        a2 = static_cast<float> ((1.0 - alpha / A) / a0);
    }

    void DeNoise::prepare (double newSampleRate)
    {
        sampleRate = (newSampleRate > 0.0) ? newSampleRate : 48000.0;

        // Scale FFT size with sample rate: 2048 @ 44.1/48 kHz, 4096 @ 88.2/96 kHz
        fftOrder = (sampleRate > 64000.0) ? 12 : 11;
        fftSize  = 1 << fftOrder;
        hopSize  = fftSize / 4; // 75% overlap
        numBins  = fftSize / 2 + 1;

        fft = std::make_unique<juce::dsp::FFT> (fftOrder);

        // Periodic sqrt-Hann window (75% overlap 4x sum of Hann = 2.0 exact -> norm = 0.5)
        window.resize (static_cast<size_t> (fftSize));
        constexpr double twoPi = 2.0 * juce::MathConstants<double>::pi;
        for (int n = 0; n < fftSize; ++n)
        {
            const double hann = 0.5 * (1.0 - std::cos (twoPi * static_cast<double> (n) / static_cast<double> (fftSize)));
            window[static_cast<size_t> (n)] = static_cast<float> (std::sqrt (hann));
        }

        for (int ch = 0; ch < kMaxChannels; ++ch)
        {
            inputFifo[static_cast<size_t> (ch)].assign (static_cast<size_t> (fftSize), 0.0f);
            outputOverlap[static_cast<size_t> (ch)].assign (static_cast<size_t> (fftSize), 0.0f);
            fftBuf[static_cast<size_t> (ch)].assign (static_cast<size_t> (fftSize * 2), 0.0f);
        }

        noiseProfile.assign (static_cast<size_t> (numBins), 1.0e-8f);
        prevCleanPow.assign (static_cast<size_t> (numBins), 0.0f);
        gainBin.assign (static_cast<size_t> (numBins), 1.0f);
        gainScratch.assign (static_cast<size_t> (numBins), 1.0f);
        minStatPow.assign (static_cast<size_t> (numBins), 1.0e-4f);

        // Fast open (~5 ms) and slow close (~80 ms) per hop
        const float hopSec = static_cast<float> (hopSize) / static_cast<float> (sampleRate);
        openCoeff  = 1.0f - std::exp (-hopSec / 0.005f);
        closeCoeff = 1.0f - std::exp (-hopSec / 0.080f);

        for (size_t h = 0; h < kMaxHumHarms; ++h)
            for (int ch = 0; ch < kMaxChannels; ++ch)
                humNotches[h][static_cast<size_t> (ch)].setNotch (sampleRate, 50.0f * (h + 1), 0.0f);

        reset();
    }

    void DeNoise::reset() noexcept
    {
        for (int ch = 0; ch < kMaxChannels; ++ch)
        {
            std::fill (inputFifo[static_cast<size_t> (ch)].begin(), inputFifo[static_cast<size_t> (ch)].end(), 0.0f);
            std::fill (outputOverlap[static_cast<size_t> (ch)].begin(), outputOverlap[static_cast<size_t> (ch)].end(), 0.0f);
            std::fill (fftBuf[static_cast<size_t> (ch)].begin(), fftBuf[static_cast<size_t> (ch)].end(), 0.0f);
        }
        std::fill (prevCleanPow.begin(), prevCleanPow.end(), 0.0f);
        std::fill (gainBin.begin(), gainBin.end(), 1.0f);
        for (auto& nh : humNotches)
            for (auto& n : nh)
                n.reset();

        hopWritePos     = 0;
        outReadPos      = 0;
        samplesSinceHop = 0;
        lastPeakRedDb   = 0.0f;
    }

    void DeNoise::setParameters (bool newBypassed, float newReductionDb, float sensitivityPct) noexcept
    {
        bypassed    = newBypassed;
        reductionDb = juce::jlimit (0.0f, kMaxRedCapDb, newReductionDb);
        sensitivity = juce::jlimit (0.0f, 1.0f, sensitivityPct * 0.01f);
    }

    void DeNoise::detectHumFromProfile() noexcept
    {
        humDetected = false;
        humDepthsDb.fill (0.0f);

        const float binHz = static_cast<float> (sampleRate) / static_cast<float> (fftSize);
        for (size_t h = 0; h < kMaxHumHarms; ++h)
        {
            const float f0 = 50.0f * static_cast<float> (h + 1);
            const int b = juce::jlimit (2, numBins - 3, static_cast<int> (std::round (f0 / binHz)));

            const float pk = noiseProfile[static_cast<size_t> (b)];
            const float nbrAvg = 0.25f * (noiseProfile[static_cast<size_t> (b - 2)]
                                        + noiseProfile[static_cast<size_t> (b - 1)]
                                        + noiseProfile[static_cast<size_t> (b + 1)]
                                        + noiseProfile[static_cast<size_t> (b + 2)]);
            const float excessDb = 10.0f * std::log10 (juce::jmax (1.0e-12f, pk) / juce::jmax (1.0e-12f, nbrAvg));

            if (excessDb > 8.0f)
            {
                humDetected = true;
                humDepthsDb[h] = juce::jlimit (0.0f, 12.0f, excessDb - 2.0f);
                for (int ch = 0; ch < kMaxChannels; ++ch)
                    humNotches[h][static_cast<size_t> (ch)].setNotch (sampleRate, f0, humDepthsDb[h]);
            }
            else
            {
                for (int ch = 0; ch < kMaxChannels; ++ch)
                    humNotches[h][static_cast<size_t> (ch)].setNotch (sampleRate, f0, 0.0f);
            }
        }
    }

    void DeNoise::learnNoiseFromSamples (const std::vector<float>& monoSamples, double newSampleRate)
    {
        // Never reallocate FFT/ring buffers while the audio thread may be reading them.
        if (fft == nullptr || (newSampleRate > 0.0 && std::abs (newSampleRate - sampleRate) > 1.0))
            return;

        const size_t minSamples = static_cast<size_t> (0.5 * sampleRate); // >= 0.5 s required
        if (monoSamples.size() < minSamples || fft == nullptr)
        {
            profileLearned = false;
            usingFallback  = true;
            return;
        }

        std::vector<std::vector<float>> framePows (static_cast<size_t> (numBins));
        std::vector<float> buf (static_cast<size_t> (fftSize * 2), 0.0f);

        for (size_t pos = 0; pos + static_cast<size_t> (fftSize) <= monoSamples.size(); pos += static_cast<size_t> (hopSize))
        {
            std::fill (buf.begin(), buf.end(), 0.0f);
            for (int n = 0; n < fftSize; ++n)
                buf[static_cast<size_t> (n)] = monoSamples[pos + static_cast<size_t> (n)] * window[static_cast<size_t> (n)];

            fft->performRealOnlyForwardTransform (buf.data());
            for (int k = 0; k < numBins; ++k)
            {
                const float re = buf[static_cast<size_t> (2 * k)];
                const float im = buf[static_cast<size_t> (2 * k + 1)];
                framePows[static_cast<size_t> (k)].push_back (re * re + im * im);
            }
        }

        if (framePows[0].size() < 4)
        {
            profileLearned = false;
            usingFallback  = true;
            return;
        }

        // Median power corrected for median bias of exponential |Y|^2 distribution: mean = median / ln(2)
        constexpr float kInvLn2 = 1.44269504f;
        double totalPow = 0.0;
        for (int k = 0; k < numBins; ++k)
        {
            auto& vec = framePows[static_cast<size_t> (k)];
            const size_t mid = vec.size() / 2;
            std::nth_element (vec.begin(), vec.begin() + static_cast<ptrdiff_t> (mid), vec.end());
            const float p = juce::jmax (1.0e-12f, vec[mid] * kInvLn2);
            noiseProfile[static_cast<size_t> (k)] = p;
            totalPow += static_cast<double> (p);
        }

        const float avgBinPow = static_cast<float> (totalPow / static_cast<double> (numBins));
        const float normSq = 1.0f / (static_cast<float> (fftSize) * 0.25f);
        noiseFloorDb = juce::Decibels::gainToDecibels (std::sqrt (avgBinPow * normSq), -96.0f);

        profileLearned = true;
        usingFallback  = false;
        detectHumFromProfile();
    }

    void DeNoise::processHop (int numChannels) noexcept
    {
        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto& buf = fftBuf[static_cast<size_t> (ch)];
            const auto& in = inputFifo[static_cast<size_t> (ch)];
            for (int n = 0; n < fftSize; ++n)
            {
                const int idx = (hopWritePos + n) % fftSize;
                buf[static_cast<size_t> (n)] = in[static_cast<size_t> (idx)] * window[static_cast<size_t> (n)];
                buf[static_cast<size_t> (fftSize + n)] = 0.0f;
            }
            fft->performRealOnlyForwardTransform (buf.data());
        }

        const float effRedDb = (bypassed || reductionDb <= 0.01f) ? 0.0f
                             : (usingFallback ? juce::jmin (reductionDb, kFallbackCapDb) : reductionDb);
        float hopMaxRed = 0.0f;

        if (effRedDb > 0.01f)
        {
            const float floorLin  = juce::Decibels::decibelsToGain (-effRedDb, -60.0f);
            // Sensitivity 0..100 scales N by 0.5..2.0
            const float nScale    = 0.5f + 1.5f * sensitivity;

            for (int k = 0; k < numBins; ++k)
            {
                float maxPow = 0.0f;
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    const auto& buf = fftBuf[static_cast<size_t> (ch)];
                    const float re = buf[static_cast<size_t> (2 * k)];
                    const float im = buf[static_cast<size_t> (2 * k + 1)];
                    const float p = re * re + im * im;
                    if (p > maxPow) maxPow = p;
                }

                // Minimum-statistics fallback ONLY when no learned silence profile exists
                float nEst = noiseProfile[static_cast<size_t> (k)];
                if (usingFallback)
                {
                    float& ms = minStatPow[static_cast<size_t> (k)];
                    ms = (maxPow < ms) ? (0.90f * ms + 0.10f * maxPow) : (0.9992f * ms + 0.0008f * maxPow);
                    nEst = juce::jmax (1.0e-12f, ms);
                }

                const float nEff  = juce::jmax (1.0e-12f, nEst * nScale);
                const float post  = maxPow / nEff;
                const float prior = 0.98f * (prevCleanPow[static_cast<size_t> (k)] / nEff)
                                  + 0.02f * juce::jmax (post - 1.0f, 0.0f);

                float gTarget = prior / (1.0f + prior);
                gTarget = juce::jlimit (floorLin, 1.0f, gTarget);

                gainScratch[static_cast<size_t> (k)] = gTarget;
                prevCleanPow[static_cast<size_t> (k)] = gTarget * gTarget * maxPow;
            }

            // Smooth G across neighbouring bins to eliminate musical noise
            for (int k = 0; k < numBins; ++k)
            {
                const float g0 = gainScratch[static_cast<size_t> (juce::jmax (0, k - 1))];
                const float g1 = gainScratch[static_cast<size_t> (k)];
                const float g2 = gainScratch[static_cast<size_t> (juce::jmin (numBins - 1, k + 1))];
                const float smoothG = 0.2f * g0 + 0.6f * g1 + 0.2f * g2;

                // Open fast (~5 ms), close slowly (~80 ms)
                float& g = gainBin[static_cast<size_t> (k)];
                const float coeff = (smoothG > g) ? openCoeff : closeCoeff;
                g = g + coeff * (smoothG - g);

                const float redDb = -juce::Decibels::gainToDecibels (juce::jmax (1.0e-4f, g), -60.0f);
                if (redDb > hopMaxRed) hopMaxRed = redDb;
            }
        }
        else
        {
            std::fill (gainBin.begin(), gainBin.end(), 1.0f);
        }

        lastPeakRedDb = hopMaxRed;

        constexpr float kOlaNorm = 0.5f; // exact unity for 75% overlap sqrt-Hann
        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto& buf = fftBuf[static_cast<size_t> (ch)];
            for (int k = 0; k < numBins; ++k)
            {
                const float g = gainBin[static_cast<size_t> (k)];
                buf[static_cast<size_t> (2 * k)]     *= g;
                buf[static_cast<size_t> (2 * k + 1)] *= g;
            }

            fft->performRealOnlyInverseTransform (buf.data());

            auto& out = outputOverlap[static_cast<size_t> (ch)];
            for (int n = 0; n < fftSize; ++n)
            {
                const int idx = (outReadPos + n) % fftSize;
                out[static_cast<size_t> (idx)] += buf[static_cast<size_t> (n)]
                                                * window[static_cast<size_t> (n)]
                                                * kOlaNorm;
            }
        }
    }

    float DeNoise::process (juce::AudioBuffer<float>& buffer) noexcept
    {
        const int numChannels = juce::jmin (buffer.getNumChannels(), kMaxChannels);
        const int numSamples  = buffer.getNumSamples();
        if (numChannels == 0 || numSamples == 0 || fft == nullptr)
            return 0.0f;

        for (int i = 0; i < numSamples; ++i)
        {
            for (int ch = 0; ch < numChannels; ++ch)
            {
                float x = buffer.getSample (ch, i);
                // Apply narrow 50 Hz mains hum harmonic notches if detected in silence
                if (! bypassed && humDetected && reductionDb > 0.01f)
                {
                    for (size_t h = 0; h < kMaxHumHarms; ++h)
                        if (humDepthsDb[h] > 0.2f)
                            x = humNotches[h][static_cast<size_t> (ch)].processSample (x);
                }

                inputFifo[static_cast<size_t> (ch)][static_cast<size_t> (hopWritePos)] = x;

                const float y = outputOverlap[static_cast<size_t> (ch)][static_cast<size_t> (outReadPos)];
                outputOverlap[static_cast<size_t> (ch)][static_cast<size_t> (outReadPos)] = 0.0f;
                buffer.setSample (ch, i, y);
            }

            hopWritePos = (hopWritePos + 1) % fftSize;
            outReadPos  = (outReadPos  + 1) % fftSize;
            ++samplesSinceHop;

            if (samplesSinceHop >= hopSize)
            {
                samplesSinceHop = 0;
                processHop (numChannels);
            }
        }

        return lastPeakRedDb;
    }
}
