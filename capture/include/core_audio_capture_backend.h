#ifndef CORE_AUDIO_CAPTURE_BACKEND_H
#define CORE_AUDIO_CAPTURE_BACKEND_H

#include "capture_backend.h"

namespace scribe {
/// This class interface wraps the `AudioCaptureManager`, so that it is the only
/// place Objective-C types cross into C++ on macOS. It can also be implemented
/// from in tests and may be used to wrap other platform-specific audio capture
/// classes.
class core_audio_capture_backend : public capture_backend {
public:
  core_audio_capture_backend();

  permission_status permission() override;
  void request_permission(std::function<void(permission_status)> done) override;
  [[nodiscard]] bool start(std::string &error) override;
  [[nodiscard]] bool stop(std::string &error) override;
  void on_format(std::function<void(double sample_rate, uint32_t channels)>
                     callback) override;
  void on_audio(
      std::function<void(std::span<const float> samples)> callback) override;
  void
  on_interrupted(std::function<void(std::string reason)> callback) override;

  ~core_audio_capture_backend() override;

private:
  struct impl;
  impl *pimpl;
};
} // end namespace scribe
#endif // CORE_AUDIO_CAPTURE_BACKEND_H
