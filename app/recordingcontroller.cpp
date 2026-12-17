#include <string>

#include <QPointer>

#include "logutil.h"
#include "recordingcontroller.h"

namespace scribe {
RecordingController::RecordingController(QObject *parent) : QObject(parent) {}

RecordingController::RecordingController(
    std::unique_ptr<capture_backend> backend, QObject *parent)
    : QObject(parent), m_audioManager(std::move(backend)) {}

bool RecordingController::isRecording() const { return m_recording; }

void RecordingController::toggleRecording() {
  if (m_recording) {
    stopRecording();
  } else {
    startRecording();
  }
}

void RecordingController::startRecording() {
  if (m_recording) {
    return;
  }

  const permission_status status = m_audioManager.permission();
  if (status == permission_status::authorized) {
    beginCapture();
    return;
  }
  if (status == permission_status::denied ||
      status == permission_status::restricted) {
    emit permissionDenied();
    return;
  }

  // NotDetermined: returns immediately; the result arrives on the main thread.
  // The controller may be destroyed while the system prompt is showing.
  QPointer<RecordingController> self(this);
  m_audioManager.request_permission([self](permission_status result) {
    if (!self) {
      return;
    }

    if (result == permission_status::authorized) {
      self->beginCapture();
    } else {
      emit self->permissionDenied();
    }
  });
}

void RecordingController::stopRecording() {
  if (!m_recording) {
    return;
  }

  if (!m_audioManager.stop_capture()) {
    emit errorOccurred(tr("Failed to stop recording."));
    return;
  }

  scribe::log("RecordingController", "Stopping recording");
  m_recording = false;
  emit recordingChanged();
  emit saveRequested();
}

bool RecordingController::saveRecording(const QUrl &fileUrl) {
  if (!fileUrl.isLocalFile()) {
    emit errorOccurred(tr("Recordings can only be saved to a local file."));
    return false;
  }

  std::string errorMessage;
  const std::filesystem::path path = fileUrl.toLocalFile().toStdU16String();
  if (!m_audioManager.write_captured_audio(path, errorMessage)) {
    emit errorOccurred(QString::fromStdString(errorMessage));
    return false;
  }

  return true;
}

void RecordingController::beginCapture() {
  if (!m_audioManager.start_capture()) {
    emit errorOccurred(tr("Failed to start recording."));
    return;
  }

  scribe::log("RecordingController",
              "Audio capture authorized - starting recording");
  m_recording = true;
  emit recordingChanged();
}
} // end namespace scribe
