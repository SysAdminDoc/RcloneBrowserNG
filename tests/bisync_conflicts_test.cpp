#include "bisync_conflicts.h"
#include "test_rclone.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>

class BisyncConflictsTest : public QObject {
  Q_OBJECT

private:
  QTemporaryDir mDir;
  QString mRclone;
  QString mConfig;

  // Runs rclone on the empty test config and hands back its exit code.
  int rclone(const QStringList &args, QString *output = nullptr) {
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(mRclone, QStringList{"--config", mConfig} + args);
    if (!process.waitForFinished(120000)) {
      process.kill();
      process.waitForFinished(5000);
      return -1;
    }
    if (output) {
      *output = QString::fromUtf8(process.readAll());
    }
    return process.exitStatus() == QProcess::NormalExit ? process.exitCode()
                                                        : -1;
  }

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

  static QByteArray read(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
  }

  static QStringList filesUnder(const QString &root) {
    QStringList found;
    QDirIterator it(root, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
      found << QDir(root).relativeFilePath(it.next());
    }
    found.sort();
    return found;
  }

private slots:
  void initTestCase() {
    QVERIFY(mDir.isValid());
    mRclone = FindRcloneForTests();
    if (mRclone.isEmpty()) {
      QSKIP("rclone is not on PATH and RCLONE_BROWSER_TEST_RCLONE is unset");
    }
    mConfig = mDir.filePath("rclone.conf");
    QVERIFY(write(mConfig, QByteArray()));
  }

  void aConflictIsListedAndSettled_data() {
    QTest::addColumn<int>("keep");
    QTest::addColumn<QStringList>("files");
    QTest::addColumn<QByteArray>("c");
    QTest::addColumn<QByteArray>("d");
    QTest::newRow("keep path1")
        << int(BisyncConflicts::Keep::Path1)
        << QStringList{"a.txt", "c.txt", "sub/d.txt"}
        << QByteArray("path one") << QByteArray("d one");
    QTest::newRow("keep path2")
        << int(BisyncConflicts::Keep::Path2)
        << QStringList{"a.txt", "c.txt", "sub/d.txt"} << QByteArray("two")
        << QByteArray("d2");
    QTest::newRow("keep both")
        << int(BisyncConflicts::Keep::Both)
        << QStringList{"a.txt", "c.txt.conflict1", "c.txt.conflict2",
                       "sub/d.txt.conflict1", "sub/d.txt.conflict2"}
        << QByteArray() << QByteArray();
  }

  // A real bisync's log lists both changed files with the copies it made,
  // and each choice leaves both paths alike, so the next run finds nothing.
  void aConflictIsListedAndSettled() {
    QFETCH(int, keep);
    QFETCH(QStringList, files);
    QFETCH(QByteArray, c);
    QFETCH(QByteArray, d);
    const QString root = mDir.filePath(QTest::currentDataTag());
    const QString path1 = root + "/p1";
    const QString path2 = root + "/p2";
    const QString work = root + "/work";
    // bisync stops when more than half the files it lists were deleted
    // (--max-delete 50), and settling a conflict removes two copies from
    // each path. A few more files than conflicts, as in any real folder,
    // keep the next run under that.
    for (int i = 0; i < 6; i++) {
      const QString name = QString("keep%1.txt").arg(i);
      files << name;
      for (const QString &side : {path1, path2}) {
        QVERIFY(write(side + "/" + name, "k", 3600));
      }
    }
    files.sort();
    for (const QString &side : {path1, path2}) {
      QVERIFY(write(side + "/a.txt", "a", 3600));
      QVERIFY(write(side + "/c.txt", "c", 3600));
      QVERIFY(write(side + "/sub/d.txt", "d", 3600));
    }
    const QStringList bisync{"bisync", path1, path2, "--workdir", work, "-v"};
    QString output;
    QVERIFY2(rclone(bisync + QStringList{"--resync"}, &output) == 0,
             qPrintable(output));
    QVERIFY(write(path1 + "/c.txt", "path one"));
    QVERIFY(write(path2 + "/c.txt", "two"));
    QVERIFY(write(path1 + "/sub/d.txt", "d one"));
    QVERIFY(write(path2 + "/sub/d.txt", "d2"));
    QVERIFY2(rclone(bisync, &output) == 0, qPrintable(output));

    QList<BisyncConflicts::Conflict> conflicts =
        BisyncConflicts::Parse(output);
    std::sort(conflicts.begin(), conflicts.end(),
              [](const BisyncConflicts::Conflict &a,
                 const BisyncConflicts::Conflict &b) {
                return a.name < b.name;
              });
    QCOMPARE(conflicts.size(), 2);
    QCOMPARE(conflicts.at(0).name, QStringLiteral("c.txt"));
    QCOMPARE(conflicts.at(0).path1Copy, QStringLiteral("c.txt.conflict1"));
    QCOMPARE(conflicts.at(0).path2Copy, QStringLiteral("c.txt.conflict2"));
    QCOMPARE(conflicts.at(1).name, QStringLiteral("sub/d.txt"));
    QCOMPARE(conflicts.at(1).path1Copy, QStringLiteral("sub/d.txt.conflict1"));
    QCOMPARE(conflicts.at(1).path2Copy, QStringLiteral("sub/d.txt.conflict2"));

    for (const BisyncConflicts::Conflict &conflict : conflicts) {
      for (const QStringList &command : BisyncConflicts::Commands(
               conflict, static_cast<BisyncConflicts::Keep>(keep), path1,
               path2)) {
        QString commandOutput;
        QVERIFY2(rclone(command, &commandOutput) == 0,
                 qPrintable(command.join(' ') + "\n" + commandOutput));
      }
    }
    QCOMPARE(filesUnder(path1), files);
    QCOMPARE(filesUnder(path2), files);
    if (!c.isEmpty()) {
      QCOMPARE(read(path1 + "/c.txt"), c);
      QCOMPARE(read(path2 + "/c.txt"), c);
      QCOMPARE(read(path1 + "/sub/d.txt"), d);
      QCOMPARE(read(path2 + "/sub/d.txt"), d);
    }

    QVERIFY2(rclone(bisync, &output) == 0, qPrintable(output));
    QVERIFY2(BisyncConflicts::Parse(output).isEmpty(), qPrintable(output));
    QCOMPARE(filesUnder(path1), files);
    QCOMPARE(filesUnder(path2), files);
  }
};

QTEST_GUILESS_MAIN(BisyncConflictsTest)
#include "bisync_conflicts_test.moc"
