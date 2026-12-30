#include "MatchEq.h"
#include <cmath>

namespace dsp
{
    void MatchEq::Biquad::setPeaking (double sampleRate, float freqHz, float q, float gainDb) noexcept
    {
        if (std::abs (gainDb) < 0.01f)
        {
            b0 = 1.0f; b1 = 0.0f; b2 = 0.0f;
            a1 = 0.0f; a2 = 0.0f;
            return;
        }

        const float safeFreq = juce::jlimit (20.0f, static_cast<float> (sampleRate * 0.45), freqHz);
        const float safeQ    = juce::jlimit (0.4f, 4.0f, q);

        const double A     = std::pow (10.0, static_cast<double> (gainDb) / 40.0);
        const double omega = 2.0 * juce::MathConstants<double>::pi * static_cast<double> (safeFreq) / sampleRate;
        const double sn    = std::sin (omega);
        const double cs    = std::cos (omega);
        const double alpha = sn / (2.0 * static_cast<double> (safeQ));

        const double a0 = 1.0 + alpha / A;
        b0 = static_cast<float> ((1.0 + alpha * A) / a0);
        b1 = static_cast<float> ((-2.0 * cs) / a0);
        b2 = static_cast<float> ((1.0 - alpha * A) / a0);
        a1 = static_cast<float> ((-2.0 * cs) / a0);
        a2 = static_cast<float> ((1.0 - alpha / A) / a0);
    }

    MatchEq::MatchEq()
    {
        currentGainsDb.fill (0.0f);
    }

    void MatchEq::prepare (double newSampleRate)
    {
        sampleRate = (newSampleRate > 0.0) ? newSampleRate : 48000.0;
        for (size_t b = 0; b < kNumBands; ++b)
            for (int ch = 0; ch < kMaxChannels; ++ch)
                filters[b][static_cast<size_t> (ch)].setPeaking (sampleRate, kBandFreqsHz[b], kBandQ, 0.0f);
        reset();
    }

    void MatchEq::reset() noexcept
    {
        for (auto& band : filters)
            for (auto& f : band)
                f.reset();
    }

    void MatchEq::setParameters (bool newBypassed,
                                 const std::array<float, kNumBands>& bandGainsDb) noexcept
    {
        bypassed = newBypassed;

        for (size_t b = 0; b < kNumBands; ++b)
        {
            // Enforce strict boost/cut safety limits (+3 dB / -5 dB)
            float g = juce::jlimit (kMinGainDb, kMaxGainDb, bandGainsDb[b]);
            if (kBandFreqsHz[b] < 150.0f || kBandFreqsHz[b] > 12000.0f)
                g = juce::jmin (0.0f, g);

            if (std::abs (g - currentGainsDb[b]) > 0.01f)
            {
                currentGainsDb[b] = g;
                for (int ch = 0; ch < kMaxChannels; ++ch)
                    filters[b][static_cast<size_t> (ch)].setPeaking (sampleRate, kBandFreqsHz[b], kBandQ, g);
            }
        }
    }

    void MatchEq::process (juce::AudioBuffer<float>& buffer) noexcept
    {
        if (bypassed)
            return;

        const int numChannels = juce::jmin (buffer.getNumChannels(), kMaxChannels);
        const int numSamples  = buffer.getNumSamples();

        for (size_t b = 0; b < kNumBands; ++b)
        {
            if (std::abs (currentGainsDb[b]) < 0.01f)
                continue;

            for (int ch = 0; ch < numChannels; ++ch)
            {
                float* data = buffer.getWritePointer (ch);
                auto& f = filters[b][static_cast<size_t> (ch)];
                for (int i = 0; i < numSamples; ++i)
                    data[i] = f.processSample (data[i]);
            }
        }
    }

    float MatchEq::evaluateCombinedDb (const std::array<float, kNumBands>& bandGainsDb,
                                       float freqHz) noexcept
    {
        // Fast, sample-rate-independent bell approximation in log-octave space
        // matching a Q=0.85 broad peaking filter (~1.6 octaves FWHM).
        const float safeFreq = juce::jmax (20.0f, freqHz);
        float totalDb = 0.0f;
        for (size_t b = 0; b < kNumBands; ++b)
        {
            const float oct = std::log2 (safeFreq / kBandFreqsHz[b]);
            const float shape = 1.0f / (1.0f + (oct * oct) / (0.85f * 0.85f));
            totalDb += bandGainsDb[b] * shape;
        }
        return totalDb;
    }
}
