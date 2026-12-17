#ifndef SPSC_RING_BUFFER_H
#define SPSC_RING_BUFFER_H

#include <algorithm>
#include <atomic>
#include <vector>

namespace scribe {
/// Handles reads and writes without locking to a single, contiguous
/// buffer, only suitable for calling from a single consumer and a single
/// producer.
template <typename T, std::size_t Size> class spsc_ring_buffer {
  static_assert((Size & (Size - 1)) == 0, "Size must be a power of 2");

public:
  spsc_ring_buffer() : m_buffer(Size) {}

  /// Storage for `count` items, possibly split across the end of the buffer.
  struct write_region {
    T *first;
    std::size_t first_size;
    T *second;
    std::size_t second_size;

    T &operator[](std::size_t i) {
      return i < first_size ? first[i] : second[i - first_size];
    }
  };

  /// Returns free slots, as seen by the producer. Only grows between this call
  /// and the producer's next write, so the result is safe to act on.
  [[nodiscard]] std::size_t write_available() const {
    const std::size_t w = m_write_idx.load(std::memory_order_relaxed);
    const std::size_t r = m_read_idx.load(std::memory_order_acquire);

    return Size - (w - r);
  }

  /// Reserves a region for writing.
  /// Fill the region, then call `commit_write(count)`.
  ///
  /// Thread: producer only.
  ///
  /// @return false and reserving nothing if `count` items do not fit, otherwise
  /// true
  [[nodiscard]] bool reserve_write(std::size_t count, write_region &region) {
    if (count > write_available()) {
      return false;
    }

    const std::size_t start =
        m_write_idx.load(std::memory_order_relaxed) & (Size - 1);
    const std::size_t first = std::min(count, Size - start);

    region = {m_buffer.data() + start, first, m_buffer.data(), count - first};

    return true;
  }

  /// Publishes items filled in after `reserve_write()`.
  ///
  /// Thread: producer only.
  ///
  /// @param count Length of write to commit.
  void commit_write(std::size_t count) {
    m_write_idx.store(m_write_idx.load(std::memory_order_relaxed) + count,
                      std::memory_order_release);
  }

  /// Writes all `count` items or none.
  ///
  /// Thread: producer only.
  ///
  /// @return false if no items were written, else true.
  [[nodiscard]] bool write(const T *items, std::size_t count) {
    write_region region;
    if (!reserve_write(count, region)) {
      return false;
    }

    std::copy_n(items, region.first_size, region.first);
    std::copy_n(items + region.first_size, region.second_size, region.second);
    commit_write(count);

    return true;
  }

  /// Consumer only and reads up to `max` items.
  ///
  /// @return How many were read.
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

  [[nodiscard]] bool finished_reading() {
    return m_write_idx.load() == m_read_idx.load();
  }

private:
  // alignas(64) prevents "False Sharing" in CPU caches
  alignas(64) std::atomic<std::size_t> m_write_idx{0};
  alignas(64) std::atomic<std::size_t> m_read_idx{0};

  // Contiguous memory layout
  std::vector<T> m_buffer;
};
#endif // SPSC_RING_BUFFER_H
} // end namespace scribe
