#include "DeEsserAndTone.h"
#include <cmath>

namespace dsp
{
    void DeEsserAndTone::Biquad::setHighShelf (double sampleRate, float freqHz, float gainDb) noexcept
    {
        if (std::abs (gainDb) < 0.01f)
        {
            b0 = 1.0f; b1 = 0.0f; b2 = 0.0f;
            a1 = 0.0f; a2 = 0.0f;
            return;
        }

        const float safeFreq = juce::jlimit (1000.0f, static_cast<float> (sampleRate * 0.45), freqHz);
        const double A       = std::pow (10.0, static_cast<double> (gainDb) / 40.0);
        const double omega   = 2.0 * juce::MathConstants<double>::pi * static_cast<double> (safeFreq) / sampleRate;
        const double sn      = std::sin (omega);
        const double cs      = std::cos (omega);
        const double alpha   = sn / std::sqrt (2.0); // Q = 0.7071
        const double twoSqrtAAlpha = 2.0 * std::sqrt (A) * alpha;

        const double a0 = (A + 1.0) - (A - 1.0) * cs + twoSqrtAAlpha;
        b0 = static_cast<float> ((A * ((A + 1.0) + (A - 1.0) * cs + twoSqrtAAlpha)) / a0);
        b1 = static_cast<float> ((-2.0 * A * ((A - 1.0) + (A + 1.0) * cs)) / a0);
        b2 = static_cast<float> ((A * ((A + 1.0) + (A - 1.0) * cs - twoSqrtAAlpha)) / a0);
        a1 = static_cast<float> ((2.0 * ((A - 1.0) - (A + 1.0) * cs)) / a0);
        a2 = static_cast<float> (((A + 1.0) - (A - 1.0) * cs - twoSqrtAAlpha) / a0);
    }

    DeEsserAndTone::DeEsserAndTone()
    {
        for (int ch = 0; ch < kMaxChannels; ++ch)
        {
            sibDetector[static_cast<size_t> (ch)].setType (juce::dsp::StateVariableTPTFilterType::bandpass);
            highSplitter[static_cast<size_t> (ch)].setType (juce::dsp::StateVariableTPTFilterType::highpass);
        }
    }

    void DeEsserAndTone::prepare (double newSampleRate, int maxBlockSize)
    {
        sampleRate = (newSampleRate > 0.0) ? newSampleRate : 48000.0;

        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = static_cast<juce::uint32> (juce::jmax (1, maxBlockSize));
        spec.numChannels = 1;

        for (int ch = 0; ch < kMaxChannels; ++ch)
        {
            sibDetector[static_cast<size_t> (ch)].prepare (spec);
            sibDetector[static_cast<size_t> (ch)].setCutoffFrequency (6500.0f);
            sibDetector[static_cast<size_t> (ch)].setResonance (1.1f); // wide 4.2-9.5 kHz catches S/SH/T

            highSplitter[static_cast<size_t> (ch)].prepare (spec);
            highSplitter[static_cast<size_t> (ch)].setCutoffFrequency (juce::jmin (4200.0f, static_cast<float> (sampleRate * 0.40)));
            highSplitter[static_cast<size_t> (ch)].setResonance (0.7071f);

            airShelf[static_cast<size_t> (ch)].setHighShelf (sampleRate, 10000.0f, 0.0f);
        }

        oversampling.reset();
        oversampling.initProcessing (static_cast<size_t> (juce::jmax (1, maxBlockSize)));

        // Fast 0.8 ms attack catches crisp T/S/CH transients immediately.
        deEssAtkCoeff = std::exp (-1.0f / (0.0008f * static_cast<float> (sampleRate)));
        deEssRelCoeff = std::exp (-1.0f / (0.050f  * static_cast<float> (sampleRate)));

        limAtkCoeff   = std::exp (-1.0f / (0.0005f * static_cast<float> (sampleRate)));
        limRelCoeff   = std::exp (-1.0f / (0.060f  * static_cast<float> (sampleRate)));

        reset();
    }

    void DeEsserAndTone::reset() noexcept
    {
        for (int ch = 0; ch < kMaxChannels; ++ch)
        {
            sibDetector[static_cast<size_t> (ch)].reset();
            highSplitter[static_cast<size_t> (ch)].reset();
            airShelf[static_cast<size_t> (ch)].reset();
        }
        oversampling.reset();
        deEssEnvDb    = -96.0f;
        deEssGrDb     = 0.0f;
        limGainLinear = 1.0f;
    }

    int DeEsserAndTone::getOversamplingLatencySamples() const noexcept
    {
        return static_cast<int> (std::lround (oversampling.getLatencyInSamples()));
    }

    void DeEsserAndTone::setParameters (bool  newDeEssBypass,
                                        float newDeEssThreshDb,
                                        float newDeEssAmountPct,
                                        bool  newToneBypass,
                                        float newAirShelfDb,
                                        float newSatAmountPct) noexcept
    {
        deEssBypass   = newDeEssBypass;
        deEssThreshDb = juce::jlimit (-48.0f, -6.0f, newDeEssThreshDb);
        deEssAmount   = juce::jlimit (0.0f, 1.0f, newDeEssAmountPct * 0.01f);

        toneBypass = newToneBypass;
        const float clampedAir = juce::jlimit (-4.0f, 4.0f, newAirShelfDb);
        if (std::abs (clampedAir - airShelfDb) > 0.01f)
        {
            airShelfDb = clampedAir;
            for (int ch = 0; ch < kMaxChannels; ++ch)
                airShelf[static_cast<size_t> (ch)].setHighShelf (sampleRate, 10000.0f, airShelfDb);
        }

        satAmount = juce::jlimit (0.0f, 1.0f, newSatAmountPct * 0.01f);
    }

    float DeEsserAndTone::processDeEsser (juce::AudioBuffer<float>& buffer) noexcept
    {
        const int numChannels = juce::jmin (buffer.getNumChannels(), kMaxChannels);
        const int numSamples  = buffer.getNumSamples();

        if (deEssBypass || deEssAmount <= 0.001f || numChannels == 0 || numSamples == 0)
        {
            deEssGrDb *= 0.85f;
            return 0.0f;
        }

        float maxGr = 0.0f;

        for (int i = 0; i < numSamples; ++i)
        {
            // Stereo-linked 5-9 kHz detection
            float detPeak = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float x  = buffer.getSample (ch, i);
                const float bp = sibDetector[static_cast<size_t> (ch)].processSample (0, x);
                detPeak = juce::jmax (detPeak, std::abs (bp));
            }

            const float detDb = juce::Decibels::gainToDecibels (detPeak, -96.0f);
            const float coeff = (detDb > deEssEnvDb) ? deEssAtkCoeff : deEssRelCoeff;
            deEssEnvDb = coeff * deEssEnvDb + (1.0f - coeff) * detDb;

            float targetGr = 0.0f;
            const float over = deEssEnvDb - deEssThreshDb;
            if (over > 0.0f)
                targetGr = juce::jlimit (0.0f, 14.0f * deEssAmount, over * 1.35f * deEssAmount);

            deEssGrDb = targetGr;
            maxGr = juce::jmax (maxGr, targetGr);

            const float highGain = juce::Decibels::decibelsToGain (-targetGr, -100.0f);

            // Split-band attenuation: low stays untouched, high (> 3.8 kHz) is attenuated cleanly.
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float x    = buffer.getSample (ch, i);
                const float high = highSplitter[static_cast<size_t> (ch)].processSample (0, x);
                const float low  = x - high;
                buffer.setSample (ch, i, low + high * highGain);
            }
        }

        return maxGr;
    }

    void DeEsserAndTone::processTone (juce::AudioBuffer<float>& buffer) noexcept
    {
        const int numChannels = juce::jmin (buffer.getNumChannels(), kMaxChannels);
        const int numSamples  = buffer.getNumSamples();
        if (numChannels == 0 || numSamples == 0)
            return;

        // 1. High shelf near 10 kHz
        if (! toneBypass && std::abs (airShelfDb) >= 0.01f)
        {
            for (int ch = 0; ch < numChannels; ++ch)
            {
                float* data = buffer.getWritePointer (ch);
                auto& f = airShelf[static_cast<size_t> (ch)];
                for (int i = 0; i < numSamples; ++i)
                    data[i] = f.processSample (data[i]);
            }
        }

        // 2. Always pass through 2x oversampling so latency stays constant for host PDC.
        juce::dsp::AudioBlock<float> block (buffer.getArrayOfWritePointers(),
                                            static_cast<size_t> (numChannels),
                                            static_cast<size_t> (numSamples));
        auto osBlock = oversampling.processSamplesUp (block);

        if (! toneBypass && satAmount > 0.001f)
        {
            // Audible, warm tube/tape-style saturation with 2x oversampling:
            // Drive ramps 1.0 -> 8.0 so it works clearly even on -18 dBFS vocals.
            const float drive    = 1.0f + satAmount * 7.0f;
            // Loudness-matched around -12 dBFS (x = 0.25) so saturation adds warmth/grit
            // without a fake volume jump!
            const float ref = 0.25f;
            const float normInv = ref / juce::jmax (1.0e-5f, std::tanh (drive * ref));
            const float asym     = 0.12f * satAmount; // subtle even-harmonic warmth
            const float wetMix   = satAmount;
            const float dryMix   = 1.0f - wetMix;
            const size_t osCount = osBlock.getNumSamples();

            for (size_t ch = 0; ch < osBlock.getNumChannels(); ++ch)
            {
                float* d = osBlock.getChannelPointer (ch);
                for (size_t i = 0; i < osCount; ++i)
                {
                    const float x = d[i];
                    const float shaped = std::tanh ((x + asym * x * x) * drive) * normInv;
                    d[i] = dryMix * x + wetMix * shaped;
                }
            }
        }

        oversampling.processSamplesDown (block);
    }

    float DeEsserAndTone::processSafetyLimiter (juce::AudioBuffer<float>& buffer) noexcept
    {
        const int numChannels = juce::jmin (buffer.getNumChannels(), kMaxChannels);
        const int numSamples  = buffer.getNumSamples();
        if (numChannels == 0 || numSamples == 0)
            return 0.0f;

        float maxGrDb = 0.0f;

        for (int i = 0; i < numSamples; ++i)
        {
            float peakAbs = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
                peakAbs = juce::jmax (peakAbs, std::abs (buffer.getSample (ch, i)));

            const float neededGain = (peakAbs > kCeilingLin) ? (kCeilingLin / peakAbs) : 1.0f;
            const float coeff = (neededGain < limGainLinear) ? limAtkCoeff : limRelCoeff;
            limGainLinear = coeff * limGainLinear + (1.0f - coeff) * neededGain;

            const float grDb = (limGainLinear < 0.9999f)
                             ? -juce::Decibels::gainToDecibels (limGainLinear, -24.0f)
                             : 0.0f;
            maxGrDb = juce::jmax (maxGrDb, grDb);

            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float y = juce::jlimit (-kCeilingLin, kCeilingLin,
                                              buffer.getSample (ch, i) * limGainLinear);
                buffer.setSample (ch, i, y);
            }
        }

        return maxGrDb;
    }
}
