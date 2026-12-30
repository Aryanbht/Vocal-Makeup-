#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <atomic>

namespace ui
{
    /**
        Fruity Limiter-style compression visualizer:
        - Left (~70%): scrolling time-domain Input peak, Output peak, Threshold line,
          and downward-hanging Gain Reduction (GR) curve.
        - Right (~30%): live Soft-Knee Transfer Curve (Input dB -> Output dB)
          with a live operating-point dot riding the knee.

        All state updates are lock-free and run on the message thread at 30 Hz.
    */
    class CompGraphComponent final : public juce::Component,
                                     private juce::Timer
    {
    public:
        static constexpr int kHistorySize = 180; // ~6 seconds at 30 Hz

        CompGraphComponent (std::atomic<float>& inPeakDbAtom,
                            std::atomic<float>& grDbAtom);
        ~CompGraphComponent() override;

        void setCompState (float thresholdDb, float ratio, bool bypassed) noexcept;
        void paint (juce::Graphics& g) override;

    private:
        void timerCallback() override;
        float computeOutputDb (float inputDb) const noexcept;

        std::atomic<float>& inPeakDbAtom;
        std::atomic<float>& grDbAtom;

        std::array<float, kHistorySize> inHistoryDb  {};
        std::array<float, kHistorySize> outHistoryDb {};
        std::array<float, kHistorySize> grHistoryDb  {};
        int writeIndex = 0;

        float currentInDb   = -48.0f;
        float currentGrDb   = 0.0f;
        float thresholdDb   = -18.0f;
        float ratio         = 3.0f;
        bool  bypassed      = false;

        static constexpr float kMinDb      = -48.0f;
        static constexpr float kMaxDb      = 0.0f;
        static constexpr float kSoftKneeDb = 6.0f;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CompGraphComponent)
    };
}
