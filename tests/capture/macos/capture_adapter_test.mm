#include <algorithm>
#include <cstddef>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "capture_adapter.h"
#include "capture_fixture.h"

namespace {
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
} // end namespace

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

  SECTION("more non-interleaved channels than supported") {
    capture_fixture fx(65, false);
    test_buffer_list list(65);
    for (UInt32 c = 0; c < 65; c++) {
      list.set(c, samples, 1);
    }
    check_dropped(fx, list.get());
  }
}
