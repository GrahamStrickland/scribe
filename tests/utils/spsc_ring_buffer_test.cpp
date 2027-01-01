#include <atomic>
#include <cstdint>
#include <numeric>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "spsc_ring_buffer.h"

namespace {
// Values first, first + 1, ..., first + count - 1.
template <typename T> std::vector<T> sequence(T first, std::size_t count) {
  std::vector<T> values(count);
  std::iota(values.begin(), values.end(), first);
  return values;
}

// Reads everything currently in the ring.
template <typename T, std::size_t Size>
std::vector<T> read_all(scribe::spsc_ring_buffer<T, Size> &ring) {
  std::vector<T> out(Size);
  out.resize(ring.read(out.data(), out.size()));
  return out;
}
} // namespace

// Single-threaded tests
TEST_CASE("read() on an empty buffer returns zero and leaves the output alone",
          "[spsc_ring_buffer]") {
  scribe::spsc_ring_buffer<int, 8> ring;
  std::vector<int> out(4, -1);

  REQUIRE(ring.read(out.data(), out.size()) == 0);
  REQUIRE(out == std::vector<int>(4, -1));
  REQUIRE(ring.finished_reading());
}

TEST_CASE("write_available() tracks writes and reads", "[spsc_ring_buffer]") {
  scribe::spsc_ring_buffer<int, 8> ring;
  REQUIRE(ring.write_available() == 8);

  const auto values = sequence(0, 5);
  REQUIRE(ring.write(values.data(), values.size()));
  REQUIRE(ring.write_available() == 3);

  std::vector<int> out(2);
  REQUIRE(ring.read(out.data(), out.size()) == 2);
  REQUIRE(ring.write_available() == 5);
}

TEST_CASE("Capacity is exactly Size, and write() fails when full",
          "[spsc_ring_buffer]") {
  scribe::spsc_ring_buffer<int, 8> ring;

  const auto values = sequence(0, 8);
  REQUIRE(ring.write(values.data(), values.size()));
  REQUIRE(ring.write_available() == 0);

  const int extra = 99;
  REQUIRE_FALSE(ring.write(&extra, 1)); // full

  int val = -1;
  REQUIRE(ring.read(&val, 1) == 1);
  REQUIRE(val == 0);
  REQUIRE(ring.write(&extra, 1)); // one slot freed, so write() works again
}

TEST_CASE("write() that does not fit writes nothing", "[spsc_ring_buffer]") {
  scribe::spsc_ring_buffer<int, 8> ring;

  const auto first = sequence(0, 5);
  REQUIRE(ring.write(first.data(), first.size()));

  // Three slots are free; four items must be rejected as a whole, not
  // truncated to three.
  const auto second = sequence(100, 4);
  REQUIRE_FALSE(ring.write(second.data(), second.size()));
  REQUIRE(ring.write_available() == 3);
  REQUIRE(read_all(ring) == first);
}

TEST_CASE("write() of more than Size items fails on an empty buffer",
          "[spsc_ring_buffer]") {
  scribe::spsc_ring_buffer<int, 8> ring;

  const auto values = sequence(0, 9);
  REQUIRE_FALSE(ring.write(values.data(), values.size()));
  REQUIRE(ring.write_available() == 8);
  REQUIRE(ring.finished_reading());
}

TEST_CASE("write() and read() of zero items succeed and change nothing",
          "[spsc_ring_buffer]") {
  scribe::spsc_ring_buffer<int, 8> ring;

  REQUIRE(ring.write(nullptr, 0));
  REQUIRE(ring.write_available() == 8);
  REQUIRE(ring.finished_reading());

  const auto values = sequence(0, 3);
  REQUIRE(ring.write(values.data(), values.size()));
  REQUIRE(ring.read(nullptr, 0) == 0);
  REQUIRE(read_all(ring) == values);
}

TEST_CASE("Items come out in the order they went in", "[spsc_ring_buffer]") {
  scribe::spsc_ring_buffer<int, 8> ring;

  const auto first = sequence(0, 3);
  const auto second = sequence(3, 2);
  REQUIRE(ring.write(first.data(), first.size()));
  REQUIRE(ring.write(second.data(), second.size()));

  REQUIRE(read_all(ring) == sequence(0, 5));
  REQUIRE(ring.finished_reading());
}

TEST_CASE("read() returns at most max items and keeps the rest",
          "[spsc_ring_buffer]") {
  scribe::spsc_ring_buffer<int, 8> ring;

  const auto values = sequence(0, 6);
  REQUIRE(ring.write(values.data(), values.size()));

  std::vector<int> out(4, -1);
  REQUIRE(ring.read(out.data(), 4) == 4);
  REQUIRE(out == sequence(0, 4));

  // Asking for more than is stored returns only what is there.
  out.assign(4, -1);
  REQUIRE(ring.read(out.data(), 4) == 2);
  REQUIRE(out == std::vector<int>{4, 5, -1, -1});
  REQUIRE(ring.finished_reading());
}

TEST_CASE("Bulk writes and reads that straddle the end of the storage wrap "
          "around correctly",
          "[spsc_ring_buffer]") {
  scribe::spsc_ring_buffer<int, 8> ring;

  // Move both indices to slot 6, so the next write covers slots 6, 7, 0, 1, 2.
  const auto filler = sequence(-6, 6);
  REQUIRE(ring.write(filler.data(), filler.size()));
  REQUIRE(read_all(ring) == filler);

  const auto values = sequence(0, 5);
  REQUIRE(ring.write(values.data(), values.size()));
  REQUIRE(read_all(ring) == values);
}

TEST_CASE("Many writes and reads past the end of the buffer wrap around "
          "correctly",
          "[spsc_ring_buffer]") {
  scribe::spsc_ring_buffer<int, 8> ring;

  // Chunk sizes 1..7 don't divide 8, so the boundary falls at every offset.
  int next = 0;
  for (int round = 0; round < 100; ++round) {
    const auto values = sequence(next, static_cast<std::size_t>(round % 7) + 1);
    next += static_cast<int>(values.size());
    REQUIRE(ring.write(values.data(), values.size()));
    REQUIRE(read_all(ring) == values);
  }
}

TEST_CASE("reserve_write() splits the region at the end of the storage",
          "[spsc_ring_buffer]") {
  scribe::spsc_ring_buffer<int, 8> ring;

  SECTION("contiguous when it fits before the end") {
    decltype(ring)::write_region region{};
    REQUIRE(ring.reserve_write(5, region));
    REQUIRE(region.first_size == 5);
    REQUIRE(region.second_size == 0);
  }

  SECTION("split when it straddles the end") {
    const auto filler = sequence(0, 6);
    REQUIRE(ring.write(filler.data(), filler.size()));
    REQUIRE(read_all(ring) == filler);

    decltype(ring)::write_region region{};
    REQUIRE(ring.reserve_write(5, region));
    REQUIRE(region.first_size == 2);
    REQUIRE(region.second_size == 3);

    // operator[] maps a logical index onto whichever part holds it.
    for (std::size_t i = 0; i < 5; ++i) {
      region[i] = static_cast<int>(10 + i);
    }
    REQUIRE(region.first[0] == 10);
    REQUIRE(region.first[1] == 11);
    REQUIRE(region.second[0] == 12);
    REQUIRE(region.second[2] == 14);

    ring.commit_write(5);
    REQUIRE(read_all(ring) == sequence(10, 5));
  }
}

TEST_CASE("reserve_write() fails without reserving when the items do not fit",
          "[spsc_ring_buffer]") {
  scribe::spsc_ring_buffer<int, 8> ring;

  const auto values = sequence(0, 6);
  REQUIRE(ring.write(values.data(), values.size()));

  decltype(ring)::write_region region{};
  REQUIRE_FALSE(ring.reserve_write(3, region));
  REQUIRE(ring.write_available() == 2);
  REQUIRE(read_all(ring) == values);
}

TEST_CASE("Reserved items are not readable until commit_write()",
          "[spsc_ring_buffer]") {
  scribe::spsc_ring_buffer<int, 8> ring;

  decltype(ring)::write_region region{};
  REQUIRE(ring.reserve_write(3, region));
  for (std::size_t i = 0; i < 3; ++i) {
    region[i] = static_cast<int>(i);
  }

  int val = -1;
  REQUIRE(ring.read(&val, 1) == 0);
  REQUIRE(ring.finished_reading());

  ring.commit_write(3);
  REQUIRE(read_all(ring) == sequence(0, 3));
}

TEST_CASE("finished_reading() changes state correctly", "[spsc_ring_buffer]") {
  scribe::spsc_ring_buffer<int, 8> ring;

  REQUIRE(ring.finished_reading());
  for (int i = 0; i < 8 * 10; ++i) {
    REQUIRE(ring.write(&i, 1));
    REQUIRE_FALSE(ring.finished_reading());
    int val = -1;
    REQUIRE(ring.read(&val, 1) == 1);
    REQUIRE(ring.finished_reading());
  }
}

// Multi-threaded tests
TEST_CASE("SPSC ring buffer write then read returns the same samples",
          "[spsc_ring_buffer]") {
  constexpr std::size_t num_samples = 1024;
  constexpr std::size_t chunk = 16;
  scribe::spsc_ring_buffer<float, 128> ring;

  std::vector<float> samples;
  for (std::size_t i = 0; i < num_samples; i++) {
    samples.push_back(0.1f * static_cast<float>(i));
  }
  std::vector<float> samples_read;

  std::atomic<bool> done{false};

  auto producer = [&]() {
    for (std::size_t i = 0; i < num_samples;) {
      if (ring.write(samples.data() + i, chunk)) {
        i += chunk;
      } else {
        std::this_thread::yield(); // ring full, spin
      }
    }
    done.store(true, std::memory_order_release);
  };

  auto consumer = [&]() {
    std::vector<float> buf(chunk);
    auto drain = [&]() {
      std::size_t n = ring.read(buf.data(), buf.size());
      samples_read.insert(samples_read.end(), buf.begin(),
                          buf.begin() + static_cast<std::ptrdiff_t>(n));
      return n;
    };
    while (true) {
      if (drain() > 0) {
        continue;
      }
      if (done.load(std::memory_order_acquire)) {
        while (drain() > 0) {
        }
        break;
      }
      std::this_thread::yield(); // ring empty, spin
    }
  };

  std::thread t1(producer);
  std::thread t2(consumer);
  t1.join();
  t2.join();

  REQUIRE(ring.finished_reading());
  REQUIRE(samples == samples_read);
}

TEST_CASE("Every message arrives exactly once and in order across threads",
          "[spsc_ring_buffer]") {
  // Many more messages than slots, so the producer regularly finds the ring
  // full and the indices wrap around thousands of times. Chunk sizes vary on
  // both sides so writes and reads straddle the end at every offset.
  constexpr uint64_t num_messages = 100'000;
  scribe::spsc_ring_buffer<uint64_t, 8> ring;

  std::atomic<bool> done{false};

  // Catch2 assertions aren't thread-safe, so the consumer records what it
  // sees and the assertions run on the main thread after join().
  std::size_t received = 0;
  bool out_of_order = false;
  uint64_t first_bad_value = 0;
  std::size_t first_bad_index = 0;

  auto producer = [&]() {
    uint64_t next = 0;
    std::size_t round = 0;
    while (next < num_messages) {
      const auto count = std::min<uint64_t>(round % 7 + 1, num_messages - next);
      const auto values = sequence(next, count);
      if (ring.write(values.data(), values.size())) {
        next += count;
        ++round;
      } else {
        std::this_thread::yield(); // ring full, spin
      }
    }
    done.store(true, std::memory_order_release);
  };

  auto check = [&](uint64_t val) {
    if (!out_of_order && val != received) {
      out_of_order = true;
      first_bad_value = val;
      first_bad_index = received;
    }
    ++received;
  };

  auto consumer = [&]() {
    std::vector<uint64_t> buf(5);
    std::size_t round = 0;
    auto drain = [&]() {
      std::size_t n = ring.read(buf.data(), round++ % 5 + 1);
      for (std::size_t i = 0; i < n; ++i) {
        check(buf[i]);
      }
      return n;
    };
    while (true) {
      if (drain() > 0) {
        continue;
      }
      if (done.load(std::memory_order_acquire)) {
        // The producer has finished, so anything left is the tail.
        while (drain() > 0) {
        }
        break;
      }
      std::this_thread::yield(); // ring empty, spin
    }
  };

  std::thread t1(producer);
  std::thread t2(consumer);
  t1.join();
  t2.join();

  INFO("first out-of-order value " << first_bad_value << " at index "
                                   << first_bad_index);
  REQUIRE_FALSE(out_of_order);
  REQUIRE(received == num_messages);
  REQUIRE(ring.finished_reading());
}
