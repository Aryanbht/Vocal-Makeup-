#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include "../Analysis/LockFreeAudioFifo.h"

namespace ui
{
    /**
        Live dual-curve FFT spectrum analyzer (Before vs After).
        Runs all FFT work on the message thread using lock-free SPSC FIFOs.
    */
    class SpectrumAnalyzerComponent final : public juce::Component,
                                            private juce::Timer
    {
    public:
        static constexpr int kFftOrder = 11;                   // 2048-point FFT
        static constexpr int kFftSize  = 1 << kFftOrder;
        static constexpr int kNumBins  = kFftSize / 2;
        static constexpr int kResBands = 64;

        SpectrumAnalyzerComponent (analysis::LockFreeAudioFifo& preFifo,
                                   analysis::LockFreeAudioFifo& postFifo);
        ~SpectrumAnalyzerComponent() override;

        void setSampleRate (double newSampleRate) noexcept;
        void setHighPassOverlay (bool active, float cutoffHz, bool is24dB) noexcept;
        void setDynamicEqOverlay (bool active,
                                  float mudFreqHz, float mudCutDb,
                                  float boxFreqHz, float boxCutDb) noexcept;
        void setResonanceOverlay (bool active,
                                  const std::array<float, kResBands>& curveDb) noexcept;

        void paint (juce::Graphics& g) override;

    private:
        struct StreamState
        {
            std::array<float, kFftSize>     rolling {};
            std::array<float, kFftSize * 2> fftData {};
            std::array<float, kNumBins>     smoothedDb {};
            std::array<float, kFftSize>     pullScratch {};
            bool newDataReady = false;
        };

        void timerCallback() override;
        void drainAndProcess (analysis::LockFreeAudioFifo& fifo, StreamState& state);
        void computeSpectrum (StreamState& state);

        float freqToX (float freqHz, juce::Rectangle<float> plotArea) const noexcept;
        float dbToY (float db, juce::Rectangle<float> plotArea) const noexcept;
        juce::Path buildCurvePath (const std::array<float, kNumBins>& binsDb,
                                   juce::Rectangle<float> plotArea,
                                   bool closeForFill) const;

        analysis::LockFreeAudioFifo& preFifo;
        analysis::LockFreeAudioFifo& postFifo;

        juce::dsp::FFT forwardFFT { kFftOrder };
        juce::dsp::WindowingFunction<float> window { kFftSize, juce::dsp::WindowingFunction<float>::hann };

        StreamState preState;
        StreamState postState;

        double sampleRate = 44100.0;
        bool   hpActive   = false;
        float  hpCutoffHz = 80.0f;
        bool   hpIs24dB   = false;

        bool   dynEqActive = false;
        float  mudFreqHz   = 275.0f;
        float  mudCutDb    = 0.0f;
        float  boxFreqHz   = 460.0f;
        float  boxCutDb    = 0.0f;

        bool   resActive = false;
        std::array<float, kResBands> resCurveDb {};

        static constexpr float kMinFreqHz = 20.0f;
        static constexpr float kMaxFreqHz = 20000.0f;
        static constexpr float kMinDb     = -72.0f;
        static constexpr float kMaxDb     = 0.0f;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectrumAnalyzerComponent)
    };
}
