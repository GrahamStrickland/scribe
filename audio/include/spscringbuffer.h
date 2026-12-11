/*
 * See https://github.com/vasusharma7/kernel_net/blob/master/ring_buffer.cc and
 * https://docs.kernel.org/trace/ring-buffer-design.html
 */
#ifndef SPSC_RING_BUFFER_H
#define SPSC_RING_BUFFER_H

#include <algorithm>
#include <atomic>
#include <vector>

/**
 * @class spsc_ring_buffer
 * @brief Handles reads and writes without locking to a single, contiguous
 * buffer, only suitable for calling from a single consumer and a single
 * producer.
 */
template <typename T, std::size_t Size> class spsc_ring_buffer {
  static_assert((Size & (Size - 1)) == 0, "Size must be a power of 2");

public:
  spsc_ring_buffer() : m_buffer(Size) {}

  /*
   * @brief Storage for `count` items, possibly split across the end of the
   * buffer.
   */
  struct write_region {
    T *m_first;
    std::size_t m_first_size;
    T *m_second;
    std::size_t m_second_size;

    T &operator[](std::size_t i) {
      return i < m_first_size ? m_first[i] : m_second[i - m_first_size];
    }
  };

  /*
   * @brief Free slots, as seen by the producer. Only grows between this call
   * and the producer's next write, so the result is safe to act on.
   */
  std::size_t write_available() const {
    const std::size_t w = m_write_idx.load(std::memory_order_relaxed);
    const std::size_t r = m_read_idx.load(std::memory_order_acquire);

    return Size - (w - r);
  }

  /*
   * @brief Producer only.
   * Fill the region, then call `commit_write(count)`.
   * @return false and reserving nothing if `count` items do not fit, otherwise
   * true
   */
  bool reserve_write(std::size_t count, write_region &region) {
    if (count > write_available()) {
      return false;
    }

    const std::size_t start =
        m_write_idx.load(std::memory_order_relaxed) & (Size - 1);
    const std::size_t first = std::min(count, Size - start);

    region = {m_buffer.data() + start, first, m_buffer.data(), count - first};

    return true;
  }

  /*
   * @brief Producer only. Publishes items filled in after `reserve_write()`.
   * @param count Length of write to commit.
   */
  void commit_write(std::size_t count) {
    m_write_idx.store(m_write_idx.load(std::memory_order_relaxed) + count,
                      std::memory_order_release);
  }

  /*
   * @brief Producer only. Writes all `count` items or none.
   * @return false if no items were written, else true.
   */
  bool write(const T *items, std::size_t count) {
    write_region region;
    if (!reserve_write(count, region)) {
      return false;
    }

    std::copy_n(items, region.m_first_size, region.m_first);
    std::copy_n(items + region.m_first_size, region.m_second_size,
                region.m_second);
    commit_write(count);

    return true;
  }

  /*
   * @brief Consumer only and reads up to `max` items.
   * @returns and returns how many were read.
   */
  std::size_t read(T *items, std::size_t max) {
    const std::size_t r = m_read_idx.load(std::memory_order_relaxed);
    const std::size_t w = m_write_idx.load(std::memory_order_acquire);
    const std::size_t count = std::min(max, w - r);
    const std::size_t start = r & (Size - 1);
    const std::size_t first = std::min(count, Size - start);

    std::copy_n(m_buffer.data() + start, first, items);
    std::copy_n(m_buffer.data(), count - first, items + first);
    m_read_idx.store(r + count, std::memory_order_release);

    return count;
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
