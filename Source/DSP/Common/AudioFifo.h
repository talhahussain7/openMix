#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

namespace omix
{

/**
    Lock-free ring buffer carrying raw samples from the audio thread to the
    background analysis thread (design: analysis pipeline). Capacity is fixed
    at prepare() time; push() and pop() never allocate, lock or block.

    push() drops samples that don't fit rather than blocking — the audio
    thread must never wait on the analysis thread falling behind.
*/
class AudioFifo
{
public:
    void prepare (int numChannels, int capacitySamples)
    {
        buffer.setSize (numChannels, capacitySamples);
        abstractFifo.setTotalSize (capacitySamples);
    }

    /** Audio thread. Silently drops samples beyond available capacity.

        @param numSamplesIn  how much of `source` to take; -1 means all of it.
                             Scratch buffers are sized for the largest block the
                             host promised, not the block actually in hand, so a
                             caller has to be able to say how much is real. */
    void push (const juce::AudioBuffer<float>& source, int numSamplesIn = -1)
    {
        const auto numChannels = juce::jmin (source.getNumChannels(), buffer.getNumChannels());
        const auto available   = numSamplesIn < 0 ? source.getNumSamples()
                                                  : juce::jmin (numSamplesIn, source.getNumSamples());
        const auto numSamples  = juce::jmin (available, abstractFifo.getFreeSpace());
        if (numSamples <= 0)
            return;

        int start1, size1, start2, size2;
        abstractFifo.prepareToWrite (numSamples, start1, size1, start2, size2);

        for (int ch = 0; ch < numChannels; ++ch)
        {
            if (size1 > 0) buffer.copyFrom (ch, start1, source, ch, 0, size1);
            if (size2 > 0) buffer.copyFrom (ch, start2, source, ch, size1, size2);
        }

        abstractFifo.finishedWrite (size1 + size2);
    }

    // Analysis thread. Returns the number of samples popped into dest.
    int pop (juce::AudioBuffer<float>& dest, int maxSamples)
    {
        const auto numSamples = juce::jmin (maxSamples, abstractFifo.getNumReady());
        if (numSamples <= 0)
            return 0;

        int start1, size1, start2, size2;
        abstractFifo.prepareToRead (numSamples, start1, size1, start2, size2);

        const auto numChannels = juce::jmin (dest.getNumChannels(), buffer.getNumChannels());
        for (int ch = 0; ch < numChannels; ++ch)
        {
            if (size1 > 0) dest.copyFrom (ch, 0,     buffer, ch, start1, size1);
            if (size2 > 0) dest.copyFrom (ch, size1, buffer, ch, start2, size2);
        }

        abstractFifo.finishedRead (size1 + size2);
        return numSamples;
    }

private:
    juce::AbstractFifo abstractFifo { 1 };
    juce::AudioBuffer<float> buffer;
};

} // namespace omix
