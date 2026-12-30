#include "GainAndHighPass.h"
#include <cmath>

namespace dsp
{
    GainAndHighPass::GainAndHighPass()
    {
        for (int ch = 0; ch < kMaxChannels; ++ch)
        {
            hpStage1[ch].setType (juce::dsp::StateVariableTPTFilterType::highpass);
            hpStage2[ch].setType (juce::dsp::StateVariableTPTFilterType::highpass);
        }
    }

    void GainAndHighPass::prepare (double newSampleRate, int maxBlockSize)
    {
        sampleRate = (newSampleRate > 0.0) ? newSampleRate : 48000.0;

        juce::dsp::ProcessSpec spec;
        spec.sampleRate = sampleRate;
        spec.maximumBlockSize = static_cast<juce::uint32> (juce::jmax (1, maxBlockSize));
        spec.numChannels = 1;

        for (int ch = 0; ch < kMaxChannels; ++ch)
        {
            hpStage1[ch].prepare (spec);
            hpStage2[ch].prepare (spec);
        }

        constexpr double kSmoothingSeconds = 0.020; // 20 ms ramp avoids zipper noise
        inputGainLinear.reset (sampleRate, kSmoothingSeconds);
        outputGainLinear.reset (sampleRate, kSmoothingSeconds);
        hpCutoffSmoothed.reset (sampleRate, kSmoothingSeconds);

        inputGainLinear.setCurrentAndTargetValue (1.0f);
        outputGainLinear.setCurrentAndTargetValue (1.0f);
        hpCutoffSmoothed.setCurrentAndTargetValue (80.0f);

        lastUse24dB = (hpSlopeIndex == 1);
        updateFilterCoefficients (80.0f, lastUse24dB);
        reset();
    }

    void GainAndHighPass::reset()
    {
        for (int ch = 0; ch < kMaxChannels; ++ch)
        {
            hpStage1[ch].reset();
            hpStage2[ch].reset();
        }
    }

    void GainAndHighPass::setParameters (float inputGainDb,
                                           bool  newHpBypassed,
                                           float hpCutoffHz,
                                           int   newHpSlopeIndex,
                                           float outputGainDb) noexcept
    {
        inputGainLinear.setTargetValue (juce::Decibels::decibelsToGain (inputGainDb, -100.0f));
        outputGainLinear.setTargetValue (juce::Decibels::decibelsToGain (outputGainDb, -100.0f));
        hpBypassed = newHpBypassed;

        const float clampedHz = juce::jlimit (60.0f, 150.0f, hpCutoffHz);
        hpCutoffSmoothed.setTargetValue (clampedHz);
        hpSlopeIndex = (newHpSlopeIndex == 1) ? 1 : 0;
    }

    void GainAndHighPass::updateFilterCoefficients (float cutoffHz, bool use24dB) noexcept
    {
        const float maxAllowedHz = static_cast<float> (sampleRate * 0.45);
        const float safeHz = juce::jlimit (20.0f, maxAllowedHz, cutoffHz);

        const float q1 = use24dB ? kButterworth4thQ1 : kButterworth2ndQ;
        const float q2 = kButterworth4thQ2;

        for (int ch = 0; ch < kMaxChannels; ++ch)
        {
            hpStage1[ch].setCutoffFrequency (safeHz);
            hpStage1[ch].setResonance (q1);

            hpStage2[ch].setCutoffFrequency (safeHz);
            hpStage2[ch].setResonance (q2);
        }
    }

    void GainAndHighPass::process (juce::AudioBuffer<float>& buffer,
                                   float& outInputPeak,
                                   float& outOutputPeak) noexcept
    {
        const int numChannels = juce::jmin (buffer.getNumChannels(), kMaxChannels);
        const int numSamples  = buffer.getNumSamples();

        const bool use24dB = (hpSlopeIndex == 1);
        const bool slopeChanged = (use24dB != lastUse24dB);
        if (slopeChanged)
        {
            lastUse24dB = use24dB;
            for (int ch = 0; ch < kMaxChannels; ++ch)
                hpStage2[ch].reset();
            updateFilterCoefficients (hpCutoffSmoothed.getCurrentValue(), use24dB);
        }

        float inPeak = 0.0f;
        float outPeak = 0.0f;

        for (int i = 0; i < numSamples; ++i)
        {
            const float inGain  = inputGainLinear.getNextValue();
            const float outGain = outputGainLinear.getNextValue();
            const bool  cutoffMoving = hpCutoffSmoothed.isSmoothing();
            const float cutoff  = hpCutoffSmoothed.getNextValue();

            if (! hpBypassed && cutoffMoving)
                updateFilterCoefficients (cutoff, use24dB);

            for (int ch = 0; ch < numChannels; ++ch)
            {
                float s = buffer.getSample (ch, i);
                inPeak = juce::jmax (inPeak, std::abs (s));

                // 1. Input gain
                s *= inGain;

                // 2. High-pass filter (12 or 24 dB/oct Butterworth)
                if (! hpBypassed)
                {
                    s = hpStage1[ch].processSample (0, s);
                    if (use24dB)
                        s = hpStage2[ch].processSample (0, s);
                }

                // 3. Output gain
                s *= outGain;

                outPeak = juce::jmax (outPeak, std::abs (s));
                buffer.setSample (ch, i, s);
            }
        }

        outInputPeak = inPeak;
        outOutputPeak = outPeak;
    }

    float GainAndHighPass::processInputAndHighPass (juce::AudioBuffer<float>& buffer) noexcept
    {
        const int numChannels = juce::jmin (buffer.getNumChannels(), kMaxChannels);
        const int numSamples  = buffer.getNumSamples();

        const bool use24dB = (hpSlopeIndex == 1);
        const bool slopeChanged = (use24dB != lastUse24dB);
        if (slopeChanged)
        {
            lastUse24dB = use24dB;
            for (int ch = 0; ch < kMaxChannels; ++ch)
                hpStage2[ch].reset();
            updateFilterCoefficients (hpCutoffSmoothed.getCurrentValue(), use24dB);
        }

        float inPeak = 0.0f;

        for (int i = 0; i < numSamples; ++i)
        {
            const float inGain = inputGainLinear.getNextValue();
            const bool  cutoffMoving = hpCutoffSmoothed.isSmoothing();
            const float cutoff = hpCutoffSmoothed.getNextValue();

            if (! hpBypassed && cutoffMoving)
                updateFilterCoefficients (cutoff, use24dB);

            for (int ch = 0; ch < numChannels; ++ch)
            {
                float s = buffer.getSample (ch, i);
                inPeak = juce::jmax (inPeak, std::abs (s));

                s *= inGain;

                if (! hpBypassed)
                {
                    s = hpStage1[ch].processSample (0, s);
                    if (use24dB)
                        s = hpStage2[ch].processSample (0, s);
                }

                buffer.setSample (ch, i, s);
            }
        }

        return inPeak;
    }

    float GainAndHighPass::processInputGainOnly (juce::AudioBuffer<float>& buffer) noexcept
    {
        const int numChannels = juce::jmin (buffer.getNumChannels(), kMaxChannels);
        const int numSamples  = buffer.getNumSamples();
        float inPeak = 0.0f;

        for (int i = 0; i < numSamples; ++i)
        {
            const float inGain = inputGainLinear.getNextValue();
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float raw = buffer.getSample (ch, i);
                inPeak = juce::jmax (inPeak, std::abs (raw));
                buffer.setSample (ch, i, raw * inGain);
            }
        }
        return inPeak;
    }

    void GainAndHighPass::processHighPassOnly (juce::AudioBuffer<float>& buffer) noexcept
    {
        const int numChannels = juce::jmin (buffer.getNumChannels(), kMaxChannels);
        const int numSamples  = buffer.getNumSamples();

        const bool use24dB = (hpSlopeIndex == 1);
        if (use24dB != lastUse24dB)
        {
            lastUse24dB = use24dB;
            for (int ch = 0; ch < kMaxChannels; ++ch)
                hpStage2[ch].reset();
            updateFilterCoefficients (hpCutoffSmoothed.getCurrentValue(), use24dB);
        }

        for (int i = 0; i < numSamples; ++i)
        {
            const bool  cutoffMoving = hpCutoffSmoothed.isSmoothing();
            const float cutoff = hpCutoffSmoothed.getNextValue();

            if (! hpBypassed && cutoffMoving)
                updateFilterCoefficients (cutoff, use24dB);

            if (hpBypassed)
                continue;

            for (int ch = 0; ch < numChannels; ++ch)
            {
                float s = hpStage1[ch].processSample (0, buffer.getSample (ch, i));
                if (use24dB)
                    s = hpStage2[ch].processSample (0, s);
                buffer.setSample (ch, i, s);
            }
        }
    }

    float GainAndHighPass::processOutputGain (juce::AudioBuffer<float>& buffer) noexcept
    {
        const int numChannels = juce::jmin (buffer.getNumChannels(), kMaxChannels);
        const int numSamples  = buffer.getNumSamples();

        float outPeak = 0.0f;

        for (int i = 0; i < numSamples; ++i)
        {
            const float outGain = outputGainLinear.getNextValue();
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float s = buffer.getSample (ch, i) * outGain;
                outPeak = juce::jmax (outPeak, std::abs (s));
                buffer.setSample (ch, i, s);
            }
        }

        return outPeak;
    }
}
