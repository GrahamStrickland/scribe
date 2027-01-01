#ifndef CAPTURE_FIXTURE_H
#define CAPTURE_FIXTURE_H

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "capture_context.h"

namespace {
// 1 << 18 ~= 2.7 s at 48 kHz stereo
constexpr std::size_t ring_size = std::size_t{1} << 18U;

// A context with its own ring, set up the way init and startCapture: do.
struct capture_fixture {
  scribe::capture_context ctx;

  capture_fixture(std::uint32_t channels, bool interleaved) {
    ctx.ring = std::make_unique<scribe::capture_context::ring_type>();
    ctx.channels = channels;
    ctx.interleaved = interleaved;
    ctx.capturing.store(true);
  }

  scribe::capture_context::ring_type &ring() { return *ctx.ring; }

  // Everything written to the ring so far.
  std::vector<float> drain() {
    std::vector<float> out;
    std::vector<float> buf(4096);
    while (std::size_t n = ring().read(buf.data(), buf.size())) {
      out.insert(out.end(), buf.begin(),
                 buf.begin() + static_cast<std::ptrdiff_t>(n));
    }
    return out;
  }

  // Writes and reads `count` filler samples so the ring's indices sit
  // `count` slots into the storage.
  void advance(std::size_t count) {
    std::vector<float> filler(count, -1.0f);
    REQUIRE(ring().write(filler.data(), filler.size()));
    REQUIRE(drain().size() == count);
  }

  // Leaves only `free_slots` slots free.
  void fill_leaving(std::size_t free_slots) {
    std::vector<float> filler(ring_size - free_slots, -1.0f);
    REQUIRE(ring().write(filler.data(), filler.size()));
  }

  std::uint64_t overruns() const { return ctx.overruns.load(); }
  std::uint64_t malformed() const { return ctx.malformed.load(); }
};
} // end namespace

#endif // CAPTURE_FIXTURE_H
