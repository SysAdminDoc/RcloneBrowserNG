#include "sleep_inhibitor.h"

#include <QCoreApplication>
#include <QProcess>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

SleepInhibitor::SleepInhibitor(QObject *parent) : QObject(parent) {}

SleepInhibitor::~SleepInhibitor() {
  if (mHelper && mHelper->state() != QProcess::NotRunning) {
    mHelper->closeWriteChannel();
    mHelper->kill();
    mHelper->waitForFinished(1000);
  }
}

SleepInhibitor::Platform SleepInhibitor::CurrentPlatform() {
#if defined(Q_OS_WIN)
  return Platform::Windows;
#elif defined(Q_OS_MACOS)
  return Platform::MacOS;
#else
  return Platform::Linux;
#endif
}

QStringList SleepInhibitor::HelperCommand(Platform platform, qint64 appPid) {
  switch (platform) {
  case Platform::MacOS:
    // -i holds off idle sleep. -w lets go once the app's process is gone.
    return {"caffeinate", "-i", "-w", QString::number(appPid)};
  case Platform::Linux:
    // cat ends when the app closes its input or exits, and the lock goes
    // with it.
    return {"systemd-inhibit",
            "--what=sleep:idle",
            "--who=Rclone Browser NG",
            "--why=Transfers are running",
            "--mode=block",
            "cat"};
  case Platform::Windows:
    break;
  }
  return {};
}

void SleepInhibitor::setHeld(bool held) {
  if (held == mHeld) {
    return;
  }
  mHeld = held;
#ifdef Q_OS_WIN
  // The flags stay set for this thread until the next call. ES_SYSTEM_REQUIRED
  // keeps the computer up and leaves the display alone.
  SetThreadExecutionState(held ? (ES_CONTINUOUS | ES_SYSTEM_REQUIRED)
                               : ES_CONTINUOUS);
#else
  if (held) {
    const QStringList command = HelperCommand(
        CurrentPlatform(), QCoreApplication::applicationPid());
    mHelper = new QProcess(this);
    mHelper->setProgram(command.first());
    mHelper->setArguments(command.mid(1));
    mHelper->setStandardOutputFile(QProcess::nullDevice());
    mHelper->setStandardErrorFile(QProcess::nullDevice());
    QProcess *helper = mHelper;
    QObject::connect(helper, &QProcess::finished, helper,
                     &QObject::deleteLater);
    QObject::connect(helper, &QProcess::errorOccurred, helper,
                     [helper](QProcess::ProcessError error) {
                       // Without the helper the computer may sleep as before.
                       if (error == QProcess::FailedToStart) {
                         helper->deleteLater();
                       }
                     });
    QObject::connect(helper, &QObject::destroyed, this, [this, helper]() {
      if (mHelper == helper) {
        mHelper = nullptr;
      }
    });
    mHelper->start();
  } else if (mHelper) {
    mHelper->closeWriteChannel();
    mHelper->terminate();
    mHelper = nullptr;
  }
#endif
}
