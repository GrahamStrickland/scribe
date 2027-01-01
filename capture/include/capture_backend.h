/// capture_backend.h
/// Pure C++ interface for the platform audio backend.

#ifndef CAPTURE_BACKEND_H
#define CAPTURE_BACKEND_H

#include <functional>
#include <span>
#include <string>

#include "permission_status.h"

namespace scribe {
class capture_backend {
public:
  /// Retrieves the current audio-capture permission state.
  ///
  /// @return The current `permission_status`.
  virtual permission_status permission() = 0;

  /// Request audio-capture permission asynchronously.
  /// The callback is always delivered on the main thread, so callers may update
  /// UI directly from it.
  ///
  /// @param done Invoked with the resulting `permission_status` once the
  /// request resolves.
  virtual void
  request_permission(std::function<void(permission_status)> done) = 0;

  /// Starts capturing system audio.
  ///
  /// @return `true` if capture started (or was already running), `false`
  /// otherwise. Failures are logged.
  [[nodiscard]] virtual bool start(std::string &error) = 0;

  /// Stops the current capture session.
  ///
  /// @return `true` if capture stopped (or was already stopped), `false`
  /// otherwise. Failures are logged.
  [[nodiscard]] virtual bool stop(std::string &error) = 0;

  /// Registers a callback which sets the current audio format.
  ///
  /// Thread: main thread only.
  ///
  /// Must be called once per start, before any audio.
  virtual void on_format(
      std::function<void(double sample_rate, uint32_t channels)> callback) = 0;

  /// Registers a callback which is called when audio data is captured.
  ///
  /// Thread: main thread only.
  ///
  /// @param callback Interleaved float samples.
  virtual void
  on_audio(std::function<void(std::span<const float>)> callback) = 0;

  /// Registers a callback which is called when audio data capture is ended by
  /// the system.
  virtual void
  on_interrupted(std::function<void(std::string reason)> callback) = 0;

  /// Destroys the audio_manager and release the capture backend.
  virtual ~capture_backend() = default;
};
} // end namespace scribe
#endif // CAPTURE_BACKEND_H
