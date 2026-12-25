#include "job_options_store.h"
#include "utils.h"

#include <QBuffer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

namespace {
JobOptions *makeTask() {
  auto jo = new JobOptions(false);
  jo->description = "Nightly upload";
  jo->operation = JobOptions::Sync;
  jo->sync = true;
  jo->syncTiming = JobOptions::After;
  jo->skipNewer = true;
  jo->transfers = "4";
  jo->checkers = "8";
  jo->source = "C:/data";
  jo->dest = "remote:backup";
  jo->isFolder = true;
  jo->DriveSharedWithMe = true;
  jo->watchFolder = true;
  jo->backupDir = "remote:backups/{date}";
  jo->backupRetainCount = 7;
  jo->conflictResolve = "newer";
  jo->vssSnapshot = true;
  jo->uniqueId = QUuid::fromString("{11111111-2222-3333-4444-555555555555}");
  return jo;
}

void writeLegacyTask(QIODevice *device, const JobOptions &jo) {
  constexpr qint32 legacyVersionWithUniqueId = 3;
  QDataStream stream(device);
  stream.setVersion(QDataStream::Qt_5_2);
  stream << jo.myName() << legacyVersionWithUniqueId << jo.description
         << static_cast<quint32>(jo.jobType)
         << static_cast<quint32>(jo.operation) << jo.sync
         << static_cast<quint32>(jo.syncTiming) << jo.skipNewer
         << jo.skipExisting << jo.compare
         << static_cast<quint32>(jo.compareOption) << jo.verbose
         << jo.sameFilesystem << jo.dontUpdateModified << jo.transfers
         << jo.checkers << jo.bandwidth << jo.minSize << jo.minAge
         << jo.maxAge << jo.maxDepth << jo.connectTimeout << jo.idleTimeout
         << jo.retries << jo.lowLevelRetries << jo.deleteExcluded
         << jo.excluded << jo.extra << jo.DriveSharedWithMe << jo.source
         << jo.dest << jo.isFolder << jo.uniqueId;
}

void verifyTaskMatches(const JobOptions *task, bool expectWatchFolder = true,
                       bool expectCurrentFields = true) {
  QCOMPARE(task->description, QString("Nightly upload"));
  QCOMPARE(task->operation, JobOptions::Sync);
  QCOMPARE(task->syncTiming, JobOptions::After);
  QVERIFY2(task->skipNewer, "skip-newer flag changed");
  QCOMPARE(task->source, QString("C:/data"));
  QCOMPARE(task->dest, QString("remote:backup"));
  QVERIFY2(task->isFolder, "folder flag changed");
  QVERIFY2(task->DriveSharedWithMe, "Drive shared flag changed");
  QCOMPARE(task->watchFolder, expectWatchFolder);
  if (expectCurrentFields) {
    QCOMPARE(task->backupDir, QString("remote:backups/{date}"));
    QCOMPARE(task->backupRetainCount, 7);
    QCOMPARE(task->conflictResolve, QString("newer"));
  } else {
    QVERIFY2(task->backupDir.isEmpty(), "legacy backup dir should be empty");
    QCOMPARE(task->backupRetainCount, 0);
    QVERIFY2(task->conflictResolve.isEmpty(),
             "legacy conflict strategy should be empty");
    QVERIFY2(!task->vssSnapshot, "legacy tasks never used a snapshot");
  }
  QCOMPARE(task->uniqueId,
           QUuid::fromString("{11111111-2222-3333-4444-555555555555}"));
}
} // namespace

class JobOptionsStoreTest : public QObject {
  Q_OBJECT

private slots:
  // kapitainsky#143 and #139: a second task that differs in one field had
  // to be built again from nothing.
  void aDuplicateKeepsEveryOptionUnderANewIdAndName() {
    JobOptions original(false);
    original.description = "Photos";
    original.operation = JobOptions::Sync;
    original.sync = true;
    original.source = "C:/Pictures";
    original.dest = "drive:Backup/Pictures";
    original.excluded = "*.tmp";
    original.extra = "--fast-list";
    original.maxDelete = 50;
    original.watchFolder = true;

    const JobOptions copy = original.Duplicate({"Photos", "Photos (copy)"});
    QCOMPARE(copy.description, QString("Photos (copy 2)"));
    QVERIFY(copy.uniqueId != original.uniqueId);
    QVERIFY(!copy.uniqueId.isNull());
    QVERIFY(!copy.watchFolder);
    QCOMPARE(copy.getOptions(), original.getOptions());
    QCOMPARE(original.Duplicate({"Photos"}).description,
             QString("Photos (copy)"));
  }

  // There was no way to carry tasks to another computer (kapitainsky#176).
  void exportedTasksLeaveSecretsOutAndImportBesideTheOthers() {
    JobOptions task(false);
    task.description = "Photos";
    task.operation = JobOptions::Sync;
    task.source = "/home/me/Pictures";
    task.dest = "olddrive:Backup/Pictures";
    task.extra = "--fast-list";
    task.heartbeatUrl = "https://hc-ping.example/secret-uuid";
    task.webhookUrl = "https://hooks.example/token";
    task.preCommand = "echo pre";
    task.postCommand = "echo post";
    task.hooksTrusted = true;
    task.watchFolder = true;
    JobOptions other(false);
    other.description = "Docs";
    other.source = "nas:docs";
    other.dest = ":local:D:/Docs";

    QByteArray bytes;
    QBuffer out(&bytes);
    QVERIFY(out.open(QIODevice::WriteOnly));
    QString error;
    QVERIFY2(WriteTaskExport(&out, {&task, &other}, &error),
             qPrintable(error));
    for (const char *secret : {"secret-uuid", "token", "echo pre", "echo post"}) {
      QVERIFY2(!bytes.contains(secret), secret);
    }

    QBuffer in(&bytes);
    QVERIFY(in.open(QIODevice::ReadOnly));
    JobOptionsStoreLoadResult imported = ReadTaskExport(&in);
    const auto cleanup =
        qScopeGuard([&imported]() { ClearJobOptionsList(&imported.tasks); });
    QVERIFY2(imported.error.isEmpty(), qPrintable(imported.error));
    QCOMPARE(imported.tasks.size(), 2);
    JobOptions *photos = imported.tasks.first();
    QCOMPARE(photos->description, QString("Photos"));
    QVERIFY(photos->uniqueId != task.uniqueId);
    QVERIFY(photos->heartbeatUrl.isEmpty() && photos->webhookUrl.isEmpty());
    QVERIFY(photos->preCommand.isEmpty() && photos->postCommand.isEmpty());
    QVERIFY(!photos->hooksTrusted && !photos->watchFolder);
    QCOMPARE(photos->extra, QString("--fast-list"));

    QCOMPARE(TaskRemoteName("nas:docs"), QString("nas"));
    QVERIFY(TaskRemoteName(":local:D:/Docs").isEmpty());
    QVERIFY(TaskRemoteName("/srv/a:b").isEmpty());
    QCOMPARE(UnknownTaskRemotes(imported.tasks, {"nas"}),
             QStringList{"olddrive"});
    RenameTaskRemotes(imported.tasks, {{"olddrive", "drive"}});
    QCOMPARE(photos->dest, QString("drive:Backup/Pictures"));
    QCOMPARE(photos->source, QString("/home/me/Pictures"));
    QCOMPARE(imported.tasks.last()->source, QString("nas:docs"));
  }

  void newFormatRoundTrip() {
    QList<JobOptions *> tasks;
    tasks.append(makeTask());

    QByteArray bytes;
    QBuffer out(&bytes);
    QVERIFY2(out.open(QIODevice::WriteOnly), "failed to open write buffer");
    QString error;
    QVERIFY2(WriteJobOptionsStore(&out, tasks, &error),
             qPrintable("failed to write new store: " + error));
    out.close();

    QBuffer in(&bytes);
    QVERIFY2(in.open(QIODevice::ReadOnly), "failed to open read buffer");
    JobOptionsStoreLoadResult loaded = ReadJobOptionsStore(&in);
    QVERIFY2(loaded.error.isEmpty(),
             qPrintable("failed to read new store: " + loaded.error));
    QVERIFY2(!loaded.migratedFromLegacy, "new store was marked legacy");
    QCOMPARE(loaded.tasks.size(), 1);
    verifyTaskMatches(loaded.tasks.first());
    ClearJobOptionsList(&loaded.tasks);
    ClearJobOptionsList(&tasks);
  }

  // tasks.json, the file the app saves to.
  void jsonRoundTrip() {
    QList<JobOptions *> tasks;
    tasks.append(makeTask());
    tasks.first()->verifyAfterTransfer = true;

    QByteArray bytes;
    QBuffer out(&bytes);
    QVERIFY(out.open(QIODevice::WriteOnly));
    QString error;
    QVERIFY2(WriteJobOptionsStoreJson(&out, tasks, &error), qPrintable(error));
    out.close();

    QBuffer in(&bytes);
    QVERIFY(in.open(QIODevice::ReadOnly));
    JobOptionsStoreLoadResult loaded = ReadJobOptionsStoreJson(&in);
    QVERIFY2(loaded.error.isEmpty(), qPrintable(loaded.error));
    QCOMPARE(loaded.tasks.size(), 1);
    const JobOptions *task = loaded.tasks.first();
    verifyTaskMatches(task);
    QVERIFY2(task->vssSnapshot, "snapshot option lost");
    QVERIFY2(task->snapshotApplies(), "a Sync task reads its source only");
    QVERIFY2(task->verifyAfterTransfer, "verify option lost");
    ClearJobOptionsList(&loaded.tasks);
    ClearJobOptionsList(&tasks);
  }

  void jsonRoundTripKeepsTheDeleteCap() {
    QList<JobOptions *> tasks;
    tasks.append(makeTask());
    tasks.first()->maxDelete = 250;
    tasks.append(makeTask());
    tasks.last()->maxDelete = 0;

    QByteArray bytes;
    QBuffer out(&bytes);
    QVERIFY(out.open(QIODevice::WriteOnly));
    QString error;
    QVERIFY2(WriteJobOptionsStoreJson(&out, tasks, &error), qPrintable(error));
    out.close();

    QBuffer in(&bytes);
    QVERIFY(in.open(QIODevice::ReadOnly));
    JobOptionsStoreLoadResult loaded = ReadJobOptionsStoreJson(&in);
    QVERIFY2(loaded.error.isEmpty(), qPrintable(loaded.error));
    QCOMPARE(loaded.tasks.size(), 2);
    QCOMPARE(loaded.tasks.at(0)->maxDelete, 250);
    // Zero is a real cap (delete nothing), not "off".
    QCOMPARE(loaded.tasks.at(1)->maxDelete, 0);
    ClearJobOptionsList(&loaded.tasks);
    ClearJobOptionsList(&tasks);
  }

  // A tasks.json from before the cap has no key. Those tasks keep running
  // the way they always did, and the store stays at version 1 so an older
  // build still opens it.
  void aTaskSavedBeforeTheCapRunsWithoutOne() {
    QJsonObject old{{"description", "Old Sync"},
                    {"jobType", static_cast<int>(JobOptions::Upload)},
                    {"operation", static_cast<int>(JobOptions::Sync)},
                    {"source", "C:/data"},
                    {"dest", "remote:data"}};
    QJsonObject garbled = old;
    garbled["description"] = "Garbled Sync";
    garbled["maxDelete"] = -40;
    QByteArray bytes =
        QJsonDocument(QJsonObject{{"version", 1},
                                  {"tasks", QJsonArray{old, garbled}}})
            .toJson();
    QBuffer in(&bytes);
    QVERIFY(in.open(QIODevice::ReadOnly));
    JobOptionsStoreLoadResult loaded = ReadJobOptionsStoreJson(&in);
    QVERIFY2(loaded.error.isEmpty(), qPrintable(loaded.error));
    QCOMPARE(loaded.tasks.size(), 2);
    QCOMPARE(loaded.tasks.at(0)->maxDelete, -1);
    QVERIFY(!loaded.tasks.at(0)->getOptions().contains("--max-delete"));
    QCOMPARE(loaded.tasks.at(1)->maxDelete, -1);
    QVERIFY(!loaded.tasks.at(1)->getOptions().contains("--max-delete"));

    QList<JobOptions *> tasks{loaded.tasks.at(0)};
    QByteArray saved;
    QBuffer out(&saved);
    QVERIFY(out.open(QIODevice::WriteOnly));
    QString error;
    QVERIFY2(WriteJobOptionsStoreJson(&out, tasks, &error), qPrintable(error));
    QCOMPARE(QJsonDocument::fromJson(saved).object().value("version").toInt(),
             1);
    ClearJobOptionsList(&loaded.tasks);
  }

  // The flags that decide how long a big sync takes and how it stops keep
  // their values through tasks.json and reach the copied command. A task
  // saved before them has none and runs with rclone's defaults.
  void theEfficiencyFlagsRoundTripAndReachTheCopiedCommand() {
    QList<JobOptions *> tasks{makeTask()};
    JobOptions *task = tasks.first();
    task->checkFirst = true;
    task->trackRenames = true;
    task->orderBy = "size,descending";
    task->maxDuration = "8h";
    task->maxTransfer = "750G";
    task->cutoffMode = "cautious";
    task->partialSuffix = ".part";
    task->inplace = false;

    QByteArray bytes;
    QBuffer out(&bytes);
    QVERIFY(out.open(QIODevice::WriteOnly));
    QString error;
    QVERIFY2(WriteJobOptionsStoreJson(&out, tasks, &error), qPrintable(error));
    out.close();
    QBuffer in(&bytes);
    QVERIFY(in.open(QIODevice::ReadOnly));
    JobOptionsStoreLoadResult loaded = ReadJobOptionsStoreJson(&in);
    const auto cleanup = qScopeGuard([&]() {
      ClearJobOptionsList(&loaded.tasks);
      ClearJobOptionsList(&tasks);
    });
    QVERIFY2(loaded.error.isEmpty(), qPrintable(loaded.error));
    const JobOptions *back = loaded.tasks.first();
    QVERIFY(back->checkFirst && back->trackRenames && !back->inplace);
    QCOMPARE(back->orderBy, QString("size,descending"));
    QCOMPARE(back->maxDuration, QString("8h"));
    QCOMPARE(back->maxTransfer, QString("750G"));
    QCOMPARE(back->cutoffMode, QString("cautious"));
    QCOMPARE(back->partialSuffix, QString(".part"));

    const QStringList command = back->getCommandLineOptions();
    const auto after = [&command](const QString &flag) {
      const qsizetype at = command.indexOf(flag);
      return at < 0 ? QString("(missing)") : command.value(at + 1);
    };
    QVERIFY(command.contains("--check-first"));
    QVERIFY(command.contains("--track-renames"));
    QCOMPARE(after("--order-by"), QString("size,descending"));
    QCOMPARE(after("--max-duration"), QString("8h"));
    QCOMPARE(after("--max-transfer"), QString("750G"));
    QCOMPARE(after("--cutoff-mode"), QString("cautious"));
    QCOMPARE(after("--partial-suffix"), QString(".part"));
    QVERIFY(!command.contains("--inplace"));

    // --inplace writes no partial file, and renames are only tracked
    // where Sync would delete.
    loaded.tasks.first()->inplace = true;
    loaded.tasks.first()->operation = JobOptions::Copy;
    const QStringList copy = loaded.tasks.first()->getOptions();
    QVERIFY(copy.contains("--inplace"));
    QVERIFY(!copy.contains("--partial-suffix"));
    QVERIFY(!copy.contains("--track-renames"));

    QByteArray old = R"({"version":1,"tasks":[{"description":"old",
        "jobType":1,"operation":3,"source":"C:/a","dest":"r:b"}]})";
    QBuffer oldIn(&old);
    QVERIFY(oldIn.open(QIODevice::ReadOnly));
    JobOptionsStoreLoadResult before = ReadJobOptionsStoreJson(&oldIn);
    QVERIFY2(before.error.isEmpty(), qPrintable(before.error));
    const QStringList plain = before.tasks.first()->getOptions();
    for (const char *flag :
         {"--check-first", "--track-renames", "--order-by", "--max-duration",
          "--max-transfer", "--cutoff-mode", "--partial-suffix", "--inplace"}) {
      QVERIFY2(!plain.contains(QString(flag)), flag);
    }
    ClearJobOptionsList(&before.tasks);
  }

  void preserveMetadataIsSavedAndBecomesTheMetadataFlag() {
    QList<JobOptions *> tasks{makeTask()};
    tasks.first()->preserveMetadata = true;
    QByteArray bytes;
    QBuffer out(&bytes);
    QVERIFY(out.open(QIODevice::WriteOnly));
    QString error;
    QVERIFY2(WriteJobOptionsStoreJson(&out, tasks, &error), qPrintable(error));
    out.close();
    QBuffer in(&bytes);
    QVERIFY(in.open(QIODevice::ReadOnly));
    JobOptionsStoreLoadResult loaded = ReadJobOptionsStoreJson(&in);
    const auto cleanup = qScopeGuard([&]() {
      ClearJobOptionsList(&loaded.tasks);
      ClearJobOptionsList(&tasks);
    });
    QVERIFY2(loaded.error.isEmpty(), qPrintable(loaded.error));
    QVERIFY(loaded.tasks.first()->preserveMetadata);
    QVERIFY(loaded.tasks.first()->getOptions().contains("--metadata"));

    // A task saved before the option existed copies the way it always did.
    QByteArray old = R"({"version":1,"tasks":[{"description":"old",
        "jobType":1,"operation":0,"source":"C:/a","dest":"r:b"}]})";
    QBuffer oldIn(&old);
    QVERIFY(oldIn.open(QIODevice::ReadOnly));
    JobOptionsStoreLoadResult before = ReadJobOptionsStoreJson(&oldIn);
    QVERIFY2(before.error.isEmpty(), qPrintable(before.error));
    QVERIFY(!before.tasks.first()->preserveMetadata);
    QVERIFY(!before.tasks.first()->getOptions().contains("--metadata"));
    ClearJobOptionsList(&before.tasks);
  }

  void aTaskThatFansOutIsSavedAsVersionTwo() {
    QList<JobOptions *> tasks{makeTask(), makeTask()};
    const auto cleanup = qScopeGuard([&]() { ClearJobOptionsList(&tasks); });
    tasks[0]->operation = JobOptions::Copy;
    tasks[0]->moreDests = QStringList{"second:b", "third:c"};
    QByteArray bytes;
    QBuffer out(&bytes);
    QVERIFY(out.open(QIODevice::WriteOnly));
    QString error;
    QVERIFY2(WriteJobOptionsStoreJson(&out, tasks, &error), qPrintable(error));
    out.close();
    const QJsonObject root = QJsonDocument::fromJson(bytes).object();
    QCOMPARE(root.value("version").toInt(), 2);
    const QJsonArray saved = root.value("tasks").toArray();
    QCOMPARE(saved.at(0).toObject().value("dests").toArray(),
             (QJsonArray{"remote:backup", "second:b", "third:c"}));
    QCOMPARE(saved.at(1).toObject().value("dests").toArray(),
             QJsonArray{"remote:backup"});

    QBuffer in(&bytes);
    QVERIFY(in.open(QIODevice::ReadOnly));
    JobOptionsStoreLoadResult loaded = ReadJobOptionsStoreJson(&in);
    QVERIFY2(loaded.error.isEmpty(), qPrintable(loaded.error));
    const auto cleanupLoaded =
        qScopeGuard([&]() { ClearJobOptionsList(&loaded.tasks); });
    const JobOptions *back = loaded.tasks.first();
    QCOMPARE(back->destinations(),
             (QStringList{"remote:backup", "second:b", "third:c"}));
    // Each job is the same command aimed at its own destination.
    for (const QString &dest : back->destinations()) {
      const QStringList args = back->forDestination(dest).getOptions();
      QCOMPARE(args.last(), dest);
      QCOMPARE(args.at(args.size() - 2), QString("C:/data"));
    }
    // A Move empties the source on the first run, so it never fans out.
    JobOptions move = *back;
    move.operation = JobOptions::Move;
    QCOMPARE(move.destinations(), QStringList{"remote:backup"});

    // A version 1 file reads as a list of one.
    QByteArray old = R"({"version":1,"tasks":[{"description":"old",
        "jobType":1,"operation":1,"source":"C:/a","dest":"r:b"}]})";
    QBuffer oldIn(&old);
    QVERIFY(oldIn.open(QIODevice::ReadOnly));
    JobOptionsStoreLoadResult before = ReadJobOptionsStoreJson(&oldIn);
    QVERIFY2(before.error.isEmpty(), qPrintable(before.error));
    QCOMPARE(before.tasks.first()->destinations(), QStringList{"r:b"});
    ClearJobOptionsList(&before.tasks);
  }

  void snapshotOnlyForReadOnlySources() {
    JobOptions jo(false);
    jo.vssSnapshot = true;
    jo.operation = JobOptions::Copy;
    QVERIFY(jo.snapshotApplies());
    jo.operation = JobOptions::Sync;
    QVERIFY(jo.snapshotApplies());
    // Both change the source, which a snapshot can't take.
    jo.operation = JobOptions::Move;
    QVERIFY(!jo.snapshotApplies());
    jo.operation = JobOptions::Bisync;
    QVERIFY(!jo.snapshotApplies());
    jo.operation = JobOptions::Copy;
    jo.vssSnapshot = false;
    QVERIFY(!jo.snapshotApplies());
  }

  void legacyFormatMigration() {
    QList<JobOptions *> tasks;
    tasks.append(makeTask());

    QByteArray legacyBytes;
    QBuffer legacyOut(&legacyBytes);
    QVERIFY2(legacyOut.open(QIODevice::WriteOnly),
             "failed to open legacy write buffer");
    writeLegacyTask(&legacyOut, *tasks.first());
    legacyOut.close();

    QBuffer legacyIn(&legacyBytes);
    QVERIFY2(legacyIn.open(QIODevice::ReadOnly),
             "failed to open legacy read buffer");
    JobOptionsStoreLoadResult legacy = ReadJobOptionsStore(&legacyIn);
    QVERIFY2(legacy.error.isEmpty(),
             qPrintable("failed to read legacy store: " + legacy.error));
    QVERIFY2(legacy.migratedFromLegacy, "legacy store was not marked migrated");
    QCOMPARE(legacy.tasks.size(), 1);
    verifyTaskMatches(legacy.tasks.first(), false, false);
    ClearJobOptionsList(&legacy.tasks);
    ClearJobOptionsList(&tasks);
  }

  void newerSchemaRejected() {
    QByteArray newerBytes;
    QBuffer newerOut(&newerBytes);
    QVERIFY2(newerOut.open(QIODevice::WriteOnly),
             "failed to open newer write buffer");
    QDataStream newerStream(&newerOut);
    newerStream.setVersion(QDataStream::Qt_5_2);
    newerStream << QString("RcloneBrowserNG.tasks") << qint32(999) << qint32(0);
    newerOut.close();

    QBuffer newerIn(&newerBytes);
    QVERIFY2(newerIn.open(QIODevice::ReadOnly),
             "failed to open newer read buffer");
    JobOptionsStoreLoadResult newer = ReadJobOptionsStore(&newerIn);
    QVERIFY2(newer.tasks.isEmpty(), "newer schema unexpectedly returned tasks");
    QVERIFY2(newer.error.contains("stored task schema is newer"),
             "newer schema error was not actionable");
  }

  void missingTasksArrayInJson() {
    QByteArray missingTasks = R"({"version":1})";
    QBuffer missingTasksIn(&missingTasks);
    QVERIFY2(missingTasksIn.open(QIODevice::ReadOnly),
             "failed to open missing-tasks JSON buffer");
    JobOptionsStoreLoadResult missingTasksLoaded =
        ReadJobOptionsStoreJson(&missingTasksIn);
    QVERIFY2(missingTasksLoaded.tasks.isEmpty(),
             "missing tasks array unexpectedly returned tasks");
    QVERIFY2(missingTasksLoaded.error.contains("tasks array"),
             "missing tasks array error was not actionable");
  }

  void nonObjectTaskInJson() {
    QByteArray nonObjectTask = R"({"version":1,"tasks":[42]})";
    QBuffer nonObjectTaskIn(&nonObjectTask);
    QVERIFY2(nonObjectTaskIn.open(QIODevice::ReadOnly),
             "failed to open non-object JSON task buffer");
    JobOptionsStoreLoadResult nonObjectTaskLoaded =
        ReadJobOptionsStoreJson(&nonObjectTaskIn);
    QVERIFY2(nonObjectTaskLoaded.tasks.isEmpty(),
             "non-object task unexpectedly returned tasks");
    QVERIFY2(nonObjectTaskLoaded.error.contains("not an object"),
             "non-object task error was not actionable");
  }

  void hookTrustGate() {
    auto *hooked = makeTask();
    hooked->preCommand = "echo pre";
    hooked->postCommand = "echo post";
    hooked->hooksTrusted = true;
    QList<JobOptions *> hookedList;
    hookedList.append(hooked);

    QByteArray jsonBytes;
    QBuffer jsonOut(&jsonBytes);
    QString error;
    QVERIFY2(jsonOut.open(QIODevice::WriteOnly), "failed to open hook json out");
    QVERIFY2(WriteJobOptionsStoreJson(&jsonOut, hookedList, &error),
             qPrintable("failed to write hooked task: " + error));
    jsonOut.close();

    QBuffer jsonIn(&jsonBytes);
    QVERIFY2(jsonIn.open(QIODevice::ReadOnly), "failed to open hook json in");
    JobOptionsStoreLoadResult hookedLoaded = ReadJobOptionsStoreJson(&jsonIn);
    QVERIFY2(hookedLoaded.error.isEmpty(),
             qPrintable("failed to read hooked task: " + hookedLoaded.error));
    QCOMPARE(hookedLoaded.tasks.size(), 1);
    QCOMPARE(hookedLoaded.tasks.first()->preCommand, QString("echo pre"));
    QCOMPARE(hookedLoaded.tasks.first()->postCommand, QString("echo post"));
    QVERIFY2(hookedLoaded.tasks.first()->hooksTrusted == true,
             "hooksTrusted should be preserved when explicitly true");
    ClearJobOptionsList(&hookedLoaded.tasks);

    // Verify that tasks without hooksTrusted in JSON default to false
    QByteArray untrustedJson =
        R"({"version":1,"tasks":[{"description":"test","preCommand":"rm -rf /","jobType":1,"operation":1,"source":"/a","dest":"r:b","uniqueId":"{11111111-2222-3333-4444-555555555555}"}]})";
    QBuffer untrustedIn(&untrustedJson);
    QVERIFY2(untrustedIn.open(QIODevice::ReadOnly), "open untrusted json");
    JobOptionsStoreLoadResult untrusted = ReadJobOptionsStoreJson(&untrustedIn);
    QVERIFY2(untrusted.error.isEmpty(), "untrusted load error");
    QCOMPARE(untrusted.tasks.size(), 1);
    QVERIFY2(!untrusted.tasks.first()->hooksTrusted,
             "task loaded without hooksTrusted key must default to untrusted");
    QCOMPARE(untrusted.tasks.first()->preCommand, QString("rm -rf /"));
    ClearJobOptionsList(&untrusted.tasks);
    ClearJobOptionsList(&hookedList);
  }

  void sensitiveFieldProtection() {
    auto *sensitive = makeTask();
    sensitive->heartbeatUrl = "https://hc-ping.com/secret-uuid-123";
    sensitive->webhookUrl = "https://discord.com/api/webhooks/SECRET";
    sensitive->preCommand = "echo secret-pre";
    sensitive->postCommand = "echo secret-post";
    QList<JobOptions *> sensitiveList;
    sensitiveList.append(sensitive);

    QByteArray sensitiveBytes;
    QBuffer sensitiveOut(&sensitiveBytes);
    QString error;
    QVERIFY2(sensitiveOut.open(QIODevice::WriteOnly), "open sensitive out");
    QVERIFY2(WriteJobOptionsStoreJson(&sensitiveOut, sensitiveList, &error),
             qPrintable("write sensitive task: " + error));
    sensitiveOut.close();

    QString stored = QString::fromUtf8(sensitiveBytes);
    QVERIFY2(!stored.contains("secret-uuid-123"),
             "heartbeatUrl secret must not appear in plain text in JSON");
    QVERIFY2(!stored.contains("SECRET"),
             "webhookUrl secret must not appear in plain text in JSON");
    QVERIFY2(!stored.contains("secret-pre"),
             "preCommand must not appear in plain text in JSON");
    QVERIFY2(!stored.contains("secret-post"),
             "postCommand must not appear in plain text in JSON");

    QBuffer sensitiveIn(&sensitiveBytes);
    QVERIFY2(sensitiveIn.open(QIODevice::ReadOnly), "open sensitive in");
    JobOptionsStoreLoadResult sensitiveLoaded =
        ReadJobOptionsStoreJson(&sensitiveIn);
    QVERIFY2(sensitiveLoaded.error.isEmpty(),
             qPrintable("load sensitive task: " + sensitiveLoaded.error));
    QCOMPARE(sensitiveLoaded.tasks.size(), 1);
    QCOMPARE(sensitiveLoaded.tasks.first()->heartbeatUrl,
             QString("https://hc-ping.com/secret-uuid-123"));
    QCOMPARE(sensitiveLoaded.tasks.first()->webhookUrl,
             QString("https://discord.com/api/webhooks/SECRET"));
    QCOMPARE(sensitiveLoaded.tasks.first()->preCommand,
             QString("echo secret-pre"));
    QCOMPARE(sensitiveLoaded.tasks.first()->postCommand,
             QString("echo secret-post"));
    ClearJobOptionsList(&sensitiveLoaded.tasks);
    ClearJobOptionsList(&sensitiveList);
  }

  void sensitiveStorageNotice() {
    const QString notice = JobOptionsStoreSecurityNotice();
    QVERIFY2(!notice.isEmpty(), "saved-task security notice must be visible");
    QVERIFY2(notice.contains("reversible", Qt::CaseInsensitive),
             "notice must identify reversible fallback storage");
    QVERIFY2(notice.contains("not encryption", Qt::CaseInsensitive),
             "notice must distinguish fallback storage from encryption");
    QVERIFY2(notice.contains("tasks.json"),
             "notice must identify the file users must protect");
  }

  // Options are built for previews and command text as well as runs, so a
  // refused global limit is noted once per value. Going back to a value
  // already noted used to note it again.
  void aRefusedGlobalLimitIsNotedOncePerValue() {
    static int notes = 0;
    notes = 0;
    const QtMessageHandler previous = qInstallMessageHandler(
        [](QtMsgType, const QMessageLogContext &, const QString &message) {
          if (message.startsWith("Runs leave out the global bandwidth")) {
            notes++;
          }
        });
    // QSettings needs a name to read or write, and the ini in a temporary
    // folder keeps this off the real settings.
    QTemporaryDir home;
    QVERIFY(home.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, home.path());
    QCoreApplication::setOrganizationName("rclone-browser-job-options-test");
    QCoreApplication::setApplicationName("rclone-browser-job-options-test");
    const auto restore = qScopeGuard([previous] {
      qInstallMessageHandler(previous);
      QSettings::setDefaultFormat(QSettings::NativeFormat);
    });
    const QString key = "Settings/globalBandwidthLimit";
    JobOptions options(false);
    for (const char *limit : {"8.5E", "8.5E", "9.5E", "8.5E", "9.5E"}) {
      GetSettings()->setValue(key, QString(limit));
      QVERIFY2(!options.getOptions().contains("--bwlimit"), limit);
    }
    QCOMPARE(notes, 2);
  }

  // kapitainsky#79: a password command in the default options never reached
  // the call that lists the remotes, so rclone asked for the config password
  // at every start.
  void theDefaultOptionsPasswordCommandUnlocksTheConfig() {
    QTemporaryDir home;
    QVERIFY(home.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, home.path());
    QCoreApplication::setOrganizationName("rclone-browser-job-options-test");
    QCoreApplication::setApplicationName("rclone-browser-job-options-test");
    const auto restore = qScopeGuard(
        [] { QSettings::setDefaultFormat(QSettings::NativeFormat); });
    GetSettings()->setValue("Settings/defaultRcloneOptions",
                            "--fast-list --password-command \"pass show rc\"");
    GetSettings()->setValue("Settings/usePasswordCommand", false);

    QStringList conf = GetRcloneConf();
    const qsizetype at = conf.indexOf("--password-command");
    QVERIFY2(at >= 0 && at + 1 < conf.size(), qPrintable(conf.join(' ')));
    QCOMPARE(conf.at(at + 1), QString("pass show rc"));
    QVERIFY(!conf.contains("--fast-list"));

#if defined(Q_OS_WIN)
    // With the credential manager on, its command is the only one passed.
    GetSettings()->setValue("Settings/usePasswordCommand", true);
    conf = GetRcloneConf();
    QCOMPARE(conf.count("--password-command"), 1);
    QVERIFY(!conf.contains("pass show rc"));
    const QStringList defaults = GetDefaultRcloneOptionsList();
    QVERIFY(!defaults.contains("--password-command"));
    QVERIFY(defaults.contains("--fast-list"));
#endif
  }
};

QTEST_MAIN(JobOptionsStoreTest)
#include "job_options_store_test.moc"
