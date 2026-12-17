#include <cstddef>

#include "capturecontext.h"

namespace scribe {
void capture_write_input(capture_context &ctx, const AudioBufferList *in) {
  if (!ctx.capturing.load(std::memory_order_acquire)) {
    return;
  }

  const UInt32 channels = ctx.channels;
  if (!in || in->mNumberBuffers == 0 || channels == 0) {
    ctx.malformed.fetch_add(1, std::memory_order_relaxed);
    return;
  }

  if (ctx.interleaved || channels == 1) {
    // The tap's stream is the last buffer, which is already in file order
    const AudioBuffer &buf = in->mBuffers[in->mNumberBuffers - 1];
    const std::size_t count = buf.mDataByteSize / sizeof(float);

    // A partial frame would shift every later sample to the wrong channel
    if (!buf.mData || buf.mNumberChannels != channels ||
        count % channels != 0) {
      ctx.malformed.fetch_add(1, std::memory_order_relaxed);
      return;
    }

    if (!ctx.ring->write(static_cast<const float *>(buf.mData), count)) {
      ctx.overruns.fetch_add(1, std::memory_order_relaxed);
    }

    return;
  }

  // Non-interleaved: the tap's channels are the last `channels` mono buffers
  if (in->mNumberBuffers < channels) {
    ctx.malformed.fetch_add(1, std::memory_order_relaxed);
    return;
  }

  const AudioBuffer *bufs = &in->mBuffers[in->mNumberBuffers - channels];
  const UInt32 bytes = bufs[0].mDataByteSize;

  for (UInt32 c = 0; c < channels; ++c) {
    if (!bufs[c].mData || bufs[c].mDataByteSize != bytes) {
      ctx.malformed.fetch_add(1, std::memory_order_relaxed);
      return;
    }
  }

  const std::size_t frames = bytes / sizeof(float);
  capture_context::ring_type::write_region region;

  if (!ctx.ring->reserve_write(frames * channels, region)) {
    ctx.overruns.fetch_add(1, std::memory_order_relaxed);
    return;
  }

  for (UInt32 c = 0; c < channels; ++c) {
    const auto *src = static_cast<const float *>(bufs[c].mData);
    for (std::size_t f = 0; f < frames; ++f) {
      region[f * channels + c] = src[f];
    }
  }
  ctx.ring->commit_write(frames * channels);
}
} // end namespace scribe
