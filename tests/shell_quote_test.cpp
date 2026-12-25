#include "shell_quote.h"
#include "terminal_launch.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextStream>
#include <QtTest>

#if defined(Q_OS_WIN)
#include <qt_windows.h>
#endif

namespace {

const char kEchoFlag[] = "--echo-args";

// Arguments a copied or exported command has to carry through a shell
// unchanged. The first rows are from the reports: a Windows path ending in
// a backslash swallowed its closing quote (kapitainsky#226), and
// `--exclude /R&D/` had to be escaped by hand (kapitainsky#176).
QStringList trickyArguments() {
  return {
      "copy",
      "C:\\my dir\\",
      "/R&D/",
      "remote:R&D",
      "*.tmp",
      "a$b",
      "50%",
      "it's",
      "say \"hi\" there",
      "%PATH%",
      "x%USERNAME%y",
      "%PATH:~0,3%",
      "50%\"q",
      "\"%x",
      "a^b",
      "(x)",
      "back`tick",
      "bang!",
      "",
      "--exclude=/Temp Data/**",
      "semi;colon",
      "pipe|x",
      "<in>",
      "tab\there",
      "trailing\\\\",
      "q\"",
      "after|quote",
      "\\\"",
      "a b\\",
      "~home",
      "=zsh",
      "#hash",
      "{a,b}",
      QString::fromUtf8("na\xc3\xafve \xd1\x84\xd0\xb0\xd0\xb9\xd0\xbb"),
  };
}

QString shPath() {
#if defined(Q_OS_WIN)
  for (const QString &candidate :
       {QStringLiteral("C:/Program Files/Git/bin/sh.exe"),
        QStringLiteral("C:/Program Files/Git/usr/bin/sh.exe")}) {
    if (QFileInfo::exists(candidate)) {
      return candidate;
    }
  }
  return QString();
#else
  return QStringLiteral("/bin/sh");
#endif
}

} // namespace

class ShellQuoteTest : public QObject {
  Q_OBJECT

private:
  QTemporaryDir mDir;
  QString mStub;
  int mRun = 0;

  // Runs `program`, which is expected to start the stub. The stub writes
  // what it was handed to `outFile`.
  void run(const QString &program, const QStringList &programArgs,
           const QString &nativeArgs, const QString &outFile) {
    QProcess process;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    // A PowerShell 7 ancestor's module path breaks Windows PowerShell, and
    // Git's sh rewrites arguments that look like Unix paths unless told not
    // to. Neither is the quoting under test.
    env.remove("PSModulePath");
    env.insert("MSYS_NO_PATHCONV", "1");
    env.insert("MSYS2_ARG_CONV_EXCL", "*");
    process.setProcessEnvironment(env);
    process.setStandardInputFile(QProcess::nullDevice());
    process.setProcessChannelMode(QProcess::MergedChannels);
#if defined(Q_OS_WIN)
    process.setCreateProcessArgumentsModifier(
        [](QProcess::CreateProcessArguments *args) {
          args->flags |= CREATE_NO_WINDOW;
        });
    if (!nativeArgs.isEmpty()) {
      process.setNativeArguments(nativeArgs);
    }
#else
    Q_UNUSED(nativeArgs);
#endif
    process.start(program, programArgs);
    if (!process.waitForFinished(60000)) {
      process.kill();
      process.waitForFinished(5000);
      qWarning() << program << "did not finish";
      return;
    }
    if (!QFileInfo::exists(outFile)) {
      qWarning().noquote() << program << "left no result. Output:"
                           << QString::fromLocal8Bit(process.readAll());
    }
  }

  static QStringList toStrings(const QString &outFile) {
    QFile file(outFile);
    QStringList out;
    if (!file.open(QIODevice::ReadOnly)) {
      return out;
    }
    const QJsonArray array = QJsonDocument::fromJson(file.readAll()).array();
    for (const QJsonValue &value : array) {
      out << value.toString();
    }
    return out;
  }

  // Runs sh with PosixHoldOnError's arguments as a terminal on Linux hands
  // them over. On Windows Git's sh reads its command line with Cygwin's
  // quoting (a lone ' starts a quoted run, so "it's" swallowed every later
  // argument), so a script carries the same argument list to it intact.
  void runHeld(const QStringList &shArgs, const QString &outFile) {
#if defined(Q_OS_WIN)
    const QString script = writeScript(
        "hold.sh", ShellQuote::Script(shArgs, ShellQuote::Shell::Posix),
        false);
    QVERIFY(!script.isEmpty());
    run(shPath(), {script}, QString(), outFile);
#else
    run(shPath(), shArgs.mid(1), QString(), outFile);
#endif
  }

  QString writeScript(const QString &name, const QString &text, bool bom) {
    const QString path = mDir.filePath(name);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
      return QString();
    }
    QTextStream out(&file);
    out.setGenerateByteOrderMark(bom);
    out << text;
    out.flush();
    file.close();
    return path;
  }

  QStringList commandFor(const QStringList &payload, QString *outFile) {
    *outFile = mDir.filePath(QString("out-%1.json").arg(++mRun));
    QStringList command;
    command << QDir::toNativeSeparators(mStub) << kEchoFlag
            << QDir::toNativeSeparators(*outFile);
    command << payload;
    return command;
  }

private slots:
  void initTestCase() {
    QVERIFY(mDir.isValid());
    // The stub is this test program under another name, in a folder with a
    // space in it, so the program's own path goes through the quoting too.
    const QString folder = mDir.filePath("stub dir");
    QVERIFY(QDir().mkpath(folder));
#if defined(Q_OS_WIN)
    mStub = folder + "/echo args.exe";
#else
    mStub = folder + "/echo args";
#endif
    QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(), mStub));
  }

  // Spelled out from the rules, not from what the functions print.
  void theWrittenForms() {
    using ShellQuote::Argument;
    using ShellQuote::Shell;
    QCOMPARE(Argument("copy", Shell::CmdPrompt), QString("copy"));
    QCOMPARE(Argument("copy", Shell::Posix), QString("copy"));
    QCOMPARE(Argument("C:\\my dir\\", Shell::CmdPrompt),
             QString("\"C:\\my dir\\\\\""));
    QCOMPARE(Argument("remote:R&D", Shell::CmdPrompt),
             QString("\"remote:R&D\""));
    QCOMPARE(Argument("remote:R&D", Shell::Posix), QString("'remote:R&D'"));
    QCOMPARE(Argument("it's", Shell::Posix), QString("'it'\\''s'"));
    QCOMPARE(Argument("50%", Shell::Batch), QString("\"50%%\""));
    QCOMPARE(Argument("%PATH%", Shell::CmdPrompt), QString("^%^PATH^%"));
    QCOMPARE(ShellQuote::CommandLine({"rclone", "%PATH%"}, Shell::PowerShell),
             QString("& 'rclone' --% \"%\"P\"ATH%\""));
    QCOMPARE(Argument("", Shell::Posix), QString("''"));
    QCOMPARE(Argument("", Shell::CmdPrompt), QString("\"\""));
    QCOMPARE(ShellQuote::CommandLine({"C:\\Program Files\\rclone.exe", "ls"},
                                     Shell::PowerShell),
             QString("& 'C:\\Program Files\\rclone.exe' --% ls"));
    QVERIFY(ShellQuote::Script({"rclone", "ls"}, Shell::Posix)
                .startsWith("#!/bin/sh\n"));
    QVERIFY(!ShellQuote::Script({"rclone", "ls"}, Shell::Posix)
                 .contains('\r'));
    QVERIFY(ShellQuote::Script({"rclone", "ls"}, Shell::Batch)
                .startsWith("@echo off\r\n"));
  }

  void everyShellHandsOverTheSameArguments_data() {
    QTest::addColumn<int>("shell");
    QTest::addColumn<bool>("asScript");
#if defined(Q_OS_WIN)
    QTest::newRow("a .bat file")
        << static_cast<int>(ShellQuote::Shell::Batch) << true;
    QTest::newRow("a line at the Command Prompt")
        << static_cast<int>(ShellQuote::Shell::CmdPrompt) << false;
    QTest::newRow("a .ps1 file")
        << static_cast<int>(ShellQuote::Shell::PowerShell) << true;
#endif
    QTest::newRow("a .sh file")
        << static_cast<int>(ShellQuote::Shell::Posix) << true;
  }

  void everyShellHandsOverTheSameArguments() {
    QFETCH(int, shell);
    QFETCH(bool, asScript);
    const auto kind = static_cast<ShellQuote::Shell>(shell);
    const QStringList payload = trickyArguments();
    QString outFile;
    const QStringList command = commandFor(payload, &outFile);

    QStringList got;
    if (kind == ShellQuote::Shell::Posix) {
      const QString sh = shPath();
      if (sh.isEmpty()) {
        QSKIP("No sh on this PC (Git for Windows isn't installed).");
      }
      const QString script = writeScript(
          "run.sh", ShellQuote::Script(command, kind), false);
      QVERIFY(!script.isEmpty());
      run(sh, {script}, QString(), outFile);
    } else if (kind == ShellQuote::Shell::PowerShell) {
      const QString script = writeScript(
          "run.ps1", ShellQuote::Script(command, kind), true);
      QVERIFY(!script.isEmpty());
      run("powershell.exe",
          {"-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass",
           "-File", QDir::toNativeSeparators(script)},
          QString(), outFile);
    } else if (asScript) {
      const QString script = writeScript(
          "run.bat", ShellQuote::Script(command, kind), false);
      QVERIFY(!script.isEmpty());
      run("cmd.exe", {"/d", "/c", QDir::toNativeSeparators(script)},
          QString(), outFile);
    } else {
      // /s /c "line" runs the line as if it had been typed.
      run("cmd.exe", {},
          "/d /s /c \"" + ShellQuote::CommandLine(command, kind) + "\"",
          outFile);
    }
    got = toStrings(outFile);
    QCOMPARE(got.size(), payload.size());
    for (qsizetype i = 0; i < payload.size(); ++i) {
      QCOMPARE(got.at(i), payload.at(i));
    }
  }

  // The config window ran rclone straight in a console that closed with it,
  // so an unreadable rclone.conf showed nothing at all (kapitainsky#104,
  // #239), and $TERMINAL always got -e (kapitainsky#163).
  void theConfigWindowPassesTheCommandAndStaysOpenAfterAnError() {
    using TerminalLaunch::ExecFlag;
    QCOMPARE(ExecFlag("gnome-terminal"), QString("--"));
    QCOMPARE(ExecFlag("/usr/bin/kitty"), QString("--"));
    QCOMPARE(ExecFlag("/usr/bin/xfce4-terminal"), QString("-x"));
    QCOMPARE(ExecFlag("wezterm"), QString("start"));
    QCOMPARE(ExecFlag("/opt/st/st"), QString("-e"));

    const QStringList payload = trickyArguments();
    QStringList wrappers;
#if defined(Q_OS_WIN)
    wrappers << "cmd";
#endif
    if (!shPath().isEmpty()) {
      wrappers << "sh";
    }
    if (wrappers.isEmpty()) {
      QSKIP("No shell to run the config window's command through.");
    }
    for (const QString &wrapper : wrappers) {
      QString outFile;
      const QStringList command = commandFor(payload, &outFile);
      if (wrapper == "cmd") {
        run("cmd.exe", {}, TerminalLaunch::CmdHoldOnError(command), outFile);
      } else {
        runHeld(TerminalLaunch::PosixHoldOnError(command), outFile);
      }
      QCOMPARE(toStrings(outFile), payload);

      // Started without the echo flag the stub fails with code 4, as rclone
      // does on a config it can't read. The wait reads an empty stdin here.
      QProcess failing;
      QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
      env.insert("MSYS_NO_PATHCONV", "1");
      failing.setProcessEnvironment(env);
      failing.setStandardInputFile(QProcess::nullDevice());
      failing.setProcessChannelMode(QProcess::MergedChannels);
      const QStringList stubOnly = {QDir::toNativeSeparators(mStub)};
#if defined(Q_OS_WIN)
      failing.setCreateProcessArgumentsModifier(
          [](QProcess::CreateProcessArguments *args) {
            args->flags |= CREATE_NO_WINDOW;
          });
      if (wrapper == "cmd") {
        failing.setNativeArguments(TerminalLaunch::CmdHoldOnError(stubOnly));
        failing.start("cmd.exe", QStringList());
      } else
#endif
      {
        failing.start(shPath(), TerminalLaunch::PosixHoldOnError(stubOnly).mid(1));
      }
      QVERIFY2(failing.waitForFinished(30000), qPrintable(wrapper));
      const QString shown = QString::fromLocal8Bit(failing.readAll());
      QVERIFY2(shown.contains("rclone stopped with"), qPrintable(shown));
      if (wrapper == "sh") {
        QVERIFY2(shown.contains("exit code 4"), qPrintable(shown));
        QCOMPARE(failing.exitCode(), 4);
      }
    }
  }
};

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  const QStringList arguments = QCoreApplication::arguments();
  if (arguments.size() >= 3 && arguments.at(1) == QLatin1String(kEchoFlag)) {
    QFile out(arguments.at(2));
    if (!out.open(QIODevice::WriteOnly)) {
      return 3;
    }
    out.write(QJsonDocument(QJsonArray::fromStringList(arguments.mid(3)))
                  .toJson(QJsonDocument::Compact));
    return 0;
  }
  // The stub is a copy of this program. Started with anything but the echo
  // flag it must not run the tests, or a quoting mistake would start the
  // suite again from inside itself.
  if (QFileInfo(QCoreApplication::applicationFilePath()).completeBaseName() ==
      QLatin1String("echo args")) {
    QTextStream(stderr) << "stub started without " << kEchoFlag << ": "
                        << arguments.mid(1).join(QLatin1String(" | ")) << "\n";
    return 4;
  }
  ShellQuoteTest test;
  return QTest::qExec(&test, argc, argv);
}

#include "shell_quote_test.moc"
