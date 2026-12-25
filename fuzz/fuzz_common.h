#pragma once

#include <QByteArray>
#include <QCoreApplication>
#include <QtGlobal>

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

// Shared by the libFuzzer targets: a quiet Qt and a way to stop on a broken
// promise that isn't a crash.
namespace Fuzz {

inline void Quiet(QtMsgType type, const QMessageLogContext &,
                  const QString &message) {
  if (type == QtFatalMsg) {
    std::fprintf(stderr, "%s\n", qPrintable(message));
    std::abort();
  }
}

// Qt's own warnings would print once per input and slow the run to a crawl.
// Some of the code reads the application's folder or process id, so there's
// an application object as there is in the app.
inline void Init() {
  qInstallMessageHandler(Quiet);
  static int argc = 1;
  static char name[] = "fuzz";
  static char *argv[] = {name, nullptr};
  static QCoreApplication *app = new QCoreApplication(argc, argv);
  Q_UNUSED(app);
}

inline QByteArray Bytes(const uint8_t *data, size_t size) {
  return QByteArray(reinterpret_cast<const char *>(data),
                    static_cast<qsizetype>(size));
}

// libFuzzer reports an abort as a crash and saves the input.
inline void Require(bool held, const char *what) {
  if (!held) {
    std::fprintf(stderr, "broken promise: %s\n", what);
    std::abort();
  }
}

} // namespace Fuzz
