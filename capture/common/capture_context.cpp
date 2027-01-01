#include <cstddef>

#include "capture_context.h"

namespace scribe {
void capture_write_interleaved(capture_context &ctx, const float *samples,
                               std::size_t frames) {

  if (!ctx.capturing.load(std::memory_order_acquire)) {
    return;
  }

  if (!ctx.ring->write(samples, frames * ctx.channels)) {
    ctx.overruns.fetch_add(1, std::memory_order_relaxed);
  }

  return;
}

void capture_write_planar(capture_context &ctx, const float *const *channels,
                          std::size_t frames) {

  if (!ctx.capturing.load(std::memory_order_acquire)) {
    return;
  }

  capture_context::ring_type::write_region region;

  if (!ctx.ring->reserve_write(frames * ctx.channels, region)) {
    ctx.overruns.fetch_add(1, std::memory_order_relaxed);
    return;
  }

  for (std::uint32_t c = 0; c < ctx.channels; ++c) {
    const auto *src = channels[c];
    for (std::size_t f = 0; f < frames; ++f) {
      region[f * ctx.channels + c] = src[f];
    }
  }
  ctx.ring->commit_write(frames * ctx.channels);
}
} // end namespace scribe
