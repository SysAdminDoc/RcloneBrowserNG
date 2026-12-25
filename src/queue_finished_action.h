#pragma once

#include <QString>
#include <QStringList>

// What the app does once the last transfer has finished and none are waiting
// for a slot (kapitainsky#80). The choice fires once, then goes back to
// Nothing. Mounts and streams don't count as transfers.
enum class QueueFinishedAction { Nothing, Quit, Sleep, ShutDown, RunCommand };

QString QueueFinishedActionLabel(QueueFinishedAction action);

// Sleep and Shut down wait out a countdown the user can cancel.
bool QueueFinishedActionNeedsCountdown(QueueFinishedAction action);

// The program and its arguments that put this computer to sleep or shut it
// down, empty for every other action. Windows sleeps through the power API
// (SleepThisComputer), so sleep is empty there too.
QStringList QueueFinishedSystemCommand(QueueFinishedAction action);

// Starts a program without a console window and doesn't wait for it.
bool StartDetachedHidden(const QStringList &command);

// Starts the user's command through cmd.exe on Windows, passed as typed, or
// /bin/sh elsewhere, the same way.
bool StartShellCommandDetached(const QString &command);

// Puts this computer to sleep, not hibernation. False when that failed.
bool SleepThisComputer();
