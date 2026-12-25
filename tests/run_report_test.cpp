#include "job_history.h"
#include "run_report.h"
#include "test_rclone.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>

class RunReportTest : public QObject {
  Q_OBJECT

private:
  QTemporaryDir mDir;

  static bool write(const QString &path, const QByteArray &text,
                    qint64 ageSeconds = 0) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
      return false;
    }
    file.write(text);
    if (ageSeconds > 0) {
      file.setFileTime(QDateTime::currentDateTime().addSecs(-ageSeconds),
                       QFileDevice::FileModificationTime);
    }
    return true;
  }

  static QStringList described(const QVector<RunReport::Entry> &entries) {
    QStringList out;
    for (const RunReport::Entry &entry : entries) {
      out << RunReport::Label(entry.change) + ": " + entry.path;
    }
    out.sort();
    return out;
  }

private slots:
  void initTestCase() {
    QVERIFY(mDir.isValid());
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName("rclone-browser-run-report-test");
    QCoreApplication::setApplicationName("rclone-browser-run-report-test");
  }

  void readsEachCommandsReport_data() {
    QTest::addColumn<QString>("command");
    QTest::addColumn<QStringList>("changes");
    QTest::newRow("sync") << "sync"
                          << QStringList{"Added: new.txt", "Deleted: extra.txt",
                                         "Replaced: sub/changed.txt"};
    QTest::newRow("copy") << "copy"
                          << QStringList{"Added: new.txt",
                                         "Only at destination: extra.txt",
                                         "Replaced: sub/changed.txt"};
    // A move reports the file that was the same on both sides as "=" and
    // then "!", though it only deleted the source.
    QTest::newRow("move") << "move"
                          << QStringList{"Added: new.txt",
                                         "Only at destination: extra.txt",
                                         "Replaced: sub/changed.txt"};
  }

  // The report a real run writes with --combined, as the card keeps it.
  void readsEachCommandsReport() {
    QFETCH(QString, command);
    QFETCH(QStringList, changes);
    const QString rclone = FindRcloneForTests();
    if (rclone.isEmpty()) {
      QSKIP("rclone is not on PATH and RCLONE_BROWSER_TEST_RCLONE is unset");
    }
    const QString root = mDir.filePath(command);
    QVERIFY(write(root + "/s/same.txt", "same", 3600));
    QVERIFY(write(root + "/d/same.txt", "same", 3600));
    QVERIFY(write(root + "/s/new.txt", "new"));
    QVERIFY(write(root + "/s/sub/changed.txt", "changed longer"));
    QVERIFY(write(root + "/d/sub/changed.txt", "old", 3600));
    QVERIFY(write(root + "/d/extra.txt", "extra"));
    const QString config = root + "/rclone.conf";
    QVERIFY(write(config, QByteArray()));
    const QString report = root + "/report.txt";

    const QStringList args{command, root + "/s", root + "/d"};
    QVERIFY(RunReport::Wanted(args));
    QProcess run;
    run.setProcessChannelMode(QProcess::MergedChannels);
    run.start(rclone, QStringList{"--config", config} +
                          RunReport::WithReport(args, report));
    QVERIFY(run.waitForFinished(120000));
    QVERIFY2(run.exitCode() == 0, run.readAll().constData());

    QFile written(report);
    QVERIFY(written.open(QIODevice::ReadOnly));
    const QString kept =
        RunReport::Kept(QString::fromUtf8(written.readAll()), command);
    QVERIFY2(!kept.contains("same.txt"), qPrintable(kept));
    QCOMPARE(described(RunReport::Read(kept, command)), changes);

    // A retry's report follows the first try's: it finds the copied files
    // the same now, or only at the destination after a move, which leaves
    // the first try's changes standing. A move's same.txt, gone from the
    // source, is only at the destination then.
    QStringList retriedChanges = changes;
    if (command == "move") {
      retriedChanges << "Only at destination: same.txt";
      retriedChanges.sort();
    }
    const QString again = root + "/again.txt";
    run.start(rclone, QStringList{"--config", config} +
                          RunReport::WithReport(args, again));
    QVERIFY(run.waitForFinished(120000));
    QVERIFY2(run.exitCode() == 0, run.readAll().constData());
    QFile retried(again);
    QVERIFY(retried.open(QIODevice::ReadOnly));
    const QString both =
        RunReport::Kept(kept + QString::fromUtf8(retried.readAll()), command);
    QCOMPARE(described(RunReport::Read(both, command)), retriedChanges);
  }

  // A row the history drops takes its report file along, and only files in
  // the reports folder are ever deleted.
  void aDroppedRowTakesItsReportAlong() {
    QFile::remove(JobHistoryStore::GetPersistenceFilePath());
    const QString outside = mDir.filePath("outside.txt");
    QVERIFY(write(outside, "+ keep me\n"));
    QStringList reports;
    for (int i = 0; i < 3; i++) {
      const QString path = JobHistoryStore::NewReportPath();
      QVERIFY(!reports.contains(path));
      QVERIFY(write(path, "+ a.txt\n"));
      reports << path;
      JobHistoryEntry entry;
      entry.name = QString("run %1").arg(i);
      entry.startedAt = QDateTime::currentDateTimeUtc();
      entry.finishedAt = entry.startedAt;
      entry.reportPath = path;
      QVERIFY(JobHistoryStore::Append(entry, nullptr, 2));
    }
    JobHistoryEntry stray;
    stray.name = "stray";
    stray.reportPath = outside;
    QVERIFY(JobHistoryStore::Append(stray, nullptr, 2));

    QVERIFY(!QFile::exists(reports.at(0)));
    QVERIFY(!QFile::exists(reports.at(1)));
    QVERIFY(QFile::exists(reports.at(2)));
    QCOMPARE(JobHistoryStore::Load().first().reportPath, reports.at(2));
    QVERIFY(JobHistoryStore::Clear());
    QVERIFY(!QFile::exists(reports.at(2)));
    QVERIFY(QFile::exists(outside));
  }
};

QTEST_GUILESS_MAIN(RunReportTest)
#include "run_report_test.moc"
