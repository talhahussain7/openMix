cmake_minimum_required(VERSION 3.22)

project(openMix VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Universal binary: Apple Silicon + Intel. macOS 12+ per spec §1.
if(APPLE)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "" FORCE)
endif()

# JUCE lives beside this project as a plain checkout, not a submodule (yet).
# Swapping this for a submodule or FetchContent later needs no source changes.
add_subdirectory(../JUCE ${CMAKE_CURRENT_BINARY_DIR}/JUCE)

juce_add_plugin(openMix
    COMPANY_NAME                openMix
    BUNDLE_ID                   com.openmix.openMix
    PLUGIN_MANUFACTURER_CODE    OMIX
    PLUGIN_CODE                 OMix
    PRODUCT_NAME                "openMix"
    DESCRIPTION                 "Mix analysis suite"

    FORMATS                     AU VST3 Standalone

    IS_SYNTH                    FALSE
    NEEDS_MIDI_INPUT            FALSE
    NEEDS_MIDI_OUTPUT           FALSE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE   # hotkeys 1-8 drive band solo, spec §5

    # Analysis only - never alters the signal outside the monitor path.
    AU_MAIN_TYPE                kAudioUnitType_Effect
    VST3_CATEGORIES             Analyzer
    AU_SANDBOX_SAFE             TRUE

    COPY_PLUGIN_AFTER_BUILD     TRUE)

# Typefaces and icons embedded in the binary - the plugin must never depend on
# a font or an asset being installed on the user's system. The four families
# are SIL OFL 1.1 and the icons are Lucide (ISC); the licence texts are
# embedded alongside them so the attribution ships too.
#
# Icon filenames are camelCase rather than Lucide's own kebab-case: the stems
# are what Source/UI/Theme/IconPaths.cpp looks them up by, and a hyphen would
# not survive into a name it can match.
juce_add_binary_data(openMixData
    SOURCES
        Resources/Fonts/ChakraPetchSemiBold.ttf
        Resources/Fonts/InterTight.ttf
        Resources/Fonts/Inter.ttf
        Resources/Fonts/JetBrainsMono.ttf
        Resources/Fonts/OFL-ChakraPetch.txt
        Resources/Fonts/OFL-InterTight.txt
        Resources/Fonts/OFL-Inter.txt
        Resources/Fonts/OFL-JetBrainsMono.txt
        Resources/Icons/LICENSE-lucide.txt
        Resources/Icons/power.svg
        Resources/Icons/snowflake.svg
        Resources/Icons/maximize.svg
        Resources/Icons/minimize.svg
        Resources/Icons/chevronDown.svg
        Resources/Icons/chevronUp.svg
        Resources/Icons/chevronLeft.svg
        Resources/Icons/chevronRight.svg
        Resources/Icons/link.svg
        Resources/Icons/repeat.svg
        Resources/Icons/play.svg
        Resources/Icons/pause.svg
        Resources/Icons/camera.svg
        Resources/Icons/sigma.svg
        Resources/Icons/save.svg
        Resources/Icons/undo.svg
        Resources/Icons/redo.svg
        Resources/Icons/rotateCcw.svg
        Resources/Icons/rotateCw.svg)

# Static lib linked into a shared plugin bundle - needs PIC.
set_target_properties(openMixData PROPERTIES POSITION_INDEPENDENT_CODE TRUE)

target_sources(openMix PRIVATE
    Source/Core/PluginProcessor.cpp
    Source/Core/PluginEditor.cpp
    Source/UI/Theme/Theme.cpp
    Source/UI/Theme/Fonts.cpp
    Source/UI/Theme/Materials.cpp
    Source/UI/Theme/IconPaths.cpp
    Source/UI/Theme/OpenMixLookAndFeel.cpp
    Source/UI/Views/Gallery/GalleryView.cpp
    Source/UI/Views/Spectrum/SpectrumView.cpp
    Source/UI/Views/Stereo/StereoView.cpp
    Source/UI/Views/Waveform/WaveformView.cpp
    Source/UI/Views/Waveform/FullTrackWaveformView.cpp
    Source/UI/Views/Controls/ABSwitch.cpp
    Source/UI/Views/Controls/MonitorSection.cpp
    Source/UI/Views/Bands/BandSoloView.cpp
    Source/Platform/Apple/ReducedMotion.mm)

# Every include site uses a bare filename (#include "X.h"), not a path from
# Source/ - so every leaf folder that holds headers needs to be on the
# include path.
target_include_directories(openMix PRIVATE
    Source/Core
    Source/DSP/Analysis
    Source/DSP/Analysis/Loudness
    Source/DSP/Analysis/Spectrum
    Source/DSP/Analysis/Alignment
    Source/DSP/Analysis/Stereo
    Source/DSP/Analysis/Waveform
    Source/DSP/Common
    Source/DSP/Monitor
    Source/DSP/Playback
    Source/DSP/Processing
    Source/Model
    Source/Platform/Apple
    Source/UI/Theme
    Source/UI/Views/Bands
    Source/UI/Views/Controls
    Source/UI/Views/Gallery
    Source/UI/Views/Spectrum
    Source/UI/Views/Stereo
    Source/UI/Views/Waveform)

target_compile_definitions(openMix PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_link_libraries(openMix
    PRIVATE
        openMixData
        juce::juce_audio_utils
        juce::juce_audio_formats
        juce::juce_dsp
        juce::juce_opengl
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# ==============================================================================
# galleryShot - renders the design system gallery to a PNG offscreen.
#
# The plugin window is 1680x1060, which is larger than a laptop display in
# logical points, so a live screenshot would be clipped. This target renders at
# full size with no window and is deterministic, which is what makes comparing
# against docs/openMix Plugin.dc.html worth doing.
#
# The design system sources are compiled into this target directly rather than
# shared as a static library: JUCE modules carry per-target configuration
# (JUCE_STANDALONE_APPLICATION among them) that does not survive being linked
# through an intermediate lib.
juce_add_console_app(galleryShot PRODUCT_NAME "galleryShot")

target_sources(galleryShot PRIVATE
    Tools/GalleryShot.cpp
    Source/UI/Theme/Theme.cpp
    Source/UI/Theme/Fonts.cpp
    Source/UI/Theme/Materials.cpp
    Source/UI/Theme/IconPaths.cpp
    Source/UI/Views/Gallery/GalleryView.cpp)

target_include_directories(galleryShot PRIVATE
    Source/UI/Theme
    Source/UI/Views/Gallery)

target_compile_definitions(galleryShot PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_link_libraries(galleryShot
    PRIVATE
        openMixData
        juce::juce_gui_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# ==============================================================================
# editorShot - renders the real editor chassis to a PNG offscreen.
#
# galleryShot above renders the design-system catalogue; this renders the
# actual plugin UI, which is what catches a panel whose contents overflow it or
# a label that collides with the control beside it. Same reasoning as
# galleryShot for why it is offscreen rather than a screenshot: the window is
# large, screen capture needs permissions a build machine has not got, and only
# an offscreen render is deterministic.
#
# The plugin sources are compiled into this target directly rather than shared
# as a static library, for the same JUCE per-target-configuration reason
# galleryShot does it.
juce_add_console_app(editorShot PRODUCT_NAME "editorShot")

target_sources(editorShot PRIVATE
    Tools/EditorShot.cpp
    Source/Core/PluginProcessor.cpp
    Source/Core/PluginEditor.cpp
    Source/UI/Theme/Theme.cpp
    Source/UI/Theme/Fonts.cpp
    Source/UI/Theme/Materials.cpp
    Source/UI/Theme/IconPaths.cpp
    Source/UI/Theme/OpenMixLookAndFeel.cpp
    Source/UI/Views/Gallery/GalleryView.cpp
    Source/UI/Views/Spectrum/SpectrumView.cpp
    Source/UI/Views/Stereo/StereoView.cpp
    Source/UI/Views/Waveform/WaveformView.cpp
    Source/UI/Views/Waveform/FullTrackWaveformView.cpp
    Source/UI/Views/Controls/ABSwitch.cpp
    Source/UI/Views/Controls/MonitorSection.cpp
    Source/UI/Views/Bands/BandSoloView.cpp
    Source/Platform/Apple/ReducedMotion.mm)

target_include_directories(editorShot PRIVATE
    Source/Core
    Source/DSP/Analysis
    Source/DSP/Analysis/Loudness
    Source/DSP/Analysis/Spectrum
    Source/DSP/Analysis/Alignment
    Source/DSP/Analysis/Stereo
    Source/DSP/Analysis/Waveform
    Source/DSP/Common
    Source/DSP/Monitor
    Source/DSP/Playback
    Source/DSP/Processing
    Source/Model
    Source/Platform/Apple
    Source/UI/Theme
    Source/UI/Views/Bands
    Source/UI/Views/Controls
    Source/UI/Views/Gallery
    Source/UI/Views/Spectrum
    Source/UI/Views/Stereo
    Source/UI/Views/Waveform)

target_compile_definitions(editorShot PUBLIC
    # This is a console app, so juce_add_plugin's generated JucePluginDefines.h
    # is not on the include path - the two macros the processor and editor
    # actually name are supplied directly instead.
    JucePlugin_Name="openMix"
    JucePlugin_VersionString="${PROJECT_VERSION}"
    JUCE_MODAL_LOOPS_PERMITTED=1   # the shot pumps the loop itself before capturing
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_link_libraries(editorShot
    PRIVATE
        openMixData
        juce::juce_audio_utils
        juce::juce_audio_formats
        juce::juce_dsp
        juce::juce_opengl
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# ==============================================================================
# spectrumTest - SpectrumEngine checks (spec §8): known sines land in the right
# display point at the right level, and the slope maths matches the spec.
# Header-only engine, so the target is one file. Exit code is the result.
juce_add_console_app(spectrumTest PRODUCT_NAME "spectrumTest")

target_sources(spectrumTest PRIVATE Tools/SpectrumTest.cpp)

target_compile_definitions(spectrumTest PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_link_libraries(spectrumTest
    PRIVATE
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# ==============================================================================
# loudnessTest - EBU Tech 3341 compliance for LoudnessEngine, on generated
# signals rather than the seq-3341-* WAV set. See Tools/LoudnessTest.cpp.
juce_add_console_app(loudnessTest PRODUCT_NAME "loudnessTest")

target_sources(loudnessTest PRIVATE Tools/LoudnessTest.cpp)

target_compile_definitions(loudnessTest PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_link_libraries(loudnessTest
    PRIVATE
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# ==============================================================================
# stereoTest - StereoEngine checks (spec §8): correlation limits, the
# band-limited bass path, and the rotation the goniometer draws with.
juce_add_console_app(stereoTest PRODUCT_NAME "stereoTest")

target_sources(stereoTest PRIVATE Tools/StereoTest.cpp)

target_compile_definitions(stereoTest PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_link_libraries(stereoTest
    PRIVATE
        juce::juce_audio_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# ==============================================================================
# alignmentTest - AlignmentEngine checks (ticket "LINK: cross-correlation
# alignment"): a known time-shifted correlated copy recovers the shift within
# tolerance; uncorrelated/different-song material reports low confidence.
juce_add_console_app(alignmentTest PRODUCT_NAME "alignmentTest")

target_sources(alignmentTest PRIVATE Tools/AlignmentTest.cpp)

target_compile_definitions(alignmentTest PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_link_libraries(alignmentTest
    PRIVATE
        juce::juce_audio_basics
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# ==============================================================================
# waveformTest - WaveformEngine checks (spec §8): trigger alignment, the
# free-running fallback, and transient survival through the min/max reduction.
juce_add_console_app(waveformTest PRODUCT_NAME "waveformTest")

target_sources(waveformTest PRIVATE Tools/WaveformTest.cpp)

target_compile_definitions(waveformTest PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_link_libraries(waveformTest
    PRIVATE
        juce::juce_audio_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

# ==============================================================================
# themeTest - Palette checks: the primary accent color is warm/amber yellow
# #FFB300 rather than the original orange, across the palette tokens and
# the material gradient stops derived from them. See Tools/ThemeTest.cpp.
juce_add_console_app(themeTest PRODUCT_NAME "themeTest")

target_sources(themeTest PRIVATE
    Tools/ThemeTest.cpp
    Source/UI/Theme/Theme.cpp)

target_include_directories(themeTest PRIVATE
    Source/UI/Theme)

target_compile_definitions(themeTest PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_link_libraries(themeTest
    PRIVATE
        juce::juce_gui_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

enable_testing()
add_test(NAME spectrum COMMAND spectrumTest)
add_test(NAME loudness COMMAND loudnessTest)
add_test(NAME stereo COMMAND stereoTest)
add_test(NAME alignment COMMAND alignmentTest)
add_test(NAME waveform COMMAND waveformTest)
add_test(NAME theme COMMAND themeTest)

# ==============================================================================
# fullTrackWaveformTest - FullTrackWaveform checks (ticket "Full-track
# waveform and loop regions"): the peak pyramid's reduceTo() finds transients
# regardless of the level it picks, and the crest/DR figures land where a
# known synthetic signal says they should.
juce_add_console_app(fullTrackWaveformTest PRODUCT_NAME "fullTrackWaveformTest")

target_sources(fullTrackWaveformTest PRIVATE Tools/FullTrackWaveformTest.cpp)

target_compile_definitions(fullTrackWaveformTest PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_link_libraries(fullTrackWaveformTest
    PRIVATE
        juce::juce_audio_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

add_test(NAME fullTrackWaveform COMMAND fullTrackWaveformTest)

# ==============================================================================
# referenceTest - ReferencePlayer checks (spec §8): the A/B crossfade reaches
# both ends without a click, and gain matching lands under the peak ceiling.
juce_add_console_app(referenceTest PRODUCT_NAME "referenceTest")

target_sources(referenceTest PRIVATE Tools/ReferenceTest.cpp)

target_include_directories(referenceTest PRIVATE
    Source/DSP/Analysis/Waveform
    Source/DSP/Analysis/Loudness
    Source/DSP/Common)

target_compile_definitions(referenceTest PUBLIC
    JUCE_MODAL_LOOPS_PERMITTED=1   # the test pumps the loop itself while the load thread works
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_link_libraries(referenceTest
    PRIVATE
        juce::juce_audio_formats
        juce::juce_events
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

add_test(NAME reference COMMAND referenceTest)

# ==============================================================================
# transportSyncTest - TransportInfo checks (spec §8): bar<->seconds maths
# across tempo changes, the no-playhead fallback, and the sample-position
# maths the time-aligned A/B seek depends on at two different session rates.
juce_add_console_app(transportSyncTest PRODUCT_NAME "transportSyncTest")

target_sources(transportSyncTest PRIVATE Tools/TransportSyncTest.cpp)

target_compile_definitions(transportSyncTest PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_link_libraries(transportSyncTest
    PRIVATE
        juce::juce_audio_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

add_test(NAME transportSync COMMAND transportSyncTest)

# ==============================================================================
# guideStoreTest - GuideStore checks (ticket "Placement guides"): a custom
# guide set round-trips through its JSON app-data file unchanged.
juce_add_console_app(guideStoreTest PRODUCT_NAME "guideStoreTest")

target_sources(guideStoreTest PRIVATE Tools/GuideStoreTest.cpp)

target_compile_definitions(guideStoreTest PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_link_libraries(guideStoreTest
    PRIVATE
        juce::juce_gui_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

add_test(NAME guideStore COMMAND guideStoreTest)

# ==============================================================================
# monitorTest - MonitorProcessor checks (ticket "Monitor section"): mono sum is
# exactly (L+R)/2, mid/side isolation is correct, and stereo mode is a
# passthrough. Header-only engine, so the target is one file.
juce_add_console_app(monitorTest PRODUCT_NAME "monitorTest")

target_sources(monitorTest PRIVATE Tools/MonitorTest.cpp)

target_compile_definitions(monitorTest PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_link_libraries(monitorTest
    PRIVATE
        juce::juce_audio_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

add_test(NAME monitor COMMAND monitorTest)

# ==============================================================================
# bandIsolationTest - BandIsolation checks (ticket "Band isolation"): reported
# latency matches the FIR's actual group delay in both linear- and
# minimum-phase mode, and the eight bands sum back to unity. Header-only
# engine, so the target is one file.
juce_add_console_app(bandIsolationTest PRODUCT_NAME "bandIsolationTest")

target_sources(bandIsolationTest PRIVATE Tools/BandIsolationTest.cpp)

target_include_directories(bandIsolationTest PRIVATE
    Source/DSP/Processing)

target_compile_definitions(bandIsolationTest PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_STANDALONE_APPLICATION=1
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_link_libraries(bandIsolationTest
    PRIVATE
        juce::juce_audio_basics
        juce::juce_dsp
        juce::juce_gui_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

add_test(NAME bandIsolation COMMAND bandIsolationTest)
