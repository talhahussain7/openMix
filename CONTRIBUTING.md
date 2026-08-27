# Contributing to openMix

## Building openMix with CMake

This project builds using [CMake](https://cmake.org/). Here are the steps:

### Prerequisites
- CMake 3.22 or later
- A JUCE checkout (not a submodule) at `../JUCE` relative to this repo root
- Compiler toolchain supporting GCC, Clang, or MSVC with standard library support for C++17+ and the required libraries

### Build Steps

```bash
mkdir build && cd build
cmake ..
cmake --build . -j$(nproc)  # adjust -j flag as needed for your system
```

This will produce binaries in `bin/` or at your configured output directory. The main plugin target is openMix, plus console apps: galleryShot, editorShot (for offscreen rendering), and the various test executables.

### Cross-platform Build Tips
- **macOS**: Requires macOS 12+ for Apple Silicon + Intel universal binaries. See CMakeLists.txt for platform-specific settings if building on macOS.
- **Linux/Windows**: Standard toolchain detection applies; no additional configuration needed beyond JUCE setup.

## Running the Test Executables in Tools/

The project includes several test executables located in `Tools/` that correspond to targets defined by CMake:

### List of Available Tests and How to Run Them

1. **galleryShot** - Renders design system gallery to PNG
   ```bash
   bin/galleyShot  # or adjust path based on your build config
   ```

2. **editorShot** - Renders editor chassis for visual inspection
   
3. **spectrumTest** - SpectrumEngine compliance checks (spec §8)

4. **loudnessTest** - EBU Tech 3341 loudness compliance tests

5. **stereoTest** - StereoEngine correlation and rotation validation

6. **alignmentTest** - Cross-correlation alignment for time-shift detection

7. **waveformTest** - Waveform trigger, fallback, transient handling checks

8. **fullTrackWaveformTest** - Full-track waveform analysis with loop regions

9. **referenceTest** - A/B crossfade and gain matching validation

10. **transportSyncTest** - TransportInfo bar/seconds maths verification

11. **guideStoreTest** - Guide store JSON round-trip integrity tests

12. **monitorTest** - Monitor section mono sum/mid-side/passthrough checks

13. **bandIsolationTest** - Band isolation latency and bandwidth validation

### Running Tests with CMake's Built-in Test Framework

After building, you can run all registered tests:

```bash
cmake --build . # rebuild if needed to add targets
ctest          # runs all tests in Tools/ via CMake testing framework
```

Alternatively, after the build is complete, test executables are available at their binary location and can be invoked directly:

```bash
bin/spectrumTest && bin/loudnessTest && ...
# or run one by one as needed
```

### Running Individual Tests Directly

Each test executable lives in a `bin/` (or configured output) directory. To find where they live, check the build tree structure after compiling:

- After building to standard CMake location (`build/bin` typically), use `ctest -V --output-on-failure` for verbose failure reporting
- Or manually execute from their binary path in your project's output folder

## Reporting Issues and Improvements

When submitting patches or bug reports, reference the relevant code section (e.g., DSP engine components per specification sections). Test executables correspond to specific engines and should be run with appropriate test inputs as specified by each target.
