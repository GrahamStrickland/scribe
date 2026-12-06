/**
 * @file fake_capture_backend.h
 * @brief Scriptable `capture_backend` for tests that must run without audio
 * hardware or capture permission.
 */
#ifndef FAKE_CAPTURE_BACKEND_H
#define FAKE_CAPTURE_BACKEND_H

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>

#include "capturebackend.h"

/**
 * @struct fake_capture_state
 * @brief The script for, and the observations from, a `fake_capture_backend`.
 *
 * The backend is handed to its owner as a `std::unique_ptr`, so a test cannot
 * keep using it directly. The test shares this state with the backend instead,
 * and it stays valid after the backend has been destroyed.
 */
struct fake_capture_state {
  // --- Script: set these before exercising the code under test. ---

  /// Returned by `permission()`.
  permission_status permission = permission_status::authorized;
  /// If set, `request_permission()` resolves immediately with this value.
  /// Otherwise the request stays pending until `resolve_permission()`.
  std::optional<permission_status> request_result;
  bool start_succeeds = true;
  bool stop_succeeds = true;
  std::string start_error = "fake start failure";
  std::string stop_error = "fake stop failure";

  // --- Observations. ---

  int permission_requests = 0;
  int start_calls = 0;
  int stop_calls = 0;
  bool capturing = false;
  bool destroyed = false;
  /// Whether capture was still running when the backend was destroyed.
  bool capturing_when_destroyed = false;

  // --- Drive the backend the way the system would. ---

  /// Answer a pending permission request, as the system prompt would.
  /// @return `false` if no request was pending.
  bool resolve_permission(permission_status result) {
    if (!pending_request) {
      return false;
    }
    permission = result;
    auto done = std::exchange(pending_request, nullptr);
    done(result);
    return true;
  }

  /// Report the capture format, as the real backend does once per start.
  void push_format(double sample_rate, uint32_t channels) {
    if (format_callback) {
      format_callback(sample_rate, channels);
    }
  }

  /// Deliver a block of interleaved samples. Like the real backend, nothing
  /// is delivered unless capture is running.
  void push_audio(std::span<const float> samples) {
    if (capturing && audio_callback) {
      audio_callback(samples);
    }
  }

  /// End the capture from the system side (see TODO 1.3).
  void interrupt(std::string reason) {
    capturing = false;
    if (interrupted_callback) {
      interrupted_callback(std::move(reason));
    }
  }

  // --- Owned by the backend; tests should not need to touch these. ---

  std::function<void(permission_status)> pending_request;
  std::function<void(double, uint32_t)> format_callback;
  std::function<void(std::span<const float>)> audio_callback;
  std::function<void(std::string)> interrupted_callback;
};

/**
 * @class fake_capture_backend
 * @brief `capture_backend` whose behaviour is scripted by a shared
 * `fake_capture_state`.
 */
class fake_capture_backend : public capture_backend {
public:
  explicit fake_capture_backend(std::shared_ptr<fake_capture_state> state)
      : m_state(std::move(state)) {}

  ~fake_capture_backend() override {
    m_state->destroyed = true;
    m_state->capturing_when_destroyed = m_state->capturing;
    m_state->capturing = false;
    // The consumer callbacks point into the owner, which is going away. A
    // pending permission request is kept: the real system prompt can also
    // resolve after its requester has been destroyed.
    m_state->format_callback = nullptr;
    m_state->audio_callback = nullptr;
    m_state->interrupted_callback = nullptr;
  }

  permission_status permission() override { return m_state->permission; }

  void
  request_permission(std::function<void(permission_status)> done) override {
    ++m_state->permission_requests;
    if (m_state->request_result) {
      m_state->permission = *m_state->request_result;
      if (done) {
        done(*m_state->request_result);
      }
      return;
    }
    m_state->pending_request = std::move(done);
  }

  bool start(std::string &error) override {
    ++m_state->start_calls;
    if (!m_state->start_succeeds) {
      error = m_state->start_error;
      return false;
    }
    m_state->capturing = true;
    return true;
  }

  bool stop(std::string &error) override {
    ++m_state->stop_calls;
    if (!m_state->stop_succeeds) {
      error = m_state->stop_error;
      return false;
    }
    m_state->capturing = false;
    return true;
  }

  void on_format(std::function<void(double sample_rate, uint32_t channels)>
                     callback) override {
    m_state->format_callback = std::move(callback);
  }

  void on_audio(
      std::function<void(std::span<const float> samples)> callback) override {
    m_state->audio_callback = std::move(callback);
  }

  void
  on_interrupted(std::function<void(std::string reason)> callback) override {
    m_state->interrupted_callback = std::move(callback);
  }

private:
  std::shared_ptr<fake_capture_state> m_state;
};

#endif // FAKE_CAPTURE_BACKEND_H
