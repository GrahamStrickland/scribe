/// audiomanager.h
/// UI-facing wrapper around the platform audio backend.

#ifndef AUDIO_MANAGER_H
#define AUDIO_MANAGER_H

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

#include "capture_backend.h"
#include "permission_status.h"

namespace scribe {
class audio_engine;

/// Thin C++ wrapper around the Objective-C capture backend.
///
/// Exposes a pure C++ interface so it can be consumed both from plain C++
/// translation units (e.g. the test suite) and from the QML UI, without
/// leaking Objective-C or Core Audio types into its callers. Internally,
/// it forwards to `capture`'s `AudioCaptureManager`. It is the
/// aggregation point for the `capture`, `audio`, and `playback` modules as
/// those are migrated in.
class audio_manager {
public:
  /// Constructs a new `audio_manager`, initializing the capture backend.
  audio_manager();

  /// Constructs a new `audio_manager`, passing in a pre-existing capture
  /// backend.
  explicit audio_manager(std::unique_ptr<capture_backend> backend);

  // The wrapper owns a single backend instance and copying would double-own
  // it
  audio_manager(const audio_manager &) = delete;
  audio_manager &operator=(const audio_manager &) = delete;

  /// Retrieves the current audio-capture permission state.
  ///
  /// @return The current `permission_status`.
  permission_status permission();

  /// Requests audio-capture permission asynchronously.
  /// The callback is always delivered on the main thread, so callers may update
  /// UI directly from it.
  ///
  /// @param callback Invoked with the resulting `permission_status` once the
  /// request resolves.
  void request_permission(std::function<void(permission_status)> callback);

  /// Starts capturing system audio.
  ///
  /// @return `true` if capture started (or was already running), `false`
  /// otherwise. Failures are logged.
  bool start_capture();

  /// Stops the current capture session.

  /// @return `true` if capture stopped (or was already stopped), `false`
  /// otherwise. Failures are logged.
  bool stop_capture();

  /// Write the captured audio to a file with name `file`.
  ///
  /// @param file Path to file to be written to.
  ///
  /// @param ui_err Error string for display in application UI, uninitialized
  /// if no error encountered.
  ///
  /// @return `true` if writing to file succeeded, `false`
  /// otherwise. Failures are logged.
  [[nodiscard]] bool write_captured_audio(const std::filesystem::path &file,
                                          std::string &ui_err);

  /// Destroy the audio_manager and release the capture backend.
  ~audio_manager();

private:
  std::unique_ptr<capture_backend> m_backend;
  scribe::audio_engine *m_audio_engine;
  bool m_capturing = false;

  void connect_backend();
};
} // namespace scribe

#endif // AUDIO_MANAGER_H
