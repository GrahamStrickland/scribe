#include <memory>
#include <string>

#include <os/log.h>

#include "audioengine.h"
#include "audiomanager.h"
#include "coreaudiocapturebackend.h"
#include "logutil.h"

namespace scribe {
audio_manager::audio_manager() {
  // TODO(1.2): Figure out a way to set thisdynamically or use a sensible
  // default
  m_audio_engine = new scribe::audio_engine(3600.0);
  m_backend = std::make_unique<core_audio_capture_backend>();
  connect_backend();
}

audio_manager::audio_manager(std::unique_ptr<capture_backend> backend) {
  // TODO(1.2): Figure out a way to set thisdynamically or use a sensible
  // default
  m_audio_engine = new scribe::audio_engine(3600.0);
  m_backend = std::move(backend);
  connect_backend();
}

permission_status audio_manager::permission() {
  return m_backend->permission();
}

void audio_manager::request_permission(
    std::function<void(permission_status)> callback) {
  m_backend->request_permission(callback);
}

bool audio_manager::start_capture() {
  std::string error;

  auto success = m_backend->start(error);

  if (!success) {
    scribe::log("audio_manager", error, OS_LOG_TYPE_ERROR);
    return false;
  }

  // Only a new recording discards the previous one; starting again while
  // already capturing must keep what has been captured so far.
  if (!m_capturing) {
    m_audio_engine->clear();
    m_capturing = true;
  }

  return true;
}

bool audio_manager::stop_capture() {
  std::string error;

  auto success = m_backend->stop(error);

  if (!success) {
    scribe::log("audio_manager", error, OS_LOG_TYPE_ERROR);
    return false;
  }

  m_capturing = false;

  return true;
}

bool audio_manager::write_captured_audio(const std::filesystem::path &file,
                                         std::string &ui_error) {
  std::string error_message;
  const bool success =
      m_audio_engine->export_audio_data_to_wav(file, error_message);
  ui_error = error_message;

  if (!success) {
    scribe::log("audio_manager", error_message, OS_LOG_TYPE_ERROR);
  }

  return success;
}

void audio_manager::connect_backend() {
  m_backend->on_format([this](double rate, uint32_t channels) {
    m_audio_engine->configure_format(rate, channels);
  });
  m_backend->on_audio([this](std::span<const float> samples) {
    m_audio_engine->capture_audio_data(samples.data(), samples.size_bytes());
  });
  m_backend->on_interrupted([](std::string) {});
}

audio_manager::~audio_manager() {
  std::string error;
  if (!m_backend->stop(error)) {
    try {
      scribe::log("audio_manager", error, OS_LOG_TYPE_ERROR);
    } catch (...) {
      os_log_error(OS_LOG_DEFAULT,
                   "audio_manager: %{public}s, unable to log error",
                   error.c_str());
    }
  }

  m_backend = nullptr;

  delete m_audio_engine;
}
} // end namespace scribe
