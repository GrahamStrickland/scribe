#ifndef CAPTURE_CONTEXT_H
#define CAPTURE_CONTEXT_H

#include <atomic>
#include <cstdint>

#include "spscringbuffer.h"

template <std::size_t Size> struct capture_context {
  spsc_ring_buffer<float *, Size> *ring;
  std::uint32_t channels;
  bool interleaved;
  std::atomic<bool> capturing;
  std::atomic<std::uint64_t> overruns;
  std::atomic<std::uint64_t> malformed;
};
#endif // CAPTURE_CONTEXT_H
