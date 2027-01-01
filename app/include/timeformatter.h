#ifndef TIMEFORMATTER_H
#define TIMEFORMATTER_H

#include <QObject>
#include <QString>
#include <QtQmlIntegration>

#include "time_format.h"

namespace scribe {
// NOLINTBEGIN(readability-identifier-naming)

/// QML singleton exposing `scribe::format_to_minutes`.
class TimeFormatter : public QObject {
  Q_OBJECT
  QML_ELEMENT
  QML_SINGLETON

public:
  explicit TimeFormatter(QObject *parent = nullptr) : QObject(parent) {}

  /// Format a duration in milliseconds as "M:SS.mmm".
  ///
  /// Called from QML.
  Q_INVOKABLE static QString toMinutes(qint64 milliseconds) {
    return QString::fromStdString(scribe::format_to_minutes(milliseconds));
  }
};

// NOLINTEND(readability-identifier-naming)

} // end namespace scribe
#endif // TIMEFORMATTER_H
