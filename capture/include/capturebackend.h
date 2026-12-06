/**
 * @file capturebackend.h
 * @brief Pure C++ interface for the platform audio backend.
 *
 * This class interface wraps the `AudioCaptureManager`, so that it is the only
 * place Objective-C types cross into C++ on macOS. It can also be implemented
 * from in tests and may be used to wrap other platform-specific audio capture
 * classes.
 */
#ifndef CAPTURE_BACKEND_H
#define CAPTURE_BACKEND_H

#include <functional>
#include <span>
#include <string>

#include "permissionstatus.h"

/**
 * @class capture_backend
 * @brief Pure C++ interface for the platform audio backend.
 *
 * Exposes a pure C++ interface so it can be consumed both from plain C++
 * translation units (e.g. the test suite) without leaking Objective-C or
 * Core Audio types into its callers.
 */
class capture_backend {
public:
  /**
   * @brief Destroy the audio_manager and release the capture backend.
   */
  virtual ~capture_backend() = default;
  /**
   * @brief Retrieve the current audio-capture permission state.
   * @return The current `permission_status`.
   */
  virtual permission_status permission() = 0;
  /**
   * @brief Request audio-capture permission asynchronously.
   * @param callback Invoked with the resulting `permission_status` once the
   * request resolves.
   *
   * The callback is always delivered on the main thread, so callers may update
   * UI directly from it.
   */
  virtual void
  request_permission(std::function<void(permission_status)> done) = 0;
  /**
   * @brief Start capturing system audio.
   * @return `true` if capture started (or was already running), `false`
   * otherwise. Failures are logged.
   */
  virtual bool start(std::string &error) = 0;
  /**
   * @brief Stop the current capture session.
   * @return `true` if capture stopped (or was already stopped), `false`
   * otherwise. Failures are logged.
   */
  virtual bool stop(std::string &error) = 0;
  /**
   * @brief Set the current audio format.
   *
   * Must be called once per start, before any audio.
   */
  virtual void
      on_format(std::function<void(double sample_rate, uint32_t channels)>) = 0;
  /**
   * @brief Called when audio data is captured.
   * @param callback Interleaved float samples.
   */
  virtual void
  on_audio(std::function<void(std::span<const float>)> callback) = 0;
  /**
   * @brief Called when audio data capture is ended by the system.
   */
  virtual void on_interrupted(std::function<void(std::string reason)>) = 0;
};
#endif // CAPTURE_BACKEND_H
