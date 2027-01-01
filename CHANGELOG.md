# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [0.0.28] - 2027-01-01

### Changed

- Renamed all files to conform to Qt/Objective-C/C++ guidelines

### Added

- `wav_writer` class for use in streaming audio data from `audio_engine`

## [0.0.27] - 2026-12-30

### Fixed

- Pause button not calling bound function in PlaybackControl

## [0.0.26] - 2026-12-30

### Changed

- Platform-specific build commands for compiling tests on Linux
- Split into separate macOS module for logging
- Moved `spsc_ring_buffer` to `utils` module

## [0.0.25] - 2026-12-30

### Changed

- Fixed behaviour of pressing stop while playing
- Split capture code for writes/reads into `common/` and `macos/` for testability

## [0.0.24] - 2026-12-17

### Added

- `playback` and `tests` modules to `HeaderFilterRegex` in .clang-tidy
- `explicit` constructor overload to `audio_manager`
- `nodiscard` annotiation to all boolean results
- Namespace `scribe` for all pure C++ code

### Fixed

- Buffer size allocation warnings
- Fallback logging in `audio_manager` destructor
- `clang-tidy` CI job

### Changed

- `scribe_log()` to `log()` in `scribe` namespace
- Cut file name and use path in `audio_manager::write_captured_audio()`

## [0.0.23] - 2026-12-15

### Fixed

- All `clang-tidy` warnings in user code

### Removed

- Border of `PlaybackControl` frame 

## [0.0.22] - 2026-12-12

### Changed

- General code cleanup and docstring improvement

## [0.0.21] - 2026-12-11

### Added

- `capture_context` struct to track `spsc_ring_buffer` access

### Changed

- Re-wrote I/O proc in `AudioCaptureManager` to use `spsc_ring_buffer`

## [0.0.20] - 2026-12-09

### Added

- Tests for `spsc_ring_buffer`
- `ThreadSanitizer` option and GitHub workflow

## [0.0.19] - 2026-12-07

### Added

- `spsc_ring_buffer` from tutorial code with single test

## [0.0.18] - 2026-12-06

### Added

- `capture_backend` interface with concrete `core_audio_capture_backend` 
  implementation to bridge Objective-C/C++ layer 
- Tests for new interface without hardware

## [0.0.17] - 2026-12-05

### Added

- Rewind to start/fast-forward to end controls
- Stop media control
- Shortcuts for all controls

### Changed

- New SVGs for controls

## [0.0.16] - 2026-12-05

### Removed

- Mono sampling
- Resampling

### Added

- Handling of non-interleaved audio taps

### Fixed

- Output wav files containing silence from incorrect audio tap
- Re-running audio capture prepending old audio data

## [0.0.15] - 2026-10-01

### Changed

- Replaced the native AppKit UI with a Qt Quick (QML) UI (`Main.qml`,
  `PlaybackControl`, `PlaybackSeekControl`, `AudioControl`), restoring the
  pre-0.0.4 controls and adding the recording, save, and permission flows plus
  File/Window/Help menus
- Replaced the AVFoundation `PlaybackEngine` with Qt Multimedia `MediaPlayer`,
  forced to the AVFoundation (`darwin`) backend
- Replaced SF Symbols with bundled SVG icons
- Qt 6.12 is now a build requirement, including in CI

### Added

- `RecordingController` QML type wrapping `AudioManager` with tests
- `TimeFormatter` QML singleton exposing `format_to_minutes`
- QML load test that fails on any QML warning

### Removed

- AppKit UI (`main.mm`, `AppDelegate`, `MainWindowController`,
  `PlaybackControlView`), `PlaybackEngine`, and its tests

## [0.0.14] - 2026-10-01

### Added

- `setAudioFormatCallback` on `AudioCaptureManager` to be used by `audio_manager`

### Fixed

- Wrong format in saved recordings in `capture/audiocapturemanager.mm`
- Reading past the buffer in `audio/audioengine.cpp`

## [0.0.13] - 2026-08-25

### Fixed

- Another mismatch in capture permissions

## [0.0.12] - 2026-08-22

### Fixed

- Mismatch in capture permissions causing audio capture to fail

### Added

- `audio_engine` for storing PCM audio data and saving to `.wav` file
- `.wav` file saving via dialog

## [0.0.11] - 2026-07-25

### Changed

- Moved PIMPL idom from `capture` module into `AudioManager` in `app` module

## [0.0.10] - 2026-07-24

### Changed

- Application renamed to Scribe

## [0.0.9] - 2026-07-24

### Removed

- LGPL license from project

## [0.0.8] - 2026-07-22

### Fixed

- `nil` pointer causing `SEGV` in `capture` module in CI workflow

## [0.0.7] - 2026-07-22

### Added

- `AddressSanitizer` build option to CMake setup
- `AddressSanitizer` tests to CI workflow
- `start/stopCapture` plumbing in `AudioPlaybackController`

### Fixed

- Bug with `_audioDataCallback` not being released in `AudioCaptureManager`

## [0.0.6] - 2026-07-10

### Changed

- Moved logging to `util` library and added `os_log` routing for app logs alongside
  ANSI terminal logging in debug builds.

## [0.0.5] - 2026-07-07

### Changed

- Added `startRecording`/`stopRecording` stubs with UI functionality to 
  to `PlaybackControlView`

## [0.0.4] - 2026-06-28

### Changed

- Replaced the Qt6/QML user interface with a native macOS AppKit UI written in
  Objective-C++ (`main.mm`, `AppDelegate`, `MainWindowController`,
  `PlaybackControlView`)
- Replaced Qt Multimedia `MediaPlayer` with an AVFoundation-backed
  `PlaybackEngine` (`AVAudioPlayer`) for audio file playback
- Replaced bundled SVG icons with native SF Symbols
- Rewrote `AudioManager` as a plain Objective-C++ wrapper (no `QObject`),
  marshalling the permission callback to the main queue via Grand Central Dispatch
- Dropped all Qt6 dependencies from the build; `Scribe` now links AppKit,
  AVFoundation, and UniformTypeIdentifiers directly

### Removed

- Qt6/QML UI files, bundled SVG assets, and Qt-based tests

### Added

- `format_to_minutes` time-formatting utility with Catch2 coverage (extracted
  from `PlaybackSeekControl.qml`)

## [0.0.3] - 2026-05-24

### Added

- Permission request when record button pressed in QML UI
- utils library to tests for permission status validation 

## [0.0.2] - 2026-05-23

### Added

- Project description, homepage URL and `SPDX_LICENSE` to CMakeLists.txt
- capture module setup with permissions checking
- Basic QML interface for audio playback

### Fixed

- QML include errors caused by `MACOS_BUNDLE_POST_BUILD` in app/CMakeLists.txt

### Changed

- Application/project name from "appscribe" to "Scribe"
- QML module to `ScribeUI` in scribe_lib for QML testing
- Millisecond formatting to M:SS:mmm in `PlaybackSeekControl`

## [0.0.1] - 2026-05-17

### Added

- Initial project setup
- app, audio, capture, playback, qml, and tests modules
- LGPL v3 license
