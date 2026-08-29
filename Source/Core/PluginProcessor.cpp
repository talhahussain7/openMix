#include "PluginProcessor.h"
#include "PluginEditor.h"

OpenMixAudioProcessor::OpenMixAudioProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    // Log the plugin version on startup.
    std::cerr << "openMix v" JucePlugin_VersionString << std::endl;

    // Band solo's latency changes only on a message-thread gesture (a hotkey
    // or a range edit) — never inside processBlock() — so it is reported
    // right here rather than polled every block.
    bandIsolation.onChanged = [this] { setLatencySamples (bandIsolation.getLatencySamples()); };

    // Reference loop playback (ticket): LoopRegions is message-thread-only,
    // so the audio thread never reads it directly — every region/selection
    // edit republishes the currently-selected region into these atomics,
    // which processBlock() hands to ReferencePlayer each block.
    loopRegions.onChanged = [this]
    {
        const auto region = loopRegions.get (loopRegions.getSelected());
        loopActive.store (region.isSet, std::memory_order_relaxed);
        loopStartSeconds.store (region.startSeconds, std::memory_order_relaxed);
        loopEndSeconds.store (region.endSeconds, std::memory_order_relaxed);
    };
}

juce::AudioProcessorValueTreeState::ParameterLayout OpenMixAudioProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back (std::make_unique<juce::AudioParameterBool> (
        juce::ParameterID { bypassParamID, 1 }, "Bypass", false));

    return { params.begin(), params.end() };
}

OpenMixAudioProcessor::~OpenMixAudioProcessor() = default;

void OpenMixAudioProcessor::prepareToPlay (double sampleRate, int maximumExpectedSamplesPerBlock)
{
    analysisEngine.prepare (sampleRate, getTotalNumInputChannels(), maximumExpectedSamplesPerBlock);
    referencePlayer.prepare (sampleRate, getTotalNumInputChannels(), maximumExpectedSamplesPerBlock);
    bandIsolation.prepare (sampleRate, getTotalNumInputChannels(), maximumExpectedSamplesPerBlock);

    // Zero latency at rest; band solo reports its FIR latency when a band is
    // already soloed going into this call (e.g. the host reconfiguring
    // sample rate mid-session with a band held).
    setLatencySamples (bandIsolation.getLatencySamples());

    // Bypass: dry copy pre-allocated here so capturing it in processBlock()
    // never (re)allocates; a few ms ramp is enough to kill zipper noise
    // without making BYPASS feel laggy.
    dryBuffer.setSize (getTotalNumInputChannels(), maximumExpectedSamplesPerBlock);
    bypassSmoothed.reset (sampleRate, 0.02);
    bypassSmoothed.setCurrentAndTargetValue (
        apvts.getRawParameterValue (bypassParamID)->load() > 0.5f ? 1.0f : 0.0f);
}

void OpenMixAudioProcessor::releaseResources()
{
    analysisEngine.stop();
}

bool OpenMixAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    // Stereo in / stereo out only, per spec §1.
    return layouts.getMainInputChannelSet()  == juce::AudioChannelSet::stereo()
        && layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void OpenMixAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer,
                                          juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    midiMessages.clear();

    // Input is always the mix, whatever the monitor path is doing — the A/B
    // switch decides what you hear, never what the analysers measure.
    analysisEngine.pushInput (buffer);

    // Bypass: the untouched host input, captured before anything downstream
    // touches this block, so BYPASS engaged is a true passthrough rather
    // than "the same processing with less gain."
    dryBuffer.setSize (buffer.getNumChannels(), buffer.getNumSamples(), false, false, true);
    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        dryBuffer.copyFrom (ch, 0, buffer, ch, 0, buffer.getNumSamples());

    // LUFS MATCH steers the reference toward the mix's short-term loudness;
    // the snapshot lags by a block or two behind the analysis thread, which
    // is well inside the 1/s cadence the match itself runs at.
    referencePlayer.setMixShortTermLufs (analysisEngine.getSnapshot().loudness.shortTermLufs);

    // Spec §4: read the host transport every block. Individual atomics, not
    // one struct behind a lock the audio thread can't take.
    const auto transport = omix::TransportInfo::readFrom (getPlayHead());
    transportBpm.store (transport.bpm, std::memory_order_relaxed);
    transportNumerator.store (transport.numerator, std::memory_order_relaxed);
    transportDenominator.store (transport.denominator, std::memory_order_relaxed);
    transportPpq.store (transport.ppqPosition, std::memory_order_relaxed);
    transportTimeSeconds.store (transport.timeInSeconds, std::memory_order_relaxed);
    transportIsPlaying.store (transport.isPlaying, std::memory_order_relaxed);
    transportHasPlayhead.store (transport.hasPlayhead, std::memory_order_relaxed);

    // Reference loop playback: hand the currently-selected loop region's
    // bounds to the reference player each block (published from
    // loopRegions.onChanged on the message thread; plain atomic reads here).
    referencePlayer.setLoopRegion (loopActive.load (std::memory_order_relaxed),
                                   loopStartSeconds.load (std::memory_order_relaxed),
                                   loopEndSeconds.load (std::memory_order_relaxed));

    // Monitor path: B swaps the host's audio for the reference, crossfaded,
    // and time-aligned to the host's position the moment B is selected.
    referencePlayer.process (buffer, transport);

    // LINK: the reference gets its own analyser, fed from the same render the
    // monitor path uses, so both curves describe the same instant.
    if (referencePlayer.hasReferenceBlock())
        analysisEngine.pushReference (referencePlayer.getReferenceBlock(), buffer.getNumSamples());

    // Any output channels the host handed us beyond the input count would
    // otherwise carry garbage.
    for (auto ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, buffer.getNumSamples());

    analysisEngine.pushOutput (buffer);

    // Monitor path only, applied last and strictly after the analysis engine
    // has read this same buffer (spec §5, "Monitoring") — band solo and
    // mono/mid/side/MONO SUM change what leaves the plugin, never what the
    // curves or meters measured. Band isolation runs identically whichever
    // source (mix or reference) referencePlayer.process() left in the
    // buffer, so A/B stays a fair comparison while a band is soloed.
    bandIsolation.process (buffer);
    monitorProcessor.process (buffer);

    // Bypass: click-free crossfade back to the untouched dry input, ramped
    // rather than switched, so engaging/disengaging BYPASS never zippers.
    const auto bypassTarget = apvts.getRawParameterValue (bypassParamID)->load() > 0.5f ? 1.0f : 0.0f;
    bypassSmoothed.setTargetValue (bypassTarget);

    for (int i = 0; i < buffer.getNumSamples(); ++i)
    {
        const auto dryAmount = bypassSmoothed.getNextValue();

        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            auto* out = buffer.getWritePointer (ch);
            const auto dry = dryBuffer.getSample (juce::jmin (ch, dryBuffer.getNumChannels() - 1), i);
            out[i] = out[i] * (1.0f - dryAmount) + dry * dryAmount;
        }
    }
}

omix::TransportInfo OpenMixAudioProcessor::getTransportInfo() const noexcept
{
    omix::TransportInfo info;
    info.bpm = transportBpm.load (std::memory_order_relaxed);
    info.numerator = transportNumerator.load (std::memory_order_relaxed);
    info.denominator = transportDenominator.load (std::memory_order_relaxed);
    info.ppqPosition = transportPpq.load (std::memory_order_relaxed);
    info.timeInSeconds = transportTimeSeconds.load (std::memory_order_relaxed);
    info.isPlaying = transportIsPlaying.load (std::memory_order_relaxed);
    info.hasPlayhead = transportHasPlayhead.load (std::memory_order_relaxed);
    return info;
}

void OpenMixAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary (*xml, destData);
}

void OpenMixAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (apvts.state.getType()))
            apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessorEditor* OpenMixAudioProcessor::createEditor()
{
    return new OpenMixAudioProcessorEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new OpenMixAudioProcessor();
}
