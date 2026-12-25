#include "shell_quote.h"

#include <cstring>

namespace {

// True when every character is an ASCII letter, a digit or one of `extra`,
// so the text means the same to the shell with or without quotes. Anything
// else, non-ASCII included, gets quoted: quoting is free and a smart quote
// or a no-break space is easy to miss.
bool isPlain(const QString &text, const char *extra) {
  if (text.isEmpty()) {
    return false;
  }
  for (const QChar c : text) {
    const ushort u = c.unicode();
    if ((u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') ||
        (u >= '0' && u <= '9')) {
      continue;
    }
    if (u == 0 || u >= 128 ||
        std::strchr(extra, static_cast<char>(u)) == nullptr) {
      return false;
    }
  }
  return true;
}

bool isAscii(const QString &text) {
  for (const QChar c : text) {
    if (c.unicode() >= 128) {
      return false;
    }
  }
  return true;
}

QString posixArgument(const QString &argument) {
  // A leading `=` is a zsh expansion, so it's quoted too.
  if (isPlain(argument, "_@+=:,./-") && !argument.startsWith('=')) {
    return argument;
  }
  return '\'' + QString(argument).replace('\'', "'\\''") + '\'';
}

// The quoting that the Microsoft C runtime, CommandLineToArgvW and Go's
// os.Args all undo. A backslash is literal unless a run of them ends at a
// double quote, so a run before a quote (or before the closing quote) is
// doubled. This is what a path ending in a backslash needs: "C:\my dir\\".
// `innerQuote` is what stands for a double quote inside the argument, after
// its backslash.
QString windowsArgument(const QString &argument, bool alwaysQuote,
                        QChar innerQuote = QLatin1Char('"')) {
  bool quote = alwaysQuote || argument.isEmpty();
  for (const QChar c : argument) {
    if (c == ' ' || c == '\t' || c == '"') {
      quote = true;
    }
  }
  if (!quote) {
    return argument;
  }
  QString out(1, '"');
  qsizetype backslashes = 0;
  for (const QChar c : argument) {
    if (c == '\\') {
      ++backslashes;
      continue;
    }
    if (c == '"') {
      out += QString(backslashes * 2 + 1, '\\');
      out += innerQuote;
    } else {
      out += QString(backslashes, '\\');
      out += c;
    }
    backslashes = 0;
  }
  out += QString(backslashes * 2, '\\');
  out += '"';
  return out;
}

const char kCmdPlain[] = "_@+=:,./\\-";
const char kCmdSpecial[] = "()%!^\"<>&|";

// cmd.exe reads the line before the program does. Inside double quotes it
// leaves & | < > ^ ( ) alone, which covers most arguments. Two things still
// get through quotes: a percent sign, and a quote inside the argument, which
// flips cmd's idea of what is quoted. A .bat writes a percent as %%. For the
// rest every special character gets a caret, the quotes included, so cmd
// never treats any part of the argument as quoted and the carets all apply.
//
// At the prompt nothing escapes a percent sign, but cmd fills in variables
// before it takes the carets out. So a caret goes on both sides of one:
// %PATH% is written ^%^PATH^%, cmd looks for a variable named ^PATH^, finds
// none and leaves the text alone.
QString cmdArgument(const QString &argument, bool batch, bool program) {
  const bool caretForm = !program && (argument.contains('"') ||
                                      (!batch && argument.contains('%')));
  if (!caretForm) {
    QString out =
        windowsArgument(argument, !isPlain(argument, kCmdPlain));
    if (batch) {
      out.replace('%', "%%");
    }
    return out;
  }
  const QString inner = windowsArgument(argument, false);
  QString out;
  bool afterPercent = false;
  for (const QChar c : inner) {
    const ushort u = c.unicode();
    if (batch && c == '%') {
      out += "%%";
      continue;
    }
    const bool special =
        u != 0 && u < 128 &&
        std::strchr(kCmdSpecial, static_cast<char>(u)) != nullptr;
    if (special || afterPercent) {
      out += '^';
    }
    out += c;
    afterPercent = c == '%';
  }
  return out;
}

// What follows PowerShell's --% goes to the program as typed, so it takes
// the program's own quoting. PowerShell still ends the verbatim part at a
// pipe or an ampersand outside double quotes, so anything not plain is
// quoted.
//
// It also still fills in %NAME% for an environment variable, and nothing
// escapes that. The program joins quoted pieces that touch, though, so the
// character after a percent sign is written outside the quotes: "%"P"ATH%"
// reaches the program as %PATH%, and PowerShell finds no variable in it.
//
// A double quote inside an argument is the last trap. PowerShell counts
// quotes to find that pipe or ampersand and knows nothing of \", so one
// inside an argument would turn the quoting of every later argument inside
// out. It's written as %RB_DQ% instead, a variable the command line sets to
// a double quote first (see CommandLine), and PowerShell puts it in after it
// has finished counting.
const char kPowerShellQuoteVariable[] = "RB_DQ";

QString powerShellArgument(const QString &argument) {
  // A private-use character the argument doesn't hold marks each inner
  // quote until the percent signs are dealt with.
  ushort markerCode = 0xE000;
  while (argument.contains(QChar(markerCode))) {
    ++markerCode;
  }
  const QChar marker(markerCode);
  const QString quoted = windowsArgument(
      argument, !isPlain(argument, kCmdPlain), marker);
  QString out;
  for (qsizetype i = 0; i < quoted.size(); ++i) {
    const QChar c = quoted.at(i);
    if (c == marker) {
      out += '%';
      out += QLatin1String(kPowerShellQuoteVariable);
      out += '%';
      continue;
    }
    out += c;
    if (c != '%' || i + 1 >= quoted.size()) {
      continue;
    }
    const QChar next = quoted.at(i + 1);
    if (next != marker && (next.isLetterOrNumber() || next == '_')) {
      out += '"';
      out += next;
      out += '"';
      ++i;
    }
  }
  return out;
}

// A single-quoted PowerShell string. PowerShell reads the four curly single
// quotes as quotes too, so they're doubled the same way.
QString powerShellLiteral(const QString &text) {
  QString out(1, '\'');
  for (const QChar c : text) {
    const ushort u = c.unicode();
    if (c == '\'' || (u >= 0x2018 && u <= 0x201B)) {
      out += c;
    }
    out += c;
  }
  out += '\'';
  return out;
}

} // namespace

namespace ShellQuote {

Shell Native() {
#if defined(Q_OS_WIN)
  return Shell::CmdPrompt;
#else
  return Shell::Posix;
#endif
}

QString Name(Shell shell) {
  switch (shell) {
  case Shell::Posix:
    return QStringLiteral("sh");
  case Shell::PowerShell:
    return QStringLiteral("PowerShell");
  case Shell::CmdPrompt:
  case Shell::Batch:
    break;
  }
  return QStringLiteral("Command Prompt");
}

QString Argument(const QString &argument, Shell shell) {
  switch (shell) {
  case Shell::Posix:
    return posixArgument(argument);
  case Shell::PowerShell:
    return powerShellArgument(argument);
  case Shell::Batch:
    return cmdArgument(argument, true, false);
  case Shell::CmdPrompt:
    break;
  }
  return cmdArgument(argument, false, false);
}

QString CommandLine(const QStringList &command, Shell shell) {
  if (command.isEmpty()) {
    return QString();
  }
  QStringList parts;
  if (shell == Shell::PowerShell) {
    for (qsizetype i = 1; i < command.size(); ++i) {
      if (command.at(i).contains('"')) {
        parts << QStringLiteral("$env:%1 = '\"';")
                     .arg(QLatin1String(kPowerShellQuoteVariable));
        break;
      }
    }
    parts << QStringLiteral("&") << powerShellLiteral(command.first());
    if (command.size() > 1) {
      parts << QStringLiteral("--%");
    }
  } else if (shell == Shell::Posix) {
    parts << posixArgument(command.first());
  } else {
    // cmd finds the program by reading up to the first space outside
    // quotes, so the program keeps real quotes.
    parts << cmdArgument(command.first(), shell == Shell::Batch, true);
  }
  for (qsizetype i = 1; i < command.size(); ++i) {
    parts << Argument(command.at(i), shell);
  }
  return parts.join(' ');
}

QString Script(const QStringList &command, Shell shell) {
  return ScriptOf(QList<QStringList>{command}, shell);
}

QString ScriptOf(const QList<QStringList> &commands, Shell shell) {
  QString lines;
  switch (shell) {
  case Shell::Posix:
    for (const QStringList &command : commands) {
      lines += CommandLine(command, shell) + '\n';
    }
    return QStringLiteral("#!/bin/sh\n") + lines;
  case Shell::PowerShell:
    for (const QStringList &command : commands) {
      lines += CommandLine(command, shell) + QStringLiteral("\r\n");
    }
    return lines;
  case Shell::CmdPrompt:
  case Shell::Batch:
    break;
  }
  for (const QStringList &command : commands) {
    lines += CommandLine(command, Shell::Batch) + QStringLiteral("\r\n");
  }
  QString out = QStringLiteral("@echo off\r\n");
  if (!isAscii(lines)) {
    // A .bat is read in the console's code page. The file is written as
    // UTF-8, so say so before the lines that hold the names.
    out += QStringLiteral("chcp 65001 >nul\r\n");
  }
  return out + lines + QStringLiteral("pause\r\n");
}

} // namespace ShellQuote
