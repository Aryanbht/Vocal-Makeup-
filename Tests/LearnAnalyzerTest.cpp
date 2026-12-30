#include <algorithm>
#include <iostream>
#include <vector>
#include <cmath>
#include "Analysis/VocalAnalyzer.h"
#include "DSP/MatchEq.h"

namespace
{
    std::vector<float> generateHarmonicVocal (double sampleRate,
                                              double durationSec,
                                              float fundamentalHz,
                                              float spectralTiltPerHarmonicDb,
                                              float extraBoomGainLinear,
                                              float extraBrightGainLinear)
    {
        const size_t numSamples = static_cast<size_t> (sampleRate * durationSec);
        std::vector<float> out (numSamples, 0.0f);
        constexpr double twoPi = 2.0 * 3.14159265358979323846;

        // Synthesize a voiced harmonic series up to 10 kHz with natural syllable amplitude modulation.
        for (size_t i = 0; i < numSamples; ++i)
        {
            const double t = static_cast<double> (i) / sampleRate;
            const double env = 0.45 + 0.55 * std::max (0.0, std::sin (twoPi * 2.2 * t));

            double s = 0.0;
            for (int h = 1; h <= 45; ++h)
            {
                const float f = fundamentalHz * static_cast<float> (h);
                if (f >= 10000.0f)
                    break;

                float amp = std::pow (10.0f, (spectralTiltPerHarmonicDb * std::log2 (static_cast<float> (h))) / 20.0f);

                if (f >= 160.0f && f <= 350.0f)
                    amp *= extraBoomGainLinear;
                if (f >= 2500.0f && f <= 9500.0f)
                    amp *= extraBrightGainLinear;

                s += amp * std::sin (twoPi * static_cast<double> (f) * t);
            }

            out[i] = static_cast<float> (s * env * 0.08);
        }
        return out;
    }

    void printResult (const char* label, const analysis::VocalAnalysisResult& r)
    {
        std::cout << "\n[" << label << "]\n";
        std::cout << "  valid=" << (r.valid ? "YES" : "NO") << " | msg: " << r.message << "\n";
        std::cout << "  pitch=" << r.lowestPitchHz << " Hz | HP=" << r.recHpFreqHz << " Hz\n";
        std::cout << "  MatchEQ (dB): ";
        for (size_t i = 0; i < r.recMatchEqGainsDb.size(); ++i)
            std::cout << static_cast<int> (dsp::MatchEq::kBandFreqsHz[i]) << "Hz="
                      << r.recMatchEqGainsDb[i] << "  ";
        std::cout << "\n";
        std::cout << "  Mud=" << r.recMudFreqHz << "Hz (-" << r.recMudMaxCutDb
                  << " dB, p70rel=" << r.recMudP70RelDb << " dB)"
                  << " | Box=" << r.recBoxFreqHz << "Hz (-" << r.recBoxMaxCutDb << " dB)\n";
        std::cout << "  Resonances=" << r.resonantPeaks.size()
                  << " | ResAmt=" << r.recResAmountPct << "% (-" << r.recResMaxDb << " dB)\n";
        std::cout << "  Comp: ratio=" << r.recCompRatio << ":1 atk=" << r.recCompAttackMs
                  << "ms rel=" << r.recCompReleaseMs << "ms thr=" << r.recCompThreshDb << " dB\n";
    }
}

int main()
{
    constexpr double kSampleRate  = 44100.0;
    constexpr double kDurationSec = 10.5;

    // Signal A: Boomy low male voice (110 Hz, strong 160-350 Hz, dark highs)
    const auto boomy  = generateHarmonicVocal (kSampleRate, kDurationSec, 110.0f, -6.5f, 3.8f, 0.35f);
    // Signal B: Bright higher voice (220 Hz, weak lows, strong 2.5-9.5 kHz)
    const auto bright = generateHarmonicVocal (kSampleRate, kDurationSec, 220.0f, -2.5f, 0.45f, 3.2f);

    analysis::VocalAnalyzer analyzer;
    const auto resBoomy  = analyzer.analyzeSamples (boomy,  kSampleRate, false);
    const auto resBright = analyzer.analyzeSamples (bright, kSampleRate, false);

    printResult ("BOOMY (110 Hz, heavy 160-350 Hz)", resBoomy);
    printResult ("BRIGHT (220 Hz, heavy 2.5-9.5 kHz)", resBright);

    if (! resBoomy.valid || ! resBright.valid)
    {
        std::cerr << "\nFAIL: One or both signals failed analysis validation.\n";
        return 1;
    }

    float totalEqDiff = 0.0f;
    for (size_t i = 0; i < resBoomy.recMatchEqGainsDb.size(); ++i)
        totalEqDiff += std::abs (resBoomy.recMatchEqGainsDb[i] - resBright.recMatchEqGainsDb[i]);

    std::cout << "\nTotal Match EQ L1 difference (boomy vs bright): " << totalEqDiff << " dB\n";

    if (totalEqDiff < 1.5f)
    {
        std::cerr << "FAIL: Boomy and bright signals produced nearly identical EQ settings!\n";
        return 1;
    }

    if (resBoomy.recMatchEqGainsDb[0] >= resBright.recMatchEqGainsDb[0])
    {
        std::cerr << "FAIL: Expected boomy 220 Hz band to be cut MORE than bright 220 Hz band!\n";
        return 1;
    }

    if (resBright.recMatchEqGainsDb[4] >= resBoomy.recMatchEqGainsDb[4])
    {
        std::cerr << "FAIL: Expected bright 8500 Hz band to be cut MORE than boomy 8500 Hz band!\n";
        return 1;
    }

    std::cout << "PASS: Boomy and bright signals produced clearly distinct, physically correct EQ settings.\n";
    return 0;
}
