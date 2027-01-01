#include <filesystem>
#include <memory>
#include <vector>

#include <QString>
#include <QUrl>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "fake_capture_backend.h"
#include "recordingcontroller.h"
#include "timeformatter.h"
#include "wav_test_util.h"

namespace fs = std::filesystem;

namespace {
// Counts every signal a RecordingController emits.
struct signal_spy {
  int recordingChanges = 0;
  int permissionDenials = 0;
  int saveRequests = 0;
  std::vector<QString> errors;

  explicit signal_spy(scribe::RecordingController &controller) {
    QObject::connect(&controller,
                     &scribe::RecordingController::recordingChanged,
                     [this] { ++recordingChanges; });
    QObject::connect(&controller,
                     &scribe::RecordingController::permissionDenied,
                     [this] { ++permissionDenials; });
    QObject::connect(&controller, &scribe::RecordingController::saveRequested,
                     [this] { ++saveRequests; });
    QObject::connect(
        &controller, &scribe::RecordingController::errorOccurred,
        [this](const QString &message) { errors.push_back(message); });
  }
};

// A RecordingController wired to a fake backend, so the whole
// record -> stop -> save flow runs without audio hardware or permission.
struct fake_fixture {
  std::shared_ptr<fake_capture_state> backend =
      std::make_shared<fake_capture_state>();
  scribe::RecordingController controller{
      std::make_unique<fake_capture_backend>(backend)};
  signal_spy spy{controller};
};

QUrl local_url(const fs::path &path) {
  return QUrl::fromLocalFile(QString::fromStdString(path.string()));
}
} // namespace

TEST_CASE("RecordingController starts idle", "[recording_controller]") {
  fake_fixture f;

  REQUIRE_FALSE(f.controller.isRecording());
  REQUIRE(f.backend->start_calls == 0);
}

// The default constructor is the one QML uses; it creates the Core Audio
// backend. Everything else in this file uses the fake.
TEST_CASE("Default-constructed RecordingController starts idle",
          "[recording_controller][hardware]") {
  scribe::RecordingController controller;

  REQUIRE_FALSE(controller.isRecording());
}

TEST_CASE("startRecording starts capture when permission is authorized",
          "[recording_controller]") {
  fake_fixture f;
  f.backend->permission = scribe::permission_status::authorized;

  f.controller.startRecording();

  REQUIRE(f.controller.isRecording());
  REQUIRE(f.backend->capturing);
  REQUIRE(f.backend->permission_requests == 0);
  REQUIRE(f.spy.recordingChanges == 1);
  REQUIRE(f.spy.permissionDenials == 0);
  REQUIRE(f.spy.errors.empty());
}

TEST_CASE("startRecording reports denied or restricted permission",
          "[recording_controller]") {
  const scribe::permission_status status = GENERATE(
      scribe::permission_status::denied, scribe::permission_status::restricted);
  fake_fixture f;
  f.backend->permission = status;

  f.controller.startRecording();

  REQUIRE_FALSE(f.controller.isRecording());
  REQUIRE(f.backend->start_calls == 0);
  REQUIRE(f.backend->permission_requests == 0);
  REQUIRE(f.spy.permissionDenials == 1);
  REQUIRE(f.spy.recordingChanges == 0);
}

TEST_CASE("startRecording waits for an undetermined permission to be granted",
          "[recording_controller]") {
  fake_fixture f;
  f.backend->permission = scribe::permission_status::not_determined;

  f.controller.startRecording();

  // The system prompt is showing; nothing has started yet.
  REQUIRE(f.backend->permission_requests == 1);
  REQUIRE_FALSE(f.controller.isRecording());
  REQUIRE(f.backend->start_calls == 0);

  REQUIRE(f.backend->resolve_permission(scribe::permission_status::authorized));

  REQUIRE(f.controller.isRecording());
  REQUIRE(f.backend->capturing);
  REQUIRE(f.spy.recordingChanges == 1);
  REQUIRE(f.spy.permissionDenials == 0);
}

TEST_CASE("startRecording reports an undetermined permission that is refused",
          "[recording_controller]") {
  fake_fixture f;
  f.backend->permission = scribe::permission_status::not_determined;

  f.controller.startRecording();
  REQUIRE(f.backend->resolve_permission(scribe::permission_status::denied));

  REQUIRE_FALSE(f.controller.isRecording());
  REQUIRE(f.backend->start_calls == 0);
  REQUIRE(f.spy.permissionDenials == 1);
  REQUIRE(f.spy.recordingChanges == 0);
}

TEST_CASE("A permission answer after the controller is destroyed is ignored",
          "[recording_controller]") {
  auto backend = std::make_shared<fake_capture_state>();
  backend->permission = scribe::permission_status::not_determined;
  {
    scribe::RecordingController controller{
        std::make_unique<fake_capture_backend>(backend)};
    controller.startRecording();
    REQUIRE(backend->permission_requests == 1);
  }
  REQUIRE(backend->destroyed);

  // Exercises the QPointer guard: this must not touch the dead controller.
  REQUIRE(backend->resolve_permission(scribe::permission_status::authorized));
  REQUIRE(backend->start_calls == 0);
}

TEST_CASE("startRecording reports a backend that fails to start",
          "[recording_controller]") {
  fake_fixture f;
  f.backend->start_succeeds = false;

  f.controller.startRecording();

  REQUIRE_FALSE(f.controller.isRecording());
  REQUIRE(f.spy.errors.size() == 1);
  REQUIRE(f.spy.recordingChanges == 0);
}

TEST_CASE("startRecording while recording does nothing",
          "[recording_controller]") {
  fake_fixture f;
  f.controller.startRecording();

  f.controller.startRecording();

  REQUIRE(f.controller.isRecording());
  REQUIRE(f.backend->start_calls == 1);
  REQUIRE(f.spy.recordingChanges == 1);
}

TEST_CASE("stopRecording on an idle controller is a no-op",
          "[recording_controller]") {
  fake_fixture f;

  f.controller.stopRecording();

  REQUIRE_FALSE(f.controller.isRecording());
  REQUIRE(f.backend->stop_calls == 0);
  REQUIRE(f.spy.recordingChanges == 0);
  REQUIRE(f.spy.saveRequests == 0);
}

TEST_CASE("stopRecording stops capture and asks to save exactly once",
          "[recording_controller]") {
  fake_fixture f;
  f.controller.startRecording();

  f.controller.stopRecording();

  REQUIRE_FALSE(f.controller.isRecording());
  REQUIRE_FALSE(f.backend->capturing);
  REQUIRE(f.spy.recordingChanges == 2);
  REQUIRE(f.spy.saveRequests == 1);
  REQUIRE(f.spy.errors.empty());
}

TEST_CASE("stopRecording reports a backend that fails to stop",
          "[recording_controller]") {
  fake_fixture f;
  f.controller.startRecording();
  f.backend->stop_succeeds = false;

  f.controller.stopRecording();

  REQUIRE(f.controller.isRecording());
  REQUIRE(f.spy.errors.size() == 1);
  REQUIRE(f.spy.recordingChanges == 1);
  REQUIRE(f.spy.saveRequests == 0);

  // Let the controller's destructor stop cleanly.
  f.backend->stop_succeeds = true;
}

TEST_CASE("toggleRecording starts when idle and stops when recording",
          "[recording_controller]") {
  fake_fixture f;

  f.controller.toggleRecording();
  REQUIRE(f.controller.isRecording());
  REQUIRE(f.spy.saveRequests == 0);

  f.controller.toggleRecording();
  REQUIRE_FALSE(f.controller.isRecording());
  REQUIRE(f.spy.saveRequests == 1);
}

TEST_CASE("saveRecording writes what the backend captured",
          "[recording_controller]") {
  temp_file_guard temp("scribe_recording_controller_save.wav");
  fake_fixture f;
  const std::vector<float> samples = {0.25f, -0.25f, 0.5f, -0.5f};

  f.controller.startRecording();
  f.backend->push_format(8000.0, 2);
  f.backend->push_audio(samples);
  f.controller.stopRecording();

  REQUIRE(f.controller.saveRecording(local_url(temp.path)));
  REQUIRE(f.spy.errors.empty());

  const wav_contents wav = read_wav(temp.path);
  REQUIRE(wav.ok);
  REQUIRE(wav.header.num_channels == 2);
  REQUIRE(wav.header.sample_rate == 8000);
  REQUIRE(wav.samples == samples);
}

TEST_CASE("saveRecording rejects non-local URLs", "[recording_controller]") {
  fake_fixture f;

  REQUIRE_FALSE(
      f.controller.saveRecording(QUrl("https://example.com/capture.wav")));
  REQUIRE(f.spy.errors.size() == 1);
}

TEST_CASE("saveRecording reports write failures", "[recording_controller]") {
  fake_fixture f;
  const fs::path missing =
      fs::temp_directory_path() / "scribe-missing-dir" / "capture.wav";
  REQUIRE_FALSE(fs::exists(missing.parent_path()));

  REQUIRE_FALSE(f.controller.saveRecording(local_url(missing)));
  REQUIRE(f.spy.errors.size() == 1);
}

TEST_CASE("TimeFormatter forwards to format_to_minutes", "[time_formatter]") {
  REQUIRE(scribe::TimeFormatter::toMinutes(0) == "0:00.000");
  REQUIRE(scribe::TimeFormatter::toMinutes(61050) == "1:01.050");
  REQUIRE(scribe::TimeFormatter::toMinutes(-5) == "0:00.000");
}
