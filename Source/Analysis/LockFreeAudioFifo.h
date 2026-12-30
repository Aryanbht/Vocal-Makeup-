#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <vector>

namespace analysis
{
    /**
        Lock-free Single-Producer Single-Consumer (SPSC) ring buffer for passing
        mono-summed audio samples from the real-time audio thread to analysis/UI.

        Producer (audio thread): calls push() — zero allocations, zero locks.
        Consumer (UI/analysis thread): calls pop() — safe on another thread.
    */
    class LockFreeAudioFifo final
    {
    public:
        explicit LockFreeAudioFifo (int capacity = 16384)
            : fifo (capacity),
              buffer (static_cast<size_t> (capacity), 0.0f)
        {
        }

        void reset() noexcept
        {
            fifo.reset();
        }

        int getNumReady() const noexcept
        {
            return fifo.getNumReady();
        }

        /** Called on the audio thread. Silently drops samples if buffer is full. */
        void pushMonoSum (const juce::AudioBuffer<float>& source) noexcept
        {
            const int numSamples  = source.getNumSamples();
            const int numChannels = source.getNumChannels();
            if (numSamples <= 0 || numChannels <= 0)
                return;

            int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
            fifo.prepareToWrite (numSamples, start1, size1, start2, size2);

            const float invCh = 1.0f / static_cast<float> (numChannels);

            int readIdx = 0;
            for (int i = 0; i < size1; ++i, ++readIdx)
            {
                float sum = 0.0f;
                for (int ch = 0; ch < numChannels; ++ch)
                    sum += source.getSample (ch, readIdx);
                buffer[static_cast<size_t> (start1 + i)] = sum * invCh;
            }

            for (int i = 0; i < size2; ++i, ++readIdx)
            {
                float sum = 0.0f;
                for (int ch = 0; ch < numChannels; ++ch)
                    sum += source.getSample (ch, readIdx);
                buffer[static_cast<size_t> (start2 + i)] = sum * invCh;
            }

            fifo.finishedWrite (size1 + size2);
        }

        /** Called on the UI or analysis thread. Returns actual sample count copied. */
        int pop (float* dest, int numToRead) noexcept
        {
            if (dest == nullptr || numToRead <= 0)
                return 0;

            int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
            fifo.prepareToRead (numToRead, start1, size1, start2, size2);

            for (int i = 0; i < size1; ++i)
                dest[i] = buffer[static_cast<size_t> (start1 + i)];

            for (int i = 0; i < size2; ++i)
                dest[size1 + i] = buffer[static_cast<size_t> (start2 + i)];

            fifo.finishedRead (size1 + size2);
            return size1 + size2;
        }

    private:
        juce::AbstractFifo fifo;
        std::vector<float> buffer;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LockFreeAudioFifo)
    };
}
