#include <atomic>
#include <cstddef>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "capture_context.h"
#include "capture_fixture.h"

TEST_CASE("capture_write_interleaved writes nothing while not capturing",
          "[capture_write_interleaved]") {
  capture_fixture fx(2, true);
  fx.ctx.capturing.store(false);

  std::vector<float> tap = {0.1f, 0.2f, 0.3f, 0.4f};

  capture_write_interleaved(fx.ctx, tap.data(), tap.size() / fx.ctx.channels);
  REQUIRE(fx.drain().empty());
  REQUIRE(fx.overruns() == 0);
}

TEST_CASE("capture_write_interleaved wraps around the end of the ring",
          "[capture_write_interleaved]") {
  // Three free slots before the end, so six samples straddle it mid-frame.
  capture_fixture fx(2, true);
  fx.advance(ring_size - 3);

  std::vector<float> tap = {1, 2, 3, 4, 5, 6};

  capture_write_interleaved(fx.ctx, tap.data(), tap.size() / fx.ctx.channels);
  REQUIRE(fx.drain() == tap);
}

TEST_CASE(
    "capture_write_interleaved drops a whole callback when the ring is full",
    "[capture_write_interleaved]") {
  // Three free slots: not enough for two stereo frames, but enough for one
  // sample more than a frame, so a partial write would be possible.
  capture_fixture fx(2, true);
  fx.fill_leaving(3);

  std::vector<float> tap = {1, 2, 3, 4};

  capture_write_interleaved(fx.ctx, tap.data(), tap.size() / fx.ctx.channels);
  REQUIRE(fx.overruns() == 1);
  REQUIRE(fx.ring().write_available() == 3);
  REQUIRE(fx.drain() == std::vector<float>(ring_size - 3, -1.0f));
}

TEST_CASE("capture_write_planar writes nothing while not capturing",
          "[capture_write_planar]") {
  capture_fixture fx(2, false);
  fx.ctx.capturing.store(false);

  std::vector<float> left = {1, 2};
  std::vector<float> right = {3, 4};
  const float *const channels[] = {left.data(), right.data()};

  capture_write_planar(fx.ctx, channels, left.size());
  REQUIRE(fx.drain().empty());
  REQUIRE(fx.overruns() == 0);
}

TEST_CASE("capture_write_planar wraps around the end of the ring",
          "[capture_write_planar]") {
  capture_fixture fx(2, false);
  fx.advance(ring_size - 3);

  std::vector<float> left = {1, 2, 3};
  std::vector<float> right = {4, 5, 6};
  const float *const channels[] = {left.data(), right.data()};

  capture_write_planar(fx.ctx, channels, left.size());
  REQUIRE(fx.drain() == std::vector<float>{1, 4, 2, 5, 3, 6});
}

TEST_CASE("capture_write_planar drops a whole callback when the ring is full",
          "[capture_write_planar]") {
  capture_fixture fx(2, false);
  fx.fill_leaving(3);

  std::vector<float> left = {1, 2};
  std::vector<float> right = {3, 4};
  const float *const channels[] = {left.data(), right.data()};

  capture_write_planar(fx.ctx, channels, left.size());
  REQUIRE(fx.overruns() == 1);
  REQUIRE(fx.ring().write_available() == 3);
  REQUIRE(fx.drain() == std::vector<float>(ring_size - 3, -1.0f));
}

TEST_CASE("capture_write_planar recovers once the ring has room again",
          "[capture_write_planar]") {
  capture_fixture fx(2, false);
  fx.fill_leaving(2);

  std::vector<float> left = {1, 2};
  std::vector<float> right = {3, 4};
  const float *const channels[] = {left.data(), right.data()};

  capture_write_planar(fx.ctx, channels, left.size());
  REQUIRE(fx.overruns() == 1);

  REQUIRE(fx.drain().size() == ring_size - 2);
  capture_write_planar(fx.ctx, channels, left.size());
  REQUIRE(fx.overruns() == 1);
  REQUIRE(fx.drain() == std::vector<float>{1, 3, 2, 4});
}

TEST_CASE("capture_write_planar keeps frames intact with a concurrent reader",
          "[capture_write_planar]") {
  // The producer plays the I/O thread: non-interleaved stereo callbacks with
  // left = 2n and right = 2n + 1 for frame n. Whatever the consumer's timing,
  // every frame it sees must be a whole (2n, 2n + 1) pair, frames must
  // increase, and frames may only go missing in whole callbacks.
  constexpr std::size_t frames_per_callback = 512;
  constexpr std::size_t callbacks = 2000;

  capture_fixture fx(2, false);
  std::atomic<bool> done{false};

  auto producer = [&]() {
    std::vector<float> left(frames_per_callback);
    std::vector<float> right(frames_per_callback);

    for (std::size_t cb = 0; cb < callbacks; ++cb) {
      for (std::size_t f = 0; f < frames_per_callback; ++f) {
        const auto frame = cb * frames_per_callback + f;
        left[f] = static_cast<float>(2 * frame);
        right[f] = static_cast<float>(2 * frame + 1);
      }
      const float *const channels[] = {left.data(), right.data()};

      capture_write_planar(fx.ctx, channels, left.size());
    }
    done.store(true, std::memory_order_release);
  };

  // Catch2 assertions aren't thread-safe; check on the main thread afterwards.
  std::vector<float> received;
  received.reserve(callbacks * frames_per_callback * 2);
  auto consumer = [&]() {
    // An odd read size, so reads regularly split frames.
    std::vector<float> buf(333);
    while (true) {
      std::size_t n = fx.ring().read(buf.data(), buf.size());
      received.insert(received.end(), buf.begin(),
                      buf.begin() + static_cast<std::ptrdiff_t>(n));
      if (n == 0) {
        if (done.load(std::memory_order_acquire) &&
            fx.ring().finished_reading()) {
          break;
        }
        std::this_thread::yield();
      }
    }
  };

  std::thread t1(producer);
  std::thread t2(consumer);
  t1.join();
  t2.join();

  REQUIRE(received.size() % 2 == 0);
  const std::size_t frames = received.size() / 2;
  REQUIRE(frames == (callbacks - fx.overruns()) * frames_per_callback);

  bool intact = true;
  std::size_t first_bad = 0;
  float previous = -2.0f;
  for (std::size_t i = 0; i < frames && intact; ++i) {
    const float l = received[2 * i];
    const float r = received[2 * i + 1];
    if (r != l + 1.0f || l <= previous ||
        static_cast<std::size_t>(l) % 2 != 0) {
      intact = false;
      first_bad = i;
    }
    previous = l;
  }
  INFO("first broken frame at index " << first_bad);
  REQUIRE(intact);
}
