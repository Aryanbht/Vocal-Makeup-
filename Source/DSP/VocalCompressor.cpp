#include "VocalCompressor.h"
#include <cmath>

namespace dsp
{
    void VocalCompressor::prepare (double newSampleRate)
    {
        sampleRate = (newSampleRate > 0.0) ? newSampleRate : 48000.0;

        makeupGainLinear.reset (sampleRate, 0.020);
        makeupGainLinear.setCurrentAndTargetValue (1.0f);

        // Peak-holder envelope (~180 ms decay) prevents audio waveform zero-crossings
        // from dragging the auto-threshold down.
        peakHoldReleaseCoeff = std::exp (-1.0f / (0.180f * static_cast<float> (sampleRate)));

        // Slow tracker (~250 ms up, ~1500 ms down) only updated on active held vocal peaks.
        autoLevelAttackCoeff  = std::exp (-1.0f / (0.250f * static_cast<float> (sampleRate)));
        autoLevelReleaseCoeff = std::exp (-1.0f / (1.500f * static_cast<float> (sampleRate)));

        // Gentle threshold smoothing (~50 ms) avoids abrupt jumps.
        threshSmoothCoeff = std::exp (-1.0f / (0.050f * static_cast<float> (sampleRate)));

        // ~20 ms RMS detector window for smooth optical-style phrase detection.
        rmsWindowCoeff = std::exp (-1.0f / (0.020f * static_cast<float> (sampleRate)));

        updateBallistics();
        reset();
    }

    void VocalCompressor::reset() noexcept
    {
        grEnvelopeDb         = 0.0f;
        peakHolderDb         = -96.0f;
        rmsSqEnv             = 0.0f;
        trackedVocalLevelDb  = -14.0f;
        effectiveThresholdDb = manualThresholdDb;
        smoothedThresholdDb  = manualThresholdDb;
    }

    void VocalCompressor::updateBallistics() noexcept
    {
        const float safeAttackSec  = juce::jlimit (0.001f, 0.100f, attackMs * 0.001f);
        const float safeReleaseSec = juce::jlimit (0.020f, 1.000f, releaseMs * 0.001f);

        attackCoeff  = std::exp (-1.0f / (safeAttackSec  * static_cast<float> (sampleRate)));
        releaseCoeff = std::exp (-1.0f / (safeReleaseSec * static_cast<float> (sampleRate)));
    }

    void VocalCompressor::setParameters (bool         newBypassed,
                                         bool         newAutoThreshold,
                                         float        newManualThresholdDb,
                                         float        newRatio,
                                         float        newAttackMs,
                                         float        newReleaseMs,
                                         float        newMakeupGainDb,
                                         DetectorMode newMode) noexcept
    {
        bypassed          = newBypassed;
        autoThreshold     = newAutoThreshold;
        manualThresholdDb = juce::jlimit (-40.0f, 0.0f, newManualThresholdDb);
        ratio             = juce::jlimit (2.0f, 4.0f, newRatio);
        detectorMode      = newMode;

        const float clampedAtk = juce::jlimit (1.0f, 50.0f, newAttackMs);
        const float clampedRel = juce::jlimit (30.0f, 300.0f, newReleaseMs);
        if (clampedAtk != attackMs || clampedRel != releaseMs)
        {
            attackMs  = clampedAtk;
            releaseMs = clampedRel;
            updateBallistics();
        }

        makeupGainLinear.setTargetValue (juce::Decibels::decibelsToGain (
            juce::jlimit (0.0f, 12.0f, newMakeupGainDb), -100.0f));
    }

    float VocalCompressor::computeGainReductionDb (float inputDb,
                                                     float thresholdDb,
                                                     float currentRatio) const noexcept
    {
        // Giannoulis, Massberg & Reiss (2012) quadratic soft-knee gain computer.
        const float halfKnee = kSoftKneeDb * 0.5f;
        const float diff     = inputDb - thresholdDb;
        const float slope    = 1.0f - (1.0f / currentRatio); // positive for ratio > 1

        if (diff <= -halfKnee)
            return 0.0f;

        if (diff < halfKnee)
        {
            const float x = diff + halfKnee;
            return slope * (x * x) / (2.0f * kSoftKneeDb);
        }

        return slope * diff;
    }

    float VocalCompressor::process (juce::AudioBuffer<float>& buffer) noexcept
    {
        const int numChannels = juce::jmin (buffer.getNumChannels(), kMaxChannels);
        const int numSamples  = buffer.getNumSamples();

        if (bypassed || numChannels == 0 || numSamples == 0)
        {
            lastInputPeakDb = -96.0f;
            return 0.0f;
        }

        const float slope = 1.0f - (1.0f / ratio);
        float maxGrDb = 0.0f;
        float maxInDb = -96.0f;

        for (int i = 0; i < numSamples; ++i)
        {
            // Stereo-linked peak detector so panning stays stable.
            float peakAbs = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
                peakAbs = juce::jmax (peakAbs, std::abs (buffer.getSample (ch, i)));

            const float peakDb = (peakAbs > 1.0e-5f)
                               ? juce::Decibels::gainToDecibels (peakAbs, -96.0f)
                               : -96.0f;
            maxInDb = juce::jmax (maxInDb, peakDb);

            // Stereo-linked 20 ms RMS envelope
            rmsSqEnv = rmsWindowCoeff * rmsSqEnv + (1.0f - rmsWindowCoeff) * (peakAbs * peakAbs);
            const float rmsDb = (rmsSqEnv > 1.0e-10f)
                              ? juce::Decibels::gainToDecibels (std::sqrt (rmsSqEnv), -96.0f)
                              : -96.0f;

            // Choose detector domain based on vocal requirement
            float inputDb = peakDb;
            if (detectorMode == DetectorMode::RMS)
                inputDb = rmsDb;
            else if (detectorMode == DetectorMode::Hybrid)
                inputDb = 0.5f * peakDb + 0.5f * rmsDb;

            // Track a peak-held vocal envelope so waveform zero-crossings
            // never pull the auto-threshold downward.
            if (inputDb > peakHolderDb)
                peakHolderDb = inputDb;
            else
                peakHolderDb = peakHoldReleaseCoeff * peakHolderDb + (1.0f - peakHoldReleaseCoeff) * inputDb;

            // Only update the auto-threshold tracker on active sung peaks (> -36 dBFS).
            if (autoThreshold && peakHolderDb > -36.0f)
            {
                const float coeff = (peakHolderDb > trackedVocalLevelDb)
                                  ? autoLevelAttackCoeff
                                  : autoLevelReleaseCoeff;
                trackedVocalLevelDb = coeff * trackedVocalLevelDb + (1.0f - coeff) * peakHolderDb;
            }

            float targetThreshDb = manualThresholdDb;
            if (autoThreshold)
            {
                targetThreshDb = trackedVocalLevelDb - (kTargetAutoGrDb / slope);
                targetThreshDb = juce::jlimit (-34.0f, -4.0f, targetThreshDb);
            }

            smoothedThresholdDb = threshSmoothCoeff * smoothedThresholdDb
                                + (1.0f - threshSmoothCoeff) * targetThreshDb;
            effectiveThresholdDb = smoothedThresholdDb;

            const float targetGrDb = computeGainReductionDb (inputDb, effectiveThresholdDb, ratio);

            // Smooth gain reduction in the dB domain (fast attack up, slower release down).
            if (targetGrDb > grEnvelopeDb)
                grEnvelopeDb = attackCoeff * grEnvelopeDb + (1.0f - attackCoeff) * targetGrDb;
            else
                grEnvelopeDb = releaseCoeff * grEnvelopeDb + (1.0f - releaseCoeff) * targetGrDb;

            if (grEnvelopeDb < 0.001f)
                grEnvelopeDb = 0.0f;

            maxGrDb = juce::jmax (maxGrDb, grEnvelopeDb);

            const float compGain   = juce::Decibels::decibelsToGain (-grEnvelopeDb, -100.0f);
            const float makeupGain = makeupGainLinear.getNextValue();
            const float totalGain  = compGain * makeupGain;

            for (int ch = 0; ch < numChannels; ++ch)
                buffer.setSample (ch, i, buffer.getSample (ch, i) * totalGain);
        }

        lastInputPeakDb = maxInDb;
        return maxGrDb;
    }
}
