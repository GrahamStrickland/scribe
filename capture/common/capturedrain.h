#ifndef CAPTURE_DRAIN_H
#define CAPTURE_DRAIN_H

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <span>
#include <thread>
#include <vector>

namespace scribe {
struct capture_context;

class capture_drain {
public:
  using consumer = std::function<void(std::span<const float>)>;

  explicit capture_drain(capture_context &ctx) : m_ctx{ctx} {}
  ~capture_drain() { stop(); }

  // Set ctx.channels first
  void start(consumer on_audio);
  // Stop the producer first
  void stop();

private:
  void run();
  void drain();

  capture_context &m_ctx;
  consumer m_on_audio;
  std::vector<float> m_buffer;
  std::mutex m_mutex;
  std::condition_variable m_wake;
  bool m_stopping = false;
  std::thread m_thread;
  std::uint64_t m_prev_overruns = 0;
  std::uint64_t m_prev_malformed = 0;
};
} // end namespace scribe
#endif // CAPTURE_DRAIN_H
