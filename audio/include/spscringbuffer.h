/*
 * See https://github.com/vasusharma7/kernel_net/blob/master/ring_buffer.cc and
 * https://docs.kernel.org/trace/ring-buffer-design.html
 */
#ifndef SPSC_RING_BUFFER_H
#define SPSC_RING_BUFFER_H

#include <atomic>
#include <vector>

template <typename T, std::size_t Size> class spsc_ring_buffer {
  static_assert((Size & (Size - 1)) == 0, "Size must be a power of 2");

public:
  spsc_ring_buffer() : m_buffer(Size) {}

  bool write(const T &item) {
    // memory_order_relaxed is fast because we just want the current value
    const std::size_t current_write =
        m_write_idx.load(std::memory_order_relaxed);
    const std::size_t next_write = current_write + 1;

    // Check if full (using acquire to synchronize with consumer)
    if (next_write - m_read_idx.load(std::memory_order_acquire) > Size) {
      return false; // Buffer is full
    }

    // Bitwise AND for fast wrap-around (requires Size to be power of 2)
    m_buffer[current_write & (Size - 1)] = item;

    // Release semantics ensure the data write is visible before the index
    // update
    m_write_idx.store(next_write, std::memory_order_release);

    return true;
  }

  bool read(T &item) {
    const std::size_t current_read = m_read_idx.load(std::memory_order_relaxed);

    // Check if empty
    if (current_read == m_write_idx.load(std::memory_order_acquire)) {
      return false; // Buffer is empty
    }

    item = m_buffer[current_read & (Size - 1)];
    m_read_idx.store(current_read + 1, std::memory_order_release);

    return true;
  }

  bool finished_reading() { return m_write_idx.load() == m_read_idx.load(); }

private:
  // alignas(64) prevents "False Sharing" in CPU caches
  alignas(64) std::atomic<std::size_t> m_write_idx{0};
  alignas(64) std::atomic<std::size_t> m_read_idx{0};

  // Contiguous memory layout
  std::vector<T> m_buffer;
};
#endif // SPSC_RING_BUFFER_H
