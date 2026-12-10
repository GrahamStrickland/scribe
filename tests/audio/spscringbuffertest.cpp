#include <atomic>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "spscringbuffer.h"

// Single-threaded tests
TEST_CASE("read() on an empty buffer fails and leaves the output alone",
          "[spsc_ring_buffer]") {
  spsc_ring_buffer<int, 8> ring;
  int val = -1;

  REQUIRE_FALSE(ring.read(val));
  REQUIRE(val == -1);
  REQUIRE(ring.finished_reading());
}

TEST_CASE("Capacity is exactly Size, and write() fails when full",
          "[spsc_ring_buffer]") {
  spsc_ring_buffer<int, 8> ring;

  for (int i = 0; i < 8; ++i)
    REQUIRE(ring.write(i));

  REQUIRE_FALSE(ring.write(99)); // full
  int val;
  REQUIRE(ring.read(val));
  REQUIRE(val == 0);
  REQUIRE(ring.write(8)); // one slot freed, so write() works again
}

TEST_CASE("Items come out in the order they went in", "[spsc_ring_buffer]") {
  spsc_ring_buffer<int, 8> ring;
  int val = -1;

  for (int i = 0; i < 5; ++i)
    ring.write(i);

  for (int i = 0; i < 5; ++i) {
    REQUIRE(ring.read(val));
    REQUIRE(val == i);
  }
  REQUIRE_FALSE(ring.read(val));
}

TEST_CASE("Write and read past the end of the buffer wrap around correctly",
          "[spsc_ring_buffer]") {
  spsc_ring_buffer<int, 8> ring;
  int val = -1;

  for (int i = 0; i < 8 * 10; ++i) {
    REQUIRE(ring.write(i));
    REQUIRE(ring.read(val));
    REQUIRE(val == i);
  }
}

TEST_CASE("finished_reading() changes state correctly", "[spsc_ring_buffer]") {
  spsc_ring_buffer<int, 8> ring;
  int val = -1;

  REQUIRE(ring.finished_reading());
  for (int i = 0; i < 8 * 10; ++i) {
    REQUIRE(ring.write(i));
    REQUIRE(!ring.finished_reading());
    REQUIRE(ring.read(val));
    REQUIRE(ring.finished_reading());
  }
}

// Multi-threaded tests
TEST_CASE("SPSC ring buffer write then read returns the same samples",
          "[spsc_ring_buffer]") {
  spsc_ring_buffer<float, 128> ring;
  std::size_t num_samples = 128;
  std::vector<float> samples;
  std::vector<float> samples_read;

  for (std::size_t i = 0; i < num_samples; i++) {
    samples.push_back(0.1 * i);
  }

  std::atomic<bool> done{false};

  auto producer = [&]() {
    for (std::size_t i = 0; i < num_samples;) {
      if (ring.write(samples[i])) {
        ++i;
      } else {
        std::this_thread::yield(); // ring full, spin
      }
    }
    done.store(true, std::memory_order_release);
  };

  auto consumer = [&]() {
    float val;
    while (true) {
      if (ring.read(val)) {
        samples_read.push_back(val);
      } else if (done.load(std::memory_order_acquire)) {
        while (ring.read(val)) {
          samples_read.push_back(val);
        }
        break;
      } else {
        std::this_thread::yield(); // ring empty, spin
      }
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
  // full and the indices wrap around thousands of times.
  constexpr std::size_t num_messages = 100'000;
  spsc_ring_buffer<uint64_t, 8> ring;

  std::atomic<bool> done{false};

  // Catch2 assertions aren't thread-safe, so the consumer records what it
  // sees and the assertions run on the main thread after join().
  std::size_t received = 0;
  bool out_of_order = false;
  uint64_t first_bad_value = 0;
  std::size_t first_bad_index = 0;

  auto producer = [&]() {
    for (uint64_t i = 0; i < num_messages;) {
      if (ring.write(i)) {
        ++i;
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
    uint64_t val;
    while (true) {
      if (ring.read(val)) {
        check(val);
      } else if (done.load(std::memory_order_acquire)) {
        // The producer has finished, so anything left is the tail.
        while (ring.read(val))
          check(val);
        break;
      } else {
        std::this_thread::yield(); // ring empty, spin
      }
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
