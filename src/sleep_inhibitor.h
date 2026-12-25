#pragma once

#include <QObject>
#include <QStringList>

class QProcess;

// Keeps the computer from going to sleep on its own while transfers run.
// The screen can still turn off, and the user can still put it to sleep.
class SleepInhibitor : public QObject {
  Q_OBJECT

public:
  enum class Platform { Windows, MacOS, Linux };

  explicit SleepInhibitor(QObject *parent = nullptr);
  ~SleepInhibitor() override;

  // Takes or lets go of the hold. Calling it twice with the same value does
  // nothing.
  void setHeld(bool held);
  bool isHeld() const { return mHeld; }

  // The helper that holds sleep off on macOS and Linux, program first. It
  // lets go by itself when the app exits, even after a crash. Empty on
  // Windows, which the app asks directly.
  static QStringList HelperCommand(Platform platform, qint64 appPid);
  static Platform CurrentPlatform();

private:
  bool mHeld = false;
  QProcess *mHelper = nullptr;
};
