#include <algorithm>
#include <atomic>
#include <cstddef>
#include <memory>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "capturecontext.h"

namespace {
// 1 << 18 ~= 2.7 s at 48 kHz stereo
constexpr std::size_t ring_size = std::size_t{1} << 18U;

// An AudioBufferList with room for `count` buffers. The struct declares a
// single trailing AudioBuffer, so larger lists need their own storage.
class test_buffer_list {
public:
  explicit test_buffer_list(UInt32 count)
      : m_storage(offsetof(AudioBufferList, mBuffers) +
                  std::max<UInt32>(count, 1) * sizeof(AudioBuffer)) {
    get()->mNumberBuffers = count;
  }

  AudioBufferList *get() {
    return reinterpret_cast<AudioBufferList *>(m_storage.data());
  }

  // Points buffer `index` at `samples`, which must outlive the list's use.
  void set(UInt32 index, std::vector<float> &samples, UInt32 channels) {
    AudioBuffer &buffer = get()->mBuffers[index];
    buffer.mNumberChannels = channels;
    buffer.mDataByteSize = static_cast<UInt32>(samples.size() * sizeof(float));
    buffer.mData = samples.data();
  }

private:
  std::vector<std::byte> m_storage;
};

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
} // namespace

TEST_CASE("capture_write_input writes nothing while not capturing",
          "[capture_write_input]") {
  capture_fixture fx(2, true);
  fx.ctx.capturing.store(false);

  std::vector<float> tap = {0.1f, 0.2f, 0.3f, 0.4f};
  test_buffer_list list(1);
  list.set(0, tap, 2);

  capture_write_input(fx.ctx, list.get());
  REQUIRE(fx.drain().empty());
  REQUIRE(fx.overruns() == 0);
  REQUIRE(fx.malformed() == 0);

  SECTION("not even malformed input is counted") {
    capture_write_input(fx.ctx, nullptr);
    REQUIRE(fx.malformed() == 0);
  }
}

TEST_CASE("capture_write_input writes the tap buffer, not the device input",
          "[capture_write_input]") {
  capture_fixture fx(2, true);

  // An output device with its own inputs (e.g. an audio interface)
  // contributes a stream ahead of the tap's.
  std::vector<float> device_input = {9.0f, 9.0f, 9.0f, 9.0f};
  std::vector<float> tap = {0.1f, 0.2f, 0.3f, 0.4f};
  test_buffer_list list(2);
  list.set(0, device_input, 2);
  list.set(1, tap, 2);

  capture_write_input(fx.ctx, list.get());
  REQUIRE(fx.drain() == tap);
  REQUIRE(fx.overruns() == 0);
  REQUIRE(fx.malformed() == 0);
}

TEST_CASE("capture_write_input writes a lone interleaved tap buffer as is",
          "[capture_write_input]") {
  capture_fixture fx(2, true);

  std::vector<float> tap = {0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f};
  test_buffer_list list(1);
  list.set(0, tap, 2);

  capture_write_input(fx.ctx, list.get());
  REQUIRE(fx.drain() == tap);
}

TEST_CASE("capture_write_input appends successive callbacks in order",
          "[capture_write_input]") {
  capture_fixture fx(2, true);

  std::vector<float> first = {1.0f, 2.0f, 3.0f, 4.0f};
  std::vector<float> second = {5.0f, 6.0f};
  test_buffer_list list(1);

  list.set(0, first, 2);
  capture_write_input(fx.ctx, list.get());
  list.set(0, second, 2);
  capture_write_input(fx.ctx, list.get());

  REQUIRE(fx.drain() == std::vector<float>{1, 2, 3, 4, 5, 6});
}

TEST_CASE("capture_write_input writes a mono tap from the last buffer",
          "[capture_write_input]") {
  // A single channel takes the interleaved path whatever the format flag says.
  capture_fixture fx(1, false);

  std::vector<float> device_input = {9.0f, 9.0f, 9.0f};
  std::vector<float> tap = {0.1f, 0.2f, 0.3f};
  test_buffer_list list(2);
  list.set(0, device_input, 1);
  list.set(1, tap, 1);

  capture_write_input(fx.ctx, list.get());
  REQUIRE(fx.drain() == tap);
}

TEST_CASE("capture_write_input interleaves a non-interleaved tap",
          "[capture_write_input]") {
  capture_fixture fx(2, false);

  // The tap's per-channel buffers are the last ones in the list.
  std::vector<float> device_input = {9.0f, 9.0f, 9.0f};
  std::vector<float> left = {1.0f, 2.0f, 3.0f};
  std::vector<float> right = {4.0f, 5.0f, 6.0f};
  test_buffer_list list(3);
  list.set(0, device_input, 1);
  list.set(1, left, 1);
  list.set(2, right, 1);

  capture_write_input(fx.ctx, list.get());
  REQUIRE(fx.drain() == std::vector<float>{1, 4, 2, 5, 3, 6});
  REQUIRE(fx.overruns() == 0);
  REQUIRE(fx.malformed() == 0);
}

TEST_CASE("capture_write_input wraps around the end of the ring",
          "[capture_write_input]") {
  // Three free slots before the end, so six samples straddle it mid-frame.
  SECTION("interleaved") {
    capture_fixture fx(2, true);
    fx.advance(ring_size - 3);

    std::vector<float> tap = {1, 2, 3, 4, 5, 6};
    test_buffer_list list(1);
    list.set(0, tap, 2);

    capture_write_input(fx.ctx, list.get());
    REQUIRE(fx.drain() == tap);
  }

  SECTION("non-interleaved") {
    capture_fixture fx(2, false);
    fx.advance(ring_size - 3);

    std::vector<float> left = {1, 2, 3};
    std::vector<float> right = {4, 5, 6};
    test_buffer_list list(2);
    list.set(0, left, 1);
    list.set(1, right, 1);

    capture_write_input(fx.ctx, list.get());
    REQUIRE(fx.drain() == std::vector<float>{1, 4, 2, 5, 3, 6});
  }
}

TEST_CASE("capture_write_input writes nothing for an empty buffer",
          "[capture_write_input]") {
  capture_fixture fx(2, true);

  std::vector<float> samples = {1.0f, 2.0f};
  test_buffer_list list(1);
  list.set(0, samples, 2);
  list.get()->mBuffers[0].mDataByteSize = 0;

  capture_write_input(fx.ctx, list.get());
  REQUIRE(fx.drain().empty());
  REQUIRE(fx.overruns() == 0);
  REQUIRE(fx.malformed() == 0);
}

TEST_CASE("capture_write_input drops and counts malformed input",
          "[capture_write_input]") {
  std::vector<float> samples = {1.0f, 2.0f, 3.0f, 4.0f};
  std::vector<float> shorter = {1.0f, 2.0f};
  std::vector<float> odd = {1.0f, 2.0f, 3.0f};

  auto check_dropped = [](capture_fixture &fx, const AudioBufferList *in) {
    capture_write_input(fx.ctx, in);
    REQUIRE(fx.drain().empty());
    REQUIRE(fx.malformed() == 1);
    REQUIRE(fx.overruns() == 0);
  };

  SECTION("null buffer list") {
    capture_fixture fx(2, true);
    check_dropped(fx, nullptr);
  }

  SECTION("empty buffer list") {
    capture_fixture fx(2, true);
    test_buffer_list list(0);
    check_dropped(fx, list.get());
  }

  SECTION("zero channels in the context") {
    capture_fixture fx(0, true);
    test_buffer_list list(1);
    list.set(0, samples, 2);
    check_dropped(fx, list.get());
  }

  SECTION("interleaved buffer with no data pointer") {
    capture_fixture fx(2, true);
    test_buffer_list list(1);
    list.set(0, samples, 2);
    list.get()->mBuffers[0].mData = nullptr;
    check_dropped(fx, list.get());
  }

  SECTION("interleaved buffer with a different channel count") {
    capture_fixture fx(2, true);
    test_buffer_list list(1);
    list.set(0, samples, 4);
    check_dropped(fx, list.get());
  }

  SECTION("interleaved buffer ending in a partial frame") {
    capture_fixture fx(2, true);
    test_buffer_list list(1);
    list.set(0, odd, 2);
    check_dropped(fx, list.get());
  }

  SECTION("fewer buffers than non-interleaved channels") {
    capture_fixture fx(2, false);
    test_buffer_list list(1);
    list.set(0, samples, 1);
    check_dropped(fx, list.get());
  }

  SECTION("non-interleaved channels of different lengths") {
    capture_fixture fx(2, false);
    test_buffer_list list(2);
    list.set(0, samples, 1);
    list.set(1, shorter, 1);
    check_dropped(fx, list.get());
  }

  SECTION("non-interleaved channel with no data pointer") {
    capture_fixture fx(2, false);
    test_buffer_list list(2);
    list.set(0, samples, 1);
    list.set(1, samples, 1);
    list.get()->mBuffers[1].mData = nullptr;
    check_dropped(fx, list.get());
  }
}

TEST_CASE("capture_write_input drops a whole callback when the ring is full",
          "[capture_write_input]") {
  // Three free slots: not enough for two stereo frames, but enough for one
  // sample more than a frame, so a partial write would be possible.
  SECTION("interleaved") {
    capture_fixture fx(2, true);
    fx.fill_leaving(3);

    std::vector<float> tap = {1, 2, 3, 4};
    test_buffer_list list(1);
    list.set(0, tap, 2);

    capture_write_input(fx.ctx, list.get());
    REQUIRE(fx.overruns() == 1);
    REQUIRE(fx.malformed() == 0);
    REQUIRE(fx.ring().write_available() == 3);
    REQUIRE(fx.drain() == std::vector<float>(ring_size - 3, -1.0f));
  }

  SECTION("non-interleaved") {
    capture_fixture fx(2, false);
    fx.fill_leaving(3);

    std::vector<float> left = {1, 2};
    std::vector<float> right = {3, 4};
    test_buffer_list list(2);
    list.set(0, left, 1);
    list.set(1, right, 1);

    capture_write_input(fx.ctx, list.get());
    REQUIRE(fx.overruns() == 1);
    REQUIRE(fx.malformed() == 0);
    REQUIRE(fx.ring().write_available() == 3);
    REQUIRE(fx.drain() == std::vector<float>(ring_size - 3, -1.0f));
  }
}

TEST_CASE("capture_write_input recovers once the ring has room again",
          "[capture_write_input]") {
  capture_fixture fx(2, false);
  fx.fill_leaving(2);

  std::vector<float> left = {1, 2};
  std::vector<float> right = {3, 4};
  test_buffer_list list(2);
  list.set(0, left, 1);
  list.set(1, right, 1);

  capture_write_input(fx.ctx, list.get());
  REQUIRE(fx.overruns() == 1);

  REQUIRE(fx.drain().size() == ring_size - 2);
  capture_write_input(fx.ctx, list.get());
  REQUIRE(fx.overruns() == 1);
  REQUIRE(fx.drain() == std::vector<float>{1, 3, 2, 4});
}

TEST_CASE("capture_write_input keeps frames intact with a concurrent reader",
          "[capture_write_input]") {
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
    test_buffer_list list(2);
    for (std::size_t cb = 0; cb < callbacks; ++cb) {
      for (std::size_t f = 0; f < frames_per_callback; ++f) {
        const auto frame = cb * frames_per_callback + f;
        left[f] = static_cast<float>(2 * frame);
        right[f] = static_cast<float>(2 * frame + 1);
      }
      list.set(0, left, 1);
      list.set(1, right, 1);
      capture_write_input(fx.ctx, list.get());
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
  REQUIRE(fx.malformed() == 0);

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
