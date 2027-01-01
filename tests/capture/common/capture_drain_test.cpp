#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <numeric>
#include <span>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "capture_context.h"
#include "capture_drain.h"
#include "capture_fixture.h"

namespace {
// Only reached when a test fails: the drain normally delivers within 50 ms.
constexpr std::chrono::seconds delivery_timeout{10};

// Collects what the drain thread delivers. Catch2 assertions aren't
// thread-safe, so the consumer only records; tests check on the main thread.
class collector {
public:
  scribe::capture_drain::consumer consumer() {
    return [this](std::span<const float> samples) {
      {
        std::lock_guard lock(m_mutex);
        m_samples.insert(m_samples.end(), samples.begin(), samples.end());
        m_chunk_sizes.push_back(samples.size());
      }
      m_delivered.notify_all();
    };
  }

  // Returns false if `count` samples have not arrived before the timeout.
  bool wait_for(std::size_t count) {
    std::unique_lock lock(m_mutex);
    return m_delivered.wait_for(lock, delivery_timeout,
                                [&] { return m_samples.size() >= count; });
  }

  std::vector<float> samples() {
    std::lock_guard lock(m_mutex);
    return m_samples;
  }

  std::vector<std::size_t> chunk_sizes() {
    std::lock_guard lock(m_mutex);
    return m_chunk_sizes;
  }

private:
  std::mutex m_mutex;
  std::condition_variable m_delivered;
  std::vector<float> m_samples;
  std::vector<std::size_t> m_chunk_sizes;
};

// `count` samples counting up from `first`.
std::vector<float> counting(std::size_t count, float first = 0.0f) {
  std::vector<float> samples(count);
  std::iota(samples.begin(), samples.end(), first);
  return samples;
}

void write(capture_fixture &fx, const std::vector<float> &samples) {
  capture_write_interleaved(fx.ctx, samples.data(),
                            samples.size() / fx.ctx.channels);
}
} // end namespace

TEST_CASE("capture_drain delivers audio while it is running",
          "[capture_drain]") {
  capture_fixture fx(2, true);
  collector received;
  scribe::capture_drain drain(fx.ctx);
  drain.start(received.consumer());

  // Several rounds, each waiting for the last, so the thread has to keep
  // waking up: one drain on start and one on stop would not be enough.
  std::vector<float> expected;
  for (int round = 0; round < 3; ++round) {
    const auto tap = counting(4, static_cast<float>(4 * round));
    write(fx, tap);
    expected.insert(expected.end(), tap.begin(), tap.end());
    REQUIRE(received.wait_for(expected.size()));
  }

  REQUIRE(received.samples() == expected);
  drain.stop();
  REQUIRE(received.samples() == expected);
}

TEST_CASE("capture_drain delivers everything left in the ring on stop",
          "[capture_drain]") {
  capture_fixture fx(2, true);
  collector received;
  scribe::capture_drain drain(fx.ctx);

  // Once the first samples arrive the thread is about to sleep, so the rest is
  // normally left for the final drain.
  const auto first = counting(2);
  write(fx, first);
  drain.start(received.consumer());
  REQUIRE(received.wait_for(first.size()));

  const auto rest = counting(100'000, 2.0f);
  write(fx, rest);
  drain.stop();

  REQUIRE(fx.ring().finished_reading());
  REQUIRE(received.samples() == counting(first.size() + rest.size()));
}

TEST_CASE("capture_drain delivers what is left when it is destroyed",
          "[capture_drain]") {
  capture_fixture fx(2, true);
  collector received;
  const auto tap = counting(1000);
  {
    scribe::capture_drain drain(fx.ctx);
    drain.start(received.consumer());
    write(fx, tap);
  }

  REQUIRE(fx.ring().finished_reading());
  REQUIRE(received.samples() == tap);
}

TEST_CASE("capture_drain keeps recordings separate", "[capture_drain]") {
  capture_fixture fx(2, true);
  collector first;
  collector second;
  const auto first_tap = counting(1000);
  const auto second_tap = counting(500, 5000.0f);
  scribe::capture_drain drain(fx.ctx);

  drain.start(first.consumer());
  write(fx, first_tap);

  SECTION("stopped before the next start") { drain.stop(); }

  // start() stops a running drain itself, so its audio still goes to the
  // consumer it was recorded for.
  SECTION("started again without a stop") {}

  drain.start(second.consumer());
  write(fx, second_tap);
  drain.stop();

  REQUIRE(first.samples() == first_tap);
  REQUIRE(second.samples() == second_tap);
}

TEST_CASE("capture_drain can be stopped when it is not running",
          "[capture_drain]") {
  capture_fixture fx(2, true);
  collector received;
  scribe::capture_drain drain(fx.ctx);

  drain.stop();

  drain.start(received.consumer());
  drain.stop();
  drain.stop();

  REQUIRE(received.samples().empty());
  // The consumer is never called with an empty chunk.
  REQUIRE(received.chunk_sizes().empty());
}

TEST_CASE("capture_drain can start with overruns already counted",
          "[capture_drain]") {
  capture_fixture fx(2, true);
  collector received;
  scribe::capture_drain drain(fx.ctx);

  // Only ThreadSanitizer can fail this: start() must not touch the previous
  // counts once the drain thread is running. Repeated, as races depend on
  // timing.
  for (int i = 0; i < 20; ++i) {
    fx.ctx.overruns.store(5);
    drain.start(received.consumer());
    drain.stop();
  }
  REQUIRE(received.samples().empty());
}

TEST_CASE("capture_drain delivers whole frames", "[capture_drain]") {
  // Three channels: a buffer sized without regard to the channel count would
  // most likely split a frame. Enough audio for several chunks, starting near
  // the end of the storage so that it wraps mid-frame.
  constexpr std::uint32_t channels = 3;
  capture_fixture fx(channels, true);
  fx.advance(ring_size - 4);
  const auto tap = counting(std::size_t{50'000} * channels);
  write(fx, tap);

  collector received;
  scribe::capture_drain drain(fx.ctx);
  drain.start(received.consumer());
  drain.stop();

  const auto chunk_sizes = received.chunk_sizes();
  REQUIRE(chunk_sizes.size() > 1);
  for (const auto size : chunk_sizes) {
    REQUIRE(size % channels == 0);
  }
  REQUIRE(received.samples() == tap);
}

TEST_CASE("capture_drain keeps audio intact with a concurrent producer",
          "[capture_drain]") {
  // Stereo callbacks with left = 2n and right = 2n + 1 for frame n, written
  // from another thread as the I/O proc would.
  constexpr std::size_t frames_per_callback = 512;
  constexpr std::size_t callback_samples = 2 * frames_per_callback;
  constexpr std::size_t callbacks = 1000;

  capture_fixture fx(2, true);
  collector received;
  scribe::capture_drain drain(fx.ctx);

  auto produce = [&](bool wait_for_room) {
    // Gives up waiting eventually, so a dead drain fails the test, not hangs
    // it.
    const auto deadline = std::chrono::steady_clock::now() + delivery_timeout;
    std::thread producer([&, wait_for_room] {
      for (std::size_t cb = 0; cb < callbacks; ++cb) {
        while (wait_for_room &&
               fx.ring().write_available() < callback_samples &&
               std::chrono::steady_clock::now() < deadline) {
          std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        write(fx, counting(callback_samples,
                           static_cast<float>(cb * callback_samples)));
      }
    });
    producer.join();
  };

  drain.start(received.consumer());

  SECTION("nothing is lost while the ring has room") {
    produce(true);
    drain.stop();

    REQUIRE(fx.overruns() == 0);
    REQUIRE(received.samples() == counting(callbacks * callback_samples));
  }

  SECTION("only whole, counted callbacks are lost when it does not") {
    produce(false);
    drain.stop();

    const auto samples = received.samples();
    REQUIRE(samples.size() == (callbacks - fx.overruns()) * callback_samples);

    bool intact = true;
    std::size_t first_bad = 0;
    float previous = -1.0f;
    for (std::size_t i = 0; i < samples.size() && intact; ++i) {
      const bool callback_start = i % callback_samples == 0;
      const bool in_order =
          callback_start
              ? samples[i] > previous &&
                    static_cast<std::size_t>(samples[i]) % callback_samples == 0
              : samples[i] == previous + 1.0f;
      if (!in_order) {
        intact = false;
        first_bad = i;
      }
      previous = samples[i];
    }
    INFO("first broken sample at index " << first_bad);
    REQUIRE(intact);
  }
  REQUIRE(fx.ring().finished_reading());
}
