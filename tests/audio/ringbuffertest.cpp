#include <thread>

#include <catch2/catch_test_macros.hpp>

#include "spscringbuffer.h"

#define CPU_PAUSE() asm volatile("yield" ::: "memory")

static constexpr std::size_t RING_SIZE = 4096;

TEST_CASE("SPSC ring buffer reads and writes from different threads",
          "[audio]") {
  spsc_ring_buffer<uint64_t, RING_SIZE> ring;
  std::size_t num_messages = 100;

  std::atomic<bool> done{false};

  auto producer = [&]() {
    for (std::size_t i = 0; i < num_messages;) {
      if (ring.push(i)) {
        ++i;
      } else {
        CPU_PAUSE(); // ring full, spin
      }
    }
    done.store(true, std::memory_order_release);
  };

  auto consumer = [&]() {
    uint64_t val;
    while (true) {
      if (ring.pop(val)) {
        // got a value
      } else if (done.load(std::memory_order_acquire)) {
        while (ring.pop(val))
          ; // drain remaining
        break;
      } else {
        CPU_PAUSE(); // ring empty, spin
      }
    }
  };

  std::thread t1(producer);
  std::thread t2(consumer);
  t1.join();
  t2.join();
}
