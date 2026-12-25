#include "vfs_upload_state.h"
#include "test_rclone.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QScopeGuard>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTest>

class VfsUploadStateTest : public QObject {
  Q_OBJECT
private slots:
  void parseQueueJson() {
    const QByteArray json = R"({
      "queue": [
        {"name": "alpha.bin", "id": 1, "size": 1048576, "uploading": true},
        {"name": "beta.bin", "id": 2, "size": 512, "uploading": false}
      ]
    })";
    const VfsUploadState state = ParseVfsQueueState(json);
    QVERIFY2(state.valid, qPrintable(state.error));
    QCOMPARE(state.pendingFiles, 2);
    QCOMPARE(state.pendingBytes, quint64(1049088));
    QVERIFY(state.bytesKnown);
  }

  void parseStatsJson() {
    const QByteArray json = R"({
      "diskCache": {
        "bytesUsed": 123456789,
        "uploadsInProgress": 1,
        "uploadsQueued": 3
      }
    })";
    const VfsUploadState state = ParseVfsStatsUploadState(json);
    QVERIFY2(state.valid, qPrintable(state.error));
    QCOMPARE(state.pendingFiles, 4);
    QVERIFY(!state.bytesKnown);
  }

  void emptyQueueIsClean() {
    const VfsUploadState state = ParseVfsQueueState("{}");
    QVERIFY(state.valid);
    QVERIFY(!state.hasPendingUploads());
  }

  void byteFormatter() {
    QCOMPARE(FormatUploadByteSize(1536), QString("1.5 K"));
  }

  // rclone 1.76.1 answers this right after a write, before its first count.
  void aCacheRcloneHasNotCountedSaysSo() {
    const QByteArray early = R"({"diskCache":{"bytesUsed":0,"files":1}})";
    QCOMPARE(ParseVfsCacheBytes(early), kVfsCacheNotCounted);
    VfsCacheReading reading;
    reading.pending = ParseVfsQueueState("{}");
    reading.cacheBytes = ParseVfsCacheBytes(early);
    QCOMPARE(DescribeVfsCache(reading),
             QString("Waiting to upload: nothing. Cache: not counted yet."));
    QCOMPARE(ParseVfsCacheBytes(R"({"diskCache":{"bytesUsed":0,"files":0}})"),
             qint64(0));
  }

  // What a mount card reads, from a real VFS behind rclone's rc. rclone
  // serve webdav keeps a VFS the way a mount does, without a drive letter.
  // With --vfs-write-back 1h a file written through it waits in the cache,
  // so the queue, the cache size and the refresh all have something to show.
  void aRealVfsReportsItsWaitingUploadAndRefreshes() {
    const QString rclone = FindRcloneForTests();
    if (rclone.isEmpty()) {
      QSKIP("no rclone; set RCLONE_BROWSER_TEST_RCLONE");
    }
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString config = dir.filePath("rclone.conf");
    {
      QFile file(config);
      QVERIFY(file.open(QIODevice::WriteOnly));
    }
    QVERIFY(QDir(dir.path()).mkpath("backing"));
    const QByteArray payload(300000, 'x');
    {
      QFile file(dir.filePath("payload.bin"));
      QVERIFY(file.open(QIODevice::WriteOnly));
      file.write(payload);
    }
    quint16 webdavPort = 0;
    quint16 rcPort = 0;
    {
      QTcpServer first;
      QTcpServer second;
      QVERIFY(first.listen(QHostAddress::LocalHost));
      QVERIFY(second.listen(QHostAddress::LocalHost));
      webdavPort = first.serverPort();
      rcPort = second.serverPort();
    }
    const QString rcAddr = QString("127.0.0.1:%1").arg(rcPort);

    QProcess serve;
    serve.setProcessChannelMode(QProcess::MergedChannels);
    serve.start(rclone, {"--config", config, "serve", "webdav",
                         dir.filePath("backing"), "--addr",
                         QString("127.0.0.1:%1").arg(webdavPort), "--rc",
                         "--rc-addr", rcAddr, "--rc-no-auth",
                         "--vfs-cache-mode", "writes", "--vfs-write-back",
                         "1h", "--cache-dir", dir.filePath("cache"),
                         // rclone counts the cache's size on this pass,
                         // once a minute by default, and says 0 until then.
                         "--vfs-cache-poll-interval", "1s"});
    QVERIFY(serve.waitForStarted(30000));
    const auto stopServe = qScopeGuard([&serve]() {
      serve.kill();
      serve.waitForFinished(10000);
    });
    QByteArray out;
    const auto rc = [&](const QStringList &command) {
      QProcess process;
      process.start(rclone, QStringList{"--config", config, "rc"} + command +
                                QStringList{"--rc-addr", rcAddr});
      if (!process.waitForFinished(60000)) {
        process.kill();
        process.waitForFinished();
        return -1;
      }
      out = process.readAllStandardOutput();
      return process.exitCode();
    };
    QTRY_VERIFY_WITH_TIMEOUT(rc({"core/version"}) == 0, 30000);

    QProcess put;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("RCLONE_WEBDAV_URL",
               QString("http://127.0.0.1:%1").arg(webdavPort));
    put.setProcessEnvironment(env);
    put.setProcessChannelMode(QProcess::MergedChannels);
    put.start(rclone, {"--config", config, "copyto", dir.filePath("payload.bin"),
                       ":webdav:payload.bin"});
    QVERIFY(put.waitForFinished(60000));
    QVERIFY2(put.exitCode() == 0, put.readAll().constData());

    QCOMPARE(rc({"vfs/queue"}), 0);
    VfsCacheReading reading;
    reading.pending = ParseVfsQueueState(out);
    QVERIFY2(reading.pending.valid, out.constData());
    QCOMPARE(reading.pending.pendingFiles, 1);
    QCOMPARE(reading.pending.pendingBytes, quint64(payload.size()));
    QTRY_VERIFY2_WITH_TIMEOUT(
        rc({"vfs/stats"}) == 0 &&
            (reading.cacheBytes = ParseVfsCacheBytes(out)) > 0,
        out.constData(), 30000);
    const QString line = DescribeVfsCache(reading);
    QVERIFY2(line.startsWith("Waiting to upload: 1 file (293 K). Cache: "),
             qPrintable(line));

    // Refresh listing's own arguments, then job/status until it's done.
    QCOMPARE(rc(QStringList{"vfs/refresh"} + VfsRefreshParams()), 0);
    const qint64 jobId = ParseRcJobId(out);
    QVERIFY2(jobId >= 0, out.constData());
    RcJobStatus status;
    for (int i = 0; i < 60 && !status.finished; ++i) {
      if (i > 0) {
        QTest::qWait(500);
      }
      QCOMPARE(rc({"job/status", QString("jobid=%1").arg(jobId)}), 0);
      status = ParseRcJobStatus(out);
      QVERIFY2(status.valid, out.constData());
    }
    QVERIFY(status.finished);
    QVERIFY2(status.success, qPrintable(status.error));
  }
};

QTEST_MAIN(VfsUploadStateTest)
#include "vfs_upload_state_test.moc"
