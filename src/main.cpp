#include "app_identity.h"
#include "app_log.h"
#include "bwlimit_timetable.h"
#include "identity_migration.h"
#include "instance_message.h"
#include "job_history.h"
#include "list_of_job_options.h"
#include "main_window.h"
#include "rclone_installer.h"
#include "rclone_exit_code.h"
#include "run_conditions.h"
#include "task_notify.h"
#include "utils.h"
#include "vss_snapshot.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>

namespace {
// Windows gives a windowed program no output of its own at a prompt, so this
// borrows the prompt's console.
bool writeOutput(const QByteArray &output, bool toStderr = false) {
#if defined(Q_OS_WIN32)
  const DWORD which = toStderr ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE;
  HANDLE handle = GetStdHandle(which);
  if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
    AttachConsole(ATTACH_PARENT_PROCESS);
    handle = GetStdHandle(which);
  }
  if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
    return false;
  }

  DWORD written = 0;
  return WriteFile(handle, output.constData(),
                   static_cast<DWORD>(output.size()), &written, nullptr) &&
         written == static_cast<DWORD>(output.size());
#else
  QTextStream(toStderr ? stderr : stdout) << QString::fromUtf8(output);
  return true;
#endif
}

struct Flag {
  const char *name;
  const char *value;
  const char *help;
};

// Every flag the app takes, in the order --help lists them.
constexpr Flag kFlags[] = {
    {"--help", "", "Print this list and exit"},
    {"--version", "", "Print the version and exit"},
    {"--list-tasks", "", "Print the names of the saved tasks and exit"},
    {"--run-task", " NAME", "Run a saved task without opening a window"},
    {RunConditions::kRequireAcFlag, "",
     "With --run-task, skip the run on battery power"},
    {RunConditions::kRequireUnmeteredFlag, "",
     "With --run-task, skip the run on a metered connection"},
    {"--send-to", " FILE...", "Open the app and upload these files"},
    {"--minimized", "", "Start in the tray"},
    {"--tray", "", "Same as --minimized"},
};

QByteArray usage() {
  QString text = QStringLiteral("Usage: Rclone Browser NG [options]\n\n");
  for (const Flag &flag : kFlags) {
    text += QStringLiteral("  ") +
            (QString::fromLatin1(flag.name) + QLatin1String(flag.value))
                .leftJustified(22) +
            QLatin1String(flag.help) + QLatin1Char('\n');
  }
  return text.toUtf8();
}

// The first argument that looks like a flag and isn't one, or nothing.
QString unknownFlag(const QStringList &arguments) {
  for (qsizetype i = 1; i < arguments.size(); ++i) {
    const QString argument = arguments.at(i);
    if (argument == QLatin1String("--run-task")) {
      // A task's name comes next, whatever it starts with.
      ++i;
      continue;
    }
    if (argument.startsWith(QLatin1String("--")) &&
        std::none_of(std::begin(kFlags), std::end(kFlags),
                     [&argument](const Flag &flag) {
                       return argument == QLatin1String(flag.name);
                     })) {
      return argument;
    }
  }
  return QString();
}
} // namespace

int main(int argc, char *argv[]) {

#if defined(Q_OS_WIN32)
  SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
#endif

  // The elevated half of a locked-file snapshot, started by the app
  // itself. It never shows a window, so it gets no QApplication and stays
  // out of the single-instance handshake.
  if (argc > 1 && std::strcmp(argv[1], VssSnapshot::kHelperFlag) == 0) {
    const QCoreApplication helper(argc, argv);
    return VssSnapshot::RunHelper(QCoreApplication::arguments());
  }

  // The elevated half of a first-start rclone download, for an install
  // folder only an administrator can write. Windowless, like the above.
  if (argc > 1 && std::strcmp(argv[1], RcloneInstaller::kHelperFlag) == 0) {
    const QCoreApplication helper(argc, argv);
    return RcloneInstaller::RunHelper(QCoreApplication::arguments());
  }

  // Answered before QApplication, which needs a display and a platform
  // plugin. A server has no display, and the macOS bundle carries only the
  // cocoa plugin, so a package check with QT_QPA_PLATFORM=offscreen aborted.
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--version") == 0) {
      QTextStream(stdout) << "Rclone Browser NG " << RCLONE_BROWSER_VERSION
                          << "\n";
      return 0;
    }
    if (std::strcmp(argv[i], "--help") == 0) {
      return writeOutput(usage()) ? 0 : 1;
    }
  }

  // A mistyped flag used to open the window as if nothing was wrong.
  QStringList given;
  for (int i = 0; i < argc; ++i) {
    given << QString::fromLocal8Bit(argv[i]);
  }
  const QString unknown = unknownFlag(given);
  if (!unknown.isEmpty() && !IsRclonePasswordCommandRequest(given)) {
    writeOutput("Unknown option " + unknown.toUtf8() + "\n\n" + usage(),
                true);
    return 2;
  }

  QApplication app(argc, argv);

  app.setApplicationDisplayName("Rclone Browser NG");
  ApplyAppIdentity();
  QGuiApplication::setDesktopFileName("io.github.sysadmindoc.rclonebrowserng");
#if !defined(Q_OS_MACOS)
  // On macOS this would also set the Dock icon, over one the user gave the
  // app in Get Info (kapitainsky#186). The bundle's icon.icns is the Dock
  // icon there, and the menu bar icon is set on its own.
  app.setWindowIcon(QIcon(":/icons/icon.png"));
#endif

  // Before anything reads or writes settings, so a first start under the new
  // identity still sees the preferences saved under the old one.
  const IdentityMigrationResult identityMigration =
      RunSharedIdentityMigration();

  // Before anything that can fail, so a startup problem is on disk too.
  AppLog::Install();
  if (!identityMigration.summary().isEmpty()) {
    qInfo().noquote() << identityMigration.summary();
  }

  QTranslator translator;
  const QStringList uiLanguages = QLocale::system().uiLanguages();
  for (const QString &locale : uiLanguages) {
    const QString baseName = "rclone-browser_" + QLocale(locale).name();
    if (translator.load(baseName, ":/i18n") ||
        translator.load(baseName,
                         QCoreApplication::applicationDirPath() +
                             "/translations")) {
      app.installTranslator(&translator);
      break;
    }
  }

  if (IsRclonePasswordCommandRequest(app.arguments())) {
    QString error;
    const QString password = ReadRcloneConfigPassword(&error);
    if (password.isEmpty()) {
      qCritical().noquote() << error;
      return 1;
    }
    return writeOutput(password.toUtf8() + '\n') ? 0 : 1;
  }

// initialize SSL libraries
// see: https://github.com/linuxdeploy/linuxdeploy-plugin-qt/issues/57
#if defined(Q_OS_LINUX)
  QString currentDir = QDir::currentPath();
  QDir::setCurrent(QCoreApplication::applicationDirPath());
  QSslSocket::supportsSsl();
  QDir::setCurrent(currentDir);
#endif

  auto settings = GetSettings();

  // initialize proxy settings
  if (!(settings->contains("Settings/useProxy"))) {
    settings->setValue("Settings/useProxy", "false");
  };
  if (!(settings->contains("Settings/http_proxy"))) {
    settings->setValue("Settings/http_proxy", "");
  };
  if (!(settings->contains("Settings/https_proxy"))) {
    settings->setValue("Settings/https_proxy", "");
  };
  if (!(settings->contains("Settings/no_proxy"))) {
    settings->setValue("Settings/no_proxy", "");
  };

  if (settings->value("Settings/useProxy").toBool()) {
    qputenv("HTTP_PROXY", settings->value("Settings/http_proxy").toByteArray());
    qputenv("http_proxy", settings->value("Settings/http_proxy").toByteArray());
    qputenv("HTTPS_PROXY",
            settings->value("Settings/https_proxy").toByteArray());
    qputenv("https_proxy",
            settings->value("Settings/https_proxy").toByteArray());
    qputenv("NO_PROXY", settings->value("Settings/no_proxy").toByteArray());
    qputenv("no_proxy", settings->value("Settings/no_proxy").toByteArray());
    QByteArray socksProxy =
        settings->value("Settings/socksProxy").toByteArray();
    if (!socksProxy.isEmpty()) {
      qputenv("ALL_PROXY", socksProxy);
      qputenv("all_proxy", socksProxy);
    }
  }

  // remmber darkMode state on app startup
  // during first run the darkModeIni key might not exist
  if (!(settings->contains("Settings/darkModeIni"))) {
    // if darkModeIni does not exist create new key
    settings->setValue("Settings/darkModeIni", "false");
  };

  // during first run the darkMode key might not exist
  if (!(settings->contains("Settings/darkMode"))) {
    // if darkMode does not exist create new key
    settings->setValue("Settings/darkMode", "false");
  };

  bool darkMode = settings->value("Settings/darkMode").toBool();

  settings->setValue("Settings/darkModeIni", darkMode);

  // during first run the iconSize key might not exist
  if (!(settings->contains("Settings/iconSize"))) {
    // if iconSize does not exist create new key
    settings->setValue("Settings/iconSize", "medium");
  };

  // enforce one instance of Rclone Browser NG per user
  QString tmpDir;
  QString applicationNameBase;
  QFileInfo applicationPath;
  QFileInfo applicationUserPath;

  // QString xdg_config_home = qgetenv("XDG_CONFIG_HOME");
  // qDebug() << QString("main.cpp $XDG_CONFIG_HOME: " + xdg_config_home);

  // QString APPIMAGE = qgetenv("APPIMAGE");
  // qDebug() << QString("main.cpp $APPIMAGE: " + APPIMAGE);

  QFileInfo appBundlePath;

  if (IsPortableMode()) {

    //  qDebug() << QString("isPortable is true");
    //  applicationPath = qApp->applicationFilePath();
#ifdef Q_OS_MACOS
    // on macOS excecutable file is located in
    // ./rclone-browser.app/Contents/MasOS/
    // to get actual bundle folder we have
    // to traverse three levels up
    applicationPath = QFileInfo(qApp->applicationFilePath());
    tmpDir = applicationPath.absolutePath() + "/../../..";

    // get bundle name
    QFileInfo MacOSPath(applicationPath.dir().path());
    QFileInfo ContentsPath(MacOSPath.dir().path());
    appBundlePath = QFileInfo(ContentsPath.dir().path());

#else
    // not macOS
#ifdef Q_OS_WIN
    applicationPath = QFileInfo(qApp->applicationFilePath());
    tmpDir = applicationPath.absolutePath();
#else
    QString xdg_config_home = qgetenv("XDG_CONFIG_HOME");
    if (xdg_config_home.isEmpty()) {
      xdg_config_home =
          QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
    }
    if (xdg_config_home.isEmpty()) {
      xdg_config_home = QDir::home().filePath(".config");
    }
    tmpDir = QDir(xdg_config_home).filePath("rclone-browser");
    // create ./rclone-browser folder
    if (!QDir(tmpDir).exists()) {
      QDir().mkpath(tmpDir);
    }
#endif
#endif
  } else {
    // not portable mode
    // get tmp folder from Qt  - OS dependend
    tmpDir = QDir::tempPath();
  }

  // check if tmpDir writable
  // as isWritable does weird things on Windows
  // we do this old fashioned way by creating temp file
  QTemporaryFile tempfile(tmpDir + "/rclone-browserXXXXXX.test");

  if (tempfile.open()) {
    tempfile.close();
    tempfile.remove();
  } else {
    // folder has no write access
    if (IsPortableMode()) {
      QMessageBox msgBox;
      msgBox.setIcon(QMessageBox::Warning);
      msgBox.setText("You need write "
                     "access to this folder:\n\n"
#ifdef Q_OS_MACOS
                     + appBundlePath.absolutePath() +
#else
#ifdef Q_OS_WIN
                     + tmpDir +
#else
                     + tmpDir.left(tmpDir.length() - 15) +
#endif
#endif
                     "\n\n"
#ifdef Q_OS_MACOS
                     "Or remove file:\n\n" +
                     appBundlePath.baseName() +
                     ".ini \n\nfrom the above folder "
#else
#ifdef Q_OS_WIN
                     "Or remove file:\n\n" +
                     applicationPath.baseName() +
                     ".ini \n\nfrom the above folder "
#else
                     "Or remove folder:\n\n" +
                     tmpDir.left(tmpDir.length() - 15) +
                     "\n\n"
#endif
#endif
                     "to disable portable mode.");
      msgBox.exec();
    } else {
      QMessageBox msgBox;
      msgBox.setIcon(QMessageBox::Warning);
      msgBox.setText("You need write "
                     "access to this folder: \n\n"
#ifdef Q_OS_MACOS
                     + tmpDir
#else

#ifdef Q_OS_WIN
                     + tmpDir
#else

                     + tmpDir.left(tmpDir.length() - 15)
#endif
#endif
      );
      msgBox.exec();
    }
    return static_cast<int>(
        0x80004004); // exit immediately if folder not writable
  }

  // Scheduled runs and --list-tasks never show a window, so they stay out of
  // the single-instance handshake below. Otherwise a run that starts while
  // the app is open only raises that window, and the app can't open while
  // a scheduled run holds the handshake.
  int runTaskIdx = app.arguments().indexOf("--run-task");
  if (runTaskIdx >= 0 && runTaskIdx + 1 < app.arguments().size()) {
    QString taskName = app.arguments().at(runTaskIdx + 1);
    auto *store = ListOfJobOptions::getInstance();
    JobOptions *found = nullptr;
    for (auto *jo : store->getTasks()) {
      if (jo->description == taskName) {
        found = jo;
        break;
      }
    }
    if (!found) {
      qCritical().noquote()
          << "Task not found:" << taskName;
      QStringList available;
      for (auto *jo : store->getTasks()) {
        available << "  " + jo->description;
      }
      if (!available.isEmpty()) {
        qCritical().noquote() << "Available tasks:\n" + available.join("\n");
      }
      return 1;
    }
    const RunConditions::Conditions conditions =
        RunConditions::FromArguments(app.arguments());
    if (conditions.any()) {
      const QString reason = RunConditions::SkipReasonNow(conditions);
      if (!reason.isEmpty()) {
        const QString message =
            QString("Skipped the scheduled run of \"%1\" because %2.")
                .arg(taskName, reason);
        AppLog::Write(AppLog::Level::Warning, "schedule", message);
        AppLog::Flush();
        QTextStream(stdout) << message << "\n";
        // A skip isn't a failure, so the scheduler shouldn't report one.
        return 0;
      }
    }
    // Only the main window used to read these, so a scheduled run started
    // an empty program path and reported success without running rclone.
    LoadRcloneSettings();
    const QString rclone = GetRclone();
    // The task's own options, as history shows them for a run in the app.
    // The snapshot path replaces the source in the run's copy only: the
    // shadow copy is gone afterwards, and Restart needs the real source.
    QStringList taskOptions = found->getOptions();
    QStringList options = taskOptions;
    QString recordDest = found->dest;
    QDateTime startedAt = QDateTime::currentDateTimeUtc();
    // The same history entry and notifications a run inside the app gets,
    // so a scheduled run that failed, or never started, doesn't go
    // unnoticed.
    const auto record = [&](bool success, int exitCode, const QString &label,
                            const QString &detail) {
      JobHistoryEntry entry;
      entry.startedAt = startedAt;
      entry.finishedAt = QDateTime::currentDateTimeUtc();
      entry.name = taskName;
      entry.source = found->source;
      entry.dest = recordDest;
      entry.success = success;
      entry.exitCode = exitCode;
      entry.statusLabel = label;
      entry.args = taskOptions;
      if (!detail.isEmpty()) {
        entry.transferDetail << detail;
      }
      QString historyError;
      if (!JobHistoryStore::Append(entry, &historyError)) {
        AppLog::Write(AppLog::Level::Warning, "schedule",
                      "Job history could not be saved: " + historyError);
      }
      TaskNotify::SendAndWait(found->heartbeatUrl, found->webhookUrl,
                              taskName, success,
                              success ? QString() : label);
      AppLog::Flush();
    };
    const auto fail = [&](const QString &label, const QString &why) {
      const QString message =
          QString("The scheduled run of \"%1\" didn't start: %2")
              .arg(taskName, why);
      AppLog::Write(AppLog::Level::Error, "schedule", message);
      AppLog::Flush();
      QTextStream(stderr) << message << "\n";
      record(false, 1, label, message);
      return 1;
    };
    if (rclone.isEmpty()) {
      return fail("Didn't start", "no rclone is set in Preferences.");
    }
    // A task or global limit saved before rclone 1.76.0 can hold a time
    // rclone now refuses (0800). The task's own one would stop the run, so
    // say what to fix. The options already leave out a refused global one.
    const QString bandwidthProblem = BwlimitTimetable::Problem(found->bandwidth);
    if (!bandwidthProblem.isEmpty()) {
      return fail("Didn't start",
                  "rclone won't accept its bandwidth limit. " +
                      bandwidthProblem + " Edit the task to fix it.");
    }
    if (found->bandwidth.isEmpty()) {
      const QStringList global = GetGlobalBandwidthLimit();
      const QString globalProblem =
          global.size() == 2 ? BwlimitTimetable::Problem(global.at(1))
                             : QString();
      if (!globalProblem.isEmpty()) {
        AppLog::Write(AppLog::Level::Warning, "schedule",
                      QString("\"%1\" runs without the global bandwidth "
                              "limit, which rclone won't accept. %2")
                          .arg(taskName, globalProblem));
      }
    }
    // A task that fans out runs one rclone per destination, in order, each
    // with its own history row and notifications. The run exits with the
    // first failing destination's code.
    int runExit = 0;
    for (const QString &legDest : found->destinations()) {
      const JobOptions leg = found->forDestination(legDest);
      taskOptions = leg.getOptions();
      options = taskOptions;
      recordDest = legDest;
      startedAt = QDateTime::currentDateTimeUtc();
      // Deleting the session ends the snapshot, on every way out of here.
      std::unique_ptr<VssSession> snapshot;
      if (found->snapshotApplies()) {
        QString snapshotError;
        bool snapshotDone = false;
        QEventLoop wait;
        VssSession::Begin(found->source, &app,
                          [&](VssSession *session, const QString &error) {
                            snapshot.reset(session);
                            snapshotError = error;
                            snapshotDone = true;
                            wait.quit();
                          });
        // Begin answers straight away when the source can't be snapshotted.
        if (!snapshotDone) {
          wait.exec();
        }
        if (!snapshot) {
          const int failed =
              fail("Snapshot failed", "the snapshot failed. " + snapshotError);
          runExit = runExit != 0 ? runExit : failed;
          continue;
        }
        options = VssSnapshot::WithSource(options,
                                          snapshot->pathFor(found->source));
      }
      const QStringList args = GetRcloneConf() + options;
      QProcess proc;
      // rclone logs to stderr. It still reaches the scheduler's console, and
      // passing through here lets the run tell a --max-delete stop from any
      // other exit 7.
      proc.setProcessChannelMode(QProcess::ForwardedOutputChannel);
      bool deleteCapHit = false;
      QByteArray partialLine;
      QObject::connect(&proc, &QProcess::readyReadStandardError, &proc, [&]() {
        const QByteArray chunk = proc.readAllStandardError();
        std::fwrite(chunk.constData(), 1, static_cast<size_t>(chunk.size()),
                    stderr);
        std::fflush(stderr);
        partialLine += chunk;
        qsizetype newline;
        while ((newline = partialLine.indexOf('\n')) >= 0) {
          deleteCapHit = deleteCapHit ||
                         RcloneExitCode::IsDeleteCapError(
                             QString::fromUtf8(partialLine.left(newline)));
          partialLine.remove(0, newline + 1);
        }
      });
      UseRclonePassword(&proc);
      proc.start(rclone, args);
      if (!proc.waitForStarted(-1)) {
        const int failed =
            fail("Didn't start",
                 QString("%1 (%2)").arg(proc.errorString(), rclone));
        runExit = runExit != 0 ? runExit : failed;
        continue;
      }
      proc.waitForFinished(-1);
      deleteCapHit = deleteCapHit ||
                     RcloneExitCode::IsDeleteCapError(
                         QString::fromUtf8(partialLine + proc.readAllStandardError()));
      const bool crashed = proc.exitStatus() != QProcess::NormalExit;
      const int exitCode = crashed ? 1 : proc.exitCode();
      const RcloneExitCode::ProcessOutcome outcome =
          RcloneExitCode::DescribeProcess(exitCode, crashed, false,
                                          deleteCapHit);
      QString finishedMessage =
          QString("The scheduled run of \"%1\" finished, rclone exit code %2.")
              .arg(taskName)
              .arg(exitCode);
      if (!outcome.success) {
        finishedMessage += QString(" %1.").arg(outcome.name);
      }
      AppLog::Write(exitCode == 0 ? AppLog::Level::Info : AppLog::Level::Error,
                    "schedule", finishedMessage);
      record(outcome.success, exitCode, outcome.name, QString());
      if (runExit == 0) {
        runExit = exitCode;
      }
    }
    return runExit;
  }

  if (app.arguments().contains("--list-tasks")) {
    auto *store = ListOfJobOptions::getInstance();
    for (auto *jo : store->getTasks()) {
      QTextStream(stdout) << jo->description << "\n";
    }
    return 0;
  }

  QString lockUser = qEnvironmentVariable("USER");
  if (lockUser.isEmpty()) lockUser = qEnvironmentVariable("USERNAME");
  if (lockUser.isEmpty()) lockUser = QString::number(qHash(QDir::homePath()));

  const QString serverName =
      "RcloneBrowserNG_" + lockUser + "_" +
      QString::number(qHash(tmpDir));

  QStringList sendToFiles;
  int sendToIdx = app.arguments().indexOf("--send-to");
  if (sendToIdx >= 0) {
    for (int i = sendToIdx + 1; i < app.arguments().size(); ++i) {
      QString arg = app.arguments().at(i);
      if (arg.startsWith("--"))
        break;
      sendToFiles << arg;
    }
  }

  // Try to connect to an already-running instance. It gets the files from
  // "Send to" too, so they aren't lost when the app is already open.
  {
    QLocalSocket socket;
    socket.connectToServer(serverName);
    if (socket.waitForConnected(500)) {
      socket.write(InstanceMessage::Encode(sendToFiles));
      socket.waitForBytesWritten(1000);
      socket.disconnectFromServer();
      if (socket.state() != QLocalSocket::UnconnectedState) {
        socket.waitForDisconnected(1000);
      }
      return 0;
    }
  }

  // No running instance found — clean up any leftover server and start ours.
  QLocalServer::removeServer(serverName);
  QLocalServer server;
  if (!server.listen(serverName)) {
    QMessageBox::warning(nullptr, "Rclone Browser NG",
                         "Could not create single-instance server:\n" +
                             server.errorString());
  }

  // Also keep the lockfile for backwards compat and stale-pid reporting
  QLockFile lockFile(tmpDir + "/.RcloneBrowser_" + lockUser + ".lock");
  if (!lockFile.tryLock(100)) {
    lockFile.removeStaleLockFile();
    lockFile.tryLock(100);
  }

  MainWindow w;
  bool startMinimized =
      app.arguments().contains("--minimized") ||
      app.arguments().contains("--tray") ||
      settings->value("Settings/startMinimized", false).toBool();
  if (startMinimized && QSystemTrayIcon::isSystemTrayAvailable()) {
    // A hidden window with no tray icon would be unreachable, so make sure
    // the icon is up before hiding (PR #14).
    w.ensureTrayIconVisible();
    w.hide();
  } else {
    w.show();
  }

  if (!sendToFiles.isEmpty()) {
    QTimer::singleShot(500, &w, [&w, sendToFiles]() {
      w.handleSendToFiles(sendToFiles);
    });
  }

  QObject::connect(&server, &QLocalServer::newConnection, &w, [&]() {
    while (auto *client = server.nextPendingConnection()) {
      // The second launch writes its message and hangs up. Read all of it
      // before acting, without blocking the window.
      auto message = std::make_shared<QByteArray>();
      auto done = std::make_shared<bool>(false);
      auto finish = [&w, client, message, done]() {
        if (*done) {
          return;
        }
        *done = true;
        *message += client->readAll();
        client->deleteLater();
        w.bringToFront();
        const QStringList files = InstanceMessage::SendToFiles(*message);
        if (!files.isEmpty()) {
          AppLog::Write(AppLog::Level::Info, "send-to",
                        QString("Got %1 file(s) from another launch.")
                            .arg(files.size()));
          // Out of the socket's signal first: the upload dialog is modal.
          QTimer::singleShot(0, &w,
                             [&w, files]() { w.handleSendToFiles(files); });
        }
      };
      QObject::connect(client, &QLocalSocket::readyRead, client,
                       [client, message]() { *message += client->readAll(); });
      QObject::connect(client, &QLocalSocket::disconnected, &w, finish);
      if (client->state() == QLocalSocket::UnconnectedState) {
        // It hung up before the signals were connected.
        finish();
      }
    }
  });

  return app.exec();
}
