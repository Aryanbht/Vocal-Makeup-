#include <iostream>
#include <vector>
#include <cmath>
#include "DSP/DeNoise.h"

int main()
{
    constexpr double kSampleRate  = 48000.0;
    constexpr double kDurationSec = 4.0;
    const size_t numSamples = static_cast<size_t> (kSampleRate * kDurationSec);
    constexpr double twoPi = 2.0 * 3.14159265358979323846;

    unsigned int rng = 987654u;
    auto nextNoise = [&]() -> float {
        rng = rng * 1664525u + 1013904223u;
        return (static_cast<float> (rng & 0xFFFFu) / 32768.0f) - 1.0f;
    };

    // 1. Generate 1.0 s silence noise profile (white hiss + 50 Hz mains hum)
    const size_t noiseOnlySamples = static_cast<size_t> (1.0 * kSampleRate);
    std::vector<float> noiseClip (noiseOnlySamples, 0.0f);
    for (size_t i = 0; i < noiseOnlySamples; ++i)
    {
        const double t = static_cast<double> (i) / kSampleRate;
        const float hum = 0.015f * static_cast<float> (std::sin (twoPi * 50.0 * t))
                        + 0.008f * static_cast<float> (std::sin (twoPi * 100.0 * t));
        noiseClip[i] = nextNoise() * 0.025f + hum;
    }

    // 2. Generate clean harmonic vocal + noise (held notes + soft endings)
    std::vector<float> clean (numSamples, 0.0f);
    std::vector<float> noisy (numSamples, 0.0f);
    for (size_t i = 0; i < numSamples; ++i)
    {
        const double t = static_cast<double> (i) / kSampleRate;
        float env = 0.0f;
        if (t >= 1.0 && t < 3.0)
            env = static_cast<float> (std::min (1.0, (3.0 - t) / 0.5)); // soft ending
        double s = 0.0;
        for (int h = 1; h <= 10; ++h)
            s += (1.0 / h) * std::sin (twoPi * 200.0 * h * t);
        clean[i] = static_cast<float> (s * env * 0.14);

        const float hum = 0.015f * static_cast<float> (std::sin (twoPi * 50.0 * t))
                        + 0.008f * static_cast<float> (std::sin (twoPi * 100.0 * t));
        noisy[i] = clean[i] + nextNoise() * 0.025f + hum;
    }

    // 3. Learn noise & run DeNoise
    dsp::DeNoise deNoise;
    deNoise.prepare (kSampleRate);
    deNoise.learnNoiseFromSamples (noiseClip, kSampleRate);
    deNoise.setParameters (false, 8.0f, 50.0f);

    const int lat = deNoise.getLatencySamples();
    std::vector<float> out (numSamples, 0.0f);
    juce::AudioBuffer<float> block (1, 512);

    for (size_t pos = 0; pos < numSamples; pos += 512)
    {
        const int n = static_cast<int> (std::min<size_t> (512, numSamples - pos));
        block.copyFrom (0, 0, noisy.data() + pos, n);
        if (n < 512) block.clear (0, n, 512 - n);
        deNoise.process (block);
        std::copy_n (block.getReadPointer (0), n, out.data() + pos);
    }

    // 4. Measure SNR gain in silent region & voice distortion in active region
    double inNoiseSq = 0.0, outNoiseSq = 0.0;
    size_t nCnt = 0;
    for (size_t i = static_cast<size_t> (0.2 * kSampleRate); i < static_cast<size_t> (0.9 * kSampleRate); ++i)
    {
        if (i + lat >= numSamples) break;
        inNoiseSq  += static_cast<double> (noisy[i]) * noisy[i];
        outNoiseSq += static_cast<double> (out[i + lat]) * out[i + lat];
        ++nCnt;
    }

    double vSigSq = 0.0, vErrSq = 0.0;
    for (size_t i = static_cast<size_t> (1.2 * kSampleRate); i < static_cast<size_t> (2.4 * kSampleRate); ++i)
    {
        if (i + lat >= numSamples) break;
        const float d = out[i + lat] - clean[i];
        vSigSq += static_cast<double> (clean[i]) * clean[i];
        vErrSq += static_cast<double> (d) * d;
    }

    const double noiseRedDb = 10.0 * std::log10 (std::max (1.0e-12, inNoiseSq) / std::max (1.0e-12, outNoiseSq));
    const double voiceSnrDb = 10.0 * std::log10 (std::max (1.0e-12, vSigSq) / std::max (1.0e-12, vErrSq));

    std::cout << "=== DE-NOISE TEST ===\n";
    std::cout << "Profile learned : " << (deNoise.hasLearnedProfile() ? "YES" : "NO") << "\n";
    std::cout << "50 Hz hum found : " << (deNoise.hasDetectedHum() ? "YES" : "NO") << "\n";
    std::cout << "Noise reduction : " << noiseRedDb << " dB\n";
    std::cout << "Voice SNR (vs clean): " << voiceSnrDb << " dB\n";

    return (deNoise.hasLearnedProfile() && noiseRedDb > 5.0) ? 0 : 1;
}
