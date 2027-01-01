#include <chrono>
#include <string>

#include "capture_context.h"
#include "capture_drain.h"
#include "logging.h"

namespace scribe {
constexpr std::size_t base_drain_frames = 8192;
constexpr std::chrono::duration drain_interval = std::chrono::milliseconds(50);

void capture_drain::start(consumer on_audio) {
  stop();
  m_on_audio = std::move(on_audio);
  m_buffer.assign(base_drain_frames * m_ctx.channels, 0.0f);
  m_stopping = false;
  m_prev_overruns = 0;
  m_prev_malformed = 0;
  m_thread = std::thread([this] { run(); });
}

void capture_drain::stop() {
  if (!m_thread.joinable()) {
    return;
  }

  {
    std::lock_guard lock(m_mutex);
    m_stopping = true;
  }

  m_wake.notify_one();
  m_thread.join();
}

void capture_drain::run() {
  std::unique_lock lock(m_mutex);

  while (true) {
    // Read before draining, so there is always one full drain after stop().
    const bool stopping = m_stopping;
    lock.unlock();
    drain();

    if (stopping) {
      return;
    }

    lock.lock();
    m_wake.wait_for(lock, drain_interval, [this] { return m_stopping; });
  }
}

void capture_drain::drain() {
  while (std::size_t n = m_ctx.ring->read(m_buffer.data(), m_buffer.size())) {
    m_on_audio(std::span<const float>(m_buffer.data(), n));
  }

  auto overruns = m_ctx.overruns.load(std::memory_order_acquire);
  auto malformed = m_ctx.malformed.load(std::memory_order_acquire);
  if (overruns > 0 && overruns != m_prev_overruns) {
    scribe::log("capture_drain",
                std::to_string(overruns - m_prev_overruns) +
                    " overruns encountered.",
                scribe::log_level::error);
    m_prev_overruns = overruns;
  }

  if (malformed > 0 && malformed != m_prev_malformed) {
    scribe::log("capture_drain",
                std::to_string(malformed - m_prev_malformed) +
                    " malformed inputs encountered.",
                scribe::log_level::error);
    m_prev_malformed = malformed;
  }
}
} // end namespace scribe
