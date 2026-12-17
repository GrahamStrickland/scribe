#ifndef CAPTURE_CONTEXT_H
#define CAPTURE_CONTEXT_H

#include <atomic>
#include <cstdint>
#include <memory>

#include <CoreAudio/CoreAudioTypes.h>

#include "spscringbuffer.h"

namespace scribe {
/// Context structure for the I/O proc of `capture_backend`.
struct capture_context {
  // 1 << 18 ~= 2.7 s at 48 kHz stereo
  using ring_type = scribe::spsc_ring_buffer<float, std::size_t{1} << 18U>;

  /// Single-producer, single-consumer, lock-free ring buffer for
  /// writing/reading audio data from separate threads without waiting.
  ///
  /// Thread: both, lock-free by design.
  std::unique_ptr<ring_type> ring = nullptr;

  /// Number of audio channels.
  ///
  /// Thread: main thread only, set before `AudioDeviceStart`.
  std::uint32_t channels = 0;

  /// Whether or not the audio data being written is interleaved.
  ///
  /// Thread: main thread only, set before `AudioDeviceStart`.
  bool interleaved = false;

  /// Whether or not audio data is currently being captured.
  ///
  /// Thread: both, atomic.
  std::atomic<bool> capturing{false};

  /// Number of writes which have been skipped because the buffer was filled
  /// without reading.
  ///
  /// Thread: both, atomic.
  std::atomic<std::uint64_t> overruns{0};

  /// Number of encounters of unexpected input data encountered while capturing
  /// audio data.
  ///
  /// Thread: both, atomic.
  std::atomic<std::uint64_t> malformed{0};
};

/// Copies the tap's samples from one I/O proc callback into `ctx.ring` as
/// interleaved floats. Each callback is written whole or not at all.
/// A full ring increments `ctx.overruns` and unexpected input increments
/// `ctx.malformed.
void capture_write_input(capture_context &ctx, const AudioBufferList *in);

} // end namespace scribe
#endif // CAPTURE_CONTEXT_H
