#ifndef CORE_AUDIO_CAPTURE_BACKEND_H
#define CORE_AUDIO_CAPTURE_BACKEND_H

#include "capturebackend.h"

class core_audio_capture_backend : public capture_backend {
public:
  /**
   * @brief Initialize the Core Audio backend using the PIMPL idiom.
   */
  core_audio_capture_backend();
  /**
   * @brief Destroy the audio_manager and release the capture backend.
   */
  ~core_audio_capture_backend() override;
  /**
   * @brief Retrieve the current audio-capture permission state.
   * @return The current `permission_status`.
   */
  permission_status permission() override;
  /**
   * @brief Request audio-capture permission asynchronously.
   * @param callback Invoked with the resulting `permission_status` once the
   * request resolves.
   *
   * The callback is always delivered on the main thread, so callers may update
   * UI directly from it.
   */
  void request_permission(std::function<void(permission_status)> done) override;
  /**
   * @brief Start capturing system audio.
   * @return `true` if capture started (or was already running), `false`
   * otherwise. Failures are logged.
   */
  bool start(std::string &error) override;
  /**
   * @brief Stop the current capture session.
   * @return `true` if capture stopped (or was already stopped), `false`
   * otherwise. Failures are logged.
   */
  bool stop(std::string &error) override;
  /**
   * @brief Set the current audio format.
   *
   * Called once per start, before any audio.
   */
  void on_format(std::function<void(double sample_rate, uint32_t channels)>
                     callback) override;
  /**
   * @brief Called when audio data is captured.
   * @param callback Interleaved float samples.
   */
  void on_audio(
      std::function<void(std::span<const float> samples)> callback) override;
  /**
   * @brief Called when audio data capture is ended by the system.
   */
  void
  on_interrupted(std::function<void(std::string reason)> callback) override;

private:
  struct impl;
  impl *pimpl;
};
#endif // CORE_AUDIO_CAPTURE_BACKEND_H
