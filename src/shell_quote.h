#pragma once

#include <QString>
#include <QStringList>

// Quoting for the commands the app hands to people: the Copy buttons and the
// task script export. What the app itself runs never goes through a shell,
// except the rclone config window (terminal_launch.h).
namespace ShellQuote {

enum class Shell {
  // sh, bash, zsh: a pasted line or a .sh file.
  Posix,
  // A line pasted at a Command Prompt.
  CmdPrompt,
  // A line in a .bat file. Differs from the prompt in how a percent sign
  // is written.
  Batch,
  // Windows PowerShell 5.1 and PowerShell 7 on Windows: a pasted line or a
  // .ps1 file.
  PowerShell,
};

// The shell a copied command is most likely pasted into on this platform.
Shell Native();
// "Command Prompt", "PowerShell" or "sh", for tooltips.
QString Name(Shell shell);

// One argument, written so the shell hands the program exactly `argument`.
// The PowerShell form is only right inside the line CommandLine builds: it
// is what follows `--%`, and an argument holding a double quote leans on a
// variable that line sets first.
QString Argument(const QString &argument, Shell shell);

// A whole command line, program first. For PowerShell this is
// `& 'program' --% arguments`, since a quoted program needs the call
// operator and PowerShell's own argument passing differs between 5.1 and 7.
QString CommandLine(const QStringList &command, Shell shell);

// The text of a script file that runs `command`: a .sh for Posix, a .bat for
// Batch (or CmdPrompt), a .ps1 for PowerShell. It carries its own line
// endings (LF for a .sh, CRLF for the other two), so write it to a file
// that isn't opened in text mode.
QString Script(const QStringList &command, Shell shell);
// The same for several commands run one after another, such as a task that
// goes to more than one destination. (Not an overload of Script: a braced
// list of strings would match both.)
QString ScriptOf(const QList<QStringList> &commands, Shell shell);

} // namespace ShellQuote
