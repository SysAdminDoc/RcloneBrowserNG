#include "queue_finished_action.h"

#include <QProcess>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

QString QueueFinishedActionLabel(QueueFinishedAction action) {
  switch (action) {
  case QueueFinishedAction::Nothing:
    return QStringLiteral("Nothing");
  case QueueFinishedAction::Quit:
    return QStringLiteral("Quit");
  case QueueFinishedAction::Sleep:
    return QStringLiteral("Sleep");
  case QueueFinishedAction::ShutDown:
    return QStringLiteral("Shut down");
  case QueueFinishedAction::RunCommand:
    return QStringLiteral("Run command");
  }
  return QString();
}

bool QueueFinishedActionNeedsCountdown(QueueFinishedAction action) {
  return action == QueueFinishedAction::Sleep ||
         action == QueueFinishedAction::ShutDown;
}

QStringList QueueFinishedSystemCommand(QueueFinishedAction action) {
#if defined(Q_OS_WIN)
  if (action == QueueFinishedAction::ShutDown) {
    return {QStringLiteral("shutdown.exe"), QStringLiteral("/s"),
            QStringLiteral("/t"), QStringLiteral("0")};
  }
#elif defined(Q_OS_MACOS)
  if (action == QueueFinishedAction::Sleep) {
    return {QStringLiteral("pmset"), QStringLiteral("sleepnow")};
  }
  if (action == QueueFinishedAction::ShutDown) {
    return {QStringLiteral("osascript"), QStringLiteral("-e"),
            QStringLiteral("tell application \"System Events\" to shut down")};
  }
#else
  if (action == QueueFinishedAction::Sleep) {
    return {QStringLiteral("systemctl"), QStringLiteral("suspend")};
  }
  if (action == QueueFinishedAction::ShutDown) {
    return {QStringLiteral("systemctl"), QStringLiteral("poweroff")};
  }
#endif
  return {};
}

namespace {
void hideConsole(QProcess &process) {
#ifdef Q_OS_WIN
  process.setCreateProcessArgumentsModifier(
      [](QProcess::CreateProcessArguments *args) {
        args->flags |= CREATE_NO_WINDOW;
      });
#else
  Q_UNUSED(process);
#endif
}
} // namespace

bool StartDetachedHidden(const QStringList &command) {
  if (command.isEmpty()) {
    return false;
  }
  QProcess process;
  process.setProgram(command.first());
  process.setArguments(command.mid(1));
  hideConsole(process);
  return process.startDetached();
}

bool StartShellCommandDetached(const QString &command) {
  QProcess process;
#ifdef Q_OS_WIN
  // /s takes the outer quotes off and runs the rest exactly as typed, so
  // the command's own quotes reach cmd untouched.
  process.setProgram(QStringLiteral("cmd.exe"));
  process.setNativeArguments(QStringLiteral("/d /s /c \"%1\"").arg(command));
#else
  process.setProgram(QStringLiteral("/bin/sh"));
  process.setArguments({QStringLiteral("-c"), command});
#endif
  hideConsole(process);
  return process.startDetached();
}

bool SleepThisComputer() {
#ifdef Q_OS_WIN
  // SetSuspendState(hibernate, force, wakeupEventsDisabled), looked up at run
  // time so the app needs no import library for one call.
  using SetSuspendStateFn = BOOLEAN(WINAPI *)(BOOLEAN, BOOLEAN, BOOLEAN);
  HMODULE powrprof = LoadLibraryW(L"powrprof.dll");
  if (!powrprof) {
    return false;
  }
  auto setSuspendState = reinterpret_cast<SetSuspendStateFn>(
      reinterpret_cast<void *>(GetProcAddress(powrprof, "SetSuspendState")));
  const bool slept = setSuspendState && setSuspendState(FALSE, FALSE, FALSE);
  FreeLibrary(powrprof);
  return slept;
#else
  return StartDetachedHidden(
      QueueFinishedSystemCommand(QueueFinishedAction::Sleep));
#endif
}
