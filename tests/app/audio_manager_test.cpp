#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "audio_manager.h"
#include "fake_capture_backend.h"
#include "permission_status.h"
#include "wav_test_util.h"

namespace {
// An audio_manager wired to a fake backend, plus the state that scripts and
// observes that backend.
struct fake_fixture {
  std::shared_ptr<fake_capture_state> backend =
      std::make_shared<fake_capture_state>();
  scribe::audio_manager manager{
      std::make_unique<fake_capture_backend>(backend)};
};

bool is_valid_permission_status(scribe::permission_status status) {
  switch (status) {
  case scribe::permission_status::not_determined:
  case scribe::permission_status::denied:
  case scribe::permission_status::authorized:
  case scribe::permission_status::restricted:
    return true;
  default:
    return false;
  }
}
} // namespace

// ---------------------------------------------------------------------------
// Wiring tests. These use the fake backend, so they need neither audio
// hardware nor capture permission and always run in CI.
// ---------------------------------------------------------------------------

TEST_CASE("permission reports the backend's status", "[audio_manager]") {
  const scribe::permission_status status = GENERATE(
      scribe::permission_status::authorized, scribe::permission_status::denied,
      scribe::permission_status::not_determined,
      scribe::permission_status::restricted);
  fake_fixture f;
  f.backend->permission = status;

  REQUIRE(f.manager.permission() == status);
}

TEST_CASE("request_permission forwards the backend's answer",
          "[audio_manager]") {
  fake_fixture f;
  f.backend->permission = scribe::permission_status::not_determined;
  std::vector<scribe::permission_status> results;

  f.manager.request_permission(
      [&](scribe::permission_status result) { results.push_back(result); });

  // The answer arrives later, as it does from the system prompt.
  REQUIRE(f.backend->permission_requests == 1);
  REQUIRE(results.empty());

  REQUIRE(f.backend->resolve_permission(scribe::permission_status::authorized));
  REQUIRE(results == std::vector{scribe::permission_status::authorized});
  REQUIRE(f.manager.permission() == scribe::permission_status::authorized);
}

TEST_CASE("start_capture starts the backend", "[audio_manager]") {
  fake_fixture f;

  REQUIRE(f.manager.start_capture());
  REQUIRE(f.backend->start_calls == 1);
  REQUIRE(f.backend->capturing);
}

TEST_CASE("start_capture reports a backend failure", "[audio_manager]") {
  fake_fixture f;
  f.backend->start_succeeds = false;

  REQUIRE_FALSE(f.manager.start_capture());
  REQUIRE_FALSE(f.backend->capturing);
}

TEST_CASE("stop_capture on an idle manager succeeds", "[audio_manager]") {
  fake_fixture f;

  REQUIRE(f.manager.stop_capture());
}

TEST_CASE("stop_capture reports a backend failure", "[audio_manager]") {
  fake_fixture f;
  REQUIRE(f.manager.start_capture());
  f.backend->stop_succeeds = false;

  REQUIRE_FALSE(f.manager.stop_capture());
  REQUIRE(f.backend->capturing);

  // Let the manager's destructor stop cleanly.
  f.backend->stop_succeeds = true;
}

TEST_CASE("start_capture and stop_capture round-trip and are idempotent",
          "[audio_manager]") {
  fake_fixture f;

  REQUIRE(f.manager.start_capture());
  REQUIRE(f.manager.start_capture());
  REQUIRE(f.backend->capturing);

  REQUIRE(f.manager.stop_capture());
  REQUIRE(f.manager.stop_capture());
  REQUIRE_FALSE(f.backend->capturing);
}

TEST_CASE("write_captured_audio writes the backend's format and samples",
          "[audio_manager]") {
  temp_file_guard temp("scribe_audio_manager_write.wav");
  fake_fixture f;
  const std::vector<float> first = {0.1f, -0.1f, 0.2f, -0.2f};
  const std::vector<float> second = {0.3f, -0.3f};

  REQUIRE(f.manager.start_capture());
  f.backend->push_format(8000.0, 2);
  f.backend->push_audio(first);
  f.backend->push_audio(second);
  REQUIRE(f.manager.stop_capture());

  std::string error;
  REQUIRE(f.manager.write_captured_audio(temp.path.string(), error));
  REQUIRE(error.empty());

  const wav_contents wav = read_wav(temp.path);
  REQUIRE(wav.ok);
  REQUIRE(wav.header.audio_format == 3);
  REQUIRE(wav.header.num_channels == 2);
  REQUIRE(wav.header.sample_rate == 8000);
  REQUIRE(wav.header.bits_per_sample == 32);
  REQUIRE(wav.header.block_align == 8);
  REQUIRE(wav.header.byte_rate == 64000);
  REQUIRE(wav.header.sub_chunk2_size == 6 * sizeof(float));
  REQUIRE(wav.header.chunk_size == 36 + 6 * sizeof(float));
  REQUIRE(wav.samples ==
          std::vector<float>{0.1f, -0.1f, 0.2f, -0.2f, 0.3f, -0.3f});
}

TEST_CASE("write_captured_audio reports a write failure", "[audio_manager]") {
  fake_fixture f;
  const std::filesystem::path missing = std::filesystem::temp_directory_path() /
                                        "scribe-missing-dir" / "capture.wav";
  REQUIRE_FALSE(std::filesystem::exists(missing.parent_path()));

  std::string error;
  REQUIRE_FALSE(f.manager.write_captured_audio(missing.string(), error));
  REQUIRE_FALSE(error.empty());
}

TEST_CASE("A second recording does not contain the first", "[audio_manager]") {
  temp_file_guard temp("scribe_audio_manager_second.wav");
  fake_fixture f;
  const std::vector<float> first = {0.1f, 0.2f, 0.3f};
  const std::vector<float> second = {0.9f, 0.8f};

  REQUIRE(f.manager.start_capture());
  f.backend->push_format(8000.0, 1);
  f.backend->push_audio(first);
  REQUIRE(f.manager.stop_capture());

  REQUIRE(f.manager.start_capture());
  f.backend->push_format(8000.0, 1);
  f.backend->push_audio(second);
  REQUIRE(f.manager.stop_capture());

  std::string error;
  REQUIRE(f.manager.write_captured_audio(temp.path.string(), error));
  REQUIRE(read_wav(temp.path).samples == second);
}

TEST_CASE("start_capture while already capturing keeps the captured audio",
          "[audio_manager]") {
  temp_file_guard temp("scribe_audio_manager_restart.wav");
  fake_fixture f;
  const std::vector<float> before = {0.1f, 0.2f};
  const std::vector<float> after = {0.3f, 0.4f};

  REQUIRE(f.manager.start_capture());
  f.backend->push_format(8000.0, 1);
  f.backend->push_audio(before);
  REQUIRE(f.manager.start_capture());
  f.backend->push_audio(after);
  REQUIRE(f.manager.stop_capture());

  std::string error;
  REQUIRE(f.manager.write_captured_audio(temp.path.string(), error));
  REQUIRE(read_wav(temp.path).samples ==
          std::vector<float>{0.1f, 0.2f, 0.3f, 0.4f});
}

TEST_CASE("A failed start_capture keeps the previous recording",
          "[audio_manager]") {
  temp_file_guard temp("scribe_audio_manager_failed_start.wav");
  fake_fixture f;
  const std::vector<float> samples = {0.5f, 0.6f};

  REQUIRE(f.manager.start_capture());
  f.backend->push_format(8000.0, 1);
  f.backend->push_audio(samples);
  REQUIRE(f.manager.stop_capture());

  f.backend->start_succeeds = false;
  REQUIRE_FALSE(f.manager.start_capture());

  std::string error;
  REQUIRE(f.manager.write_captured_audio(temp.path.string(), error));
  REQUIRE(read_wav(temp.path).samples == samples);
}

TEST_CASE("Audio delivered while stopped is not recorded", "[audio_manager]") {
  temp_file_guard temp("scribe_audio_manager_stopped.wav");
  fake_fixture f;
  const std::vector<float> samples = {0.5f, 0.6f};
  const std::vector<float> late = {0.7f};

  REQUIRE(f.manager.start_capture());
  f.backend->push_format(8000.0, 1);
  f.backend->push_audio(samples);
  REQUIRE(f.manager.stop_capture());
  f.backend->push_audio(late);

  std::string error;
  REQUIRE(f.manager.write_captured_audio(temp.path.string(), error));
  REQUIRE(read_wav(temp.path).samples == samples);
}

TEST_CASE("Destroying audio_manager while capturing stops the backend first",
          "[audio_manager]") {
  auto backend = std::make_shared<fake_capture_state>();
  {
    scribe::audio_manager manager{
        std::make_unique<fake_capture_backend>(backend)};
    REQUIRE(manager.start_capture());
  }

  REQUIRE(backend->destroyed);
  REQUIRE(backend->stop_calls == 1);
  REQUIRE_FALSE(backend->capturing_when_destroyed);
}

// ---------------------------------------------------------------------------
// Real-hardware tests. These use the default constructor, which creates the
// Core Audio backend, and skip where capture permission is not granted.
// request_permission() is not covered here: it only resolves once the user
// answers the interactive system prompt.
// ---------------------------------------------------------------------------

TEST_CASE("Core Audio backend reports a valid permission status",
          "[audio_manager][hardware]") {
  scribe::audio_manager manager;

  REQUIRE(is_valid_permission_status(manager.permission()));
}

TEST_CASE("Core Audio backend fails to start without capture permission",
          "[audio_manager][hardware]") {
  scribe::audio_manager manager;

  if (manager.permission() == scribe::permission_status::authorized) {
    SKIP("Permission is granted, so start_capture() is expected to succeed; "
         "that path is covered by the round-trip test.");
  }

  REQUIRE_FALSE(manager.start_capture());
}

TEST_CASE("Core Audio backend records and writes a WAV file",
          "[audio_manager][hardware]") {
  temp_file_guard temp("scribe_audio_manager_hardware.wav");
  scribe::audio_manager manager;

  if (manager.permission() != scribe::permission_status::authorized) {
    SKIP("start_capture() requires audio capture permission, which cannot be "
         "granted in a non-interactive environment such as CI.");
  }

  REQUIRE(manager.start_capture());
  REQUIRE(manager.start_capture());
  REQUIRE(manager.stop_capture());
  REQUIRE(manager.stop_capture());

  std::string error;
  REQUIRE(manager.write_captured_audio(temp.path.string(), error));

  const wav_contents wav = read_wav(temp.path);
  REQUIRE(wav.ok);
  REQUIRE(wav.header.audio_format == 3);
  REQUIRE(wav.header.bits_per_sample == 32);
}
