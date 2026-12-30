#include "VocalAnalyzer.h"
#include "../DSP/MatchEq.h"
#include "../DSP/GainAndHighPass.h"
#include "../DSP/DynamicEq.h"
#include "../DSP/VocalCompressor.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace analysis
{
    void VocalAnalyzer::startCapture (double newSampleRate)
    {
        sampleRate = (newSampleRate > 0.0) ? newSampleRate : 48000.0;
        maxSamples = static_cast<size_t> (sampleRate * kMaxLearnSec);

        // Fully reset every buffer on each Learn run.
        captureBuffer.clear();
        captureBuffer.reserve (maxSamples);
        pullScratch.assign (4096, 0.0f);

        capturing = true;
    }

    void VocalAnalyzer::pullFromFifo (LockFreeAudioFifo& fifo)
    {
        if (! capturing)
            return;

        while (fifo.getNumReady() > 0 && captureBuffer.size() < maxSamples)
        {
            const int space = static_cast<int> (maxSamples - captureBuffer.size());
            const int chunk = juce::jmin (fifo.getNumReady(), juce::jmin (4096, space));
            const int n = fifo.pop (pullScratch.data(), chunk);
            if (n <= 0)
                break;

            captureBuffer.insert (captureBuffer.end(), pullScratch.begin(), pullScratch.begin() + n);
        }
    }

    double VocalAnalyzer::getCapturedSeconds() const noexcept
    {
        if (sampleRate <= 0.0)
            return 0.0;
        return static_cast<double> (captureBuffer.size()) / sampleRate;
    }

    float VocalAnalyzer::computeMedian (std::vector<float>& values) noexcept
    {
        return computePercentile (values, 0.5f);
    }

    float VocalAnalyzer::computePercentile (std::vector<float>& values, float p01) noexcept
    {
        if (values.empty())
            return -96.0f;

        std::sort (values.begin(), values.end());
        const float idxF = juce::jlimit (0.0f, 1.0f, p01) * static_cast<float> (values.size() - 1);
        const size_t lo  = static_cast<size_t> (std::floor (idxF));
        const size_t hi  = juce::jmin (values.size() - 1, lo + 1);
        const float frac = idxF - static_cast<float> (lo);
        return values[lo] * (1.0f - frac) + values[hi] * frac;
    }

    float VocalAnalyzer::estimatePitchYin (const float* frame, float& outMinCmnd) const noexcept
    {
        const int maxLag = juce::jmin (kFftSize / 2 - 2,
                                       static_cast<int> (sampleRate / 70.0));
        const int minLag = juce::jmax (2,
                                       static_cast<int> (sampleRate / 600.0));

        if (maxLag <= minLag)
        {
            outMinCmnd = 1.0f;
            return 0.0f;
        }

        yinDiff.fill (0.0f);
        const int windowLen = kFftSize / 2;

        for (int tau = minLag; tau <= maxLag; ++tau)
        {
            float sum = 0.0f;
            for (int j = 0; j < windowLen; ++j)
            {
                const float delta = frame[j] - frame[j + tau];
                sum += delta * delta;
            }
            yinDiff[static_cast<size_t> (tau)] = sum;
        }

        yinCmnd[0] = 1.0f;
        float runningSum = 0.0f;
        for (int tau = 1; tau <= maxLag; ++tau)
        {
            runningSum += yinDiff[static_cast<size_t> (tau)];
            if (tau < minLag || runningSum <= 1.0e-12f)
                yinCmnd[static_cast<size_t> (tau)] = 1.0f;
            else
                yinCmnd[static_cast<size_t> (tau)] = yinDiff[static_cast<size_t> (tau)]
                                                   * static_cast<float> (tau) / runningSum;
        }

        constexpr float kThreshold = 0.15f;
        int bestTau = -1;
        float minVal = 1.0f;
        int globalMinTau = minLag;

        for (int tau = minLag; tau <= maxLag; ++tau)
        {
            const float val = yinCmnd[static_cast<size_t> (tau)];
            if (val < minVal)
            {
                minVal = val;
                globalMinTau = tau;
            }
            if (val < kThreshold)
            {
                while (tau + 1 <= maxLag && yinCmnd[static_cast<size_t> (tau + 1)] < yinCmnd[static_cast<size_t> (tau)])
                    ++tau;
                bestTau = tau;
                minVal = yinCmnd[static_cast<size_t> (tau)];
                break;
            }
        }

        if (bestTau < 0)
        {
            outMinCmnd = minVal;
            if (minVal > 0.25f)
                return 0.0f;
            bestTau = globalMinTau;
        }
        else
        {
            outMinCmnd = minVal;
        }

        float betterTau = static_cast<float> (bestTau);
        if (bestTau > minLag && bestTau < maxLag)
        {
            const float s0 = yinCmnd[static_cast<size_t> (bestTau - 1)];
            const float s1 = yinCmnd[static_cast<size_t> (bestTau)];
            const float s2 = yinCmnd[static_cast<size_t> (bestTau + 1)];
            const float denom = 2.0f * (2.0f * s1 - s2 - s0);
            if (std::abs (denom) > 1.0e-6f)
                betterTau += (s2 - s0) / denom;
        }

        return static_cast<float> (sampleRate) / betterTau;
    }

    VocalAnalysisResult VocalAnalyzer::analyzeSamples (const std::vector<float>& samples,
                                                       double newSampleRate,
                                                       bool writeLogFile)
    {
        sampleRate = (newSampleRate > 0.0) ? newSampleRate : 48000.0;
        captureBuffer = samples;
        capturing = false;
        return finishAndAnalyze (writeLogFile);
    }

    VocalAnalysisResult VocalAnalyzer::finishAndAnalyze (bool writeLogFile)
    {
        capturing = false;
        VocalAnalysisResult res;
        res.durationSec = getCapturedSeconds();
        res.bandDensityDb.fill (-96.0f);
        res.recMatchEqGainsDb.fill (0.0f);

        // Validate duration
        if (res.durationSec < kMinLearnSec)
        {
            res.message = "Too short (" + juce::String (res.durationSec, 1)
                        + " s). Play at least 10 s of the loudest section. No changes made.";
            if (writeLogFile) writeLearnLog (res);
            return res;
        }

        // Raw peak, RMS & clip check
        float maxAbs = 0.0f;
        double sumSq = 0.0;
        size_t clippedSamples = 0;
        for (float s : captureBuffer)
        {
            const float a = std::abs (s);
            if (a > maxAbs) maxAbs = a;
            sumSq += static_cast<double> (s) * static_cast<double> (s);
            if (a >= 0.995f) ++clippedSamples;
        }

        const float rawRms = std::sqrt (static_cast<float> (sumSq / static_cast<double> (captureBuffer.size())));
        res.peakDb        = juce::Decibels::gainToDecibels (maxAbs, -96.0f);
        res.rmsDb         = juce::Decibels::gainToDecibels (rawRms, -96.0f);
        res.crestFactorDb = juce::jmax (0.0f, res.peakDb - res.rmsDb);

        if (clippedSamples >= 25)
        {
            res.message = "Audio is clipped (" + juce::String (static_cast<int> (clippedSamples))
                        + " clipped samples). Lower level and retry. No changes made.";
            if (writeLogFile) writeLearnLog (res);
            return res;
        }

        if (res.peakDb < -35.0f || res.rmsDb < -48.0f)
        {
            res.message = "Too quiet (Peak " + juce::String (res.peakDb, 1)
                        + " dB, RMS " + juce::String (res.rmsDb, 1)
                        + " dB). Raise level and retry. No changes made.";
            if (writeLogFile) writeLearnLog (res);
            return res;
        }

        // ============================================================
        // STEP 1: Normalize analysis copy to fixed level (-18 dBFS RMS)
        // ============================================================
        const float normGain = juce::Decibels::decibelsToGain (kNormRmsDb - res.rmsDb, -40.0f);
        std::vector<float> normAudio (captureBuffer.size(), 0.0f);
        for (size_t i = 0; i < captureBuffer.size(); ++i)
            normAudio[i] = captureBuffer[i] * normGain;

        const float binHz = static_cast<float> (sampleRate) / static_cast<float> (kFftSize);
        const int sibLo   = juce::jmax (1, static_cast<int> (5000.0f / binHz));
        const int sibHi   = juce::jmin (kNumBins - 1, static_cast<int> (9000.0f / binHz));
        const int fullLo  = juce::jmax (1, static_cast<int> (80.0f / binHz));
        const int fullHi  = juce::jmin (kNumBins - 1, static_cast<int> (16000.0f / binHz));
        const int mudLo   = juce::jmax (1, static_cast<int> (200.0f / binHz));
        const int mudHi   = juce::jmin (kNumBins - 1, static_cast<int> (350.0f / binHz));
        const int boxLo   = juce::jmax (1, static_cast<int> (350.0f / binHz));
        const int boxHi   = juce::jmin (kNumBins - 1, static_cast<int> (600.0f / binHz));

        // Gather all frame RMS values first to estimate noise floor cleanly.
        std::vector<float> allFrameRmsDb;
        for (size_t pos = 0; pos + kFftSize <= normAudio.size(); pos += kHopSize)
        {
            double fSq = 0.0;
            for (int i = 0; i < kFftSize; ++i)
            {
                const float v = normAudio[pos + static_cast<size_t> (i)];
                fSq += static_cast<double> (v) * static_cast<double> (v);
            }
            const float fRms = std::sqrt (static_cast<float> (fSq / static_cast<double> (kFftSize)));
            allFrameRmsDb.push_back (juce::Decibels::gainToDecibels (fRms, -96.0f));
        }

        res.noiseFloorDb = computePercentile (allFrameRmsDb, 0.15f);
        const float activeGateDb = juce::jmax (-42.0f, res.noiseFloorDb + 6.0f);

        // Per-band frame collections for 1/3-octave median density
        std::array<std::vector<float>, VocalAnalysisResult::kNumThirdOctBands> bandFrameValues;
        std::vector<float> pitchesHz;
        std::vector<float> voicedRawRmsValues;
        std::vector<std::array<float, kNumBins>> voicedSpectraDb;

        double sibPowerSum  = 0.0;
        double fullPowerSum = 0.0;
        std::array<float, kFftSize * 2> fftData {};
        const float hannPowNorm = 2.0f / (static_cast<float> (kFftSize) * 0.5f);

        for (size_t pos = 0; pos + kFftSize <= normAudio.size(); pos += kHopSize)
        {
            const float* frame = normAudio.data() + pos;
            double fSq = 0.0;
            for (int i = 0; i < kFftSize; ++i)
                fSq += static_cast<double> (frame[i]) * static_cast<double> (frame[i]);
            const float fRms = std::sqrt (static_cast<float> (fSq / static_cast<double> (kFftSize)));
            const float fRmsDb = juce::Decibels::gainToDecibels (fRms, -96.0f);

            if (fRmsDb < activeGateDb)
                continue;

            float minCmnd = 1.0f;
            const float pitchHz = estimatePitchYin (frame, minCmnd);
            const bool isVoiced = (pitchHz >= 70.0f && pitchHz <= 600.0f && minCmnd < 0.25f);
            if (! isVoiced)
                continue;

            pitchesHz.push_back (pitchHz);

            // Track original raw voiced RMS for input gain recommendation
            double rawSq = 0.0;
            for (int i = 0; i < kFftSize; ++i)
            {
                const float v = captureBuffer[pos + static_cast<size_t> (i)];
                rawSq += static_cast<double> (v) * static_cast<double> (v);
            }
            voicedRawRmsValues.push_back (juce::Decibels::gainToDecibels (
                std::sqrt (static_cast<float> (rawSq / static_cast<double> (kFftSize))), -96.0f));

            // FFT on normalized voiced frame
            fftData.fill (0.0f);
            std::copy_n (frame, kFftSize, fftData.data());
            window.multiplyWithWindowingTable (fftData.data(), kFftSize);
            forwardFFT.performFrequencyOnlyForwardTransform (fftData.data());

            std::array<float, kNumBins> frameDb {};
            for (int b = 0; b < kNumBins; ++b)
            {
                const float mag = fftData[static_cast<size_t> (b)] * hannPowNorm;
                frameDb[static_cast<size_t> (b)] = juce::Decibels::gainToDecibels (mag, -96.0f);
                if (b >= fullLo && b <= fullHi)
                {
                    const double p = static_cast<double> (mag) * static_cast<double> (mag);
                    fullPowerSum += p;
                    if (b >= sibLo && b <= sibHi)
                        sibPowerSum += p;
                }
            }
            voicedSpectraDb.push_back (frameDb);

            // 1/3-octave band average power density (dB per bin) for this voiced frame
            constexpr float kThirdOctFactor = 1.12246205f; // 2^(1/6)
            for (size_t bi = 0; bi < VocalAnalysisResult::kNumThirdOctBands; ++bi)
            {
                const float fc  = kThirdOctCentresHz[bi];
                const int b0 = juce::jmax (1, static_cast<int> ((fc / kThirdOctFactor) / binHz));
                const int b1 = juce::jmin (kNumBins - 1, juce::jmax (b0, static_cast<int> ((fc * kThirdOctFactor) / binHz)));

                double pSum = 0.0;
                int cnt = 0;
                for (int b = b0; b <= b1; ++b)
                {
                    const float mag = fftData[static_cast<size_t> (b)] * hannPowNorm;
                    pSum += static_cast<double> (mag) * static_cast<double> (mag);
                    ++cnt;
                }
                const float densityDb = juce::Decibels::gainToDecibels (
                    std::sqrt (static_cast<float> (pSum / static_cast<double> (juce::jmax (1, cnt)))), -96.0f);
                bandFrameValues[bi].push_back (densityDb);
            }
        }

        res.voicedFrameCount  = static_cast<int> (voicedSpectraDb.size());
        res.voicedDurationSec = (static_cast<double> (res.voicedFrameCount) * kHopSize) / sampleRate;

        if (res.voicedFrameCount < 8)
        {
            res.message = "Not enough sung/voiced audio detected. Sing clearly and retry. No changes made.";
            if (writeLogFile) writeLearnLog (res);
            return res;
        }

        // Median 1/3-octave band densities
        for (size_t bi = 0; bi < VocalAnalysisResult::kNumThirdOctBands; ++bi)
            res.bandDensityDb[bi] = computeMedian (bandFrameValues[bi]);

        std::sort (pitchesHz.begin(), pitchesHz.end());
        res.lowestPitchHz = pitchesHz[juce::jmin (pitchesHz.size() - 1, pitchesHz.size() / 10)];
        res.voicedRmsDb   = computeMedian (voicedRawRmsValues);

        if (fullPowerSum > 1.0e-12)
            res.sibilanceRatioDb = static_cast<float> (10.0 * std::log10 (juce::jmax (1.0e-12, sibPowerSum) / fullPowerSum));

        // ============================================================
        // STEP 2: Tone Correction (5-band Match EQ after High-Pass)
        // Target density: flat 150-500 Hz, then falling 4.5 dB/octave
        // Align target and voice levels using 500 Hz - 2 kHz
        // ============================================================
        std::array<float, VocalAnalysisResult::kNumThirdOctBands> targetDb {};
        for (size_t bi = 0; bi < VocalAnalysisResult::kNumThirdOctBands; ++bi)
        {
            const float fc = kThirdOctCentresHz[bi];
            if (fc <= 500.0f)
                targetDb[bi] = 0.0f;
            else
                targetDb[bi] = -4.5f * std::log2 (fc / 500.0f);
        }

        // Alignment offset across 500 Hz - 2 kHz (indices 7..13)
        float measAlignSum = 0.0f, targAlignSum = 0.0f;
        int alignCnt = 0;
        for (size_t bi = 0; bi < VocalAnalysisResult::kNumThirdOctBands; ++bi)
        {
            const float fc = kThirdOctCentresHz[bi];
            if (fc >= 500.0f && fc <= 2000.0f)
            {
                measAlignSum += res.bandDensityDb[bi];
                targAlignSum += targetDb[bi];
                ++alignCnt;
            }
        }
        const float alignOffset = (alignCnt > 0) ? (measAlignSum - targAlignSum) / static_cast<float> (alignCnt) : 0.0f;

        // Raw difference * 60%
        std::array<float, VocalAnalysisResult::kNumThirdOctBands> diffDb {};
        for (size_t bi = 0; bi < VocalAnalysisResult::kNumThirdOctBands; ++bi)
            diffDb[bi] = ((targetDb[bi] + alignOffset) - res.bandDensityDb[bi]) * 0.60f;

        // Heavy smoothing (2 passes of [0.2, 0.6, 0.2])
        for (int pass = 0; pass < 2; ++pass)
        {
            auto prev = diffDb;
            for (size_t bi = 1; bi + 1 < VocalAnalysisResult::kNumThirdOctBands; ++bi)
                diffDb[bi] = 0.2f * prev[bi - 1] + 0.6f * prev[bi] + 0.2f * prev[bi + 1];
        }

        // Noise factor reduces high boosts if recording noise floor is high (> -42 dBFS normalized)
        const float noiseBoostScale = juce::jlimit (0.0f, 1.0f, (-28.0f - res.noiseFloorDb) / 16.0f);

        // Map to 5 broad Match EQ filters (220, 550, 1400, 3500, 8500 Hz)
        // Use LINEAR POWER average across each broad region so an empty inter-harmonic
        // valley (like 200 Hz or 400 Hz on a 280 Hz note) never drags the region down!
        constexpr std::array<std::pair<float, float>, VocalAnalysisResult::kNumMatchBands> kBandRanges {{
            { 150.0f,  350.0f },
            { 350.0f,  850.0f },
            { 850.0f,  2200.0f },
            { 2200.0f, 5200.0f },
            { 5200.0f, 12000.0f }
        }};

        // Compute power-averaged density per broad Match EQ region + target region level
        std::array<float, VocalAnalysisResult::kNumMatchBands> regionMeasDb {};
        std::array<float, VocalAnalysisResult::kNumMatchBands> regionTargDb {};
        for (size_t mb = 0; mb < VocalAnalysisResult::kNumMatchBands; ++mb)
        {
            double measPow = 0.0, targPow = 0.0;
            int cnt = 0;
            for (size_t bi = 0; bi < VocalAnalysisResult::kNumThirdOctBands; ++bi)
            {
                const float fc = kThirdOctCentresHz[bi];
                if (fc >= kBandRanges[mb].first && fc <= kBandRanges[mb].second)
                {
                    measPow += std::pow (10.0, static_cast<double> (res.bandDensityDb[bi]) / 10.0);
                    targPow += std::pow (10.0, static_cast<double> (targetDb[bi]) / 10.0);
                    ++cnt;
                }
            }
            regionMeasDb[mb] = (cnt > 0) ? static_cast<float> (10.0 * std::log10 (juce::jmax (1.0e-12, measPow / cnt))) : -60.0f;
            regionTargDb[mb] = (cnt > 0) ? static_cast<float> (10.0 * std::log10 (juce::jmax (1.0e-12, targPow / cnt))) : -60.0f;
        }

        // Re-align using the power-averaged mid regions (550 Hz & 1400 Hz)
        const float regionAlignOffset = ((regionMeasDb[1] - regionTargDb[1]) + (regionMeasDb[2] - regionTargDb[2])) * 0.5f;

        std::array<float, VocalAnalysisResult::kNumMatchBands> regionDiff {};
        for (size_t mb = 0; mb < VocalAnalysisResult::kNumMatchBands; ++mb)
            regionDiff[mb] = ((regionTargDb[mb] + regionAlignOffset) - regionMeasDb[mb]) * 0.60f;

        // Smooth across adjacent broad regions
        {
            auto prev = regionDiff;
            for (size_t mb = 1; mb + 1 < VocalAnalysisResult::kNumMatchBands; ++mb)
                regionDiff[mb] = 0.2f * prev[mb - 1] + 0.6f * prev[mb] + 0.2f * prev[mb + 1];
        }

        for (size_t mb = 0; mb < VocalAnalysisResult::kNumMatchBands; ++mb)
        {
            float g = juce::jlimit (dsp::MatchEq::kMinGainDb, dsp::MatchEq::kMaxGainDb, regionDiff[mb]);

            // Reduce high boosts when noise is high.
            if (g > 0.0f && dsp::MatchEq::kBandFreqsHz[mb] >= 3500.0f)
                g *= noiseBoostScale;

            res.recMatchEqGainsDb[mb] = g;
        }

        // ============================================================
        // STEP 3: Remaining Problems AFTER Match EQ Tone Correction
        // ============================================================
        const int resStartBin = juce::jmax (3, static_cast<int> (300.0f / binHz));
        const int resEndBin   = juce::jmin (kNumBins - 3, static_cast<int> (5500.0f / binHz));

        // Precompute Match EQ response per bin
        std::array<float, kNumBins> matchRespDb {};
        for (int b = 1; b < kNumBins; ++b)
            matchRespDb[static_cast<size_t> (b)] = dsp::MatchEq::evaluateCombinedDb (
                res.recMatchEqGainsDb, static_cast<float> (b) * binHz);

        std::array<int, kNumBins>   persistCount {};
        std::array<float, kNumBins> excessAccum {};
        std::vector<float> mudRelValues;
        std::vector<float> boxRelValues;
        std::vector<float> mudFrameAbsDb;
        std::vector<float> boxFrameAbsDb;

        int mudPeakBin = mudLo;
        int boxPeakBin = boxLo;
        std::array<float, kNumBins> postEqMedianAccum {};

        for (size_t fi = 0; fi < voicedSpectraDb.size(); ++fi)
        {
            const auto& frameDb = voicedSpectraDb[fi];
            const float framePitch = (fi < pitchesHz.size()) ? pitchesHz[fi] : 0.0f;

            std::array<float, kNumBins> postDb {};
            double fullPow = 0.0, mudPow = 0.0, boxPow = 0.0;
            int mudCnt = 0, boxCnt = 0;
            for (int b = 1; b < kNumBins; ++b)
            {
                const float pdb = frameDb[static_cast<size_t> (b)] + matchRespDb[static_cast<size_t> (b)];
                postDb[static_cast<size_t> (b)] = pdb;
                postEqMedianAccum[static_cast<size_t> (b)] += pdb;

                const double p = std::pow (10.0, static_cast<double> (pdb) / 10.0);
                if (b >= fullLo && b <= fullHi) fullPow += p;
                if (b >= mudLo  && b <= mudHi)  { mudPow += p; ++mudCnt; }
                if (b >= boxLo  && b <= boxHi)  { boxPow += p; ++boxCnt; }
            }

            const float fullDb = static_cast<float> (10.0 * std::log10 (juce::jmax (1.0e-12, fullPow)));
            const float mudDb  = static_cast<float> (10.0 * std::log10 (juce::jmax (1.0e-12, mudPow)));
            const float boxDb  = static_cast<float> (10.0 * std::log10 (juce::jmax (1.0e-12, boxPow)));

            // Normalized RMS scale matching DynamicEq's SVF bandpass detector
            const float mudRmsDb = static_cast<float> (10.0 * std::log10 (juce::jmax (1.0e-12, mudPow / juce::jmax (1, mudCnt))));
            const float boxRmsDb = static_cast<float> (10.0 * std::log10 (juce::jmax (1.0e-12, boxPow / juce::jmax (1, boxCnt))));

            mudRelValues.push_back (mudDb - fullDb);
            boxRelValues.push_back (boxDb - fullDb);
            mudFrameAbsDb.push_back (mudRmsDb);
            boxFrameAbsDb.push_back (boxRmsDb);

            // Check per-frame NON-HARMONIC peaks > +6 dB above smoothed spectrum.
            // Singer's own fundamental and integer harmonics (h * f0) are music, NOT resonances!
            for (int b = resStartBin; b <= resEndBin; ++b)
            {
                const float freqHz = static_cast<float> (b) * binHz;

                // Skip bins near any harmonic of this frame's sung pitch (within +-6%)
                bool isHarmonic = false;
                if (framePitch >= 70.0f)
                {
                    const float hFloat = freqHz / framePitch;
                    const float hNear  = std::round (hFloat);
                    if (hNear >= 1.0f && hNear <= 20.0f && std::abs (hFloat - hNear) / hNear < 0.06f)
                        isHarmonic = true;
                }
                if (isHarmonic)
                    continue;

                const int halfW = juce::jlimit (6, 18, b / 6);
                const int lo = juce::jmax (1, b - halfW);
                const int hi = juce::jmin (kNumBins - 1, b + halfW);

                // Use linear-power mean as baseline so deep inter-harmonic valleys
                // don't artificially inflate peak excess by +20 dB.
                double basePow = 0.0;
                int cnt = 0;
                for (int k = lo; k <= hi; ++k)
                {
                    basePow += std::pow (10.0, static_cast<double> (postDb[static_cast<size_t> (k)]) / 10.0);
                    ++cnt;
                }
                const float base   = static_cast<float> (10.0 * std::log10 (juce::jmax (1.0e-12, basePow / juce::jmax (1, cnt))));
                const float excess = postDb[static_cast<size_t> (b)] - base;
                if (excess > 6.0f && postDb[static_cast<size_t> (b)] > -48.0f)
                {
                    ++persistCount[static_cast<size_t> (b)];
                    excessAccum[static_cast<size_t> (b)] += excess;
                }
            }
        }

        // Find dominant mud/box frequencies after Match EQ
        float bestMud = -1.0e9f, bestBox = -1.0e9f;
        for (int b = mudLo; b <= mudHi; ++b)
            if (postEqMedianAccum[static_cast<size_t> (b)] > bestMud) { bestMud = postEqMedianAccum[static_cast<size_t> (b)]; mudPeakBin = b; }
        for (int b = boxLo; b <= boxHi; ++b)
            if (postEqMedianAccum[static_cast<size_t> (b)] > bestBox) { bestBox = postEqMedianAccum[static_cast<size_t> (b)]; boxPeakBin = b; }

        // Keep only resonant peaks persisting in > 40% of voiced frames, max 4 peaks, max 4 dB each.
        std::vector<ResonantPeak> candidates;
        for (int b = resStartBin; b <= resEndBin; ++b)
        {
            const float persist = static_cast<float> (persistCount[static_cast<size_t> (b)])
                                / static_cast<float> (res.voicedFrameCount);
            if (persist > 0.40f)
            {
                const float avgExc = excessAccum[static_cast<size_t> (b)]
                                   / static_cast<float> (persistCount[static_cast<size_t> (b)]);
                candidates.push_back ({ static_cast<float> (b) * binHz, avgExc, persist * 100.0f });
            }
        }
        std::sort (candidates.begin(), candidates.end(),
                   [] (const ResonantPeak& a, const ResonantPeak& b) { return a.excessDb > b.excessDb; });

        for (const auto& c : candidates)
        {
            bool tooClose = false;
            for (const auto& chosen : res.resonantPeaks)
            {
                const float r = (c.freqHz > chosen.freqHz) ? (c.freqHz / chosen.freqHz) : (chosen.freqHz / c.freqHz);
                if (r < 1.15f) { tooClose = true; break; }
            }
            if (! tooClose)
            {
                res.resonantPeaks.push_back (c);
                if (res.resonantPeaks.size() >= 4)
                    break;
            }
        }

        if (! res.resonantPeaks.empty())
        {
            float maxExc = 0.0f;
            for (const auto& p : res.resonantPeaks)
                maxExc = juce::jmax (maxExc, p.excessDb - 6.0f);
            res.recResMaxDb     = juce::jlimit (0.5f, 4.0f, 1.0f + maxExc * 0.6f);
            res.recResAmountPct = juce::jlimit (15.0f, 80.0f, 20.0f + static_cast<float> (res.resonantPeaks.size()) * 14.0f);
        }

        // Input gain targets voiced RMS around -18 dBFS without clipping peaks
        const float rawGainRec = -18.0f - res.voicedRmsDb;
        const float peakSafe   = -1.0f - res.peakDb;
        res.recInputGainDb = juce::jlimit (-12.0f, 12.0f, juce::jmin (rawGainRec, peakSafe));

        // High-pass gently below lowest note, capped 65-110 Hz
        res.recHpFreqHz     = juce::jlimit (65.0f, 110.0f, res.lowestPitchHz * 0.70f);
        res.recHpSlopeIndex = (res.lowestPitchHz >= 180.0f) ? 1 : 0;

        // Mud dynamic EQ: 70th percentile of band level relative to full level, max 3 dB
        res.recMudFreqHz  = juce::jlimit (200.0f, 350.0f, static_cast<float> (mudPeakBin) * binHz);
        res.recBoxFreqHz  = juce::jlimit (350.0f, 600.0f, static_cast<float> (boxPeakBin) * binHz);
        res.recMudP70RelDb = computePercentile (mudRelValues, 0.70f);
        const float boxP70RelDb = computePercentile (boxRelValues, 0.70f);

        const float mudMatchCut = juce::jmax (0.0f, -dsp::MatchEq::evaluateCombinedDb (res.recMatchEqGainsDb, res.recMudFreqHz));
        const float boxMatchCut = juce::jmax (0.0f, -dsp::MatchEq::evaluateCombinedDb (res.recMatchEqGainsDb, res.recBoxFreqHz));

        // Enforce combined cut <= 6 dB in any region & max 3 dB for dynamic EQ.
        const float mudHeadroom = juce::jmax (0.0f, 6.0f - mudMatchCut);
        const float boxHeadroom = juce::jmax (0.0f, 6.0f - boxMatchCut);

        const float mudWant = juce::jlimit (0.0f, 3.0f, (res.recMudP70RelDb + 12.0f) * 0.35f);
        const float boxWant = juce::jlimit (0.0f, 3.0f, (boxP70RelDb + 12.0f) * 0.35f);

        res.recMudMaxCutDb = juce::jmin (mudWant, mudHeadroom);
        res.recBoxMaxCutDb = juce::jmin (boxWant, boxHeadroom);

        // Anchor dynamic thresholds relative to post-gain normalized level
        res.recMudThreshDb = juce::jlimit (-40.0f, -8.0f, computePercentile (mudFrameAbsDb, 0.70f));
        res.recBoxThreshDb = juce::jlimit (-40.0f, -8.0f, computePercentile (boxFrameAbsDb, 0.70f));

        // ============================================================
        // STEP 4: Compressor mode (Peak / RMS / Hybrid) + short-term levels
        // Spiky transients (crest > 15 dB) -> Peak
        // Dense/even vocal (crest < 10.5 dB) -> RMS
        // Balanced dynamic vocal -> Hybrid
        // ============================================================
        const int stWin = juce::jmax (1, static_cast<int> (0.080 * sampleRate)); // 80 ms short-term block
        std::vector<float> stPeakLevelsDb;
        std::vector<float> stRmsLevelsDb;
        for (size_t pos = 0; pos + static_cast<size_t> (stWin) <= captureBuffer.size(); pos += static_cast<size_t> (stWin / 2))
        {
            float stPeak = 0.0f;
            double stSq = 0.0;
            for (int i = 0; i < stWin; ++i)
            {
                const float v = captureBuffer[pos + static_cast<size_t> (i)];
                const float a = std::abs (v);
                if (a > stPeak) stPeak = a;
                stSq += static_cast<double> (v) * static_cast<double> (v);
            }
            const float stPeakDb = juce::Decibels::gainToDecibels (stPeak, -96.0f);
            const float stRmsDb  = juce::Decibels::gainToDecibels (
                std::sqrt (static_cast<float> (stSq / static_cast<double> (stWin))), -96.0f);

            if (stPeakDb > -38.0f)
            {
                stPeakLevelsDb.push_back (stPeakDb + res.recInputGainDb);
                stRmsLevelsDb.push_back  (stRmsDb  + res.recInputGainDb);
            }
        }

        if (res.crestFactorDb > 15.0f)
            res.recCompMode = 0; // Peak
        else if (res.crestFactorDb < 10.5f)
            res.recCompMode = 1; // RMS
        else
            res.recCompMode = 2; // Hybrid

        const float stPeakP50 = stPeakLevelsDb.empty() ? -14.0f : computePercentile (stPeakLevelsDb, 0.50f);
        const float stPeakP90 = stPeakLevelsDb.empty() ? -6.0f  : computePercentile (stPeakLevelsDb, 0.90f);
        const float stRmsP50  = stRmsLevelsDb.empty()  ? -22.0f : computePercentile (stRmsLevelsDb, 0.50f);
        const float stRmsP90  = stRmsLevelsDb.empty()  ? -14.0f : computePercentile (stRmsLevelsDb, 0.90f);

        float chosenP50 = stPeakP50, chosenP90 = stPeakP90;
        if (res.recCompMode == 1)      { chosenP50 = stRmsP50; chosenP90 = stRmsP90; }
        else if (res.recCompMode == 2) { chosenP50 = 0.5f * (stPeakP50 + stRmsP50); chosenP90 = 0.5f * (stPeakP90 + stRmsP90); }

        const float stDyn = juce::jmax (0.0f, chosenP90 - chosenP50);
        res.recCompRatio     = juce::jlimit (2.0f, 3.0f, 2.0f + stDyn * 0.12f);
        res.recCompAttackMs  = juce::jlimit (10.0f, 20.0f, 18.0f - (res.crestFactorDb - 10.0f) * 0.5f);
        res.recCompReleaseMs = juce::jlimit (80.0f, 150.0f, 95.0f + (res.crestFactorDb - 10.0f) * 4.0f);

        const float slope = 1.0f - (1.0f / res.recCompRatio);
        res.recCompThreshDb = juce::jlimit (-32.0f, -4.0f, chosenP90 - (3.5f / slope));

        // ============================================================
        // STEP 5: Offline Safety Render Check (up to 3 passes)
        // Verifies sibilance rise <= +3.0 dB and noise rise <= +4.0 dB
        // ============================================================
        auto measureSibAndNoise = [&] (const std::vector<float>& sig, float& outSibDb, float& outNoiseRelDb)
        {
            std::vector<float> frameRms;
            double sPow = 0.0, fPow = 0.0;
            std::array<float, kFftSize * 2> fd {};
            for (size_t pos = 0; pos + kFftSize <= sig.size(); pos += kHopSize * 2)
            {
                double sq = 0.0;
                for (int i = 0; i < kFftSize; ++i)
                {
                    const float v = sig[pos + static_cast<size_t> (i)];
                    sq += static_cast<double> (v) * static_cast<double> (v);
                }
                const float rDb = juce::Decibels::gainToDecibels (
                    std::sqrt (static_cast<float> (sq / static_cast<double> (kFftSize))), -96.0f);
                frameRms.push_back (rDb);

                if (rDb > -45.0f)
                {
                    fd.fill (0.0f);
                    std::copy_n (sig.data() + pos, kFftSize, fd.data());
                    window.multiplyWithWindowingTable (fd.data(), kFftSize);
                    forwardFFT.performFrequencyOnlyForwardTransform (fd.data());
                    for (int b = fullLo; b <= fullHi; ++b)
                    {
                        const double p = static_cast<double> (fd[static_cast<size_t> (b)]) * fd[static_cast<size_t> (b)];
                        fPow += p;
                        if (b >= sibLo && b <= sibHi) sPow += p;
                    }
                }
            }
            outSibDb = (fPow > 1.0e-12) ? static_cast<float> (10.0 * std::log10 (juce::jmax (1.0e-12, sPow) / fPow)) : -40.0f;
            const float p15 = computePercentile (frameRms, 0.15f);
            const float p80 = computePercentile (frameRms, 0.80f);
            outNoiseRelDb = p15 - p80;
        };

        float preSibDb = -40.0f, preNoiseRelDb = -40.0f;
        measureSibAndNoise (captureBuffer, preSibDb, preNoiseRelDb);

        float scale = 1.0f;
        for (int attempt = 0; attempt < 3; ++attempt)
        {
            dsp::GainAndHighPass offlineHp;
            dsp::MatchEq offlineMatch;
            dsp::DynamicEq offlineDyn;
            dsp::VocalCompressor offlineComp;

            offlineHp.prepare (sampleRate, 512);
            offlineMatch.prepare (sampleRate);
            offlineDyn.prepare (sampleRate);
            offlineComp.prepare (sampleRate);

            std::array<float, dsp::MatchEq::kNumBands> scaledMatch {};
            for (size_t i = 0; i < dsp::MatchEq::kNumBands; ++i)
                scaledMatch[i] = res.recMatchEqGainsDb[i] * scale;

            offlineHp.setParameters (res.recInputGainDb * scale, false, res.recHpFreqHz, res.recHpSlopeIndex, 0.0f);
            offlineMatch.setParameters (false, scaledMatch);
            offlineDyn.setParameters (false,
                { res.recMudFreqHz, 1.8f, res.recMudThreshDb, res.recMudMaxCutDb * scale },
                { res.recBoxFreqHz, 2.0f, res.recBoxThreshDb, res.recBoxMaxCutDb * scale });
            offlineComp.setParameters (false, false, res.recCompThreshDb,
                1.0f + (res.recCompRatio - 1.0f) * scale,
                res.recCompAttackMs, res.recCompReleaseMs, 0.0f,
                static_cast<dsp::VocalCompressor::DetectorMode> (res.recCompMode));

            std::vector<float> rendered (captureBuffer.begin(), captureBuffer.end());
            juce::AudioBuffer<float> block (1, 512);
            for (size_t pos = 0; pos < rendered.size(); pos += 512)
            {
                const int n = static_cast<int> (juce::jmin<size_t> (512, rendered.size() - pos));
                block.copyFrom (0, 0, rendered.data() + pos, n);
                if (n < 512) block.clear (0, n, 512 - n);

                offlineHp.processInputAndHighPass (block);
                offlineMatch.process (block);
                offlineDyn.process (block);
                offlineComp.process (block);

                std::copy_n (block.getReadPointer (0), n, rendered.data() + pos);
            }

            float postSibDb = -40.0f, postNoiseRelDb = -40.0f;
            measureSibAndNoise (rendered, postSibDb, postNoiseRelDb);
            res.safetySibRiseDb   = postSibDb - preSibDb;
            res.safetyNoiseRiseDb = postNoiseRelDb - preNoiseRelDb;

            if (res.safetySibRiseDb <= 3.0f && res.safetyNoiseRiseDb <= 4.0f)
                break;

            scale *= 0.75f;
        }

        if (scale < 0.99f)
        {
            for (auto& g : res.recMatchEqGainsDb) g *= scale;
            res.recMudMaxCutDb *= scale;
            res.recBoxMaxCutDb *= scale;
            res.recResMaxDb    *= scale;
            res.recCompRatio    = juce::jlimit (2.0f, 3.0f, 1.0f + (res.recCompRatio - 1.0f) * scale);
        }
        res.safetyScale = scale;

        // Compute adaptive De-esser & Tone settings from measured sibilance, noise floor & crest
        // Sibilance ratio typically spans -30 dB (warm/dark) to -14 dB (bright/sibilant).
        const float sibNorm = juce::jlimit (0.0f, 1.0f, (res.sibilanceRatioDb + 30.0f) / 16.0f);
        res.recDeEssThreshDb  = juce::jlimit (-38.0f, -24.0f, -25.0f - sibNorm * 11.0f);
        res.recDeEssAmountPct = juce::jlimit (35.0f, 80.0f, 40.0f + sibNorm * 38.0f);

        // Air shelf: gentle lift on dark clean vocals, pulled back if bright or noisy
        const float airWant = (1.0f - sibNorm) * 2.2f * noiseBoostScale;
        res.recAirShelfDb   = juce::jlimit (0.0f, 2.5f, airWant);

        // Gentle saturation scaled from vocal dynamics (crest factor)
        res.recSatAmountPct = juce::jlimit (12.0f, 38.0f, 12.0f + (res.crestFactorDb - 9.0f) * 2.5f);

        // ============================================================
        // STEP 6: Detailed Reason Report (auto-applied with Amount = 70%)
        // ============================================================
        const char* modeName = (res.recCompMode == 0) ? "Peak"
                             : (res.recCompMode == 1) ? "RMS" : "Hybrid";

        juce::String r;
        r << "Measured: " << juce::String (res.durationSec, 1) << " s ("
          << res.voicedFrameCount << " voiced frames)\n"
          << "Lowest Pitch: " << juce::String (res.lowestPitchHz, 1) << " Hz  |  "
          << "Crest: " << juce::String (res.crestFactorDb, 1) << " dB  |  "
          << "Noise Floor: " << juce::String (res.noiseFloorDb, 1) << " dBFS\n\n";
        r << "Input Gain: " << (res.recInputGainDb >= 0.0f ? "+" : "")
          << juce::String (res.recInputGainDb, 1) << " dB  (target -18 dBFS voiced RMS)\n";
        r << "High-Pass: " << juce::String (res.recHpFreqHz, 0) << " Hz, "
          << (res.recHpSlopeIndex == 1 ? "24" : "12") << " dB/oct  (0.70x lowest note, capped 65-110 Hz)\n\n";
        r << "Match EQ (vs flat 150-500 Hz, -4.5 dB/oct target):\n";
        for (size_t i = 0; i < VocalAnalysisResult::kNumMatchBands; ++i)
        {
            const float g = res.recMatchEqGainsDb[i];
            r << "  " << static_cast<int> (dsp::MatchEq::kBandFreqsHz[i]) << " Hz: "
              << (g >= 0.0f ? "+" : "") << juce::String (g, 1) << " dB\n";
        }
        r << "\nDynamic EQ:\n";
        r << "  Mud " << juce::String (res.recMudFreqHz, 0) << " Hz: max -"
          << juce::String (res.recMudMaxCutDb, 1) << " dB @ "
          << juce::String (res.recMudThreshDb, 1) << " dB (70th percentile)\n";
        r << "  Box " << juce::String (res.recBoxFreqHz, 0) << " Hz: max -"
          << juce::String (res.recBoxMaxCutDb, 1) << " dB @ "
          << juce::String (res.recBoxThreshDb, 1) << " dB\n";
        r << "Resonances (>6 dB in >40% voiced frames): " << res.resonantPeaks.size()
          << " found -> " << juce::String (res.recResAmountPct, 0) << "% (max -"
          << juce::String (res.recResMaxDb, 1) << " dB)\n\n";
        r << "Compressor (" << modeName << " mode, chosen from "
          << juce::String (res.crestFactorDb, 1) << " dB crest):\n";
        r << "  Ratio " << juce::String (res.recCompRatio, 2) << ":1 | "
          << "Attack " << juce::String (res.recCompAttackMs, 1) << " ms | "
          << "Release " << juce::String (res.recCompReleaseMs, 1) << " ms | "
          << "Thresh " << juce::String (res.recCompThreshDb, 1) << " dB\n\n";
        r << "Safety Check: scale=" << juce::String (res.safetyScale * 100.0f, 0)
          << "% | Sib rise " << (res.safetySibRiseDb >= 0.0f ? "+" : "")
          << juce::String (res.safetySibRiseDb, 1) << " dB | Noise rise "
          << (res.safetyNoiseRiseDb >= 0.0f ? "+" : "")
          << juce::String (res.safetyNoiseRiseDb, 1) << " dB\n"
          << "Applied automatically with Amount = 70%.";
        res.reportText = r;

        res.message = "Pitch " + juce::String (static_cast<int> (std::round (res.lowestPitchHz))) + " Hz -> HP "
                    + juce::String (static_cast<int> (std::round (res.recHpFreqHz))) + " | "
                    + "Comp " + modeName + " " + juce::String (res.recCompRatio, 1) + ":1 @"
                    + juce::String (res.recCompThreshDb, 1) + " | "
                    + "Safety " + juce::String (static_cast<int> (std::round (res.safetyScale * 100.0f))) + "% | Amt 70%";

        res.valid = true;
        if (writeLogFile) writeLearnLog (res);
        return res;
    }

    void VocalAnalyzer::writeLearnLog (const VocalAnalysisResult& res) const
    {
        const auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                             .getChildFile ("VocalMakeup");
        dir.createDirectory();
        const auto logFile = dir.getChildFile ("learn_log.txt");

        juce::String text;
        text << "=== LEARN RUN " << juce::Time::getCurrentTime().toISO8601 (true) << " ===\n";
        text << "Valid: " << (res.valid ? "YES" : "NO") << "\n";
        text << "Duration: " << juce::String (res.durationSec, 2) << " s"
             << " | Voiced: " << juce::String (res.voicedDurationSec, 2) << " s"
             << " (" << res.voicedFrameCount << " frames)\n";
        text << "Raw Peak: " << juce::String (res.peakDb, 2) << " dBFS"
             << " | Raw RMS: " << juce::String (res.rmsDb, 2) << " dBFS"
             << " | Voiced RMS: " << juce::String (res.voicedRmsDb, 2) << " dBFS"
             << " | Crest: " << juce::String (res.crestFactorDb, 2) << " dB"
             << " | NoiseFloor(norm): " << juce::String (res.noiseFloorDb, 2) << " dBFS\n";
        text << "Lowest Pitch: " << juce::String (res.lowestPitchHz, 1) << " Hz"
             << " | Sibilance Ratio: " << juce::String (res.sibilanceRatioDb, 2) << " dB\n";

        text << "1/3-Octave Median Band Densities (dB):\n  ";
        for (size_t i = 0; i < VocalAnalysisResult::kNumThirdOctBands; ++i)
            text << juce::String (static_cast<int> (kThirdOctCentresHz[i])) << ":"
                 << juce::String (res.bandDensityDb[i], 1) << "  ";
        text << "\n";

        text << "Match EQ 5-Band Gains (dB): ";
        for (size_t i = 0; i < VocalAnalysisResult::kNumMatchBands; ++i)
            text << juce::String (static_cast<int> (dsp::MatchEq::kBandFreqsHz[i])) << "Hz="
                 << juce::String (res.recMatchEqGainsDb[i], 2) << "  ";
        text << "\n";

        text << "Persistent Resonances (>6 dB in >40% voiced frames): " << res.resonantPeaks.size() << "\n";
        for (const auto& p : res.resonantPeaks)
            text << "  - " << juce::String (p.freqHz, 1) << " Hz | excess +"
                 << juce::String (p.excessDb, 2) << " dB | persistence "
                 << juce::String (p.persistencePct, 1) << "%\n";

        text << "Final Params: InGain=" << juce::String (res.recInputGainDb, 2) << " dB"
             << " | HP=" << juce::String (res.recHpFreqHz, 1) << " Hz (" << (res.recHpSlopeIndex == 1 ? "24" : "12") << " dB/oct)"
             << " | Mud=" << juce::String (res.recMudFreqHz, 1) << " Hz (-" << juce::String (res.recMudMaxCutDb, 2)
             << " dB, thr=" << juce::String (res.recMudThreshDb, 1) << ", p70rel=" << juce::String (res.recMudP70RelDb, 1) << ")"
             << " | Box=" << juce::String (res.recBoxFreqHz, 1) << " Hz (-" << juce::String (res.recBoxMaxCutDb, 2) << " dB)"
             << " | Res=" << juce::String (res.recResAmountPct, 1) << "% (-" << juce::String (res.recResMaxDb, 2) << " dB)"
             << " | Comp=" << juce::String (res.recCompRatio, 2) << ":1"
             << " atk=" << juce::String (res.recCompAttackMs, 1) << "ms"
             << " rel=" << juce::String (res.recCompReleaseMs, 1) << "ms"
             << " thr=" << juce::String (res.recCompThreshDb, 1) << " dB\n";
        text << "Message: " << res.message << "\n\n";

        logFile.appendText (text);
    }
}
