#include <iostream>
#include <vector>
#include <cmath>
#include "DSP/DeClick.h"

int main()
{
    constexpr double kSampleRate  = 44100.0;
    constexpr double kDurationSec = 4.0;
    const size_t numSamples = static_cast<size_t> (kSampleRate * kDurationSec);
    constexpr double twoPi = 2.0 * 3.14159265358979323846;

    // 1. Generate clean harmonic vocal
    std::vector<float> clean (numSamples, 0.0f);
    for (size_t i = 0; i < numSamples; ++i)
    {
        const double t = static_cast<double> (i) / kSampleRate;
        const float env = static_cast<float> (0.4 + 0.5 * std::sin (twoPi * 1.5 * t));
        double s = 0.0;
        for (int h = 1; h <= 12; ++h)
            s += (1.0 / h) * std::sin (twoPi * 190.0 * h * t);
        clean[i] = static_cast<float> (s * env * 0.14);
    }

    // Add a sustained 25 ms consonant-like noise burst at 3.2 s (must NOT be mis-detected as a click!)
    const size_t burstStart = static_cast<size_t> (3.2 * kSampleRate);
    const size_t burstLen   = static_cast<size_t> (0.025 * kSampleRate);
    unsigned int rng = 12345u;
    auto nextNoise = [&]() -> float {
        rng = rng * 1664525u + 1013904223u;
        return (static_cast<float> (rng & 0xFFFFu) / 32768.0f) - 1.0f;
    };
    for (size_t i = 0; i < burstLen && burstStart + i < numSamples; ++i)
        clean[burstStart + i] += nextNoise() * 0.12f;

    // 2. Copy and inject 20 synthetic lip/saliva clicks (0.2 - 1.0 ms impulses)
    std::vector<float> clicked = clean;
    constexpr int kNumInjected = 20;
    std::vector<size_t> clickPositions;
    for (int c = 0; c < kNumInjected; ++c)
    {
        const size_t pos = static_cast<size_t> ((0.35 + c * 0.13) * kSampleRate);
        if (pos + 16 < numSamples)
        {
            clickPositions.push_back (pos);
            clicked[pos]     += (c % 2 == 0 ? 0.55f : -0.55f);
            clicked[pos + 1] += (c % 2 == 0 ? -0.35f : 0.35f);
        }
    }

    // 3. Process through DeClick
    dsp::DeClick deClick;
    deClick.prepare (kSampleRate);
    deClick.setParameters (false, 65.0f, 3.0f);

    const int lat = deClick.getLatencySamples();
    std::vector<float> out (numSamples, 0.0f);
    juce::AudioBuffer<float> block (1, 256);

    int totalRepaired = 0;
    for (size_t pos = 0; pos < numSamples; pos += 256)
    {
        const int n = static_cast<int> (std::min<size_t> (256, numSamples - pos));
        block.copyFrom (0, 0, clicked.data() + pos, n);
        if (n < 256) block.clear (0, n, 256 - n);

        totalRepaired += deClick.process (block);
        std::copy_n (block.getReadPointer (0), n, out.data() + pos);
    }

    // 4. Measure click peak reduction & clean-voice preservation
    int clicksCaught = 0;
    double cleanErrSq = 0.0;
    double cleanSigSq = 0.0;

    for (size_t pos : clickPositions)
    {
        if (pos + lat + 2 < numSamples)
        {
            const float beforeErr = std::abs (clicked[pos] - clean[pos]);
            const float afterErr  = std::abs (out[pos + lat] - clean[pos]);
            if (afterErr < beforeErr * 0.35f)
                ++clicksCaught;
        }
    }

    for (size_t i = 0; i + lat < numSamples; ++i)
    {
        bool nearClick = false;
        for (size_t cp : clickPositions)
            if (i + 20 >= cp && i <= cp + 20) { nearClick = true; break; }
        if (nearClick) continue;

        const float diff = out[i + lat] - clean[i];
        cleanErrSq += static_cast<double> (diff) * diff;
        cleanSigSq += static_cast<double> (clean[i]) * clean[i];
    }

    const double snrDb = 10.0 * std::log10 (std::max (1.0e-12, cleanSigSq) / std::max (1.0e-12, cleanErrSq));
    const int falseDetections = std::max (0, totalRepaired - clicksCaught);

    std::cout << "=== DE-CLICK TEST ===\n";
    std::cout << "Injected clicks : " << kNumInjected << "\n";
    std::cout << "Clicks caught   : " << clicksCaught << "\n";
    std::cout << "Total repaired  : " << totalRepaired << "\n";
    std::cout << "False detections: " << falseDetections << "\n";
    std::cout << "Clean voice SNR : " << snrDb << " dB (higher = less damage to clean audio)\n";

    return (clicksCaught >= 14 && snrDb > 30.0) ? 0 : 1;
}
