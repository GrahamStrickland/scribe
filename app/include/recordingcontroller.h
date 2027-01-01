/// recordingcontroller.h
/// QML-facing recording state machine built on `audio_manager`.

#ifndef RECORDINGCONTROLLER_H
#define RECORDINGCONTROLLER_H

#include <QObject>
#include <QString>
#include <QUrl>
#include <QtQmlIntegration>

#include "audio_manager.h"

namespace scribe {
// NOLINTBEGIN(readability-identifier-naming)

/// Exposes system-audio recording to QML.
///
/// Owns an `audio_manager` and drives the record -> stop -> save flow: checking
/// and requesting capture permission, starting and stopping capture, and
/// writing the captured audio to a file the user chooses. `audio_manager` stays
/// free of Qt so it can be tested on its own; this class only adapts it to
/// signals and properties.
class RecordingController : public QObject {
  Q_OBJECT
  QML_ELEMENT

  Q_PROPERTY(bool recording READ isRecording NOTIFY recordingChanged)

public:
  explicit RecordingController(QObject *parent = nullptr);
  RecordingController(std::unique_ptr<capture_backend> backend,
                      QObject *parent = nullptr);

  /// Whether system audio is currently being captured.
  [[nodiscard]] bool isRecording() const;

  /// Starts recording if idle, otherwise stops it.
  ///
  /// Called from QML in either state.
  Q_INVOKABLE void toggleRecording();

  /// Starts recording, requesting capture permission first if needed.
  ///
  /// Called from QML. Expects recording not to have been started.
  ///
  /// Emits `permissionDenied()` if permission is denied or restricted, or
  /// `recordingChanged()` once capture starts. If the user has not yet been
  /// asked, the system prompt is shown and recording starts asynchronously.
  Q_INVOKABLE void startRecording();

  /// Stops recording and emits `saveRequested()` so the UI can ask where
  /// to write the captured audio.
  ///
  /// Called from QML. Expects recording to have been started.
  Q_INVOKABLE void stopRecording();

  /// Writes the captured audio to `fileUrl` as a WAV file.
  ///
  /// Called from QML. Expects audio capturing to have been started and then
  /// stopped.
  ///
  /// @param fileUrl Local file URL chosen by the user.
  ///
  /// @return `true` on success; otherwise emits `errorOccurred()` and returns
  /// `false`.
  Q_INVOKABLE bool saveRecording(const QUrl &fileUrl);

signals:
  /// Emitted when recording started or changed. Used for testing.
  void recordingChanged();

  /// Emitted when permission denied. Used for testing.
  void permissionDenied();

  /// Emitted when `saveRecording()` runs. Used for testing.
  void saveRequested();

  /// Emitted when error encountered. Used for testing.
  void errorOccurred(const QString &message);

private:
  void beginCapture();

  audio_manager m_audioManager;
  bool m_recording = false;
};
// NOLINTEND(readability-identifier-naming)

} // end namespace scribe
#endif // RECORDINGCONTROLLER_H
