#include <array>

#include "capture_adapter.h"

namespace scribe {

constexpr std::size_t max_planar_channels = 64;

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

    capture_write_interleaved(ctx, static_cast<const float *>(buf.mData),
                              count / channels);
  } else {
    // Non-interleaved: the tap's channels are the last `channels` mono buffers
    if (in->mNumberBuffers < channels || channels > max_planar_channels) {
      ctx.malformed.fetch_add(1, std::memory_order_relaxed);
      return;
    }

    const AudioBuffer *bufs = &in->mBuffers[in->mNumberBuffers - channels];
    const UInt32 bytes = bufs[0].mDataByteSize;
    std::array<const float *, max_planar_channels> samples;

    for (UInt32 c = 0; c < channels; ++c) {
      if (!bufs[c].mData || bufs[c].mDataByteSize != bytes) {
        ctx.malformed.fetch_add(1, std::memory_order_relaxed);
        return;
      }
      samples[c] = static_cast<const float *>(bufs[c].mData);
    }

    capture_write_planar(ctx, samples.data(), bytes / sizeof(float));
  }
}
} // namespace scribe
