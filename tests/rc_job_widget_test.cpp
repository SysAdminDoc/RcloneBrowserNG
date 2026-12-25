#include "fake_rc_server.h"
#include "job_history.h"
#include "rc_job_result.h"
#include "rc_job_widget.h"
#include "rclone_exit_code.h"
#include "rclone_rc_engine.h"
#include "run_report.h"
#include "test_rclone.h"
#include "utils.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <functional>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

// Drives the daemon route's job card against a real rclone rcd. The card is
// what turns a finished job into the history row, the status label and the
// "completed fully" answer the backup pruning waits on, and none of that
// shows in a test of RcJobResult alone.
class RcJobWidgetTest : public QObject {
  Q_OBJECT

private slots:
  void initTestCase() {
    QVERIFY(mDir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, mDir.path());
    QCoreApplication::setOrganizationName("rclone-browser-rc-job-widget-test");
    QCoreApplication::setApplicationName("rclone-browser-rc-job-widget-test");

    const QString rclone = FindRcloneForTests();
    if (rclone.isEmpty()) {
      QSKIP("rclone is not on PATH and RCLONE_BROWSER_TEST_RCLONE is unset");
    }
    const QString configPath = QDir(mDir.path()).filePath("rclone.conf");
    QFile config(configPath);
    QVERIFY(config.open(QIODevice::WriteOnly | QIODevice::Text));
    config.write("[local]\ntype = alias\nremote = " + mDir.path().toUtf8() +
                 "\n");
    config.close();
    SetRclone(rclone);
    SetRcloneConf(configPath);
  }

  // A --max-transfer stop: a success at the limit, not a finished copy, so
  // backup pruning must not run. History keeps the real arguments, which
  // Restart and Dry Run can run again. A Sync takes sync/sync now that the
  // delete timings map to DeleteMode, and --one-file-system, which sync/*
  // can't carry, keeps the same run on core/command.
  void aLimitStopIsASuccessThatDidNotFinish() {
    const QList<QPair<QStringList, QString>> routes{
        {{}, "rclonebrowser-"}, {{"--one-file-system"}, "job/"}};
    for (const auto &route : routes) {
      const QString name = route.second.left(3);
      const QString source = makeDir("limit-src-" + name);
      const QString dest = makeDir("limit-dst-" + name);
      writeFile(source + "/big.bin", QByteArray(2 * 1024 * 1024, 'x'));
      QStringList args{"sync", "--delete-during", "--max-transfer", "1k",
                       "--transfers", "1"};
      args << route.first << source << dest;

      const JobHistoryEntry entry = runCard(args, route.second);
      QVERIFY2(mSuccess, qPrintable(route.second));
      QVERIFY(!mCompletedFully);
      QCOMPARE(entry.exitCode, 8);
      QCOMPARE(entry.statusLabel, RcloneExitCode::Describe(8).name);
      QCOMPARE(entry.args, args);
      QVERIFY(CanRerun(entry));
      // The CLI ends a hard --max-transfer stop with this line, not with
      // an attempt that succeeded.
      QVERIFY2(!mOutput.contains("succeeded"), qPrintable(mOutput));
      if (route.second == "rclonebrowser-") {
        QVERIFY2(mOutput.contains(
                     "Fatal error received - not attempting retries"),
                 qPrintable(mOutput));
      }
    }
  }

  // A job that failed without counting an error failed before it got to
  // the files, as a remote that cannot be opened does. The CLI fails those
  // before its retry loop and tries once.
  void aJobThatFailedBeforeTheFilesIsNotRetried() {
    const FakeRun run = runFakeCard(
        [](const QString &path, const QJsonObject &,
           const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            reply(QJsonObject{{"finished", true},
                              {"success", false},
                              {"error", "didn't find section in config file"},
                              {"output", QJsonObject()}});
          } else {
            reply(QJsonObject{{"errors", 0}});
          }
        });
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY(!run.success);
    QCOMPARE(run.resubmits, 0);
    QVERIFY2(!run.output.contains("Attempt"), qPrintable(run.output));
  }

  // A --max-transfer stop with --cutoff-mode soft counts no fatal error,
  // and the CLI says it has nothing it can retry. A hard one is the fatal
  // line. A --max-duration stop is the fatal line whatever the stats say,
  // since cmd.Run counts the fatal error the sync returns for it.
  void aLimitStopSaysWhyItIsNotRetried_data() {
    QTest::addColumn<QString>("error");
    QTest::addColumn<int>("exitCode");
    QTest::addColumn<bool>("fatal");
    QTest::addColumn<bool>("retryable");
    QTest::addColumn<QString>("line");
    const QString transfer =
        "max transfer limit reached as set by --max-transfer";
    const QString duration =
        "max transfer duration reached as set by --max-duration";
    const QString fatalLine = "Fatal error received - not attempting retries";
    const QString noRetryLine =
        "Can't retry any of the errors - not attempting retries";
    QTest::newRow("transfer hard")
        << transfer << 8 << true << false << fatalLine;
    QTest::newRow("transfer soft")
        << transfer << 8 << false << false << noRetryLine;
    QTest::newRow("duration hard")
        << duration << 10 << true << false << fatalLine;
    QTest::newRow("duration soft")
        << duration << 10 << false << false << fatalLine;
    QTest::newRow("duration, retryable errors")
        << duration << 10 << false << true << fatalLine;
  }

  void aLimitStopSaysWhyItIsNotRetried() {
    QFETCH(QString, error);
    QFETCH(int, exitCode);
    QFETCH(bool, fatal);
    QFETCH(bool, retryable);
    QFETCH(QString, line);
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            reply(QJsonObject{{"finished", true},
                              {"success", false},
                              {"error", error},
                              {"output", QJsonObject()}});
          } else {
            reply(QJsonObject{{"errors", 1},
                              {"fatalError", fatal},
                              {"retryError", retryable}});
          }
        });
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY(run.success);
    QCOMPARE(run.entry.exitCode, exitCode);
    QCOMPARE(run.resubmits, 0);
    QVERIFY2(run.output.contains(line), qPrintable(run.output));
    QCOMPARE(run.output.count("not attempting retries"), 1);
    QVERIFY2(!run.output.contains("succeeded"), qPrintable(run.output));
  }

  // A soft stop is the job's error only when the attempt had no plain one,
  // but rclone can have counted one it never returned, and then the
  // attempt's own group says a retry could fix it. cmd.Run retries any
  // attempt like that, and exits 8 on the stop the last one returned.
  void aSoftStopWithItsOwnRetryErrorIsRetried_data() {
    QTest::addColumn<bool>("laterRetryable");
    QTest::newRow("every attempt") << true;
    QTest::newRow("only the first") << false;
  }

  // cmd.Run counts the stop the try returned on top of the group's errors,
  // so its attempt line has one error more and names the stop, whatever the
  // group counted last (measured on v1.76.0 with a destination file that
  // couldn't be hashed: the CLI's count was the group's plus one, and every
  // line ended "and: max transfer limit reached as set by --max-transfer").
  void aSoftStopWithItsOwnRetryErrorIsRetried() {
    QFETCH(bool, laterRetryable);
    const QString stop = "max transfer limit reached as set by --max-transfer";
    const QString counted = "hash: failed to open: The process cannot access "
                            "the file because it is being used by another "
                            "process.";
    int current = 1;
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &body,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            current = body.value("jobid").toInt();
            reply(QJsonObject{{"finished", true},
                              {"success", false},
                              {"error", stop},
                              {"output", QJsonObject()}});
            return;
          }
          reply(QJsonObject{{"errors", 2},
                            {"fatalError", false},
                            {"retryError", current == 1 || laterRetryable},
                            {"lastError", counted}});
        });
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY(run.success);
    QCOMPARE(run.entry.exitCode, 8);
    QCOMPARE(run.resubmits, laterRetryable ? 2 : 1);
    QCOMPARE(run.resubmittedAll.value(0).value("_group").toString(),
             QString("rclonebrowser-1-attempt-2"));
    QVERIFY2(run.output.contains("Attempt 1/3 failed with 3 errors and: " +
                                 stop),
             qPrintable(run.output));
    QCOMPARE(run.output.contains("Attempt 3/3 failed with 3 errors and: " +
                                 stop),
             laterRetryable);
    QVERIFY2(!run.output.contains(counted), qPrintable(run.output));
    QCOMPARE(run.output.count(
                 "Can't retry any of the errors - not attempting retries"),
             laterRetryable ? 0 : 1);
    QVERIFY2(!run.output.contains("succeeded"), qPrintable(run.output));
  }

  // A copy that couldn't set a destination file's modtime returns nothing,
  // and the job succeeds, but the group counted the error. cmd.Run takes
  // that last error as the try's, so the CLI tried 3 times and exited 1
  // ("Attempt n/3 failed with 1 errors and: chtimes ...: Access is
  // denied.", measured on v1.76.0) where the card used to say Finished.
  void aSuccessThatCountedErrorsIsRetried_data() {
    QTest::addColumn<bool>("retryable");
    QTest::addColumn<bool>("secondClean");
    QTest::addColumn<int>("resubmits");
    QTest::addColumn<bool>("success");
    QTest::addColumn<int>("exitCode");
    QTest::newRow("every try") << true << false << 2 << false << 1;
    QTest::newRow("the next try clean") << true << true << 1 << true << 0;
    QTest::newRow("nothing to retry") << false << false << 0 << false << 6;
  }

  void aSuccessThatCountedErrorsIsRetried() {
    QFETCH(bool, retryable);
    QFETCH(bool, secondClean);
    QFETCH(int, resubmits);
    QFETCH(bool, success);
    QFETCH(int, exitCode);
    const QString counted = "chtimes \\\\?\\C:\\dst\\a.txt: Access is denied.";
    int current = 1;
    const FakeRun run = runFakeCard([&](const QString &path,
                                        const QJsonObject &body,
                                        const FakeRcServer::Reply &reply) {
      if (path == "job/status") {
        current = body.value("jobid").toInt();
        reply(QJsonObject{{"finished", true},
                          {"success", true},
                          {"error", QString()},
                          {"output", QJsonObject()}});
        return;
      }
      if (secondClean && current > 1) {
        reply(QJsonObject{{"errors", 0}});
        return;
      }
      reply(QJsonObject{{"errors", 1},
                        {"fatalError", false},
                        {"retryError", retryable},
                        {"lastError", counted}});
    });
    QVERIFY2(run.finished, qPrintable(run.output));
    QCOMPARE(run.success, success);
    QCOMPARE(run.entry.success, success);
    QCOMPARE(run.entry.exitCode, exitCode);
    QCOMPARE(run.resubmits, resubmits);
    QCOMPARE(run.output.contains("Attempt 1/3 failed with 1 errors and: " +
                                 counted),
             retryable);
    QCOMPARE(run.output.contains("Attempt 3/3 failed with 1 errors and: " +
                                 counted),
             retryable && !secondClean);
    QCOMPARE(run.output.contains("Attempt 2/3 succeeded"), secondClean);
    QCOMPARE(run.output.contains(
                 "Can't retry any of the errors - not attempting retries"),
             !retryable);
  }

  // Measured with the CLI on v1.76.0: every --cutoff-mode ends a
  // --max-duration stop with the fatal line, and exits 10.
  void aMaxDurationStopEndsWithTheFatalLine_data() {
    QTest::addColumn<QString>("mode");
    QTest::newRow("hard") << QString("hard");
    QTest::newRow("soft") << QString("soft");
    QTest::newRow("cautious") << QString("cautious");
  }

  void aMaxDurationStopEndsWithTheFatalLine() {
    QFETCH(QString, mode);
    const QString source = makeDir("duration-src-" + mode);
    const QString dest = makeDir("duration-dst-" + mode);
    for (int i = 0; i < 4; ++i) {
      writeFile(source + QString("/f%1.bin").arg(i),
                QByteArray(1024 * 1024, char('a' + i)));
    }
    const QStringList args{"copy",          "--max-duration", "2s",
                           "--cutoff-mode", mode,             "--bwlimit-file",
                           "300k",          "--transfers",    "1",
                           source,          dest};
    const JobHistoryEntry entry = runCard(args, "rclonebrowser-");
    QVERIFY2(mSuccess, qPrintable(mOutput));
    QCOMPARE(entry.exitCode, 10);
    QVERIFY2(!mOutput.contains("succeeded"), qPrintable(mOutput));
    QVERIFY2(mOutput.contains("Fatal error received - not attempting retries"),
             qPrintable(mOutput));
    QVERIFY2(!mOutput.contains("Can't retry"), qPrintable(mOutput));
  }

  // A sync's own checks return their error without counting it, and
  // cmd.Run counts it as one. A plain one is retried on every attempt
  // (the CLI logs this line three times), and one rclone marks fatal is
  // not.
  void aSyncsOwnCheckIsRetriedLikeTheCli() {
    const QString source = makeDir("check-src");
    const QString dest = makeDir("check-dst");
    writeFile(source + "/a.txt", "a");
    const QStringList args{"sync", "--delete-after", "--no-check-dest", source,
                           dest};
    runCard(args, "rclonebrowser-");
    QVERIFY(!mSuccess);
    const QString line = "failed with 1 errors and: can't use --no-check-dest "
                         "with sync: use copy instead";
    QVERIFY2(mOutput.contains("Attempt 1/3 " + line), qPrintable(mOutput));
    QVERIFY2(mOutput.contains("Attempt 3/3 " + line), qPrintable(mOutput));
    QVERIFY2(!mOutput.contains("not attempting retries"), qPrintable(mOutput));
  }

  void aFatalCheckBeforeTheSyncIsNotRetried() {
    const FakeRun run = runFakeCard(
        [](const QString &path, const QJsonObject &,
           const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            reply(QJsonObject{
                {"finished", true},
                {"success", false},
                {"error",
                 "destination and parameter to --backup-dir mustn't overlap"},
                {"output", QJsonObject()}});
          } else {
            reply(QJsonObject{{"errors", 0}});
          }
        });
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY(!run.success);
    QCOMPARE(run.resubmits, 0);
    QVERIFY2(run.output.contains(
                 "Fatal error received - not attempting retries"),
             qPrintable(run.output));
    QVERIFY2(!run.output.contains("Attempt"), qPrintable(run.output));
    // The CLI exits 7 on a fatal error (resolveExitCode in cmd/cmd.go).
    QCOMPARE(run.entry.exitCode, 7);
    QCOMPARE(run.entry.statusLabel, RcloneExitCode::Describe(7).name);
  }

  // newPipe wraps a bad --order-by in a fatal error before the sync starts
  // (fs/sync/pipe.go), and the CLI says so and tries once. The pattern rows
  // are newLess's errors for --order-by pattern,<globs>, which v1.76.0's
  // CLI ends with the same fatal line and exit 7.
  void aBadOrderByIsFatal_data() {
    QTest::addColumn<QString>("orderBy");
    QTest::addColumn<QString>("error");
    QTest::newRow("comparison") << "foo" << "unknown --order-by comparison";
    QTest::newRow("no glob")
        << "pattern" << "pattern requires at least one glob";
    QTest::newRow("empty glob") << "pattern,," << "empty pattern glob";
    QTest::newRow("bad glob") << "pattern,[" << "bad pattern glob \"[\"";
  }

  void aBadOrderByIsFatal() {
    QFETCH(QString, orderBy);
    QFETCH(QString, error);
    const QString name = QTest::currentDataTag();
    const QString source = makeDir("order-by-src-" + name);
    const QString dest = makeDir("order-by-dst-" + name);
    writeFile(source + "/a.txt", "a");
    const QStringList args{"copy", "--order-by", orderBy, source, dest};
    const JobHistoryEntry entry = runCard(args, "rclonebrowser-");
    QVERIFY(!mSuccess);
    QVERIFY2(mOutput.contains(error), qPrintable(mOutput));
    QVERIFY2(mOutput.contains("Fatal error received - not attempting retries"),
             qPrintable(mOutput));
    QVERIFY2(!mOutput.contains("Attempt"), qPrintable(mOutput));
    QCOMPARE(entry.exitCode, 7);
  }

  // resolveExitCode (cmd/cmd.go) looks at what the error was before it
  // looks at whether it was fatal or worth a retry. Measured with the CLI
  // on v1.76.0 (2026-11-16): a source folder that isn't there exits 3 after
  // three tries, on either route. A --backup-dir or --compare-dest on a
  // server that refused the connection exits 5 after the fatal line, though
  // it isn't retried, and a --backup-dir on a remote with no config section
  // exits 7. A destination that can't be opened fails before cmd.Run and
  // exits 1.
  void theExitCodeIsWhatTheErrorWas_data() {
    QTest::addColumn<QString>("command");
    // "alias" for a missing folder on the [local] alias remote, which the
    // daemon runs, "path" for a missing local path, which goes to
    // core/command, "dir" for a folder that's there.
    QTest::addColumn<QString>("source");
    // Empty for a local folder.
    QTest::addColumn<QString>("dest");
    QTest::addColumn<QStringList>("extra");
    QTest::addColumn<QString>("route");
    QTest::addColumn<int>("exitCode");
    QTest::addColumn<QString>("line");
    QTest::addColumn<QStringList>("absent");
    const QString refused =
        ":ftp,host=127.0.0.1,port=1,user=x,pass=FCttksagUh8jS5IqsxpEKhs:x";
    const QStringList quick{"--contimeout", "10s", "--low-level-retries", "1"};
    const QString lastTry =
        "Attempt 3/3 failed with 1 errors and: directory not found";
    const QString fatalLine = "Fatal error received - not attempting retries";
    const QStringList noTries{"Attempt"};
    for (const char *command : {"copy", "sync", "move"}) {
      QTest::addRow("%s, no source folder", command)
          << QString(command) << "alias" << QString() << QStringList()
          << "rclonebrowser-" << 3 << lastTry << QStringList();
    }
    // The child's exit code is read from its log, which is JSON since
    // JobOptions::getOptions always adds --use-json-log.
    QTest::newRow("copy, no source folder, own rclone")
        << "copy" << "path" << QString() << QStringList{"--use-json-log"}
        << "job/" << 3 << "Failed to copy: directory not found"
        << QStringList();
    QTest::newRow("sync, backup dir refused")
        << "sync" << "dir" << QString()
        << (QStringList{"--backup-dir", refused} + quick) << "rclonebrowser-"
        << 5 << fatalLine << noTries;
    QTest::newRow("copy, compare dest refused")
        << "copy" << "dir" << QString()
        << (QStringList{"--compare-dest", refused} + quick)
        << "rclonebrowser-" << 5 << fatalLine << noTries;
    QTest::newRow("sync, backup dir with no section")
        << "sync" << "dir" << QString()
        << QStringList{"--backup-dir", "nosuch:bk"} << "rclonebrowser-" << 7
        << fatalLine << noTries;
    QTest::newRow("copy, destination refused")
        << "copy" << "dir" << refused << quick << "rclonebrowser-" << 1
        << "failed to make FTP connection"
        << QStringList{"Attempt", "not attempting retries"};
  }

  void theExitCodeIsWhatTheErrorWas() {
    QFETCH(QString, command);
    QFETCH(QString, source);
    QFETCH(QString, dest);
    QFETCH(QStringList, extra);
    QFETCH(QString, route);
    QFETCH(int, exitCode);
    QFETCH(QString, line);
    QFETCH(QStringList, absent);
    QString name = QString::fromLatin1(QTest::currentDataTag());
    name.replace(QChar(' '), QChar('-')).replace(QChar(','), QChar('-'));
    QString from = makeDir("exit-src-" + name);
    writeFile(from + "/a.txt", "a");
    if (source == "alias") {
      from = "local:nosuch-" + name;
    } else if (source == "path") {
      from = QDir(mDir.path()).filePath("nosuch-" + name);
    }
    const QString to = dest.isEmpty() ? makeDir("exit-dst-" + name) : dest;
    const QStringList args = QStringList{command} + extra + QStringList{from, to};
    const JobHistoryEntry entry = runCard(args, route);
    QVERIFY(!mSuccess);
    QVERIFY2(mOutput.contains(line), qPrintable(mOutput));
    for (const QString &text : absent) {
      QVERIFY2(!mOutput.contains(text), qPrintable(mOutput));
    }
    QCOMPARE(entry.exitCode, exitCode);
    QCOMPARE(entry.statusLabel, RcloneExitCode::Describe(exitCode).name);
  }

  // The fake daemon's side of the same: the code comes from the error the
  // run stopped on, after the tries ran out, a fatal error or one that
  // can't be retried. A no-retry error comes ahead of a fatal one, and a
  // cause ahead of both, as in resolveExitCode.
  void theErrorItStoppedOnGivesTheExitCode_data() {
    QTest::addColumn<QString>("error");
    QTest::addColumn<bool>("fatal");
    QTest::addColumn<bool>("retryable");
    QTest::addColumn<int>("exitCode");
    const QString refused =
        "dial tcp 127.0.0.1:1: connectex: No connection could be made "
        "because the target machine actively refused it.";
    QTest::newRow("tries out, missing folder")
        << QString("directory not found") << false << true << 3;
    QTest::newRow("tries out, missing file")
        << QString("failed to open source object: object not found") << false
        << true << 4;
    QTest::newRow("tries out, connection reset")
        << QString("read tcp 10.0.0.2:50122->10.0.0.9:22: read: connection "
                   "reset by peer")
        << false << true << 5;
    QTest::newRow("tries out, client timeout")
        << QString("Get \"https://example.com/x\": context deadline exceeded "
                   "(Client.Timeout exceeded while awaiting headers)")
        << false << true << 5;
    QTest::newRow("tries out, plain")
        << QString("failed to open source object: Access is denied.") << false
        << true << 1;
    // A local file that grew while it was copied: cmd.Run still retries the
    // run, and the CLI exits 6 on the no-low-level-retry mark (measured on
    // v1.76.0, the rc stats saying retryError).
    QTest::newRow("tries out, source file changed")
        << QString("can't copy - source file is being updated (size changed "
                   "from 3145728 to 3149728)")
        << false << true << 6;
    // Measured on v1.76.0 against rclone serve sftp with a changed key: the
    // CLI exits 6, and rc fails the sync/copy with this text.
    QTest::newRow("fatal, sftp host key")
        << QString("failed to make fs for --compare-dest [\"sf:cmp\"]: NewFs: "
                   "couldn't connect SSH: ssh: handshake failed: sftp: host "
                   "key mismatch for 127.0.0.1:47651: server offered "
                   "ecdsa-sha2-nistp256 key with fingerprint SHA256:MJvx; "
                   "pinned fingerprints for this algorithm: SHA256:IYwg -- if "
                   "the server key has changed legitimately, clear host_keys "
                   "and re-run with --sftp-pin-host-key")
        << true << false << 6;
    QTest::newRow("fatal, refused")
        << QString("failed to make fs for --backup-dir \":ftp:bk\": NewFs: "
                   "failed to make FTP connection to \"127.0.0.1:1\": ") +
               refused
        << true << false << 5;
    QTest::newRow("fatal, plain") << QString("boom") << true << false << 7;
    QTest::newRow("can't retry, plain") << QString("boom") << false << false
                                        << 6;
    QTest::newRow("can't retry, missing folder")
        << QString("directory not found") << false << false << 3;
  }

  void theErrorItStoppedOnGivesTheExitCode() {
    QFETCH(QString, error);
    QFETCH(bool, fatal);
    QFETCH(bool, retryable);
    QFETCH(int, exitCode);
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            reply(QJsonObject{{"finished", true},
                              {"success", false},
                              {"error", error},
                              {"output", QJsonObject()}});
          } else {
            reply(QJsonObject{{"errors", 1},
                              {"fatalError", fatal},
                              {"retryError", retryable},
                              {"lastError", error}});
          }
        });
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY(!run.success);
    const bool triesOut = retryable && !fatal;
    QCOMPARE(run.resubmits, triesOut ? 2 : 0);
    if (triesOut) {
      QVERIFY2(run.output.contains("Attempt 3/3 failed with 1 errors and: " +
                                   error),
               qPrintable(run.output));
    } else {
      QVERIFY2(run.output.contains(fatal ? "Fatal error received"
                                         : "Can't retry any of the errors"),
               qPrintable(run.output));
    }
    QCOMPARE(run.entry.exitCode, exitCode);
    QCOMPARE(run.entry.statusLabel, RcloneExitCode::Describe(exitCode).name);
  }

  // The bisync command wraps "bisync aborted" in a fatal error, and the CLI
  // exits 7 on it, where rc's sync/bisync hands the error back bare. Any
  // other error bisync returns is read as resolveExitCode reads it. rc's
  // answer has the run's session only when bisync ran, and a path that
  // couldn't be opened, which has none, fails before cmd.Run on the CLI and
  // exits 1. A second path that's a file is one of those: the CLI exits 1 on
  // "Source doesn't exist or is a directory and destination is a file". A
  // first path that's a file runs on core/command (measured on v1.76.0).
  void bisyncExitsOnWhatItReturned_data() {
    QTest::addColumn<QString>("error");
    QTest::addColumn<bool>("ran");
    QTest::addColumn<int>("exitCode");
    const QString refused =
        "NewFs: failed to make FTP connection to \"127.0.0.1:1\": dial tcp "
        "127.0.0.1:1: connectex: No connection could be made because the "
        "target machine actively refused it.";
    QTest::newRow("aborted") << QString("bisync aborted") << true << 7;
    QTest::newRow("returned, connection reset")
        << QString("read: connection reset by peer") << true << 5;
    QTest::newRow("returned, plain") << QString("boom") << true << 1;
    QTest::newRow("path refused") << refused << false << 1;
    QTest::newRow("second path is a file")
        << QString("is a file not a directory") << false << 1;
    QTest::newRow("returned, is a file")
        << QString("is a file not a directory") << true << 1;
  }

  void bisyncExitsOnWhatItReturned() {
    QFETCH(QString, error);
    QFETCH(bool, ran);
    QFETCH(int, exitCode);
    const QJsonObject output =
        ran ? QJsonObject{{"session", "a..b"}, {"output", ""}} : QJsonObject();
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            reply(QJsonObject{{"finished", true},
                              {"success", false},
                              {"error", error},
                              {"output", output}});
          } else {
            reply(QJsonObject{{"errors", 0}});
          }
        },
        {}, QJsonObject(), capsOff(), "sync/bisync", 1);
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY(!run.success);
    QCOMPARE(run.resubmits, 0);
    QCOMPARE(run.entry.exitCode, exitCode);
    QCOMPARE(run.entry.statusLabel, RcloneExitCode::Describe(exitCode).name);
  }

  // Stopping a native bisync partway makes rclone set its listings aside,
  // and every later run fails with "cannot find prior Path1 or Path2
  // listings" until one with --resync (measured on v1.76.1). The card
  // then offers Resync and says why, as it does when rclone's log says a
  // bisync needs one. A bisync that failed some other way gets no offer.
  void aStoppedOrAbortedBisyncOffersResync_data() {
    QTest::addColumn<bool>("stop");
    QTest::addColumn<QString>("error");
    QTest::addColumn<QString>("log");
    QTest::addColumn<bool>("offered");
    const QString canceled = "ERROR : new.bin: Failed to copy: context "
                             "canceled\n";
    QTest::newRow("stopped")
        << true << QString("bisync aborted") << canceled << true;
    QTest::newRow("aborted")
        << false << QString("bisync aborted")
        << QString("ERROR : Bisync critical error: cannot find prior "
                   "Path1 or Path2 listings\nERROR : Bisync aborted. "
                   "Must run --resync to recover.\n")
        << true;
    QTest::newRow("too many deletes")
        << false << QString("too many deletes")
        << QString("ERROR : Bisync aborted. Please try again.\n") << false;
  }

  void aStoppedOrAbortedBisyncOffersResync() {
    QFETCH(bool, stop);
    QFETCH(QString, error);
    QFETCH(QString, log);
    QFETCH(bool, offered);
    bool stopped = false;
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            if (stop && !stopped) {
              reply(QJsonObject{{"finished", false}});
              return;
            }
            reply(QJsonObject{
                {"finished", true},
                {"success", false},
                {"error", error},
                {"output", QJsonObject{{"output", log},
                                       {"session", "a..b"}}}});
            return;
          }
          reply(QJsonObject{{"errors", 1}, {"lastError", error}});
        },
        [&](RcJobWidget &card) {
          if (stop) {
            card.cancel();
            stopped = true;
          }
        },
        QJsonObject(), capsOff(), "sync/bisync", 1);
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY(!run.success);
    QCOMPARE(run.resyncOffered, offered);
    QCOMPARE(run.resyncRequests, offered ? 1 : 0);
    QCOMPARE(run.output.contains("needs --resync"), offered);
    if (stop) {
      QVERIFY2(run.output.contains("Stopping a bisync partway"),
               qPrintable(run.output));
    }
  }

  // bisync runs cmd.Run with Retry off (cmd/bisync/cmd.go), which tries once
  // and prints none of the retry loop's lines, whatever the group counted.
  void bisyncPrintsNoAttemptLines_data() {
    QTest::addColumn<QString>("error");
    QTest::addColumn<bool>("retryable");
    QTest::newRow("retryable error") << QString("bisync aborted") << true;
    QTest::newRow("transfer stop")
        << QString("max transfer limit reached as set by --max-transfer")
        << false;
  }

  void bisyncPrintsNoAttemptLines() {
    QFETCH(QString, error);
    QFETCH(bool, retryable);
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            reply(QJsonObject{{"finished", true},
                              {"success", false},
                              {"error", error},
                              {"output", QJsonObject()}});
          } else {
            reply(QJsonObject{{"errors", 1},
                              {"retryError", retryable},
                              {"lastError", "failed to open source object"}});
          }
        },
        {}, QJsonObject(), capsOff(), "sync/bisync", 1);
    QVERIFY2(run.finished, qPrintable(run.output));
    QCOMPARE(run.resubmits, 0);
    QVERIFY2(!run.output.contains("Attempt"), qPrintable(run.output));
    QVERIFY2(!run.output.contains("not attempting retries"),
             qPrintable(run.output));
  }

  // cmd.Run clears the errors and the retry flag between attempts, so an
  // attempt that only hits errors a retry can't fix is the last one, even
  // after an attempt that could be retried. Attempt 1: a locked file
  // (retryable) and an --immutable mismatch (not). Attempt 2, unlocked:
  // only the mismatch.
  void aLaterAttemptWithOnlyNoRetryErrorsIsTheLast() {
#ifdef Q_OS_WIN
    const QString source = makeDir("immutable-src");
    const QString dest = makeDir("immutable-dst");
    writeFile(source + "/keep.txt", "k");
    writeFile(source + "/locked.txt", "locked");
    writeFile(source + "/changed.txt", "AAAAAAAA");
    writeFile(dest + "/changed.txt", "BB");
    HANDLE lock = lockFile(source + "/locked.txt");
    QVERIFY(lock != INVALID_HANDLE_VALUE);
    const QStringList args{"copy", "--immutable", "--retries-sleep", "1s",
                           source, dest};
    const JobHistoryEntry entry = runCard(args, "rclonebrowser-",
                                          [&](RcJobWidget &card) {
      QPlainTextEdit *output = card.findChild<QPlainTextEdit *>("output");
      QVERIFY(output);
      QVERIFY2(QTest::qWaitFor(
                   [&]() {
                     return output->toPlainText().contains(
                         "Attempt 1/3 failed with 2 errors");
                   },
                   60000),
               qPrintable(output->toPlainText()));
      CloseHandle(lock);
      lock = INVALID_HANDLE_VALUE;
    });
    if (lock != INVALID_HANDLE_VALUE) {
      CloseHandle(lock);
    }
    QVERIFY(!mSuccess);
    QVERIFY(QFile::exists(dest + "/locked.txt"));
    QVERIFY2(!mOutput.contains("Attempt 2/3 failed"), qPrintable(mOutput));
    QVERIFY2(!mOutput.contains("Attempt 3/3"), qPrintable(mOutput));
    QVERIFY2(mOutput.contains(
                 "Can't retry any of the errors - not attempting retries"),
             qPrintable(mOutput));
    // The CLI exits 6 here, on the no-retry error it stopped for.
    QCOMPARE(entry.exitCode, 6);
#else
    QSKIP("locks a file the Windows way");
#endif
  }

  // Each attempt reads a stats group of its own, and the card adds the
  // earlier attempts' transfers and bytes to it, as one CLI run counts
  // them. Read from the first attempt's group, attempt 2 would count its
  // files twice and carry attempt 1's error.
  void eachAttemptHasAStatsGroupOfItsOwn() {
    QStringList groups;
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &body,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            if (body.value("jobid").toInt() == 1) {
              reply(QJsonObject{{"finished", true},
                                {"success", false},
                                {"error", "boom"},
                                {"output", QJsonObject()}});
            } else {
              reply(QJsonObject{{"finished", true},
                                {"success", true},
                                {"output", QJsonObject()}});
            }
            return;
          }
          const QString group = body.value("group").toString();
          if (!groups.contains(group)) {
            groups << group;
          }
          if (group == "rclonebrowser-1") {
            reply(QJsonObject{{"errors", 1},
                              {"retryError", true},
                              {"lastError", "boom"},
                              {"transfers", 2},
                              {"bytes", 100},
                              {"totalBytes", 200},
                              {"checks", 3}});
          } else {
            reply(QJsonObject{{"errors", 0},
                              {"transfers", 1},
                              {"bytes", 50},
                              {"totalBytes", 50},
                              {"checks", 4}});
          }
        });
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY2(run.success, qPrintable(run.output));
    QCOMPARE(run.resubmits, 1);
    QCOMPARE(run.resubmitted.value("_group").toString(),
             QString("rclonebrowser-1-attempt-2"));
    QCOMPARE(groups, (QStringList{"rclonebrowser-1",
                                  "rclonebrowser-1-attempt-2"}));
    QVERIFY2(run.output.contains("Attempt 1/3 failed with 1 errors and: boom"),
             qPrintable(run.output));
    QVERIFY2(run.output.contains("Attempt 2/3 succeeded"),
             qPrintable(run.output));
    QCOMPARE(run.entry.files, 3);
    QCOMPARE(run.entry.bytes, qint64(150));
    QCOMPARE(run.entry.errors, 0);
  }

  // A run on core/command (--one-file-system) sends no combined report
  // back, so the child on this PC writes it to a file (--combined, measured
  // through core/command on v1.76.1) and the card keeps that file as the
  // run's list of changes, as it does a sync/* job's. It comes after a
  // quick test: the first rcd a test process starts can miss the 30
  // second start, and a run of this test alone failed that way twice.
  void aSeparateRunKeepsItsListOfChanges() {
    const QString source = makeDir("report-src");
    const QString dest = makeDir("report-dst");
    makeDir("report-src/sub");
    writeFile(source + "/a.txt", "a");
    writeFile(source + "/sub/b.txt", "b");
    writeFile(dest + "/extra.txt", "x");
    const QString handedOut =
        QDir(makeDir("report-files")).filePath("run.txt");
    bool asked = false;
    const QStringList args{"copy", "--one-file-system", source, dest};
    const JobHistoryEntry entry =
        runCard(args, "job/", {}, [&](RcloneRcEngine &engine) {
          engine.setReportChanges(true);
          engine.setCommandReportPaths([&]() {
            asked = true;
            return handedOut;
          });
        });
    QVERIFY2(mSuccess, qPrintable(mOutput));
    QVERIFY(asked);
    QCOMPARE(entry.reportPath, handedOut);
    QFile kept(entry.reportPath);
    QVERIFY(kept.open(QIODevice::ReadOnly));
    QStringList changes;
    for (const RunReport::Entry &change :
         RunReport::Read(QString::fromUtf8(kept.readAll()), "copy")) {
      changes << RunReport::Label(change.change) + ": " + change.path;
    }
    changes.sort();
    QCOMPARE(changes, (QStringList{"Added: a.txt", "Added: sub/b.txt",
                                   "Only at destination: extra.txt"}));
  }

  // rclone counts --max-delete and --max-transfer per stats group, and the
  // CLI's one group keeps counting across attempts. A new group gets the
  // caps less what the earlier attempts deleted and moved.
  void theCapsCarryIntoTheNextAttemptsGroup() {
    int current = 1;
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &body,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            current = body.value("jobid").toInt();
            const bool last = current == 3;
            reply(QJsonObject{{"finished", true},
                              {"success", last},
                              {"error", last ? QString() : QString("boom")},
                              {"output", QJsonObject()}});
            return;
          }
          if (current == 3) {
            reply(QJsonObject{{"errors", 0}});
          } else {
            reply(QJsonObject{{"errors", 1},
                              {"retryError", true},
                              {"lastError", "boom"},
                              {"deletes", current == 1 ? 2 : 1},
                              {"bytes", current == 1 ? 1000 : 24}});
          }
        },
        {}, QJsonObject{{"MaxDelete", 5}, {"MaxTransfer", "1M"},
                        {"Transfers", 1}});
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY2(run.success, qPrintable(run.output));
    QCOMPARE(run.resubmits, 2);
    const QJsonObject second = run.resubmittedAll.at(0);
    const QJsonObject third = run.resubmittedAll.at(1);
    QCOMPARE(second.value("_group").toString(),
             QString("rclonebrowser-1-attempt-2"));
    QCOMPARE(third.value("_group").toString(),
             QString("rclonebrowser-1-attempt-3"));
    const QJsonObject config2 = second.value("_config").toObject();
    const QJsonObject config3 = third.value("_config").toObject();
    QCOMPARE(config2.value("MaxDelete").toInteger(), qint64(3));
    QCOMPARE(config2.value("MaxTransfer").toString(), QString("1047576b"));
    QCOMPARE(config2.value("Transfers").toInteger(), qint64(1));
    QCOMPARE(config3.value("MaxDelete").toInteger(), qint64(2));
    QCOMPARE(config3.value("MaxTransfer").toString(), QString("1047552b"));
    QVERIFY2(run.output.contains("Attempt 3/3 succeeded"),
             qPrintable(run.output));
  }

  // A --max-delete-size run whose deletes core/transferred doesn't list in
  // full (here it lists none, as once rclone has pruned them) can't tell
  // what they came to, so it stays in its group, which still counts them.
  // The card then reads each attempt's errors on top of the earlier ones',
  // and the group's transfers already include the earlier attempts'.
  void aDeleteSizeCapKeepsTheRunInOneGroup() {
    int current = 1;
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &body,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            current = body.value("jobid").toInt();
            const bool last = current == 3;
            reply(QJsonObject{{"finished", true},
                              {"success", last},
                              {"error", last ? QString() : QString("boom")},
                              {"output", QJsonObject()}});
            return;
          }
          const QStringList lastErrors{"boom", "boom2", "boom2"};
          const QList<int> errors{1, 3, 3};
          reply(QJsonObject{{"errors", errors.at(current - 1)},
                            {"retryError", true},
                            {"lastError", lastErrors.at(current - 1)},
                            {"deletes", current},
                            {"transfers", current}});
        },
        {}, QJsonObject{{"MaxDeleteSize", "10M"}});
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY2(run.success, qPrintable(run.output));
    QCOMPARE(run.resubmits, 2);
    for (const QJsonObject &payload : run.resubmittedAll) {
      QCOMPARE(payload.value("_group").toString(), QString("rclonebrowser-1"));
      QCOMPARE(payload.value("_config").toObject(),
               (QJsonObject{{"MaxDeleteSize", "10M"}}));
    }
    QVERIFY2(run.output.contains("Attempt 1/3 failed with 1 errors and: boom"),
             qPrintable(run.output));
    QVERIFY2(
        run.output.contains("Attempt 2/3 failed with 2 errors and: boom2"),
        qPrintable(run.output));
    QVERIFY2(run.output.contains("Attempt 3/3 succeeded"),
             qPrintable(run.output));
    QCOMPARE(run.entry.files, 3);
    QCOMPARE(run.entry.errors, 0);
  }

  // In that one group the retry flag attempt 1 raised stays up, since rc
  // can't clear a group's errors without its deletes too. A sync returns a
  // plain error ahead of one rclone marks as not worth a retry, so an
  // attempt that returned that kind had nothing a retry could fix, and it's
  // the last, as on the CLI, whose cmd.Run clears the flag between attempts.
  // A soft --max-transfer stop is that kind too. This misses a retryable
  // error rclone counted and never returned, a failed hash next to the
  // mismatch, which only a group of its own can tell apart
  // (aLockedFileNextToAnImmutableMismatchIsRetried).
  void aRetryFlagLeftFromAnEarlierAttemptIsNotThisOnes_data() {
    QTest::addColumn<QString>("error");
    QTest::addColumn<bool>("limitStop");
    QTest::newRow("immutable") << QString("immutable file modified") << false;
    QTest::newRow("deadline") << QString("context deadline exceeded")
                              << false;
    QTest::newRow("transfer stop")
        << QString("max transfer limit reached as set by --max-transfer")
        << true;
  }

  void aRetryFlagLeftFromAnEarlierAttemptIsNotThisOnes() {
    QFETCH(QString, error);
    QFETCH(bool, limitStop);
    int current = 1;
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &body,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            current = body.value("jobid").toInt();
            reply(QJsonObject{{"finished", true},
                              {"success", false},
                              {"error", current == 1 ? QString("boom") : error},
                              {"output", QJsonObject()}});
            return;
          }
          reply(QJsonObject{
              {"errors", current == 1 ? 1 : 2},
              {"retryError", true},
              {"lastError", current == 1 ? QString("boom") : error},
              {"deletes", 1}});
        },
        {}, QJsonObject{{"MaxDeleteSize", "10M"}});
    QVERIFY2(run.finished, qPrintable(run.output));
    QCOMPARE(run.success, limitStop);
    QCOMPARE(run.resubmits, 1);
    QCOMPARE(run.resubmitted.value("_group").toString(),
             QString("rclonebrowser-1"));
    QVERIFY2(run.output.contains("Attempt 1/3 failed with 1 errors and: boom"),
             qPrintable(run.output));
    QVERIFY2(run.output.contains(
                 "Can't retry any of the errors - not attempting retries"),
             qPrintable(run.output));
    QCOMPARE(run.output.count("not attempting retries"), 1);
    QVERIFY2(!run.output.contains("Attempt 2/3 failed"), qPrintable(run.output));
    QVERIFY2(!run.output.contains("Attempt 3/3"), qPrintable(run.output));
  }

  // When core/transferred lists every file the group deleted, a
  // --max-delete-size run gets a group of its own for the next attempt,
  // its cap lowered by their sizes: 3 and 4 bytes here, with a check and a
  // delete the cap refused left out. With one of them gone from the list,
  // as once rclone has pruned it, the run stays in its group. A cap the
  // daemon has from its own settings is lowered the same way. A --backup-dir
  // delete that replaces an older backup lists its name twice, with the same
  // size and times, and the two count as two deletes.
  void aDeleteSizeCapIsLoweredByWhatWasDeleted_data() {
    QTest::addColumn<bool>("allListed");
    QTest::addColumn<bool>("daemonsOwn");
    QTest::addColumn<bool>("sameName");
    QTest::addColumn<QString>("lowered");
    QTest::newRow("all listed")
        << true << false << false << QString("10485753b");
    QTest::newRow("one pruned") << false << false << false << QString();
    QTest::newRow("daemon's own") << true << true << false << QString("1017b");
    QTest::newRow("same name twice")
        << false << false << true << QString("10485752b");
  }

  void aDeleteSizeCapIsLoweredByWhatWasDeleted() {
    QFETCH(bool, allListed);
    QFETCH(bool, daemonsOwn);
    QFETCH(bool, sameName);
    QFETCH(QString, lowered);
    const auto entry = [](const QString &name, const QString &what, int size,
                          const QString &error) {
      return QJsonObject{{"name", name},
                         {"what", what},
                         {"size", size},
                         {"bytes", 0},
                         {"error", error},
                         {"group", "rclonebrowser-1"},
                         {"started_at", "2026-11-16T10:00:00Z"},
                         {"completed_at", "2026-11-16T10:00:00Z"}};
    };
    QJsonArray listed{
        entry("b.txt", "deleting", 4, QString()),
        entry("c.txt", "checking", 100, QString()),
        entry("d.txt", "deleting", 50, "--max-delete-size threshold reached")};
    if (allListed) {
      listed.prepend(entry("a.txt", "deleting", 3, QString()));
    }
    if (sameName) {
      listed.prepend(entry("b.txt", "deleting", 4, QString()));
    }
    int current = 1;
    int lists = 0;
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &body,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            current = body.value("jobid").toInt();
            const bool last = current == 2;
            reply(QJsonObject{{"finished", true},
                              {"success", last},
                              {"error", last ? QString() : QString("boom")},
                              {"output", QJsonObject()}});
            return;
          }
          const bool firstGroup =
              body.value("group").toString() == "rclonebrowser-1";
          if (path == "core/transferred") {
            lists++;
            reply(QJsonObject{
                {"transferred", firstGroup ? listed : QJsonArray()}});
            return;
          }
          if (!firstGroup) {
            reply(QJsonObject{{"errors", 0}});
            return;
          }
          reply(QJsonObject{{"errors", 1},
                            {"retryError", true},
                            {"lastError", "boom"},
                            {"deletes", 2}});
        },
        {},
        daemonsOwn ? QJsonObject()
                   : QJsonObject{{"MaxDeleteSize", "10M"}},
        daemonsOwn ? QJsonObject{{"MaxDelete", -1},
                                 {"MaxDeleteSize", 1024},
                                 {"MaxTransfer", -1}}
                   : capsOff());
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY2(run.success, qPrintable(run.output));
    QVERIFY(lists > 0);
    QCOMPARE(run.resubmits, 1);
    QCOMPARE(run.settingsReads, 1);
    const QJsonObject config = run.resubmitted.value("_config").toObject();
    if (lowered.isEmpty()) {
      QCOMPARE(run.resubmitted.value("_group").toString(),
               QString("rclonebrowser-1"));
      QCOMPARE(config, (QJsonObject{{"MaxDeleteSize", "10M"}}));
    } else {
      QCOMPARE(run.resubmitted.value("_group").toString(),
               QString("rclonebrowser-1-attempt-2"));
      QCOMPARE(config.value("MaxDeleteSize").toString(), lowered);
    }
    QVERIFY2(run.output.contains("Attempt 2/3 succeeded"),
             qPrintable(run.output));
  }

  // The daemon's caps are read again before each retry, since another
  // client can set them while the run goes on (options/set). The daemon had
  // none when it connected and has --max-delete 2 by the retry, after
  // attempt 1 deleted a file, so attempt 2 may delete one more. A daemon
  // that won't say what its caps are may have any, so the run stays in its
  // group, which still counts that delete.
  void theDaemonsCapsAreReadAgainBeforeARetry_data() {
    QTest::addColumn<bool>("answers");
    QTest::newRow("set since") << true;
    QTest::newRow("not said") << false;
  }

  void theDaemonsCapsAreReadAgainBeforeARetry() {
    QFETCH(bool, answers);
    const QJsonObject later =
        answers ? QJsonObject{{"MaxDelete", 2},
                              {"MaxDeleteSize", -1},
                              {"MaxTransfer", -1}}
                : QJsonObject();
    int current = 1;
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &body,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            current = body.value("jobid").toInt();
            const bool last = current == 2;
            reply(QJsonObject{{"finished", true},
                              {"success", last},
                              {"error", last ? QString() : QString("boom")},
                              {"output", QJsonObject()}});
            return;
          }
          if (path == "core/transferred") {
            reply(QJsonObject{{"transferred", QJsonArray()}});
            return;
          }
          if (body.value("group").toString() != "rclonebrowser-1") {
            reply(QJsonObject{{"errors", 0}});
            return;
          }
          reply(QJsonObject{{"errors", 1},
                            {"retryError", true},
                            {"lastError", "boom"},
                            {"deletes", 1}});
        },
        {}, QJsonObject(), capsOff(), "sync/copy", 3, {later});
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY2(run.success, qPrintable(run.output));
    QCOMPARE(run.resubmits, 1);
    QCOMPARE(run.settingsReads, 1);
    if (answers) {
      QCOMPARE(run.resubmitted.value("_group").toString(),
               QString("rclonebrowser-1-attempt-2"));
      QCOMPARE(run.resubmitted.value("_config")
                   .toObject()
                   .value("MaxDelete")
                   .toInteger(-1),
               qint64(1));
    } else {
      QCOMPARE(run.resubmitted.value("_group").toString(),
               QString("rclonebrowser-1"));
      QVERIFY(!run.resubmitted.contains("_config"));
    }
    QVERIFY2(run.output.contains("Attempt 2/3 succeeded"),
             qPrintable(run.output));
  }

  // Attempt 1 deletes a file core/transferred never lists, which no size
  // cap needed at the time, so attempt 2 got a group of its own. The daemon
  // has --max-delete-size 25 by attempt 3, and no group holds what attempt
  // 1 deleted, so attempt 3 may delete nothing with a size rather than
  // count from 0 and pass the cap.
  void aSizeCapAfterUncountedDeletesLeavesNoRoom() {
    const QJsonObject capped{
        {"MaxDelete", -1}, {"MaxDeleteSize", 25}, {"MaxTransfer", -1}};
    const FakeRun run = runFakeCard(
        [](const QString &path, const QJsonObject &body,
           const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            const bool last = body.value("jobid").toInt() == 3;
            reply(QJsonObject{{"finished", true},
                              {"success", last},
                              {"error", last ? QString() : QString("boom")},
                              {"output", QJsonObject()}});
            return;
          }
          if (path == "core/transferred") {
            reply(QJsonObject{{"transferred", QJsonArray()}});
            return;
          }
          const QString group = body.value("group").toString();
          if (group == "rclonebrowser-1-attempt-3") {
            reply(QJsonObject{{"errors", 0}});
            return;
          }
          reply(QJsonObject{{"errors", 1},
                            {"retryError", true},
                            {"lastError", "boom"},
                            {"deletes", group == "rclonebrowser-1" ? 1 : 0}});
        },
        {}, QJsonObject(), capsOff(), "sync/copy", 3, {capsOff(), capped});
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY2(run.success, qPrintable(run.output));
    QCOMPARE(run.resubmits, 2);
    QCOMPARE(run.settingsReads, 2);
    const QJsonObject second = run.resubmittedAll.value(0);
    QCOMPARE(second.value("_group").toString(),
             QString("rclonebrowser-1-attempt-2"));
    QVERIFY(!second.contains("_config"));
    const QJsonObject third = run.resubmittedAll.value(1);
    QCOMPARE(third.value("_group").toString(),
             QString("rclonebrowser-1-attempt-3"));
    QCOMPARE(
        third.value("_config").toObject().value("MaxDeleteSize").toString(),
        QString("0b"));
    QVERIFY2(run.output.contains("Attempt 3/3 succeeded"),
             qPrintable(run.output));
  }

  // As above, but by attempt 3 the daemon's --max-delete isn't a number, so
  // the run stays in attempt 2's group, which already counted a 7-byte
  // delete. A cap of 0 there would refuse even a 0-byte delete that a group
  // of its own lets through. A cap at what the group listed deleting
  // refuses every delete with a size and lets that one through.
  void aSizeCapInTheSameGroupLetsAZeroByteDeleteThrough() {
    const QJsonObject unsaid{
        {"MaxDelete", "x"}, {"MaxDeleteSize", 25}, {"MaxTransfer", -1}};
    const FakeRun run = runFakeCard(
        [](const QString &path, const QJsonObject &body,
           const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            const bool last = body.value("jobid").toInt() == 3;
            reply(QJsonObject{{"finished", true},
                              {"success", last},
                              {"error", last ? QString() : QString("boom")},
                              {"output", QJsonObject()}});
            return;
          }
          const QString group = body.value("group").toString();
          if (path == "core/transferred") {
            QJsonArray listed;
            if (group == "rclonebrowser-1-attempt-2") {
              listed << QJsonObject{{"name", "small.txt"},
                                    {"what", "deleting"},
                                    {"size", 7},
                                    {"started_at", "2026-11-16T12:00:00Z"},
                                    {"completed_at", "2026-11-16T12:00:00Z"}};
            }
            reply(QJsonObject{{"transferred", listed}});
            return;
          }
          reply(QJsonObject{{"errors", 1},
                            {"retryError", true},
                            {"lastError", "boom"},
                            {"deletes", 1}});
        },
        {}, QJsonObject(), capsOff(), "sync/copy", 3, {capsOff(), unsaid});
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY2(run.success, qPrintable(run.output));
    QCOMPARE(run.resubmits, 2);
    const QJsonObject third = run.resubmittedAll.value(1);
    QCOMPARE(third.value("_group").toString(),
             QString("rclonebrowser-1-attempt-2"));
    QCOMPARE(
        third.value("_config").toObject().value("MaxDeleteSize").toString(),
        QString("7b"));
    QVERIFY2(run.output.contains("Attempt 3/3 succeeded"),
             qPrintable(run.output));
  }

  // A daemon that won't say its caps keeps a run that transferred bytes in
  // one group, which then still has the retry flag an earlier try raised.
  // Here every try counts a hash failure of its own next to the soft
  // --max-transfer stop it returns. cmd.Run clears the flag between tries
  // and each try raises it again, so the CLI tries 3 times and exits 8.
  // The card used to take the flag for an old one and stop after try 2.
  void aSoftStopInTheSameGroupWithANewRetryErrorIsRetried() {
    const QString stop = "max transfer limit reached as set by --max-transfer";
    const QString hash = "failed to hash: Access is denied.";
    int current = 1;
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &body,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            current = body.value("jobid").toInt();
            reply(QJsonObject{{"finished", true},
                              {"success", false},
                              {"error", stop},
                              {"output", QJsonObject()}});
            return;
          }
          if (path == "core/transferred") {
            reply(QJsonObject{{"transferred", QJsonArray()}});
            return;
          }
          reply(QJsonObject{{"errors", current},
                            {"retryError", true},
                            {"lastError", hash},
                            {"bytes", 100}});
        },
        {}, QJsonObject(), QJsonObject());
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY2(run.success, qPrintable(run.output));
    QCOMPARE(run.resubmits, 2);
    QCOMPARE(run.resubmitted.value("_group").toString(),
             QString("rclonebrowser-1"));
    QVERIFY2(run.output.contains("Attempt 2/3 failed with 2 errors and: " +
                                 stop),
             qPrintable(run.output));
    QVERIFY2(run.output.contains("Attempt 3/3 failed with 2 errors and: " +
                                 stop),
             qPrintable(run.output));
    QVERIFY2(!run.output.contains("not attempting retries"),
             qPrintable(run.output));
    QCOMPARE(run.entry.exitCode, 8);
  }

  // cmd.Run's elapsed time is each attempt's own time plus the
  // --retries-sleep before each retry. A group's elapsedTime keeps growing
  // after its job ends, so the card adds up job/status' duration instead.
  // After a last attempt that failed with errors a retry could fix, the CLI
  // sleeps once more before it exits, so it shows 6s for the last row. It
  // doesn't after a fatal error or a Can't retry.
  void theElapsedTimeIsWhatCmdRunCounts_data() {
    QTest::addColumn<QList<double>>("durations");
    QTest::addColumn<bool>("lastSucceeds");
    QTest::addColumn<qint64>("sleepMs");
    QTest::addColumn<QString>("elapsed");
    QTest::newRow("no sleep")
        << QList<double>{2.5, 1.6} << true << qint64(0) << QString("4s");
    QTest::newRow("a sleep")
        << QList<double>{2.5, 1.6} << true << qint64(1000) << QString("5s");
    QTest::newRow("every attempt fails")
        << QList<double>{1.2, 1.2, 1.2} << false << qint64(1000)
        << QString("5s");
  }

  void theElapsedTimeIsWhatCmdRunCounts() {
    QFETCH(QList<double>, durations);
    QFETCH(bool, lastSucceeds);
    QFETCH(qint64, sleepMs);
    QFETCH(QString, elapsed);
    bool lastOk = false;
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &body,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            const qsizetype job = body.value("jobid").toInt();
            const bool ok = lastSucceeds && job == durations.size();
            lastOk = ok;
            reply(QJsonObject{{"finished", true},
                              {"success", ok},
                              {"error", ok ? QString() : QString("boom")},
                              {"duration", durations.value(job - 1)},
                              {"output", QJsonObject()}});
            return;
          }
          if (path == "core/transferred") {
            reply(QJsonObject{{"transferred", QJsonArray()}});
            return;
          }
          // The try that succeeds has a group of its own with nothing in it.
          if (lastOk) {
            reply(QJsonObject{{"errors", 0}, {"elapsedTime", 30.0}});
            return;
          }
          reply(QJsonObject{{"errors", 1},
                            {"retryError", true},
                            {"lastError", "boom"},
                            {"elapsedTime", 30.0}});
        },
        {}, QJsonObject(), capsOff(), "sync/copy", 3, {}, sleepMs);
    QVERIFY2(run.finished, qPrintable(run.output));
    QCOMPARE(run.success, lastSucceeds);
    QCOMPARE(qsizetype(run.resubmits), durations.size() - 1);
    QCOMPARE(run.elapsed, elapsed);
  }

  // Go's time.Duration.String() and time.ParseDuration (v1.76.0's toolchain).
  void readingAGoDuration_data() {
    QTest::addColumn<QString>("text");
    QTest::addColumn<qint64>("ms");
    QTest::newRow("minutes") << QString("1m29.5s") << qint64(89500);
    QTest::newRow("hours") << QString("2h0m0s") << qint64(7200000);
    QTest::newRow("milliseconds") << QString("750ms") << qint64(750);
    QTest::newRow("nanoseconds") << QString("59.999999123s") << qint64(60000);
    QTest::newRow("micro sign")
        << (QString("1500") + QChar(0x00B5) + "s") << qint64(2);
    QTest::newRow("greek mu")
        << (QString("2500") + QChar(0x03BC) + "s") << qint64(3);
    QTest::newRow("us") << QString("400us") << qint64(0);
    QTest::newRow("ns") << QString("900000ns") << qint64(1);
    QTest::newRow("zero") << QString("0s") << qint64(0);
    QTest::newRow("bare zero") << QString("0") << qint64(0);
    QTest::newRow("negative") << QString("-2s") << qint64(-2000);
    QTest::newRow("no unit") << QString("5") << qint64(-1);
    QTest::newRow("trailing number") << QString("1m30") << qint64(-1);
    QTest::newRow("empty") << QString() << qint64(-1);
    QTest::newRow("sign only") << QString("-") << qint64(-1);
    QTest::newRow("words") << QString("soon") << qint64(-1);
    // ParseDuration takes no padding and nothing past about 292 years.
    QTest::newRow("padded") << QString(" 1s") << qint64(-1);
    QTest::newRow("trailing space") << QString("1s ") << qint64(-1);
    QTest::newRow("overflow") << QString("9999999999h") << qint64(-1);
    QTest::newRow("largest")
        << QString("2562047h47m16.854775807s") << qint64(9223372036854);
  }

  void readingAGoDuration() {
    QFETCH(QString, text);
    QFETCH(qint64, ms);
    QCOMPARE(RcJobResult::GoDurationMs(text), ms);
  }

  // fserrors.ErrorRetryAfter.Error() in v1.76.0 is "try again after
  // <RFC3339Nano> (<time.Until>)".
  void readingARetryAfterWait() {
    const QString until = "2026-11-16T12:00:00.123456789Z";
    const QString wrapped =
        "Failed to copy: try again after " + until + " (1m29.5s)";
    RcJobResult::RetryAfter wait = RcJobResult::RetryAfterWait({wrapped});
    QCOMPARE(wait.waitMs, qint64(89500));
    QCOMPARE(wait.until, until);
    QCOMPARE(wait.left, QString("1m29.5s"));

    // The longest of them, as stats keeps the latest retry-after time.
    const QString shorter = "try again after 2026-11-16T11:59:00Z (30s)";
    wait = RcJobResult::RetryAfterWait({shorter, wrapped});
    QCOMPARE(wait.waitMs, qint64(89500));
    const QString both = shorter + ": " + wrapped;
    wait = RcJobResult::RetryAfterWait({both});
    QCOMPARE(wait.left, QString("1m29.5s"));

    // A time already past, or no retry-after text, is no wait at all.
    wait = RcJobResult::RetryAfterWait(
        {"try again after 2026-11-16T11:00:00Z (-2s)"});
    QCOMPARE(wait.waitMs, qint64(0));
    QVERIFY(wait.until.isEmpty());
    wait = RcJobResult::RetryAfterWait({"boom", QString()});
    QCOMPARE(wait.waitMs, qint64(0));
    wait = RcJobResult::RetryAfterWait({"try again after soon (later)"});
    QCOMPARE(wait.waitMs, qint64(0));
    // Only an error that carries a retry-after time makes cmd.Run wait, and
    // its text always has one where this has a word.
    wait = RcJobResult::RetryAfterWait({"server says: try again after noon (5m)"});
    QCOMPARE(wait.waitMs, qint64(0));

    // A wrapped text keeps the time left it had when it was made. cmd.Run
    // waits from the end of the try, the job's endTime in the same clock.
    const QString frozen = "failed to open source object: try again after "
                           "2026-11-16T06:29:30.6725768-05:00 (1m1s)";
    // To the nanosecond, as Go's Duration.String writes it, and a wait
    // that ends partway through a millisecond still waits that one out.
    wait = RcJobResult::RetryAfterWait({frozen}, "2026-11-16T11:29:28.1Z");
    QCOMPARE(wait.waitMs, qint64(2573));
    QCOMPARE(wait.until, QString("2026-11-16T06:29:30.6725768-05:00"));
    QCOMPARE(wait.left, QString("2.5725768s"));
    wait = RcJobResult::RetryAfterWait({frozen},
                                       "2026-11-16T06:28:00-05:00");
    QCOMPARE(wait.left, QString("1m30.6725768s"));
    // cmd.Run sleeps a wait under a millisecond too.
    wait = RcJobResult::RetryAfterWait({frozen},
                                       "2026-11-16T11:29:30.6721768Z");
    QCOMPARE(wait.waitMs, qint64(1));
    QCOMPARE(wait.left, QString("400") + QChar(0x00B5) + "s");
    // Past by the time the try ended, as the CLI saw it after a slow file.
    wait = RcJobResult::RetryAfterWait({frozen},
                                       "2026-11-16T11:30:36.64Z");
    QCOMPARE(wait.waitMs, qint64(0));
    QVERIFY(wait.until.isEmpty());
    // An endTime that isn't a time leaves the text's own time left.
    wait = RcJobResult::RetryAfterWait({frozen}, "later");
    QCOMPARE(wait.waitMs, qint64(61000));
    QCOMPARE(wait.left, QString("1m1s"));
    // A time left Go's ParseDuration refuses isn't one at all.
    wait = RcJobResult::RetryAfterWait(
        {"try again after 2026-11-16T12:00:00Z ( 1m1s)"}, "later");
    QCOMPARE(wait.waitMs, qint64(0));
    wait = RcJobResult::RetryAfterWait(
        {"try again after 2026-11-16T12:00:00Z (9999999999h)"});
    QCOMPARE(wait.waitMs, qint64(0));
  }

  // cmd.Run (cmd/cmd.go:275-281, v1.76.0) sleeps until the stats' retry-after
  // time and logs it before its attempt line, then sleeps --retries-sleep.
  // It sleeps out the retry-after time after the last try as well.
  void aRetryAfterWaitComesBeforeTheNextAttempt_data() {
    QTest::addColumn<QList<double>>("durations");
    QTest::addColumn<bool>("lastSucceeds");
    QTest::addColumn<QString>("left");
    QTest::addColumn<qint64>("sleepMs");
    QTest::addColumn<int>("waitLines");
    QTest::addColumn<qint64>("minWallMs");
    QTest::addColumn<QString>("elapsed");
    QTest::addColumn<QString>("endTime");
    QTest::addColumn<QString>("shown");
    QTest::newRow("before a retry")
        << QList<double>{2.5, 1.6} << true << QString("1s") << qint64(1000)
        << 1 << qint64(2000) << QString("6s") << QString() << QString("1s");
    QTest::newRow("after the last try too")
        << QList<double>{1.2, 1.2, 1.2} << false << QString("250ms")
        << qint64(0) << 3 << qint64(750) << QString("4s") << QString()
        << QString("250ms");
    QTest::newRow("already past")
        << QList<double>{2.5, 1.6} << true << QString("-2s") << qint64(0)
        << 0 << qint64(0) << QString("4s") << QString() << QString("-2s");
    // A minute left in a text made long before the try ended at 11:59:59.
    // The card waits the second that's left, and says so.
    QTest::newRow("a frozen time left")
        << QList<double>{2.5, 1.6} << true << QString("1m1s") << qint64(0)
        << 1 << qint64(1500) << QString("5s")
        << QString("2026-11-16T11:59:58.75Z") << QString("1.75s");
  }

  void aRetryAfterWaitComesBeforeTheNextAttempt() {
    QFETCH(QList<double>, durations);
    QFETCH(bool, lastSucceeds);
    QFETCH(QString, left);
    QFETCH(qint64, sleepMs);
    QFETCH(int, waitLines);
    QFETCH(qint64, minWallMs);
    QFETCH(QString, elapsed);
    QFETCH(QString, endTime);
    QFETCH(QString, shown);
    const QString until = "2026-11-16T12:00:00.5Z";
    const QString error = "Failed to copy: try again after " + until + " (" +
                          left + ")";
    QElapsedTimer wall;
    wall.start();
    bool lastOk = false;
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &body,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            const qsizetype job = body.value("jobid").toInt();
            const bool ok = lastSucceeds && job == durations.size();
            lastOk = ok;
            QJsonObject status{{"finished", true},
                               {"success", ok},
                               {"error", ok ? QString() : error},
                               {"duration", durations.value(job - 1)},
                               {"output", QJsonObject()}};
            if (!endTime.isEmpty()) {
              status.insert("endTime", endTime);
            }
            reply(status);
            return;
          }
          if (path == "core/transferred") {
            reply(QJsonObject{{"transferred", QJsonArray()}});
            return;
          }
          // The try that succeeds has a group of its own with nothing in it.
          if (lastOk) {
            reply(QJsonObject{{"errors", 0}});
            return;
          }
          reply(QJsonObject{{"errors", 1},
                            {"retryError", true},
                            {"lastError", error}});
        },
        {}, QJsonObject(), capsOff(), "sync/copy", 3, {}, sleepMs);
    const qint64 wallMs = wall.elapsed();
    QVERIFY2(run.finished, qPrintable(run.output));
    QCOMPARE(run.success, lastSucceeds);
    QCOMPARE(qsizetype(run.resubmits), durations.size() - 1);
    const QString waitLine =
        "Received retry after error - sleeping until " + until + " (" + shown +
        ")";
    QCOMPARE(int(run.output.count(waitLine)), waitLines);
    if (waitLines > 0) {
      const qsizetype waitAt = run.output.indexOf(waitLine);
      const qsizetype attemptAt =
          run.output.indexOf("Attempt 1/3 failed with 1 errors and: " + error);
      QVERIFY2(waitAt >= 0 && attemptAt > waitAt, qPrintable(run.output));
    }
    if (!lastSucceeds) {
      // The last wait comes between the last two attempt lines, and the run
      // ends only once it's over.
      const qsizetype lastAt = run.output.indexOf("Attempt 3/3 failed with ");
      const qsizetype lastWait = run.output.lastIndexOf(waitLine);
      QVERIFY2(lastWait > run.output.indexOf("Attempt 2/3 failed with ") &&
                   lastAt > lastWait,
               qPrintable(run.output));
    }
    QVERIFY2(wallMs >= minWallMs, qPrintable(QString::number(wallMs)));
    QCOMPARE(run.elapsed, elapsed);
  }

  void planningTheNextAttempt() {
    const QJsonObject off = capsOff();
    const auto payload = [](const QJsonObject &config) {
      QJsonObject out{{"srcFs", "a:"}, {"_group", "g"}};
      if (!config.isEmpty()) {
        out.insert("_config", config);
      }
      return out;
    };
    using RcJobResult::PlanNextAttempt;

    // No caps: a new group, nothing added.
    RcJobResult::NextAttempt next =
        PlanNextAttempt(payload({}), payload({}), 2, 10, 3, off);
    QVERIFY(!next.sameGroup);
    QCOMPARE(next.payload.value("_group").toString(), QString("g-attempt-2"));
    QVERIFY(!next.payload.contains("_config"));

    // A cap of 0 is a cap, and a lowered one stops at 0.
    next = PlanNextAttempt(payload({{"MaxDelete", 0}}), payload({}), 2, 0, 0,
                           off);
    QCOMPARE(next.payload.value("_config").toObject().value("MaxDelete")
                 .toInteger(-1),
             qint64(0));
    next = PlanNextAttempt(payload({{"MaxDelete", 2}, {"MaxTransfer", "1k"}}),
                           payload({}), 2, 5000, 5, off);
    QVERIFY(!next.sameGroup);
    QCOMPARE(next.payload.value("_config").toObject().value("MaxDelete")
                 .toInteger(-1),
             qint64(0));
    QCOMPARE(next.payload.value("_config").toObject().value("MaxTransfer")
                 .toString(),
             QString("0b"));

    // Off stays off.
    next = PlanNextAttempt(
        payload({{"MaxTransfer", "off"}, {"MaxDeleteSize", "OFF"}}),
        payload({}), 3, 100, 2, off);
    QVERIFY(!next.sameGroup);
    QCOMPARE(next.payload.value("_group").toString(), QString("g-attempt-3"));
    QCOMPARE(next.payload.value("_config").toObject().value("MaxTransfer")
                 .toString(),
             QString("off"));

    // A size cap on deletes: a new group only while nothing was deleted.
    const QJsonObject sized = payload({{"MaxDeleteSize", "1k"}});
    const QJsonObject current{{"srcFs", "a:"}, {"_group", "g-attempt-2"}};
    next = PlanNextAttempt(sized, current, 3, 100, 0, off);
    QVERIFY(!next.sameGroup);
    next = PlanNextAttempt(sized, current, 3, 100, 1, off);
    QVERIFY(next.sameGroup);
    QCOMPARE(next.payload, current);
    // Unless core/transferred told what those deletes came to. The cap is
    // then lowered by that, and stops at 0. Deletes of empty files leave it
    // as it was.
    next = PlanNextAttempt(sized, current, 3, 100, 1, off, 24);
    QVERIFY(!next.sameGroup);
    QCOMPARE(next.payload.value("_group").toString(), QString("g-attempt-3"));
    QCOMPARE(next.payload.value("_config").toObject().value("MaxDeleteSize")
                 .toString(),
             QString("1000b"));
    next = PlanNextAttempt(sized, current, 3, 100, 1, off, 5000);
    QCOMPARE(next.payload.value("_config").toObject().value("MaxDeleteSize")
                 .toString(),
             QString("0b"));
    next = PlanNextAttempt(sized, current, 3, 100, 2, off, 0);
    QVERIFY(!next.sameGroup);
    QCOMPARE(next.payload.value("_config").toObject().value("MaxDeleteSize")
                 .toString(),
             QString("1k"));

    // A token this can't read is no cap it can lower.
    next = PlanNextAttempt(payload({{"MaxTransfer", "1MB"}}), current, 3, 1, 0,
                           off);
    QVERIFY(next.sameGroup);
    next = PlanNextAttempt(payload({{"MaxTransfer", "1MB"}}), current, 3, 0, 0,
                           off);
    QVERIFY(!next.sameGroup);

    // A cap _config leaves out is the daemon's own, from its environment or
    // flags, which options/get gives, sizes as a byte count. It's lowered
    // like one the job set, which takes its place.
    next = PlanNextAttempt(payload({}), current, 3, 1000, 1,
                           QJsonObject{{"MaxDelete", 4},
                                       {"MaxDeleteSize", -1},
                                       {"MaxTransfer", 1048576}});
    QVERIFY(!next.sameGroup);
    QCOMPARE(next.payload.value("_config").toObject().value("MaxDelete")
                 .toInteger(-1),
             qint64(3));
    QCOMPARE(next.payload.value("_config").toObject().value("MaxTransfer")
                 .toString(),
             QString("1047576b"));
    next = PlanNextAttempt(payload({{"MaxDelete", 2}}), current, 3, 0, 1,
                           QJsonObject{{"MaxDelete", 4}});
    QCOMPARE(next.payload.value("_config").toObject().value("MaxDelete")
                 .toInteger(-1),
             qint64(1));
    // An rclone whose settings have no such key has no such cap.
    next = PlanNextAttempt(payload({}), current, 3, 100, 1,
                           QJsonObject{{"Transfers", 4}});
    QVERIFY(!next.sameGroup);
    QVERIFY(!next.payload.contains("_config"));
    // The daemon's --max-delete-size goes the same way as the job's.
    next = PlanNextAttempt(payload({}), current, 3, 0, 1,
                           QJsonObject{{"MaxDeleteSize", 1024}});
    QVERIFY(next.sameGroup);
    next = PlanNextAttempt(payload({}), current, 3, 0, 1,
                           QJsonObject{{"MaxDeleteSize", 1024}}, 24);
    QVERIFY(!next.sameGroup);
    QCOMPARE(next.payload.value("_config").toObject().value("MaxDeleteSize")
                 .toString(),
             QString("1000b"));

    // A daemon that never said may have any cap, so a run that deleted or
    // moved something stays in its group, and one that didn't has nothing
    // to carry.
    next = PlanNextAttempt(payload({}), current, 3, 0, 1, QJsonObject());
    QVERIFY(next.sameGroup);
    next = PlanNextAttempt(payload({}), current, 3, 1, 0, QJsonObject());
    QVERIFY(next.sameGroup);
    next = PlanNextAttempt(payload({}), current, 3, 0, 0, QJsonObject());
    QVERIFY(!next.sameGroup);
    // A value that isn't a number is one this can't read either.
    next = PlanNextAttempt(payload({}), current, 3, 1, 0,
                           QJsonObject{{"MaxTransfer", "1G"}});
    QVERIFY(next.sameGroup);

    // An earlier group's deletes were never all listed, which kept no run
    // in place while no size cap was set. A size cap set since, by the job
    // or the daemon, then has no room left for a delete with a size.
    next = PlanNextAttempt(sized, current, 3, 100, 1, off, -1, true);
    QVERIFY(!next.sameGroup);
    QCOMPARE(next.payload.value("_group").toString(), QString("g-attempt-3"));
    QCOMPARE(next.payload.value("_config").toObject().value("MaxDeleteSize")
                 .toString(),
             QString("0b"));
    next = PlanNextAttempt(payload({}), current, 3, 0, 1,
                           QJsonObject{{"MaxDeleteSize", 1024}}, -1, true);
    QVERIFY(!next.sameGroup);
    QCOMPARE(next.payload.value("_config").toObject().value("MaxDeleteSize")
                 .toString(),
             QString("0b"));
    // With no size cap, or nothing deleted, there's nothing to hold back.
    next = PlanNextAttempt(payload({}), current, 3, 100, 1, off, -1, true);
    QVERIFY(!next.sameGroup);
    QVERIFY(!next.payload.contains("_config"));
    next = PlanNextAttempt(sized, current, 3, 100, 0, off, -1, true);
    QVERIFY(!next.sameGroup);
    QCOMPARE(next.payload.value("_config").toObject().value("MaxDeleteSize")
                 .toString(),
             QString("1k"));
    // A run another cap keeps in its group gets the same 0 bytes there.
    next = PlanNextAttempt(
        payload({{"MaxTransfer", "1MB"}, {"MaxDeleteSize", "1k"}}), current,
        3, 1, 1, off, -1, true);
    QVERIFY(next.sameGroup);
    QCOMPARE(next.payload.value("_group").toString(), QString("g-attempt-2"));
    QCOMPARE(next.payload.value("_config").toObject().value("MaxDeleteSize")
                 .toString(),
             QString("0b"));
    // A daemon that never said keeps the run where it is, as above.
    next = PlanNextAttempt(payload({}), current, 3, 0, 1, QJsonObject(), -1,
                           true);
    QVERIFY(next.sameGroup);
    QCOMPARE(next.payload, current);

    // With no group to stay in, the caps that can be lowered are.
    const QJsonObject loose{{"srcFs", "a:"},
                            {"_config", QJsonObject{{"MaxDelete", 3},
                                                    {"MaxDeleteSize", "1k"}}}};
    next = PlanNextAttempt(loose, loose, 2, 0, 1, off);
    QVERIFY(!next.sameGroup);
    QVERIFY(!next.payload.contains("_group"));
    QCOMPARE(next.payload.value("_config").toObject().value("MaxDelete")
                 .toInteger(-1),
             qint64(2));
  }

  // What core/transferred says a group deleted. Transfers, checks and the
  // deletes a cap refused don't count. A delete that failed does, as rclone
  // counts it before it tries, and one with no size counts 0. Two deletes
  // can share their times, and a file a later answer lists again counts
  // once. A --backup-dir delete that replaces an older backup lists its name
  // twice with the same size and times (the file, then the old backup), and
  // counts twice, even once a later answer lists only one of the two.
  void countingWhatWasDeleted() {
    const auto entry = [](const QString &name, const QString &what,
                          qint64 size, const QString &error = QString()) {
      return QJsonObject{{"name", name},
                         {"what", what},
                         {"size", size},
                         {"error", error},
                         {"started_at", "2026-11-16T10:00:00Z"},
                         {"completed_at", "2026-11-16T10:00:01Z"}};
    };
    using RcJobResult::DeleteCount;
    using RcJobResult::DeletedBytes;
    RcJobResult::ListedDeletes deletes;
    RcJobResult::AddDeletes(
        QJsonObject{
            {"transferred",
             QJsonArray{
                 entry("a.txt", "deleting", 3),
                 entry("big.txt", "transferring", 100),
                 entry("c.txt", "checking", 7),
                 entry("d.txt", "deleting", 50,
                       "--max-delete-size threshold reached"),
                 entry("e.txt", "deleting", 9, "--max-delete threshold reached"),
                 entry("f.txt", "deleting", -1),
                 entry("g.txt", "deleting", 4, "Access is denied."),
                 entry("x1.txt", "deleting", 2),
                 entry("x2.txt", "deleting", 2)}}},
        &deletes);
    QCOMPARE(DeleteCount(deletes), qint64(5));
    QCOMPARE(DeletedBytes(deletes), qint64(11));
    RcJobResult::AddDeletes(
        QJsonObject{{"transferred", QJsonArray{entry("a.txt", "deleting", 3),
                                               entry("h.txt", "deleting", 5)}}},
        &deletes);
    QCOMPARE(DeleteCount(deletes), qint64(6));
    QCOMPARE(DeletedBytes(deletes), qint64(16));
    RcJobResult::AddDeletes(QJsonObject(), &deletes);
    QCOMPARE(DeleteCount(deletes), qint64(6));
    RcJobResult::AddDeletes(
        QJsonObject{
            {"transferred", QJsonArray{entry("dup.txt", "deleting", 6),
                                       entry("dup.txt", "deleting", 6)}}},
        &deletes);
    QCOMPARE(DeleteCount(deletes), qint64(8));
    QCOMPARE(DeletedBytes(deletes), qint64(28));
    RcJobResult::AddDeletes(
        QJsonObject{
            {"transferred", QJsonArray{entry("dup.txt", "deleting", 6)}}},
        &deletes);
    QCOMPARE(DeleteCount(deletes), qint64(8));
    QCOMPARE(DeletedBytes(deletes), qint64(28));
  }

  // The CLI's attempts share one --max-delete count. Attempt 1 deletes two
  // of the destination's extra files and fails on a locked one. Two more
  // extras turn up before attempt 2, which may delete only one of them
  // under --max-delete 3. In a group of its own with the cap as given, it
  // would delete both.
  void maxDeleteCountsAcrossAttempts_data() {
    QTest::addColumn<bool>("fromDaemon");
    QTest::newRow("--max-delete") << false;
    // A cap the daemon has from its own environment or flags isn't in the
    // job's _config, and options/get says what it is. The daemon here gets
    // RCLONE_MAX_DELETE from this app's environment, which loses it before
    // attempt 2 is planned, as with a daemon the app didn't start.
    QTest::newRow("daemon's own") << true;
  }

  void maxDeleteCountsAcrossAttempts() {
#ifdef Q_OS_WIN
    QFETCH(bool, fromDaemon);
    const QString name = fromDaemon ? "daemon" : "flag";
    const QString source = makeDir("cap-src-" + name);
    const QString dest = makeDir("cap-dst-" + name);
    writeFile(source + "/keep.txt", "k");
    writeFile(source + "/locked.txt", "locked");
    writeFile(dest + "/x1.txt", "1");
    writeFile(dest + "/x2.txt", "2");
    HANDLE lock = lockFile(source + "/locked.txt");
    QVERIFY(lock != INVALID_HANDLE_VALUE);
    QStringList args{"sync", "--delete-during", "--retries-sleep", "2s"};
    if (fromDaemon) {
      qputenv("RCLONE_MAX_DELETE", "3");
    } else {
      args << "--max-delete" << "3";
    }
    args << source << dest;
    runCard(args, "rclonebrowser-", [&](RcJobWidget &card) {
      qunsetenv("RCLONE_MAX_DELETE");
      QPlainTextEdit *output = card.findChild<QPlainTextEdit *>("output");
      QVERIFY(output);
      QVERIFY2(QTest::qWaitFor(
                   [&]() {
                     return output->toPlainText().contains(
                         "Attempt 1/3 failed with");
                   },
                   60000),
               qPrintable(output->toPlainText()));
      writeFile(dest + "/x3.txt", "3");
      writeFile(dest + "/x4.txt", "4");
    });
    qunsetenv("RCLONE_MAX_DELETE");
    CloseHandle(lock);
    QVERIFY(!mSuccess);
    QVERIFY(!QFile::exists(dest + "/x1.txt"));
    QVERIFY(!QFile::exists(dest + "/x2.txt"));
    const int left = int(QFile::exists(dest + "/x3.txt")) +
                     int(QFile::exists(dest + "/x4.txt"));
    QVERIFY2(left == 1, qPrintable(mOutput));
    QVERIFY2(mOutput.contains("Fatal error received - not attempting retries"),
             qPrintable(mOutput));
    QVERIFY2(!mOutput.contains("Attempt 2/3 failed"), qPrintable(mOutput));
#else
    QSKIP("locks a file the Windows way");
#endif
  }

  // A source file held open is one rclone can list but not hash. Next to an
  // --immutable mismatch, each attempt counts the hash failure, which a
  // retry could fix, and returns only the mismatch, which it can't, and the
  // CLI tries all 3 times. Under --max-delete-size, attempt 1's delete used
  // to keep the run in one group, where the mismatch the job returned was
  // all the card could go by, and it stopped after attempt 2.
  void aLockedFileNextToAnImmutableMismatchIsRetried() {
#ifdef Q_OS_WIN
    const QString source = makeDir("hash-src");
    const QString dest = makeDir("hash-dst");
    writeFile(source + "/same.txt", "AAAA");
    writeFile(source + "/moveme.txt", "m");
    writeFile(dest + "/same.txt", "BBBB");
    writeFile(dest + "/extra.txt", "extra");
    {
      QFile older(dest + "/same.txt");
      QVERIFY(older.open(QIODevice::ReadWrite));
      QVERIFY(older.setFileTime(QDateTime::currentDateTime().addDays(-1),
                                QFileDevice::FileModificationTime));
    }
    HANDLE lock = lockFile(source + "/same.txt");
    QVERIFY(lock != INVALID_HANDLE_VALUE);
    const QStringList args{"sync", "--delete-before", "--immutable",
                           "--max-delete-size", "1G", "--retries-sleep", "1s",
                           source, dest};
    const JobHistoryEntry entry = runCard(args, "rclonebrowser-");
    CloseHandle(lock);
    QVERIFY(!mSuccess);
    QVERIFY(!QFile::exists(dest + "/extra.txt"));
    QVERIFY(QFile::exists(dest + "/moveme.txt"));
    QVERIFY2(mOutput.contains("Attempt 1/3 failed"), qPrintable(mOutput));
    QVERIFY2(mOutput.contains("immutable file modified"), qPrintable(mOutput));
    QVERIFY2(mOutput.contains("Attempt 3/3 failed"), qPrintable(mOutput));
    QVERIFY2(!mOutput.contains("not attempting retries"), qPrintable(mOutput));
    // The last attempt returned the mismatch, a no-retry error, and the CLI
    // exits 6 on it.
    QCOMPARE(entry.exitCode, 6);
#else
    QSKIP("locks a file the Windows way");
#endif
  }

  // A soft --max-transfer stop next to an error a retry could fix, as the
  // CLI ran the same files on v1.76.0. A source file held open fails to
  // copy, and the job returns that plain error ahead of the stop, so
  // attempt 1 is retried, and attempt 2, with none of the cap left, stops
  // at once with nothing to retry. A destination file held open can't be
  // hashed, which rclone counts and never returns, so every attempt
  // returns only the stop with a retry error in its own group, and the CLI
  // tries all 3 times and exits 8. The card used to end after attempt 1.
  void aSoftStopNextToARetryableErrorIsRetried_data() {
    QTest::addColumn<bool>("lockDest");
    QTest::newRow("locked source") << false;
    QTest::newRow("unhashable destination") << true;
  }

  void aSoftStopNextToARetryableErrorIsRetried() {
#ifdef Q_OS_WIN
    QFETCH(bool, lockDest);
    const QString tag = lockDest ? "dst" : "src";
    const QString source = makeDir("softstop-src-" + tag);
    const QString dest = makeDir("softstop-dst-" + tag);
    writeFile(source + "/a.txt", "same content");
    if (lockDest) {
      writeFile(dest + "/a.txt", "same content");
      QFile older(dest + "/a.txt");
      QVERIFY(older.open(QIODevice::ReadWrite));
      QVERIFY(older.setFileTime(QDateTime::currentDateTime().addDays(-1),
                                QFileDevice::FileModificationTime));
    }
    const QStringList bins{"b.bin", "c.bin", "d.bin"};
    for (const QString &name : bins) {
      writeFile(source + "/" + name, QByteArray(300, 'x'));
    }
    HANDLE lock = lockFile((lockDest ? dest : source) + "/a.txt");
    QVERIFY(lock != INVALID_HANDLE_VALUE);
    const QStringList args{"copy",        "--max-transfer",  "100b",
                           "--cutoff-mode", "soft",          "--transfers",
                           "1",           "--checkers",      "1",
                           "--order-by",  "name,ascending", source,
                           dest};
    const JobHistoryEntry entry = runCard(args, "rclonebrowser-");
    CloseHandle(lock);
    QVERIFY2(mSuccess, qPrintable(mOutput));
    QCOMPARE(entry.exitCode, 8);
    QVERIFY2(mOutput.contains("Attempt 1/3 failed with "), qPrintable(mOutput));
    const bool allTries = mOutput.contains("Attempt 3/3 failed with ");
    QVERIFY2(allTries == lockDest, qPrintable(mOutput));
    const bool noRetryLine = mOutput.contains(
        "Can't retry any of the errors - not attempting retries");
    QVERIFY2(noRetryLine == !lockDest, qPrintable(mOutput));
    if (!lockDest) {
      // The count v1.76.1's CLI gives for the same files.
      QVERIFY2(mOutput.contains("Attempt 1/3 failed with 2 errors and: max "
                                "transfer limit reached as set by "
                                "--max-transfer"),
               qPrintable(mOutput));
    }
    if (lockDest) {
      // The CLI names the stop on every attempt line, not the hash failure
      // the group counted, and counts 4 errors on each (v1.76.1).
      static const QRegularExpression attemptLine(
          QStringLiteral("^Attempt \\d/3 failed with (\\d+) errors and: (.*)$"),
          QRegularExpression::MultilineOption);
      QRegularExpressionMatchIterator lines = attemptLine.globalMatch(mOutput);
      int count = 0;
      while (lines.hasNext()) {
        const QRegularExpressionMatch line = lines.next();
        QVERIFY2(line.captured(2) == QLatin1String("max transfer limit reached "
                                                   "as set by --max-transfer"),
                 qPrintable(mOutput));
        QVERIFY2(line.captured(1) == QLatin1String("4"), qPrintable(mOutput));
        count++;
      }
      QCOMPARE(count, 3);
    }
    QVERIFY(QFile::exists(dest + "/b.bin"));
    QVERIFY(!QFile::exists(dest + "/c.bin"));
#else
    QSKIP("locks a file the Windows way");
#endif
  }

  // A cancel that comes after an attempt ended, while its last stats are
  // read, stops a retry that was due. When none was due the click changed
  // nothing, and the run keeps the result it had.
  void aCancelAfterAnAttemptThatCantBeRetriedKeepsItsResult() {
    bool ended = false;
    FakeRcServer::Reply lastStats;
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            ended = true;
            reply(QJsonObject{{"finished", true},
                              {"success", false},
                              {"error", "immutable file modified"},
                              {"output", QJsonObject()}});
          } else if (ended && !lastStats) {
            lastStats = reply;
          } else {
            reply(QJsonObject{{"errors", 0}});
          }
        },
        [&](RcJobWidget &card) {
          if (!QTest::qWaitFor([&]() { return bool(lastStats); }, 20000)) {
            qWarning() << "the last stats read never came";
            return;
          }
          card.cancel();
          lastStats(QJsonObject{{"errors", 1},
                                {"retryError", false},
                                {"lastError", "immutable file modified"}});
        });
    QVERIFY2(run.finished, qPrintable(run.output));
    QCOMPARE(run.resubmits, 0);
    QVERIFY2(run.output.contains(
                 "Can't retry any of the errors - not attempting retries"),
             qPrintable(run.output));
    QVERIFY2(!run.output.contains("Cancelled"), qPrintable(run.output));
    // The CLI exits 6 after "Can't retry any of the errors".
    QCOMPARE(run.entry.exitCode, 6);
    QCOMPARE(run.entry.statusLabel, RcloneExitCode::Describe(6).name);
  }

  // Cancel clicked after the job ended, while its last stats are still on
  // the way, has no job to stop. It used to be dropped, and the failed
  // attempt was posted again as if nobody had clicked.
  void aCancelWhileTheLastStatsAreReadStopsTheRetry() {
    bool ended = false;
    FakeRcServer::Reply lastStats;
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            ended = true;
            reply(QJsonObject{{"finished", true},
                              {"success", false},
                              {"error", "directory not found"},
                              {"output", QJsonObject()}});
          } else if (ended && !lastStats) {
            lastStats = reply;
          } else {
            reply(QJsonObject{{"errors", 0}});
          }
        },
        [&](RcJobWidget &card) {
          if (!QTest::qWaitFor([&]() { return bool(lastStats); }, 20000)) {
            qWarning() << "the last stats read never came";
            return;
          }
          card.cancel();
          lastStats(QJsonObject{{"errors", 1},
                                {"retryError", true},
                                {"lastError", "directory not found"}});
        });
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY(!run.success);
    QCOMPARE(run.resubmits, 0);
    QVERIFY2(run.output.contains("Cancelled before the next attempt started."),
             qPrintable(run.output));
    QCOMPARE(run.entry.statusLabel,
             RcloneExitCode::DescribeProcess(run.entry.exitCode, false, true,
                                             false)
                 .name);
  }

  // The same click after a soft --max-transfer stop that was due a retry.
  // The run ended at the limit, and the history records that as a success,
  // so the card says so too rather than Cancelled.
  void aCancelBeforeALimitStopsRetryKeepsTheStop() {
    const QString stop = "max transfer limit reached as set by --max-transfer";
    bool ended = false;
    FakeRcServer::Reply lastStats;
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            ended = true;
            reply(QJsonObject{{"finished", true},
                              {"success", false},
                              {"error", stop},
                              {"output", QJsonObject()}});
          } else if (ended && !lastStats) {
            lastStats = reply;
          } else {
            reply(QJsonObject{{"errors", 0}});
          }
        },
        [&](RcJobWidget &card) {
          if (!QTest::qWaitFor([&]() { return bool(lastStats); }, 20000)) {
            qWarning() << "the last stats read never came";
            return;
          }
          card.cancel();
          lastStats(QJsonObject{{"errors", 1},
                                {"retryError", true},
                                {"lastError", "boom"}});
        });
    QVERIFY2(run.finished, qPrintable(run.output));
    QCOMPARE(run.resubmits, 0);
    QVERIFY2(run.output.contains("Cancelled before the next attempt started."),
             qPrintable(run.output));
    QVERIFY(run.entry.success);
    QCOMPARE(run.entry.exitCode, 8);
    QCOMPARE(run.entry.statusLabel, RcloneExitCode::Describe(8).name);
  }

  // The same click a moment later, in the pause before the next try, keeps
  // the stop as well. It used to record Cancelled with exit 1.
  void aCancelInThePauseAfterALimitStopKeepsTheStop() {
    const QString stop = "max transfer limit reached as set by --max-transfer";
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            reply(QJsonObject{{"finished", true},
                              {"success", false},
                              {"error", stop},
                              {"output", QJsonObject()}});
          } else {
            reply(QJsonObject{{"errors", 1},
                              {"retryError", true},
                              {"lastError", "boom"}});
          }
        },
        [&](RcJobWidget &card) {
          auto *pane = card.findChild<QPlainTextEdit *>("output");
          if (!pane || !QTest::qWaitFor(
                           [&]() {
                             return pane->toPlainText().contains(
                                 "Attempt 1/3 failed");
                           },
                           20000)) {
            qWarning() << "the first try never failed";
            return;
          }
          card.cancel();
        },
        QJsonObject(), capsOff(), "sync/copy", 3, {}, 20000);
    QVERIFY2(run.finished, qPrintable(run.output));
    QCOMPARE(run.resubmits, 0);
    QVERIFY2(run.output.contains("Cancelled before the next attempt started."),
             qPrintable(run.output));
    QVERIFY(run.entry.success);
    QCOMPARE(run.entry.exitCode, 8);
    QCOMPARE(run.entry.statusLabel, RcloneExitCode::Describe(8).name);
  }

  // When the stats read after a try fails, the try's last live read shows
  // what it counted. cmd.Run always has its stats, so a try that returned
  // nothing but counted errors is retried and the run exits 1, where the
  // card used to record a clean finish.
  void aFailedLastStatsReadFallsBackToTheLiveOnes() {
    const QString counted = "chtimes \\\\?\\C:\\dst\\a.txt: Access is denied.";
    bool ended = false;
    const FakeRun run = runFakeCard([&](const QString &path,
                                        const QJsonObject &,
                                        const FakeRcServer::Reply &reply) {
      if (path == "job/status") {
        ended = true;
        reply(QJsonObject{{"finished", true},
                          {"success", true},
                          {"error", QString()},
                          {"output", QJsonObject()}});
      } else if (path == "core/transferred") {
        reply(QJsonObject{{"transferred", QJsonArray()}});
      } else if (ended) {
        ended = false;
        reply(QJsonObject{{"error", "stats group not found"}, {"status", 500}});
      } else {
        reply(QJsonObject{{"errors", 1},
                          {"retryError", true},
                          {"lastError", counted}});
      }
    });
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY(!run.success);
    QCOMPARE(run.resubmits, 2);
    QVERIFY2(run.output.contains("Attempt 1/3 failed with 1 errors and: " +
                                 counted),
             qPrintable(run.output));
    QCOMPARE(run.entry.exitCode, 1);
    QCOMPARE(run.entry.statusLabel, RcloneExitCode::Describe(1).name);
  }

  // A bisync that returns nothing exits on the group's last error, and a
  // group with no retry flag counted only no-retry errors, which the CLI
  // exits 6 on (resolveExitCode in cmd/cmd.go).
  void aBisyncThatReturnedNothingExitsOnWhatItCounted_data() {
    QTest::addColumn<bool>("retryable");
    QTest::addColumn<int>("exitCode");
    QTest::newRow("only no-retry errors") << false << 6;
    QTest::newRow("a retryable error") << true << 1;
  }

  void aBisyncThatReturnedNothingExitsOnWhatItCounted() {
    QFETCH(bool, retryable);
    QFETCH(int, exitCode);
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &,
            const FakeRcServer::Reply &reply) {
          if (path == "job/status") {
            reply(QJsonObject{
                {"finished", true},
                {"success", true},
                {"error", QString()},
                {"output", QJsonObject{{"session", "a..b"}, {"output", ""}}}});
          } else {
            reply(QJsonObject{{"errors", 1},
                              {"fatalError", false},
                              {"retryError", retryable},
                              {"lastError", "the backend refused it"}});
          }
        },
        {}, QJsonObject(), capsOff(), "sync/bisync", 1);
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY(!run.success);
    QCOMPARE(run.resubmits, 0);
    QCOMPARE(run.entry.exitCode, exitCode);
    QCOMPARE(run.entry.statusLabel, RcloneExitCode::Describe(exitCode).name);
  }

  // core/stats shows only the latest error, and cmd.Run waits for the
  // latest retry-after time any error of the try set. A 500 after the 429
  // used to start the next try at once.
  void aRetryAfterAnEarlierReadSawIsWaitedFor() {
    const QString until = "2026-11-16T12:00:00Z";
    const QString tooMany =
        "failed to open source object: try again after " + until + " (1m1s)";
    const QString serverError = "HTTP error 500 (500 Internal Server Error)";
    int statusReads = 0;
    bool laterError = false;
    QElapsedTimer wall;
    wall.start();
    qint64 secondTryAt = -1;
    const FakeRun run = runFakeCard([&](const QString &path,
                                        const QJsonObject &body,
                                        const FakeRcServer::Reply &reply) {
      const int job = body.value("jobid").toInt();
      if (path == "job/status") {
        if (job == 1 && statusReads++ == 0) {
          // The first poll saw the 429. The 500 comes before the end.
          laterError = true;
          reply(QJsonObject{{"finished", false}});
          return;
        }
        if (job == 2 && secondTryAt < 0) {
          secondTryAt = wall.elapsed();
        }
        reply(QJsonObject{{"finished", true},
                          {"success", job != 1},
                          {"error", job == 1 ? serverError : QString()},
                          {"endTime", "2026-11-16T11:59:58.5Z"},
                          {"output", QJsonObject()}});
      } else if (path == "core/transferred") {
        reply(QJsonObject{{"transferred", QJsonArray()}});
      } else if (body.value("group").toString().endsWith("-attempt-2")) {
        reply(QJsonObject{{"errors", 0}});
      } else {
        reply(QJsonObject{{"errors", laterError ? 2 : 1},
                          {"retryError", true},
                          {"lastError", laterError ? serverError : tooMany}});
      }
    });
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY(run.success);
    QCOMPARE(run.resubmits, 1);
    QVERIFY2(run.output.contains("Received retry after error - sleeping until " +
                                 until + " (1.5s)"),
             qPrintable(run.output));
    QVERIFY2(secondTryAt >= 1500, qPrintable(QString::number(secondTryAt)));
  }

  // A sync's delete step returns an error it never counts, and cmd.Run
  // counts it on top of the try's own (measured on v1.76.1 with a source
  // file it couldn't hash, and with a destination file it couldn't delete).
  void aSyncsDeleteStepErrorIsCountedLikeTheCli_data() {
    QTest::addColumn<QString>("returned");
    QTest::addColumn<QString>("counted");
    QTest::newRow("deletes skipped")
        << QString("not deleting files as there were IO errors")
        << QString("hash: failed to open: The process cannot access the file "
                   "because it is being used by another process.");
    QTest::newRow("a delete failed")
        << QString("failed to delete 1 files")
        << QString("remove \\\\?\\C:\\dst\\zlocked.txt: The process cannot "
                   "access the file because it is being used by another "
                   "process.");
  }

  void aSyncsDeleteStepErrorIsCountedLikeTheCli() {
    QFETCH(QString, returned);
    QFETCH(QString, counted);
    const FakeRun run = runFakeCard([&](const QString &path,
                                        const QJsonObject &body,
                                        const FakeRcServer::Reply &reply) {
      const bool first = body.value("jobid").toInt() == 1 ||
                         body.value("group").toString() == "rclonebrowser-1";
      if (path == "job/status") {
        reply(QJsonObject{{"finished", true},
                          {"success", !first},
                          {"error", first ? returned : QString()},
                          {"output", QJsonObject()}});
      } else if (path == "core/transferred") {
        reply(QJsonObject{{"transferred", QJsonArray()}});
      } else if (!first) {
        reply(QJsonObject{{"errors", 0}});
      } else {
        reply(QJsonObject{{"errors", 1},
                          {"retryError", true},
                          {"lastError", counted}});
      }
    }, {}, QJsonObject(), capsOff(), "sync/sync");
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY(run.success);
    QCOMPARE(run.resubmits, 1);
    QVERIFY2(run.output.contains("Attempt 1/3 failed with 2 errors and: " +
                                 returned),
             qPrintable(run.output));
    QVERIFY2(run.output.contains("Attempt 2/3 succeeded"),
             qPrintable(run.output));
  }

  // A task with its own --log-file sends the child rclone's whole log
  // there, and core/command hands back an empty result. The CLI exits 3
  // on a missing source (measured on v1.76.1), and the card reads that
  // from this run's part of the file. A usage error an earlier run left
  // in it would read as 2.
  void aChildThatLogsToItsOwnFileGetsItsExitCode() {
    const QString dest = makeDir("ownlog-dst");
    const QString log = QDir(mDir.path()).filePath("ownlog.log");
    writeFile(log, "2026/11/16 12:00:00 NOTICE: Fatal error: unknown "
                   "flag: --bogus\n");
    const QStringList args{"copy",
                           "--retries",
                           "1",
                           "--use-json-log",
                           "-v",
                           "--log-file",
                           log,
                           QDir(mDir.path()).filePath("ownlog-missing"),
                           dest};
    const JobHistoryEntry entry = runCard(args, "job/");
    QVERIFY2(!mSuccess, qPrintable(mOutput));
    QCOMPARE(entry.exitCode, 3);
    QVERIFY2(mOutput.contains("directory not found"), qPrintable(mOutput));
  }

  // A remote daemon's log file isn't this computer's to read, and a file
  // now shorter than it was before the run is read from its start.
  void readingAChildLogFromItsFile() {
    const QJsonObject empty{
        {"output", QJsonObject{{"result", ""}, {"error", true}}}};
    bool unreadable = false;
    QCOMPARE(RcJobResult::WithChildLog(empty, "/var/log/rclone.log", -1,
                                       &unreadable),
             empty);
    QVERIFY(unreadable);
    const QString path = QDir(mDir.path()).filePath("child-short.log");
    writeFile(path, "short");
    const QJsonObject read =
        RcJobResult::WithChildLog(empty, path, 100, &unreadable);
    QVERIFY(!unreadable);
    QCOMPARE(read.value("output").toObject().value("result").toString(),
             QString("short"));
    // A result that isn't empty is the log already.
    const QJsonObject full{
        {"output", QJsonObject{{"result", "log"}, {"error", true}}}};
    QCOMPARE(RcJobResult::WithChildLog(full, path, 0, &unreadable), full);
    QVERIFY(!unreadable);
  }

  // A bisync with --ignore-errors whose Path2 copy refuses a new
  // modification time counts the error and still returns success. The
  // CLI then exits on the group's last error, 1 here ("Failed to bisync:
  // chtimes ...: Access is denied.", measured on v1.76.1), and so does
  // the card. Without --ignore-errors the sync's delete step returns "not
  // deleting files as there were IO errors" and bisync aborts (exit 7).
  // bisync keeps its listings under the cache folder, here the test's.
  void aBisyncThatCountedAnErrorAndReturnedNothingFails() {
#ifdef Q_OS_WIN
    struct RestoreCache {
      QByteArray value = qgetenv("LOCALAPPDATA");
      ~RestoreCache() { qputenv("LOCALAPPDATA", value); }
    } restoreCache;
    qputenv("LOCALAPPDATA",
            QDir::toNativeSeparators(makeDir("chtimes-cache")).toUtf8());
    const QString path1 = makeDir("chtimes-p1");
    const QString path2 = makeDir("chtimes-p2");
    const QDateTime before = QDateTime::currentDateTime().addDays(-2);
    // A file that stays the same, as bisync aborts a run that finds every
    // file changed.
    for (const QString &dir : {path1, path2}) {
      for (const QString &name : {"stamp.txt", "same.txt"}) {
        writeFile(dir + "/" + name, name.toUtf8());
        QFile file(dir + "/" + name);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(
            file.setFileTime(before, QFileDevice::FileModificationTime));
      }
    }
    runCard({"bisync", "--resync", path1, path2}, "job/");
    QVERIFY2(mSuccess, qPrintable(mOutput));
    {
      QFile file(path1 + "/stamp.txt");
      QVERIFY(file.open(QIODevice::ReadWrite));
      QVERIFY(file.setFileTime(before.addSecs(3600),
                               QFileDevice::FileModificationTime));
    }
    QVERIFY(denyWriteAttributes(path2 + "/stamp.txt", true));
    const JobHistoryEntry entry =
        runCard({"bisync", "--ignore-errors", path1, path2},
                "rclonebrowser-");
    QVERIFY(denyWriteAttributes(path2 + "/stamp.txt", false));
    QVERIFY2(!mSuccess, qPrintable(mOutput));
    QCOMPARE(entry.exitCode, 1);
    QVERIFY2(mOutput.contains("Access is denied."), qPrintable(mOutput));
#else
    QSKIP("denies a file's attributes the Windows way");
#endif
  }

  // The daemon has one bandwidth limit for every job on it and ignores a
  // per-job one, so a task with its own limit runs as its own rclone, and
  // the card says why it has no live progress.
  void aJobWithItsOwnLimitRunsAsItsOwnRclone() {
    const QString source = makeDir("bw-src");
    const QString dest = makeDir("bw-dst");
    writeFile(source + "/a.txt", "a");
    const QStringList args{"copy", "--bwlimit", "10M", source, dest};

    const JobHistoryEntry entry = runCard(args, "job/");
    QVERIFY(mSuccess);
    QVERIFY2(mOutput.contains("because --bwlimit is one limit shared by "
                              "every job on the daemon"),
             qPrintable(mOutput));
    QVERIFY(QFile::exists(dest + "/a.txt"));
  }

  // sync/copy doesn't retry, so the card does what the CLI's loop does: a
  // file locked for the first attempt copies on the second, and the card
  // ends with that attempt's error count.
  void aFailedAttemptIsRetriedLikeTheCli() {
#ifdef Q_OS_WIN
    const QString source = makeDir("retry-src");
    const QString dest = makeDir("retry-dst");
    writeFile(source + "/keep.txt", "k");
    writeFile(source + "/locked.txt", "locked");
    HANDLE lock = lockFile(source + "/locked.txt");
    QVERIFY(lock != INVALID_HANDLE_VALUE);
    const QStringList args{"copy", "--retries-sleep", "1s", source, dest};

    const JobHistoryEntry entry =
        runCard(args, "rclonebrowser-", [&](RcJobWidget &card) {
          QPlainTextEdit *output = card.findChild<QPlainTextEdit *>("output");
          QVERIFY(output);
          QVERIFY2(QTest::qWaitFor(
                       [&]() {
                         return output->toPlainText().contains(
                             "Attempt 1/3 failed with ");
                       },
                       60000),
                   qPrintable(output->toPlainText()));
          CloseHandle(lock);
          lock = INVALID_HANDLE_VALUE;
        });
    if (lock != INVALID_HANDLE_VALUE) {
      CloseHandle(lock);
    }
    QVERIFY2(mSuccess, qPrintable(mOutput));
    QVERIFY2(mOutput.contains("Attempt 2/3 succeeded"), qPrintable(mOutput));
    QCOMPARE(entry.errors, 0);
    QVERIFY(QFile::exists(dest + "/locked.txt"));
    QVERIFY(QFile::exists(dest + "/keep.txt"));
    // The CLI's elapsed time runs on through --retries-sleep, which no
    // attempt's stats group covers.
    QVERIFY2(mElapsed.endsWith('s') && mElapsed.chopped(1).toInt() >= 1,
             qPrintable(mElapsed));
#else
    QSKIP("locks a file the Windows way");
#endif
  }

  // --retries 1 is one attempt and no more, as on the CLI.
  void oneRetryMeansOneAttempt() {
#ifdef Q_OS_WIN
    const QString source = makeDir("once-src");
    const QString dest = makeDir("once-dst");
    writeFile(source + "/locked.txt", "locked");
    HANDLE lock = lockFile(source + "/locked.txt");
    QVERIFY(lock != INVALID_HANDLE_VALUE);
    const QStringList args{"copy", "--retries", "1", source, dest};

    const JobHistoryEntry entry = runCard(args, "rclonebrowser-");
    CloseHandle(lock);
    QVERIFY(!mSuccess);
    QVERIFY2(mOutput.contains("Attempt 1/1 failed with "), qPrintable(mOutput));
    QVERIFY2(!mOutput.contains("Attempt 2/"), qPrintable(mOutput));
    QVERIFY(entry.errors > 0);
    // A locked file is a plain error, which the CLI exits 1 on.
    QCOMPARE(entry.exitCode, 1);
#else
    QSKIP("locks a file the Windows way");
#endif
  }

  // sync/copy reports a run with nothing to copy as plain success even with
  // --error-on-no-transfer. The process route exits 9 for it, and the card
  // now says the same from the transfer count.
  void nothingToCopyOnTheNativeRouteIsExit9() {
    const QString source = makeDir("none-src");
    const QString dest = makeDir("none-dst");
    writeFile(source + "/same.txt", "unchanged");
    writeFile(dest + "/same.txt", "unchanged");
    {
      QFile copy(dest + "/same.txt");
      QVERIFY(copy.open(QIODevice::ReadWrite));
      QVERIFY(copy.setFileTime(QFileInfo(source + "/same.txt").lastModified(),
                               QFileDevice::FileModificationTime));
    }
    const QStringList args{"copy", "--error-on-no-transfer", source, dest};

    const JobHistoryEntry entry = runCard(args, "rclonebrowser-");
    QVERIFY(mSuccess);
    QVERIFY(!mCompletedFully);
    QCOMPARE(entry.exitCode, 9);
    QCOMPARE(entry.statusLabel, RcloneExitCode::Describe(9).name);
    QCOMPARE(entry.files, 0);
  }

  // The same copy with something to copy finishes fully, and the transfer
  // count comes from the stats read after the job ended.
  void aCopyThatCopiesCompletesFully() {
    const QString source = makeDir("full-src");
    const QString dest = makeDir("full-dst");
    writeFile(source + "/new.txt", "new");
    const QStringList args{"copy", "--error-on-no-transfer", source, dest};

    const JobHistoryEntry entry = runCard(args, "rclonebrowser-");
    QVERIFY(mSuccess);
    QVERIFY(mCompletedFully);
    QCOMPARE(entry.exitCode, 0);
    QCOMPARE(entry.files, 1);
    QVERIFY(QFile::exists(dest + "/new.txt"));
    // The pane and the history row name the file a real daemon copied.
    QVERIFY2(mOutput.contains("new.txt: Copied (3B)"), qPrintable(mOutput));
    QCOMPARE(entry.transferDetail.size(), 1);
    QVERIFY2(entry.transferDetail.value(0).endsWith(
                 "[info] new.txt: Copied (3B)"),
             qPrintable(entry.transferDetail.value(0)));
  }

  // On a native run the output pane said "Started through rclone rc job 1."
  // and nothing more until the job ended. rclone keeps a group's last
  // finished files in core/transferred, so each poll shows the ones the pane
  // hasn't shown yet, once each, and says how many rclone finished but no
  // longer lists.
  void aNativeRunListsEachFinishedFile() {
    const auto file = [](const QString &name, int size, const QString &what,
                         const QString &error = QString()) {
      return QJsonObject{{"name", name},
                         {"size", size},
                         {"what", what},
                         {"checked", what != "transferring"},
                         {"error", error},
                         {"started_at", "2026-12-25T00:52:54.26-05:00"},
                         {"completed_at", "2026-12-25T00:52:55.26-05:00"}};
    };
    const QJsonArray firstPoll{file("a.txt", 3, "transferring"),
                               file("b.txt", 6, "transferring"),
                               file("same.txt", 9, "checking")};
    // b.txt is still in rclone's list, and two of the five transfers the
    // stats count by now never show in it.
    const QJsonArray laterPolls{
        file("b.txt", 6, "transferring"), file("c.txt", 1536, "transferring"),
        file("old.txt", 5, "deleting"),
        file("bad.txt", 7, "transferring", "permission denied")};
    bool later = false;
    QString paneWhileRunning;
    const FakeRun run = runFakeCard(
        [&](const QString &path, const QJsonObject &,
            const FakeRcServer::Reply &reply) {
          if (path == "core/stats") {
            reply(QJsonObject{{"transfers", later ? 5 : 2},
                              {"deletes", later ? 1 : 0},
                              {"checks", 1}});
          } else if (path == "core/transferred") {
            reply(QJsonObject{{"transferred", later ? laterPolls : firstPoll}});
          } else {
            reply(QJsonObject{{"finished", later},
                              {"success", true},
                              {"output", QJsonObject()}});
          }
        },
        [&](RcJobWidget &card) {
          auto *pane = card.findChild<QPlainTextEdit *>("output");
          QVERIFY(pane);
          QTRY_VERIFY_WITH_TIMEOUT(
              pane->toPlainText().contains("b.txt: Copied (6B)"), 10000);
          paneWhileRunning = pane->toPlainText();
          later = true;
        });
    QVERIFY2(run.finished, qPrintable(run.output));
    QVERIFY2(paneWhileRunning.contains("a.txt: Copied (3B)"),
             qPrintable(paneWhileRunning));
    QVERIFY2(!run.output.contains("same.txt"), qPrintable(run.output));
    QCOMPARE(run.output.count("b.txt: Copied (6B)"), 1);
    QVERIFY2(run.output.contains("c.txt: Copied (1.500KiB)"),
             qPrintable(run.output));
    QVERIFY2(run.output.contains("old.txt: Deleted (5B)"),
             qPrintable(run.output));
    QVERIFY2(run.output.contains("bad.txt: Failed to copy: permission denied"),
             qPrintable(run.output));
    QCOMPARE(run.output.count(
                 "2 more files finished that rclone no longer lists."),
             1);
    QCOMPARE(run.entry.transferDetail.size(), 5);
    QVERIFY2(run.entry.transferDetail.value(4).endsWith(
                 "[error] bad.txt: Failed to copy: permission denied"),
             qPrintable(run.entry.transferDetail.value(4)));
  }

private:
  QTemporaryDir mDir;
  bool mSuccess = false;
  bool mCompletedFully = false;
  QString mOutput;
  QString mElapsed;

  // options/get's "main" from a daemon with every cap off.
  static QJsonObject capsOff() {
    return QJsonObject{
        {"MaxDelete", -1}, {"MaxDeleteSize", -1}, {"MaxTransfer", -1}};
  }

#ifdef Q_OS_WIN
  // Open with no sharing, so rclone can list the file but not read it.
  static HANDLE lockFile(const QString &path) {
    return CreateFileW(reinterpret_cast<LPCWSTR>(
                           QDir::toNativeSeparators(path).utf16()),
                       GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                       FILE_ATTRIBUTE_NORMAL, nullptr);
  }
#endif

#ifdef Q_OS_WIN
  // Denies everyone writing the file's attributes, or takes that back, so
  // rclone can read the file but can't set its modification time.
  static bool denyWriteAttributes(const QString &path, bool deny) {
    const QStringList args =
        deny ? QStringList{QDir::toNativeSeparators(path), "/deny",
                           "*S-1-1-0:(WA)"}
             : QStringList{QDir::toNativeSeparators(path), "/remove:d",
                           "*S-1-1-0"};
    return QProcess::execute("icacls", args) == 0;
  }
#endif

  QString makeDir(const QString &name) {
    const QString path = QDir(mDir.path()).filePath(name);
    if (!QDir().mkpath(path)) {
      qWarning() << "couldn't make" << path;
    }
    return path;
  }

  static void writeFile(const QString &path, const QByteArray &data) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
      qWarning() << "couldn't write" << path;
      return;
    }
    file.write(data);
  }

  struct FakeRun {
    bool finished = false;
    bool success = false;
    QString output;
    JobHistoryEntry entry;
    int resubmits = 0;
    // How often the card asked for the daemon's settings.
    int settingsReads = 0;
    // The last job posted again, and every one in order.
    QJsonObject resubmitted;
    QList<QJsonObject> resubmittedAll;
    // The card's elapsed time when it finished.
    QString elapsed;
    // The card offered Resync, and how often a click on it asked for one.
    bool resyncOffered = false;
    int resyncRequests = 0;
  };

  // Puts a card on a fake daemon, as attempt 1 of 3 of a sync/copy job, and
  // waits for it to finish. answers takes job/status (given the job id here),
  // core/stats and core/transferred, and anything else gets an empty answer.
  // A repost of the job counts as a resubmit and starts job 2, then job 3.
  // config, when given, is the job's _config, and daemonMain is what the
  // daemon said its own settings are when it connected. options/get gives
  // daemonLater's entries as "main" when the card asks again before each
  // retry, the last one from then on, and daemonMain when it's empty.
  // retrySleepMs is the run's --retries-sleep.
  FakeRun runFakeCard(
      const FakeRcServer::Handler &answers,
      const std::function<void(RcJobWidget &)> &whileRunning = {},
      const QJsonObject &config = QJsonObject(),
      const QJsonObject &daemonMain = capsOff(),
      const QString &endpoint = QStringLiteral("sync/copy"),
      int attempts = 3, const QList<QJsonObject> &daemonLater = {},
      qint64 retrySleepMs = 0) {
    FakeRun run;
    FakeRcServer daemon([&](const QString &path, const QJsonObject &body,
                            const FakeRcServer::Reply &reply) {
      if (path == "job/status") {
        // rclone puts the job id in every status answer, and the engine
        // takes an answer without it for a failed call.
        const QJsonValue id = body.value("jobid");
        answers(path, body, [reply, id](const QJsonObject &answer) {
          QJsonObject status = answer;
          status.insert("id", id);
          reply(status);
        });
      } else if (path == "core/stats" || path == "core/transferred") {
        answers(path, body, reply);
      } else if (path == "options/get") {
        const qsizetype read = run.settingsReads++;
        reply(QJsonObject{
            {"main", daemonLater.isEmpty()
                         ? daemonMain
                         : daemonLater.value(
                               qMin(read, daemonLater.size() - 1))}});
      } else if (path == endpoint) {
        run.resubmits++;
        run.resubmitted = body;
        run.resubmittedAll << body;
        reply(QJsonObject{{"jobid", run.resubmits + 1}});
      } else {
        reply(QJsonObject());
      }
    });
    if (!daemon.isListening()) {
      qWarning() << "the fake daemon isn't listening";
      return run;
    }
    RcloneRcEngine engine;
    engine.useRemoteDaemon(daemon.url(), "user", "pass");
    bool up = false;
    engine.ensureStartedAsync(this, [&](bool ok, const QString &) { up = ok; });
    if (!QTest::qWaitFor([&]() { return up; }, 10000)) {
      qWarning() << "the engine never reached the fake daemon";
      return run;
    }

    RcloneRcEngine::StartedJob job;
    job.jobId = 1;
    job.group = "rclonebrowser-1";
    job.endpoint = endpoint;
    job.payload = QJsonObject{{"srcFs", "nas:a"},
                              {"dstFs", "nas:b"},
                              {"_async", true},
                              {"_group", job.group}};
    if (!config.isEmpty()) {
      job.payload.insert("_config", config);
    }
    job.attempts = attempts;
    job.retrySleepMs = retrySleepMs;
    job.daemonMain = daemonMain;
    const QStringList args{"copy", "nas:a", "nas:b"};
    RcJobWidget card(&engine, job.jobId, job.group, "test run", args,
                     "nas:a", "nas:b");
    card.setHistoryArgs(args);
    card.setStartedJob(job);
    QSignalSpy finished(&card, &RcJobWidget::finished);
    if (whileRunning) {
      whileRunning(card);
    }
    run.finished = !finished.isEmpty() || finished.wait(30000);
    if (QPlainTextEdit *output = card.findChild<QPlainTextEdit *>("output")) {
      run.output = output->toPlainText();
    }
    if (QLineEdit *elapsed = card.findChild<QLineEdit *>("elapsed")) {
      run.elapsed = elapsed->text();
    }
    run.success = card.wasSuccessful();
    run.entry = card.historyEntry();
    if (auto *resync = card.findChild<QToolButton *>("resync")) {
      run.resyncOffered = true;
      QSignalSpy asked(&card, &RcJobWidget::resyncRequested);
      resync->click();
      run.resyncRequests = int(asked.count());
    }
    return run;
  }

  // Starts args on a fresh daemon, puts the card on it the way MainWindow
  // does, and waits for the card to finish. groupPrefix names the route
  // the run must have taken.
  JobHistoryEntry runCard(
      const QStringList &args, const QString &groupPrefix,
      const std::function<void(RcJobWidget &)> &whileRunning = {},
      const std::function<void(RcloneRcEngine &)> &setUp = {}) {
    mSuccess = false;
    mCompletedFully = false;
    mOutput.clear();
    mElapsed.clear();
    RcloneRcEngine engine;
    if (setUp) {
      setUp(engine);
    }
    RcloneRcEngine::StartedJob job;
    bool started = false;
    engine.runCommand(args, this,
                      [&](const RcloneRcEngine::StartedJob &result) {
                        job = result;
                        started = true;
                      });
    if (!QTest::qWaitFor([&]() { return started; }, 60000) || job.jobId < 0) {
      qWarning() << "the job never started:" << job.error;
      return JobHistoryEntry();
    }
    if (!job.group.startsWith(groupPrefix)) {
      qWarning() << "took the wrong route:" << job.group << job.routeNote;
      return JobHistoryEntry();
    }
    RcJobWidget card(&engine, job.jobId, job.group, "test run",
                     job.displayCommand, args.value(args.size() - 2),
                     args.last());
    card.setHistoryArgs(args);
    card.setStartedJob(job);
    QSignalSpy finished(&card, &RcJobWidget::finished);
    if (whileRunning) {
      whileRunning(card);
    }
    if (finished.isEmpty() && !finished.wait(120000)) {
      qWarning() << "the card never finished";
      return JobHistoryEntry();
    }
    if (QPlainTextEdit *output = card.findChild<QPlainTextEdit *>("output")) {
      mOutput = output->toPlainText();
    }
    if (QLineEdit *elapsed = card.findChild<QLineEdit *>("elapsed")) {
      mElapsed = elapsed->text();
    }
    mSuccess = card.wasSuccessful();
    mCompletedFully = card.completedFully();
    return card.historyEntry();
  }
};

QTEST_MAIN(RcJobWidgetTest)
#include "rc_job_widget_test.moc"
