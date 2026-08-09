#pragma once

#include "AnalysisEngine.h"
#include "BandIsolation.h"
#include "GuideStore.h"
#include "LoopRegions.h"
#include "MonitorProcessor.h"
#include "ReferencePlayer.h"
#include "TransportSync.h"

#include <juce_audio_processors/juce_audio_processors.h>

/**
    openMix measures; it does not fix.

    The signal path is a pass-through. Later tickets add a monitor path (mono sum,
    band solo, A/B source switch) which diverges from the analysis path, but the
    plugin never applies corrective processing to the audio leaving the host.
*/
class OpenMixAudioProcessor final : public juce::AudioProcessor
{
public:
    OpenMixAudioProcessor();
    ~OpenMixAudioProcessor() override;

    void prepareToPlay (double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                          { return true; }

    const juce::String getName() const override              { return JucePlugin_Name; }

    bool acceptsMidi() const override                        { return false; }
    bool producesMidi() const override                       { return false; }
    bool isMidiEffect() const override                       { return false; }
    double getTailLengthSeconds() const override             { return 0.0; }

    int getNumPrograms() override                            { return 1; }
    int getCurrentProgram() override                         { return 0; }
    void setCurrentProgram (int) override                    {}
    const juce::String getProgramName (int) override         { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    omix::AnalysisEngine& getAnalysisEngine() noexcept { return analysisEngine; }
    omix::ReferencePlayer& getReferencePlayer() noexcept { return referencePlayer; }

    //== Monitor section (ticket "Monitor section") =============================
    // Mode and MONO SUM are set from the UI (message thread) and read back on
    // the audio thread via atomics inside MonitorProcessor itself; nothing
    // here needs its own lock.
    omix::MonitorProcessor& getMonitorProcessor() noexcept { return monitorProcessor; }

    //== Band isolation (ticket "Band isolation") ================================
    // The model (soloed band, ranges) lives on the message thread and shares
    // the processor's UndoManager, the same shape as LoopRegions; the audio
    // thread only reads coefficients it already published. Solo/range
    // changes call setLatencySamples() here (message thread), never from
    // inside processBlock().
    omix::BandIsolation& getBandIsolation() noexcept { return bandIsolation; }

    //== Loop regions (ticket "Full-track waveform and loop regions") ==========
    // Message thread only - editing a loop handle is a UI gesture. The
    // AudioProcessorValueTreeState the persistence ticket adds will take this
    // same UndoManager rather than owning a second one.
    juce::UndoManager& getUndoManager() noexcept { return undoManager; }
    omix::LoopRegions& getLoopRegions() noexcept { return loopRegions; }

    //== Target curve store (spec §3, "Capture curve") =========================
    // Message thread only. Holds a single in-memory captured curve, which is
    // all "Capture curve" needs: outliving the editor. A JSON-backed store of
    // named targets in app-data is separate scope (see docs/features.md,
    // "Placement guides" - custom guide sets).
    omix::TargetCurve& getTargetCurve() noexcept { return targetCurve; }

    //== Placement guides (ticket "Placement guides") ===========================
    // Message thread only - genre/element selection and zone drags are UI
    // gestures; the store's own JSON persistence keeps custom sets across
    // sessions.
    omix::GuideStore& getGuideStore() noexcept { return guideStore; }

    //== Transport sync (spec §4, "Transport sync and bar-aligned loops") =====
    // Written from atomics each processBlock() on the audio thread, read from
    // the message thread (UI timer, LoopRegions bar<->seconds resolution).
    // Individual atomics rather than one struct so the audio thread never
    // takes a lock a wider atomic might need.
    omix::TransportInfo getTransportInfo() const noexcept;

    //== Bypass (ticket) =========================================================
    static constexpr const char* bypassParamID = "bypass";
    juce::AudioProcessorValueTreeState& getAPVTS() noexcept { return apvts; }

private:
    omix::AnalysisEngine analysisEngine;
    omix::ReferencePlayer referencePlayer;
    omix::MonitorProcessor monitorProcessor;
    omix::TargetCurve targetCurve;
    omix::GuideStore guideStore;

    juce::UndoManager undoManager;
    omix::LoopRegions loopRegions { undoManager };
    omix::BandIsolation bandIsolation { undoManager };

    // Bypass (ticket): the one host-automatable APVTS parameter the plugin
    // has today. Persisted automatically via getStateInformation()'s
    // apvts.state; processBlock() ramps a dry/wet crossfade off its raw
    // value rather than switching hard, to stay click-free.
    juce::AudioProcessorValueTreeState apvts { *this, &undoManager, "PARAMETERS", createParameterLayout() };

    std::atomic<double> transportBpm { 120.0 };
    std::atomic<int> transportNumerator { 4 };
    std::atomic<int> transportDenominator { 4 };
    std::atomic<double> transportPpq { 0.0 };
    std::atomic<double> transportTimeSeconds { 0.0 };
    std::atomic<bool> transportIsPlaying { false };
    std::atomic<bool> transportHasPlayhead { false };

    // Reference loop playback (ticket): published from loopRegions.onChanged
    // on the message thread, read into ReferencePlayer::setLoopRegion() every
    // block on the audio thread — LoopRegions itself stays message-thread-only.
    std::atomic<bool> loopActive { false };
    std::atomic<double> loopStartSeconds { 0.0 };
    std::atomic<double> loopEndSeconds { 0.0 };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    // Bypass crossfade: dryBuffer is the untouched host input, captured
    // before any processing touches the block; bypassSmoothed ramps between
    // processed and dry output over a few ms so flipping BYPASS never clicks.
    juce::AudioBuffer<float> dryBuffer;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> bypassSmoothed;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OpenMixAudioProcessor)
};
