#ifndef CAPTURE_CONTEXT_H
#define CAPTURE_CONTEXT_H

#include <atomic>
#include <cstdint>
#include <memory>

#include <CoreAudio/CoreAudioTypes.h>

#include "spscringbuffer.h"

struct capture_context {
  using ring_type = spsc_ring_buffer<float, 1 << 18>;
  std::unique_ptr<ring_type> ring =
      nullptr; // 1 << 18 ~= 2.7 s at 48 kHz stereo
  std::uint32_t channels = 0;
  bool interleaved = false;
  std::atomic<bool> capturing{false};
  std::atomic<std::uint64_t> overruns{0};
  std::atomic<std::uint64_t> malformed{0};
};

// Copies the tap's samples from one I/O proc callback into ctx.ring as
// interleaved floats. Each callback is written whole or not at all.
// A full ring increments ctx.overruns and unexpected input increments
// ctx.malformed.
void capture_write_input(capture_context &ctx, const AudioBufferList *in);

#endif // CAPTURE_CONTEXT_H
