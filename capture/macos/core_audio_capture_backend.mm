#include <string>

#import <Foundation/Foundation.h>
#import <dispatch/dispatch.h>
#include <os/log.h>

#import "AudioCaptureManager.h"
#import "core_audio_capture_backend.h"
#import "logging.h"

namespace scribe {
// The capture library is built without ARC, so `captureManager` is owned
// manually: retained by alloc/init in the constructor and released in the
// destructor.
struct core_audio_capture_backend::impl {
  AudioCaptureManager *captureManager;
  std::function<void(double, uint32_t)> format_callback;
  std::function<void(std::span<const float>)> audio_callback;
  std::function<void(std::string)> interrupted_callback;
};

namespace {
// -localizedDescription and -UTF8String both return nil/NULL when the error is
// nil, and constructing a std::string from NULL is undefined behaviour.
std::string describe_error(NSError *nsError) {
  const char *description = [[nsError localizedDescription] UTF8String];
  return description ? std::string(description) : std::string("unknown error");
}
} // namespace

core_audio_capture_backend::core_audio_capture_backend() : pimpl(new impl) {
  pimpl->captureManager = [[AudioCaptureManager alloc] init];
  impl *state = pimpl;

  [pimpl->captureManager
      setAudioFormatCallback:^(Float64 sampleRate, UInt32 numChannels) {
        if (state->format_callback) {
          state->format_callback(sampleRate, numChannels);
        }
      }];

  [pimpl->captureManager setAudioDataCallback:^(NSData *audioData) {
    if (!audioData || !state->audio_callback) {
      return;
    }
    const auto *samples = static_cast<const float *>([audioData bytes]);
    state->audio_callback(
        std::span<const float>(samples, [audioData length] / sizeof(float)));
  }];
}

core_audio_capture_backend::~core_audio_capture_backend() {
  NSError *nsError = nil;
  const bool success = [pimpl->captureManager stopCapture:&nsError];
  if (!success) {
    try {
      scribe::log("core_audio_capture_backend", describe_error(nsError),
                  scribe::log_level::error);
    } catch (...) {
      os_log_error(OS_LOG_DEFAULT,
                   "core_audio_capture_backend: stopCapture failed and the "
                   "error could not be logged");
    }
  }

  // Detach the blocks so the manager cannot call into `pimpl` once it is
  // deleted. Blocks already queued on the main queue are not covered.
  [pimpl->captureManager setAudioFormatCallback:nil];
  [pimpl->captureManager setAudioDataCallback:nil];

  [pimpl->captureManager release];
  delete pimpl;
}

permission_status core_audio_capture_backend::permission() {
  return static_cast<permission_status>(
      [pimpl->captureManager permissionStatus]);
}

void core_audio_capture_backend::request_permission(
    std::function<void(permission_status)> callback) {
  [pimpl->captureManager requestPermission:^(::PermissionStatus status) {
    const auto mapped = static_cast<permission_status>(status);
    // The capture backend resolves this on a TCC-internal background thread;
    // hop onto the main queue so AppKit callers can update views directly.
    dispatch_async(dispatch_get_main_queue(), ^{
      if (callback) {
        callback(mapped);
      }
    });
  }];
}

bool core_audio_capture_backend::start(std::string &error) {
  @autoreleasepool {
    NSError *nsError = nil;
    const bool success = [pimpl->captureManager startCapture:&nsError];
    if (!success) {
      error = describe_error(nsError);
      return false;
    }
    return true;
  }
}

bool core_audio_capture_backend::stop(std::string &error) {
  @autoreleasepool {
    NSError *nsError = nil;
    const bool success = [pimpl->captureManager stopCapture:&nsError];
    if (!success) {
      error = describe_error(nsError);
      return false;
    }
    return true;
  }
}

void core_audio_capture_backend::on_format(
    std::function<void(double, uint32_t)> callback) {
  pimpl->format_callback = std::move(callback);
}

void core_audio_capture_backend::on_audio(
    std::function<void(std::span<const float>)> callback) {
  pimpl->audio_callback = std::move(callback);
}

void core_audio_capture_backend::on_interrupted(
    std::function<void(std::string)> callback) {
  pimpl->interrupted_callback = std::move(callback);
}
} // end namespace scribe
