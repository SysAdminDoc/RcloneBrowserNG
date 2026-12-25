#pragma once

#include <QDir>
#include <QStandardPaths>

// The app writes logs and job history under AppLocalDataLocation. A test
// that renames the app without test mode left a folder in the developer's
// real %LOCALAPPDATA% on every run. Test mode moves it under "qttest", and
// Remove clears it, and the folders above it once they're empty.
namespace TestAppData {

inline void Isolate() { QStandardPaths::setTestModeEnabled(true); }

inline void Remove() {
  if (!QStandardPaths::isTestModeEnabled()) {
    return;
  }
  QString folder =
      QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
  if (!folder.contains("qttest")) {
    return;
  }
  QDir(folder).removeRecursively();
  // The organization folder, then qttest itself, each only when empty.
  for (int up = 0; up < 2; ++up) {
    folder = QFileInfo(folder).path();
    if (!folder.contains("qttest") || !QDir().rmdir(folder)) {
      break;
    }
  }
}

} // namespace TestAppData
