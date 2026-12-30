#include "DynamicEq.h"
#include <cmath>

namespace dsp
{
    void DynamicEq::Biquad::setPeaking (double sampleRate, float freqHz, float q, float gainDb) noexcept
    {
        if (std::abs (gainDb) < 0.01f)
        {
            b0 = 1.0f; b1 = 0.0f; b2 = 0.0f;
            a1 = 0.0f; a2 = 0.0f;
            return;
        }

        const float safeFreq = juce::jlimit (20.0f, static_cast<float> (sampleRate * 0.45), freqHz);
        const float safeQ    = juce::jlimit (0.5f, 6.0f, q);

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

    DynamicEq::DynamicEq()
    {
        bands[0].params = { 275.0f, 1.4f, -24.0f, 4.0f }; // Mud
        bands[1].params = { 460.0f, 1.6f, -24.0f, 4.0f }; // Boxiness

        for (auto& band : bands)
            for (int ch = 0; ch < kMaxChannels; ++ch)
                band.detector[ch].setType (juce::dsp::StateVariableTPTFilterType::bandpass);
    }

    void DynamicEq::prepare (double newSampleRate)
    {
        sampleRate = (newSampleRate > 0.0) ? newSampleRate : 48000.0;

        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = 512;
        spec.numChannels = 1;

        for (auto& band : bands)
        {
            for (int ch = 0; ch < kMaxChannels; ++ch)
            {
                band.detector[ch].prepare (spec);
                band.detector[ch].setCutoffFrequency (band.params.freqHz);
                band.detector[ch].setResonance (band.params.q);
                band.eq[ch].setPeaking (sampleRate, band.params.freqHz, band.params.q, 0.0f);
            }
        }

        // Control update every 16 samples (~0.35 ms at 44.1 kHz)
        const float ctrlRate = static_cast<float> (sampleRate) / 16.0f;
        attackCoeff    = std::exp (-1.0f / (0.010f * ctrlRate));
        releaseCoeff   = std::exp (-1.0f / (0.140f * ctrlRate));
        cutSmoothCoeff = std::exp (-1.0f / (0.012f * ctrlRate));

        reset();
    }

    void DynamicEq::reset() noexcept
    {
        for (auto& band : bands)
        {
            for (int ch = 0; ch < kMaxChannels; ++ch)
            {
                band.detector[ch].reset();
                band.eq[ch].reset();
            }
            band.envDb        = -96.0f;
            band.currentCutDb = 0.0f;
            band.rmsAccum     = 0.0f;
            band.subCount     = 0;
        }
    }

    void DynamicEq::setParameters (bool newBypassed,
                                   const BandParams& mudBand,
                                   const BandParams& boxBand) noexcept
    {
        bypassed = newBypassed;

        auto applyBand = [this] (BandState& state, const BandParams& p, float minHz, float maxHz)
        {
            const float newFreq = juce::jlimit (minHz, maxHz, p.freqHz);
            const float newQ    = juce::jlimit (0.8f, 4.0f, p.q);
            const bool freqChanged = (std::abs (newFreq - state.params.freqHz) > 0.25f)
                                  || (std::abs (newQ - state.params.q) > 0.01f);

            state.params.freqHz      = newFreq;
            state.params.q           = newQ;
            state.params.thresholdDb = juce::jlimit (-45.0f, -6.0f, p.thresholdDb);
            state.params.maxCutDb    = juce::jlimit (0.0f, kMaxCutCapDb, p.maxCutDb);

            if (freqChanged)
            {
                for (int ch = 0; ch < kMaxChannels; ++ch)
                {
                    state.detector[ch].setCutoffFrequency (newFreq);
                    state.detector[ch].setResonance (newQ);
                }
            }
        };

        applyBand (bands[0], mudBand, 200.0f, 350.0f);
        applyBand (bands[1], boxBand, 350.0f, 600.0f);
    }

    void DynamicEq::process (juce::AudioBuffer<float>& buffer) noexcept
    {
        const int numChannels = juce::jmin (buffer.getNumChannels(), kMaxChannels);
        const int numSamples  = buffer.getNumSamples();

        if (bypassed || numChannels == 0 || numSamples == 0)
        {
            for (auto& band : bands)
                band.currentCutDb *= 0.85f;
            return;
        }

        constexpr int kControlInterval = 16;

        for (int i = 0; i < numSamples; ++i)
        {
            for (auto& band : bands)
            {
                // Stereo-linked sidechain bandpass detection
                float detEnergy = 0.0f;
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    const float x = buffer.getSample (ch, i);
                    const float bp = band.detector[ch].processSample (0, x);
                    detEnergy = juce::jmax (detEnergy, bp * bp);
                }

                band.rmsAccum += detEnergy;
                ++band.subCount;

                if (band.subCount >= kControlInterval)
                {
                    const float rms = std::sqrt (band.rmsAccum / static_cast<float> (kControlInterval));
                    band.rmsAccum = 0.0f;
                    band.subCount = 0;

                    const float levelDb = juce::Decibels::gainToDecibels (rms, -96.0f);
                    const float coeff   = (levelDb > band.envDb) ? attackCoeff : releaseCoeff;
                    band.envDb = coeff * band.envDb + (1.0f - coeff) * levelDb;

                    // Cut only above threshold, soft 2.5:1 ratio, capped at maxCutDb (<= 6 dB)
                    float targetCut = 0.0f;
                    const float over = band.envDb - band.params.thresholdDb;
                    if (over > 0.0f && band.params.maxCutDb > 0.01f)
                        targetCut = juce::jlimit (0.0f, band.params.maxCutDb, over * 0.65f);

                    band.currentCutDb = cutSmoothCoeff * band.currentCutDb
                                      + (1.0f - cutSmoothCoeff) * targetCut;

                    for (int ch = 0; ch < numChannels; ++ch)
                        band.eq[ch].setPeaking (sampleRate,
                                                band.params.freqHz,
                                                band.params.q,
                                                -band.currentCutDb);
                }

                // Apply dynamic peaking cut in-place
                for (int ch = 0; ch < numChannels; ++ch)
                {
                    const float x = buffer.getSample (ch, i);
                    buffer.setSample (ch, i, band.eq[ch].processSample (x));
                }
            }
        }
    }
}
