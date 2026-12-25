#pragma once

#include "shell_quote.h"

#include <QFileInfo>
#include <QString>
#include <QStringList>

// How the rclone config window is opened. A terminal that closed the moment
// rclone exited took rclone's error with it, so the Config button seemed to
// do nothing when rclone couldn't read its config (kapitainsky#239, #104). A
// failed run now keeps the window open until a key is pressed.
namespace TerminalLaunch {

struct Terminal {
  const char *name;
  // What goes in front of the command so the terminal runs the rest of the
  // line as a program and its arguments.
  const char *flag;
};

// Tried in this order on Linux and the BSDs when $TERMINAL isn't set.
// xfce4-terminal and mate-terminal read -e as one command string, so they
// get -x, which takes the rest of the line the way -e does for xterm.
inline constexpr Terminal kTerminals[] = {
    {"gnome-terminal", "--"}, {"konsole", "-e"},
    {"xfce4-terminal", "-x"}, {"mate-terminal", "-x"},
    {"tilix", "-e"},          {"kitty", "--"},
    {"alacritty", "-e"},      {"foot", "--"},
    {"wezterm", "start"},     {"xterm", "-e"},
    {"x-terminal-emulator", "-e"}, {"lxterminal", "-e"},
};

// The flag for a terminal named by its path or file name, from the same
// table whether it came from the list above or from $TERMINAL, which always
// got -e before. -e for a terminal the table doesn't know.
inline QString ExecFlag(const QString &terminal) {
  const QString name = QFileInfo(terminal).fileName();
  for (const Terminal &known : kTerminals) {
    if (name == QLatin1String(known.name)) {
      return QString::fromLatin1(known.flag);
    }
  }
  return QStringLiteral("-e");
}

// sh and its arguments: runs command, program first, and when it fails
// prints the exit code and waits for Enter before the window closes.
inline QStringList PosixHoldOnError(const QStringList &command) {
  QStringList args = {
      QStringLiteral("sh"), QStringLiteral("-c"),
      QStringLiteral("\"$0\" \"$@\"; status=$?; if [ \"$status\" -ne 0 ]; "
                     "then printf '\\nrclone stopped with exit code %s. Press "
                     "Enter to close this window.\\n' \"$status\"; read reply; "
                     "fi; exit \"$status\"")};
  return args + command;
}

// cmd.exe's command line, for QProcess::setNativeArguments: runs command and
// when it fails waits for a key before the console closes. /s /c reads the
// quoted line as if it were typed at the prompt.
inline QString CmdHoldOnError(const QStringList &command) {
  return QStringLiteral("/d /s /c \"") +
         ShellQuote::CommandLine(command, ShellQuote::Shell::CmdPrompt) +
         QStringLiteral(" || (echo. & echo rclone stopped with an error. & "
                        "pause)\"");
}

} // namespace TerminalLaunch
