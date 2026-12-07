#include "app_identity.h"
#include "identity_migration.h"
#include "job_options_store.h"
#include "utils.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QPair>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

namespace {
JobOptions *makeTask(const QString &description, const QString &source,
                     const QString &dest) {
  auto jo = new JobOptions(false);
  jo->description = description;
  jo->operation = JobOptions::Copy;
  jo->transfers = "4";
  jo->source = source;
  jo->dest = dest;
  jo->isFolder = true;
  jo->uniqueId = QUuid::createUuid();
  return jo;
}

// Writes tasks the way classic RcloneBrowser 1.8 does: one record after
// another with no header, class version 3 (or 2, from before tasks had ids).
void writeClassicRecord(QDataStream &stream, const JobOptions *jo,
                        qint32 version) {
  stream << jo->myName() << version << jo->description
           << static_cast<quint32>(jo->jobType)
           << static_cast<quint32>(jo->operation) << jo->sync
           << static_cast<quint32>(jo->syncTiming) << jo->skipNewer
           << jo->skipExisting << jo->compare
           << static_cast<quint32>(jo->compareOption) << jo->verbose
           << jo->sameFilesystem << jo->dontUpdateModified << jo->transfers
           << jo->checkers << jo->bandwidth << jo->minSize << jo->minAge
           << jo->maxAge << jo->maxDepth << jo->connectTimeout
           << jo->idleTimeout << jo->retries << jo->lowLevelRetries
           << jo->deleteExcluded << jo->excluded << jo->extra
           << jo->DriveSharedWithMe << jo->source << jo->dest
           << jo->isFolder;
  if (version >= 3) {
    stream << jo->uniqueId;
  }
}

void writeClassicTasks(const QString &path, const QList<JobOptions *> &tasks,
                       qint32 version = 3) {
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QDataStream stream(&file);
  stream.setVersion(QDataStream::Qt_5_2);
  for (const JobOptions *jo : tasks) {
    writeClassicRecord(stream, jo, version);
  }
}

// The fields Alkl58's RcloneBrowser fork adds after classic's version 3.
struct ForkFields {
  QString remoteMode;
  QString remoteType;
  QString mountVolume;
  QString mountScript;
  QString included;
  QString filtered;
  bool noTraverse = false;
  bool createEmptySrcDirs = false;
  bool deleteEmptySrcDirs = false;
};

// Writes tasks the way that fork does today (its classVersion 8, from
// operator<< in src/list_of_job_options.cpp there), the tasks.bin
// classic users of 2026 have.
void writeAlkl58Tasks(const QString &path,
                      const QList<QPair<JobOptions *, ForkFields>> &tasks) {
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QDataStream stream(&file);
  stream.setVersion(QDataStream::Qt_5_2);
  for (const auto &task : tasks) {
    const ForkFields &f = task.second;
    writeClassicRecord(stream, task.first, 8);
    stream << f.remoteMode << f.remoteType << true /* mountReadOnly */
           << quint32(2) /* mountCacheLevel Writes */ << f.mountVolume
           << false /* mountAutoStart */ << QString("5582") /* mountRcPort */
           << f.mountScript << true /* mountWinDriveMode */ << f.included
           << f.noTraverse << f.createEmptySrcDirs << f.filtered
           << f.deleteEmptySrcDirs;
  }
}

// That fork's operations past Sync, which NG has no task for.
constexpr quint32 kAlkl58Mount = 4;
constexpr quint32 kAlkl58Check = 5;

// Three transfer tasks covering what the fork stores past version 3, and a
// mount and a check task between them.
void writeAlkl58Profile(const QString &path) {
  JobOptions *photos = makeTask("Photos", "C:/Pictures", "gdrive:Photos");
  photos->extra = "--fast-list";
  ForkFields photosFields;
  photosFields.remoteType = "drive";
  photosFields.remoteMode = "shared";
  photosFields.included = "*.jpg\n\n*.png\n";
  photosFields.noTraverse = true;

  JobOptions *mount = makeTask("Mount", "gdrive:", "X:");
  mount->operation = static_cast<JobOptions::Operation>(kAlkl58Mount);
  ForkFields mountFields;
  mountFields.remoteType = "drive";
  mountFields.remoteMode = "main";
  mountFields.mountVolume = "Cloud drive";
  mountFields.mountScript = "C:/scripts/after mount.cmd";

  JobOptions *trash = makeTask("Trash", "gdrive:", "D:/Drive trash");
  trash->operation = JobOptions::Sync;
  trash->DriveSharedWithMe = true; // from before the fork had modes
  ForkFields trashFields;
  trashFields.remoteType = "drive";
  trashFields.remoteMode = "trash";
  trashFields.filtered = "- *.tmp\n+ My \"Docs\"/**";
  trashFields.createEmptySrcDirs = true;
  trashFields.deleteEmptySrcDirs = true;

  JobOptions *check = makeTask("Check", "C:/Music", "pcloud:Music");
  check->operation = static_cast<JobOptions::Operation>(kAlkl58Check);

  JobOptions *music = makeTask("Music", "C:/Music", "pcloud:Music");
  music->DriveSharedWithMe = true; // ignored by the fork off Google Drive
  ForkFields musicFields;
  musicFields.remoteType = "pcloud";

  writeAlkl58Tasks(path, {{photos, photosFields},
                          {mount, mountFields},
                          {trash, trashFields},
                          {check, ForkFields()},
                          {music, musicFields}});
  QList<JobOptions *> all{photos, mount, trash, check, music};
  ClearJobOptionsList(&all);
}

// The tasks in tasks.json by description. The caller clears the list.
QHash<QString, JobOptions *> tasksIn(const QString &jsonPath,
                                     QList<JobOptions *> *owned) {
  QHash<QString, JobOptions *> byName;
  QFile file(jsonPath);
  if (!file.open(QIODevice::ReadOnly)) {
    return byName;
  }
  JobOptionsStoreLoadResult loaded = ReadJobOptionsStoreJson(&file);
  *owned = loaded.tasks;
  for (JobOptions *task : loaded.tasks) {
    byName.insert(task->description, task);
  }
  return byName;
}

void writeJsonTasks(const QString &path, const QList<JobOptions *> &tasks) {
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QString error;
  QVERIFY2(WriteJobOptionsStoreJson(&file, tasks, &error), qPrintable(error));
}

void writeBytes(const QString &path, const QByteArray &bytes) {
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QCOMPARE(file.write(bytes), bytes.size());
}

QByteArray fileHash(const QString &path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    return QByteArray();
  }
  return QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256);
}

QStringList descriptionsIn(const QString &jsonPath) {
  QFile file(jsonPath);
  if (!file.open(QIODevice::ReadOnly)) {
    return {"<missing>"};
  }
  JobOptionsStoreLoadResult loaded = ReadJobOptionsStoreJson(&file);
  QStringList names;
  for (const JobOptions *task : loaded.tasks) {
    names << task->description;
  }
  ClearJobOptionsList(&loaded.tasks);
  names.sort();
  return names;
}

// A legacy profile (the shared classic RcloneBrowser identity) and a new one,
// each an ini file and a data folder inside one temporary directory.
struct Profiles {
  QTemporaryDir root;
  QString legacyDir;
  QString dataDir;
  std::unique_ptr<QSettings> legacy;
  std::unique_ptr<QSettings> current;

  Profiles() {
    legacyDir = root.filePath("legacy-data");
    dataDir = root.filePath("ng-data");
    QDir().mkpath(legacyDir);
    legacy.reset(
        new QSettings(root.filePath("legacy.ini"), QSettings::IniFormat));
    current.reset(new QSettings(root.filePath("ng.ini"), QSettings::IniFormat));
  }

  QString legacyFile(const QString &name) const {
    return QDir(legacyDir).filePath(name);
  }
  QString dataFile(const QString &name) const {
    return QDir(dataDir).filePath(name);
  }

  IdentityMigrationResult migrate(
      const IdentityMigrationOptions &options = IdentityMigrationOptions()) {
    return MigrateFromSharedIdentity(*legacy, *current, legacyDir, dataDir,
                                     options);
  }
};
} // namespace

class IdentityMigrationTest : public QObject {
  Q_OBJECT

private slots:
  void ngNoLongerSharesClassicsIdentity() {
    // The whole of #17: classic RcloneBrowser and its portable launcher read
    // and write HKCU\Software\rclone-browser\rclone-browser and
    // %LOCALAPPDATA%\rclone-browser\rclone-browser.
    const QString savedOrg = QCoreApplication::organizationName();
    const QString savedApp = QCoreApplication::applicationName();

    QCoreApplication::setOrganizationName(kLegacyOrganization);
    QCoreApplication::setApplicationName(kLegacyAppName);
    const QString classicData =
        QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    const QString classicSettings = QSettings().fileName();

    ApplyAppIdentity();
    const QString ngData =
        QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    const QString ngSettings = QSettings().fileName();

    QCoreApplication::setOrganizationName(savedOrg);
    QCoreApplication::setApplicationName(savedApp);

    QVERIFY2(QDir::cleanPath(ngData).compare(QDir::cleanPath(classicData),
                                             Qt::CaseInsensitive) != 0,
             qPrintable(ngData));
    QVERIFY2(ngSettings.compare(classicSettings, Qt::CaseInsensitive) != 0,
             qPrintable(ngSettings));
  }

  void copiesTheSharedSettingsOnFirstStart() {
    Profiles p;
    p.legacy->setValue("Settings/rclone", "C:/Apps/rclone/rclone.exe");
    p.legacy->setValue("Settings/rcloneConf", "C:/Apps/rclone/rclone.conf");
    p.legacy->setValue("Settings/iconSize", "large");
    p.legacy->sync();

    const IdentityMigrationResult result = p.migrate();

    QCOMPARE(result.settingsCopied, 3);
    QCOMPARE(p.current->value("Settings/rclone").toString(),
             QString("C:/Apps/rclone/rclone.exe"));
    QCOMPARE(p.current->value("Settings/rcloneConf").toString(),
             QString("C:/Apps/rclone/rclone.conf"));
    QCOMPARE(p.current->value("Settings/iconSize").toString(),
             QString("large"));
    QVERIFY(p.current->contains(kIdentityMigrationKey));
    // Copied, not moved: classic still has its settings.
    QCOMPARE(p.legacy->allKeys().size(), 3);
    QVERIFY(!p.legacy->contains(kIdentityMigrationKey));
  }

  void keepsSettingsAlreadySavedUnderTheNewIdentity() {
    Profiles p;
    p.legacy->setValue("Settings/rclone", "C:/classic/rclone.exe");
    p.legacy->setValue("Settings/rcloneConf", "C:/classic/rclone.conf");
    p.legacy->sync();
    p.current->setValue("Settings/rclone", "C:/ng/rclone.exe");
    p.current->sync();

    const IdentityMigrationResult result = p.migrate();

    QCOMPARE(result.settingsCopied, 0);
    QCOMPARE(p.current->value("Settings/rclone").toString(),
             QString("C:/ng/rclone.exe"));
    QVERIFY(!p.current->contains("Settings/rcloneConf"));
  }

  void runsOnlyOnce() {
    Profiles p;
    p.legacy->setValue("Settings/rclone", "C:/first/rclone.exe");
    p.legacy->sync();
    QVERIFY(!p.migrate().alreadyDone);

    // The portable launcher rewrites the shared key on every start. After
    // the first migration NG must not pick that up again.
    p.legacy->setValue("Settings/rclone", "C:/launcher/rclone.exe");
    p.legacy->sync();
    QList<JobOptions *> classic{makeTask("Later", "C:/later", "b2:later")};
    writeClassicTasks(p.legacyFile("tasks.bin"), classic);
    ClearJobOptionsList(&classic);

    const IdentityMigrationResult again = p.migrate();
    QVERIFY(again.alreadyDone);
    QVERIFY(!again.changedAnything());
    QCOMPARE(p.current->value("Settings/rclone").toString(),
             QString("C:/first/rclone.exe"));
    QVERIFY(!QFile::exists(p.dataFile("tasks.json")));
  }

  void importsClassicTasksAndLeavesTasksBinAlone() {
    Profiles p;
    QList<JobOptions *> classic{
        makeTask("Photos", "C:/Users/me/Pictures", "gdrive:Pictures"),
        makeTask("Documents", "C:/Users/me/Documents", "nas:Documents"),
        makeTask("Music", "D:/Music", "pcloud:Music")};
    writeClassicTasks(p.legacyFile("tasks.bin"), classic);
    ClearJobOptionsList(&classic);
    const QByteArray before = fileHash(p.legacyFile("tasks.bin"));

    const IdentityMigrationResult result = p.migrate();

    QVERIFY2(result.classicTasksError.isEmpty(),
             qPrintable(result.classicTasksError));
    QCOMPARE(result.classicTasksImported, 3);
    QCOMPARE(descriptionsIn(p.dataFile("tasks.json")),
             QStringList({"Documents", "Music", "Photos"}));
    QCOMPARE(fileHash(p.legacyFile("tasks.bin")), before);
    QVERIFY(!QFile::exists(p.dataFile("tasks.bin")));
  }

  void doesNotDuplicateTasksAnOlderNgAlreadyImported() {
    Profiles p;
    // NG up to 2.0.2 read classic's tasks.bin and saved the tasks to its own
    // tasks.json in the same shared folder. Version 2 records carry no id,
    // so every read gives them a new one.
    QList<JobOptions *> classic{
        makeTask("Photos", "C:/Users/me/Pictures", "gdrive:Pictures"),
        makeTask("Added in classic later", "E:/Video", "onedrive:Video")};
    writeClassicTasks(p.legacyFile("tasks.bin"), classic, 2);
    QList<JobOptions *> ng{
        makeTask("Photos", "C:/Users/me/Pictures", "gdrive:Pictures"),
        makeTask("Made in NG", "C:/Code", "b2:code")};
    writeJsonTasks(p.legacyFile("tasks.json"), ng);
    ClearJobOptionsList(&classic);
    ClearJobOptionsList(&ng);
    writeBytes(p.legacyFile("job-history.json"), "{\"runs\":[]}");

    const IdentityMigrationResult result = p.migrate();

    QCOMPARE(result.filesCopied,
             QStringList({"tasks.json", "job-history.json"}));
    QCOMPARE(result.classicTasksImported, 1);
    QCOMPARE(descriptionsIn(p.dataFile("tasks.json")),
             QStringList({"Added in classic later", "Made in NG", "Photos"}));
    QVERIFY(QFile::exists(p.legacyFile("tasks.json")));
    QCOMPARE(fileHash(p.dataFile("job-history.json")),
             fileHash(p.legacyFile("job-history.json")));
  }

  void putsBackTheTasksFileNg202Renamed() {
    Profiles p;
    QList<JobOptions *> classic{makeTask("Photos", "C:/Pictures", "gdrive:")};
    writeClassicTasks(p.legacyFile("tasks.bin.corrupt"), classic);
    ClearJobOptionsList(&classic);

    const IdentityMigrationResult result = p.migrate();

    QVERIFY(result.restoredClassicTasksFile);
    QVERIFY(QFile::exists(p.legacyFile("tasks.bin")));
    QVERIFY(!QFile::exists(p.legacyFile("tasks.bin.corrupt")));
    QCOMPARE(result.classicTasksImported, 1);
  }

  void keepsTheRenamedFileWhenClassicStartedANewOne() {
    Profiles p;
    QList<JobOptions *> renamed{makeTask("Old", "C:/old", "gdrive:old")};
    writeClassicTasks(p.legacyFile("tasks.bin.corrupt"), renamed);
    QList<JobOptions *> current{makeTask("New", "C:/new", "gdrive:new")};
    writeClassicTasks(p.legacyFile("tasks.bin"), current);
    ClearJobOptionsList(&renamed);
    ClearJobOptionsList(&current);
    const QByteArray renamedBefore = fileHash(p.legacyFile("tasks.bin.corrupt"));

    const IdentityMigrationResult result = p.migrate();

    QVERIFY(!result.restoredClassicTasksFile);
    QCOMPARE(fileHash(p.legacyFile("tasks.bin.corrupt")), renamedBefore);
    QCOMPARE(descriptionsIn(p.dataFile("tasks.json")), QStringList({"New"}));
  }

  void leavesAnUnreadableClassicFileUntouched() {
    Profiles p;
    writeBytes(p.legacyFile("tasks.bin"), QByteArray("not a task store", 16));
    const QByteArray before = fileHash(p.legacyFile("tasks.bin"));

    const IdentityMigrationResult result = p.migrate();

    QVERIFY(!result.classicTasksError.isEmpty());
    QCOMPARE(result.classicTasksImported, 0);
    QCOMPARE(fileHash(p.legacyFile("tasks.bin")), before);
    QVERIFY(!QFile::exists(p.legacyFile("tasks.bin.corrupt")));
    QVERIFY(!QFile::exists(p.dataFile("tasks.json")));
    QVERIFY(result.summary().contains("left classic tasks.bin untouched"));
  }

  void neverWritesOverATasksJsonItCannotRead() {
    Profiles p;
    QDir().mkpath(p.dataDir);
    writeBytes(p.dataFile("tasks.json"), "{\"version\": 7, \"tasks\": []}");
    const QByteArray before = fileHash(p.dataFile("tasks.json"));
    QList<JobOptions *> classic{makeTask("Photos", "C:/Pictures", "gdrive:")};
    writeClassicTasks(p.legacyFile("tasks.bin"), classic);
    ClearJobOptionsList(&classic);

    const IdentityMigrationResult result = p.migrate();

    QCOMPARE(result.classicTasksImported, 0);
    QVERIFY(result.classicTasksError.contains("tasks.json"));
    QCOMPARE(fileHash(p.dataFile("tasks.json")), before);
  }

  void portableModeOnlySetsTheMarker() {
    Profiles p;
    p.legacy->setValue("Settings/rclone", "C:/classic/rclone.exe");
    p.legacy->sync();
    QList<JobOptions *> classic{makeTask("Photos", "C:/Pictures", "gdrive:")};
    writeClassicTasks(p.legacyFile("tasks.bin"), classic);
    ClearJobOptionsList(&classic);
    // A portable copy on a USB stick used to copy these into the host's
    // profile, a folder it never reads.
    writeBytes(p.legacyFile("tasks.json"), "{\"version\": 1, \"tasks\": []}");
    writeBytes(p.legacyFile("job-history.json"), "[]");

    IdentityMigrationOptions portable;
    portable.copySettings = false;
    portable.importClassicTasks = false;
    portable.copyDataFiles = false;
    const IdentityMigrationResult result = p.migrate(portable);

    QCOMPARE(result.settingsCopied, 0);
    QCOMPARE(result.classicTasksImported, 0);
    QCOMPARE(result.filesCopied, QStringList());
    QVERIFY(!QFileInfo::exists(p.dataDir));
    QVERIFY(!p.current->contains("Settings/rclone"));
    QVERIFY(p.current->contains(kIdentityMigrationKey));
  }

  void loadKeepsACopyOfAnUnreadableTasksJson() {
    QTemporaryDir dir;
    const QString json = dir.filePath("tasks.json");
    const QString bin = dir.filePath("tasks.bin");
    writeBytes(json, "{\"version\": 7, \"tasks\": []}");

    SavedTasksLoadResult first = LoadSavedTasks(json, bin);
    QVERIFY(!first.loaded);
    QVERIFY(first.error.contains("tasks.json"));
    QCOMPARE(fileHash(json + ".unreadable"), fileHash(json));

    // The same broken file on the next start reuses the copy.
    SavedTasksLoadResult second = LoadSavedTasks(json, bin);
    QVERIFY(!second.loaded);
    QVERIFY(!QFile::exists(json + ".unreadable2"));
  }

  void loadLeavesAnUnreadableTasksBinWhereItIs() {
    QTemporaryDir dir;
    const QString json = dir.filePath("tasks.json");
    const QString bin = dir.filePath("tasks.bin");
    writeBytes(bin, QByteArray("not a task store", 16));
    const QByteArray before = fileHash(bin);

    SavedTasksLoadResult result = LoadSavedTasks(json, bin);

    QVERIFY(!result.loaded);
    QVERIFY(result.error.contains("left as it is"));
    QCOMPARE(fileHash(bin), before);
    QVERIFY(!QFile::exists(bin + ".corrupt"));
    QVERIFY(!QFile::exists(json));
  }

  void loadReadsAClassicTasksBin() {
    QTemporaryDir dir;
    const QString json = dir.filePath("tasks.json");
    const QString bin = dir.filePath("tasks.bin");
    QList<JobOptions *> classic{makeTask("Photos", "C:/Pictures", "gdrive:"),
                                makeTask("Music", "D:/Music", "pcloud:")};
    writeClassicTasks(bin, classic);
    ClearJobOptionsList(&classic);

    SavedTasksLoadResult result = LoadSavedTasks(json, bin);

    QVERIFY(result.loaded);
    QVERIFY(result.fromLegacyFile);
    QVERIFY(result.error.isEmpty());
    QCOMPARE(result.tasks.size(), 2);
    ClearJobOptionsList(&result.tasks);
  }

  void importsTheAlkl58ForksTasks() {
    // #17: classic users on Alkl58's fork had to make every task again,
    // because NG read that fork's version 4 to 8 fields as its own.
    Profiles p;
    writeAlkl58Profile(p.legacyFile("tasks.bin"));
    const QByteArray before = fileHash(p.legacyFile("tasks.bin"));

    const IdentityMigrationResult result = p.migrate();

    QVERIFY2(result.classicTasksError.isEmpty(),
             qPrintable(result.classicTasksError));
    QCOMPARE(result.classicTasksImported, 3);
    QCOMPARE(result.classicTasksSkipped, 2);
    QVERIFY(result.summary().contains("left out 2 classic mount or check"));
    QCOMPARE(fileHash(p.legacyFile("tasks.bin")), before);

    QList<JobOptions *> owned;
    const auto tasks = tasksIn(p.dataFile("tasks.json"), &owned);
    QCOMPARE(tasks.size(), 3);
    QVERIFY(tasks.contains("Photos") && tasks.contains("Trash") &&
            tasks.contains("Music"));

    const JobOptions *photos = tasks.value("Photos");
    QCOMPARE(photos->operation, JobOptions::Copy);
    QCOMPARE(photos->source, QString("C:/Pictures"));
    QCOMPARE(photos->dest, QString("gdrive:Photos"));
    QVERIFY(photos->DriveSharedWithMe);
    QCOMPARE(SplitRcloneOptions(photos->extra),
             QStringList({"--fast-list", "--no-traverse", "--include",
                          "*.jpg", "--include", "*.png"}));

    const JobOptions *trash = tasks.value("Trash");
    QCOMPARE(trash->operation, JobOptions::Sync);
    QVERIFY(!trash->DriveSharedWithMe);
    QCOMPARE(SplitRcloneOptions(trash->extra),
             QStringList({"--create-empty-src-dirs", "--delete-empty-src-dirs",
                          "--filter", "- *.tmp", "--filter",
                          "+ My \"Docs\"/**", "--drive-trashed-only"}));

    const JobOptions *music = tasks.value("Music");
    QVERIFY(!music->DriveSharedWithMe);
    QVERIFY(music->extra.isEmpty());
    ClearJobOptionsList(&owned);
  }

  void importsTheAlkl58ForksTasksOnceMoreAfterAnOlderNg() {
    // 2.1.0 and 2.2.0 migrated these profiles but could not read the file.
    Profiles p;
    p.current->setValue(kIdentityMigrationKey, "2026-11-18T16:00:00Z");
    QDir().mkpath(p.dataDir);
    QList<JobOptions *> remade{makeTask("Photos", "C:/Pictures", "gdrive:Photos"),
                               makeTask("Made in NG", "C:/NG", "b2:ng")};
    writeJsonTasks(p.dataFile("tasks.json"), remade);
    ClearJobOptionsList(&remade);
    writeAlkl58Profile(p.legacyFile("tasks.bin"));

    const IdentityMigrationResult result = p.migrate();

    QVERIFY(result.alreadyDone);
    QVERIFY2(result.classicTasksError.isEmpty(),
             qPrintable(result.classicTasksError));
    // Photos was made again by hand with the same source and destination.
    QCOMPARE(result.classicTasksImported, 2);
    QCOMPARE(descriptionsIn(p.dataFile("tasks.json")),
             QStringList({"Made in NG", "Music", "Photos", "Trash"}));
    QVERIFY(p.current->contains(kClassicTasksLayoutKey));

    const IdentityMigrationResult again = p.migrate();
    QVERIFY(again.alreadyDone);
    QVERIFY(!again.changedAnything());
    QCOMPARE(descriptionsIn(p.dataFile("tasks.json")),
             QStringList({"Made in NG", "Music", "Photos", "Trash"}));
  }

  void doesNotImportAClassicFileTheFirstMigrationRead() {
    // A version 3 tasks.bin was imported back then. Its tasks may have been
    // deleted in NG since, and must not come back.
    Profiles p;
    p.current->setValue(kIdentityMigrationKey, "2026-11-18T16:00:00Z");
    QList<JobOptions *> classic{makeTask("Deleted in NG", "C:/a", "b2:a")};
    writeClassicTasks(p.legacyFile("tasks.bin"), classic);
    ClearJobOptionsList(&classic);

    const IdentityMigrationResult result = p.migrate();

    QVERIFY(result.alreadyDone);
    QCOMPARE(result.classicTasksImported, 0);
    QVERIFY(!QFile::exists(p.dataFile("tasks.json")));
    QVERIFY(p.current->contains(kClassicTasksLayoutKey));
  }

  void loadReadsAnAlkl58TasksBin() {
    // A portable copy sharing its folder with the fork's portable build.
    QTemporaryDir dir;
    const QString json = dir.filePath("tasks.json");
    const QString bin = dir.filePath("tasks.bin");
    writeAlkl58Profile(bin);

    SavedTasksLoadResult result = LoadSavedTasks(json, bin);

    QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
    QVERIFY(result.loaded);
    QCOMPARE(result.tasks.size(), 3);
    ClearJobOptionsList(&result.tasks);
  }
};

QTEST_MAIN(IdentityMigrationTest)
#include "identity_migration_test.moc"
