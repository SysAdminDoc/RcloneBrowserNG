#pragma once

#include <QProcess>
#include <QTimer>

// Stops a program that has no window, which here means rclone. On Windows
// terminate() only posts a message to a program's windows, so rclone never
// gets it and has to be killed. Everywhere else it's a SIGTERM, and rclone has
// graceMs to finish up before it's killed.
inline void StopProcess(QProcess *process, int graceMs) {
#if defined(Q_OS_WIN32)
  Q_UNUSED(graceMs);
  process->kill();
#else
  process->terminate();
  QTimer::singleShot(graceMs, process, [process]() {
    if (process->state() != QProcess::NotRunning) {
      process->kill();
    }
  });
#endif
}
