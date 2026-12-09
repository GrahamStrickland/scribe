/**
 * @file audiomanager.h
 * @brief UI-facing wrapper around the platform audio backend.
 */
#ifndef AUDIOMANAGER_H
#define AUDIOMANAGER_H

#include <functional>
#include <memory>
#include <string>

#include "capturebackend.h"
#include "permissionstatus.h"

namespace audio {
class audio_engine;
} // namespace audio

/**
 * @class audio_manager
 * @brief Thin C++ wrapper around the Objective-C capture backend.
 *
 * Exposes a pure C++ interface so it can be consumed both from plain C++
 * translation units (e.g. the test suite) and from the Objective-C++ AppKit UI,
 * without leaking Objective-C or Core Audio types into its callers. Internally
 * it forwards to capture's `AudioCaptureManager`; it is the aggregation point
 * for the capture, audio, and playback modules as those are migrated in.
 */
class audio_manager {
public:
  /**
   * @brief Construct a new audio_manager, initializing the capture backend.
   */
  audio_manager();

  /**
   * @brief Construct a new audio_manager, passing in a pre-existing capture
   * backend.
   */
  audio_manager(std::unique_ptr<capture_backend> backend);

  /**
   * @brief Destroy the audio_manager and release the capture backend.
   */
  ~audio_manager();

  // The wrapper owns a single backend instance; copying would double-own it.
  audio_manager(const audio_manager &) = delete;
  audio_manager &operator=(const audio_manager &) = delete;

  /**
   * @brief Retrieve the current audio-capture permission state.
   * @return The current `permission_status`.
   */
  permission_status get_permission();

  /**
   * @brief Request audio-capture permission asynchronously.
   * @param callback Invoked with the resulting `permission_status` once the
   * request resolves.
   *
   * The callback is always delivered on the main thread, so callers may update
   * UI directly from it.
   */
  void request_permission(std::function<void(permission_status)> callback);

  /**
   * @brief Start capturing system audio.
   * @return `true` if capture started (or was already running), `false`
   * otherwise. Failures are logged.
   */
  bool start_capture();

  /**
   * @brief Stop the current capture session.
   * @return `true` if capture stopped (or was already stopped), `false`
   * otherwise. Failures are logged.
   */
  bool stop_capture();

  /**
   * @brief Write the captured audio to a file with name `filename`.
   * @param filename Name of file to be written to.
   * @param uiError Error string for display in application UI.
   * @return `true` if writing to file succeeded, `false`
   * otherwise. Failures are logged.
   */
  bool write_captured_audio(std::string filename, std::string &uiError);

private:
  std::unique_ptr<capture_backend> m_backend;
  audio::audio_engine *m_audio_engine;
  bool m_capturing = false;

  void connect_backend();
};

#endif // AUDIOMANAGER_H
