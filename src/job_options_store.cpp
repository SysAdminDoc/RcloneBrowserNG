#include "job_options_store.h"

#if defined(Q_OS_WIN32)
#include <wincrypt.h>
#pragma comment(lib, "crypt32.lib")
#endif

namespace {
const QString kStoreMagic = "RcloneBrowserNG.tasks";

QString protectSensitiveValue(const QString &plaintext) {
  if (plaintext.isEmpty()) {
    return plaintext;
  }
#if defined(Q_OS_WIN32)
  QByteArray utf8 = plaintext.toUtf8();
  DATA_BLOB input;
  input.pbData = reinterpret_cast<BYTE *>(utf8.data());
  input.cbData = static_cast<DWORD>(utf8.size());
  DATA_BLOB output;
  if (CryptProtectData(&input, nullptr, nullptr, nullptr, nullptr, 0,
                        &output)) {
    QByteArray encrypted(reinterpret_cast<const char *>(output.pbData),
                         static_cast<int>(output.cbData));
    LocalFree(output.pbData);
    return "dpapi:" + QString::fromLatin1(encrypted.toBase64());
  }
#endif
  return "b64:" + QString::fromLatin1(plaintext.toUtf8().toBase64());
}

QString unprotectSensitiveValue(const QString &stored) {
  if (stored.isEmpty()) {
    return stored;
  }
#if defined(Q_OS_WIN32)
  if (stored.startsWith("dpapi:")) {
    QByteArray encrypted =
        QByteArray::fromBase64(stored.mid(6).toLatin1());
    DATA_BLOB input;
    input.pbData = reinterpret_cast<BYTE *>(encrypted.data());
    input.cbData = static_cast<DWORD>(encrypted.size());
    DATA_BLOB output;
    if (CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, 0,
                            &output)) {
      QString result = QString::fromUtf8(
          reinterpret_cast<const char *>(output.pbData),
          static_cast<int>(output.cbData));
      LocalFree(output.pbData);
      return result;
    }
    return stored;
  }
#endif
  if (stored.startsWith("b64:")) {
    return QString::fromUtf8(
        QByteArray::fromBase64(stored.mid(4).toLatin1()));
  }
  return stored;
}
constexpr qint32 kStoreSchemaVersion = 1;
constexpr qint32 kMaxTaskCount = 100000;

QDataStream &operator>>(QDataStream &in, JobOptions::Operation &e) {
  quint32 v = 0;
  in >> v;
  e = static_cast<JobOptions::Operation>(v);
  return in;
}

QDataStream &operator>>(QDataStream &in, JobOptions::SyncTiming &e) {
  quint32 v = 0;
  in >> v;
  e = static_cast<JobOptions::SyncTiming>(v);
  return in;
}

QDataStream &operator>>(QDataStream &in, JobOptions::CompareOption &e) {
  quint32 v = 0;
  in >> v;
  e = static_cast<JobOptions::CompareOption>(v);
  return in;
}

QDataStream &operator>>(QDataStream &in, JobOptions::JobType &e) {
  quint32 v = 0;
  in >> v;
  e = static_cast<JobOptions::JobType>(v);
  return in;
}

QDataStream &operator<<(QDataStream &stream, const JobOptions &jo) {
  stream << jo.myName() << JobOptions::classVersion << jo.description
         << jo.jobType << jo.operation << jo.sync << jo.syncTiming
         << jo.skipNewer << jo.skipExisting << jo.compare << jo.compareOption
         << jo.verbose << jo.sameFilesystem << jo.dontUpdateModified
         << jo.transfers << jo.checkers << jo.bandwidth << jo.minSize
         << jo.minAge << jo.maxAge << jo.maxDepth << jo.connectTimeout
         << jo.idleTimeout << jo.retries << jo.lowLevelRetries
         << jo.deleteExcluded << jo.excluded << jo.extra
         << jo.DriveSharedWithMe << jo.source << jo.dest << jo.isFolder
         << jo.uniqueId << jo.heartbeatUrl << jo.nameTransform
         << jo.preCommand << jo.postCommand << jo.webhookUrl
         << jo.watchFolder << jo.backupDir << jo.backupRetainCount
         << jo.conflictResolve;

  return stream;
}

// A tasks.bin with no header was written by classic RcloneBrowser (or by an
// NG from before the header, which matches classic up to version 3). Classic
// forks went on adding fields after version 3 that NG never had, so from
// version 4 on the same number means a different record. Alkl58's fork, the
// classic most people still run, writes version 8
// (src/list_of_job_options.cpp there):
//   4: remoteMode, remoteType
//   5: mountReadOnly, mountCacheLevel, mountVolume, mountAutoStart,
//      mountRcPort, mountScript, mountWinDriveMode
//   6: included
//   7: noTraverse, createEmptySrcDirs
//   8: filtered, deleteEmptySrcDirs
// NG put its header on tasks.bin three days before its own first version 4
// record, and added Bisync after that, so a header-less record is always
// this layout, and an operation past Sync is classic's Mount, Check or
// CryptCheck, never NG's Bisync.
enum class RecordLayout { Ng, Classic };
constexpr qint32 kClassicMaxVersion = 8;

// Quoted for SplitRcloneOptions (QProcess::splitCommand), which reads three
// quotes in a row inside a quoted argument as one literal quote.
QString quoteOption(const QString &value) {
  QString escaped = value;
  escaped.replace(QLatin1Char('"'), QStringLiteral("\"\"\""));
  return QLatin1Char('"') + escaped + QLatin1Char('"');
}

// Reads the fields classic added after version 3 and turns the ones a
// transfer task uses into what NG has for them, the way classic's own
// getOptions() turned them into rclone flags.
void readClassicFields(QDataStream &stream, JobOptions &jo, qint32 version) {
  QString remoteMode;
  QString remoteType;
  QString included;
  QString filtered;
  bool noTraverse = false;
  bool createEmptySrcDirs = false;
  bool deleteEmptySrcDirs = false;
  if (version >= 4) {
    stream >> remoteMode >> remoteType;
  }
  if (version >= 5) {
    // Mount settings. NG keeps no mount tasks, so only skip past them.
    bool readOnly = false;
    quint32 cacheLevel = 0;
    QString volume;
    bool autoStart = false;
    QString rcPort;
    QString script;
    bool winDriveMode = false;
    stream >> readOnly >> cacheLevel >> volume >> autoStart >> rcPort >>
        script >> winDriveMode;
  }
  if (version >= 6) {
    stream >> included;
  }
  if (version >= 7) {
    stream >> noTraverse >> createEmptySrcDirs;
  }
  if (version >= 8) {
    stream >> filtered >> deleteEmptySrcDirs;
  }
  if (version < 4) {
    return;
  }

  QStringList options;
  if (noTraverse) {
    options << QStringLiteral("--no-traverse");
  }
  if (createEmptySrcDirs) {
    options << QStringLiteral("--create-empty-src-dirs");
  }
  if (deleteEmptySrcDirs) {
    options << QStringLiteral("--delete-empty-src-dirs");
  }
  // rclone groups filter flags by kind, so these work the same after the
  // task's excluded lines as they did before them in classic.
  const auto addRules = [&options](const QString &flag, const QString &lines) {
    for (const QString &line : lines.split(QLatin1Char('\n'))) {
      const QString rule = line.trimmed();
      if (!rule.isEmpty()) {
        options << flag + QLatin1Char(' ') + quoteOption(rule);
      }
    }
  };
  addRules(QStringLiteral("--include"), included);
  addRules(QStringLiteral("--filter"), filtered);

  // Classic used "shared with me" only for Drive remotes, and from version 4
  // on remoteMode decides it. An empty mode is a task from before modes.
  if (remoteType != QLatin1String("drive")) {
    jo.DriveSharedWithMe = false;
  } else if (remoteMode == QLatin1String("shared")) {
    jo.DriveSharedWithMe = true;
  } else if (remoteMode == QLatin1String("trash")) {
    jo.DriveSharedWithMe = false;
    options << QStringLiteral("--drive-trashed-only");
  } else if (remoteMode == QLatin1String("main")) {
    jo.DriveSharedWithMe = false;
  }

  if (!options.isEmpty()) {
    const QString extra = jo.extra.trimmed();
    jo.extra = (extra.isEmpty() ? QString() : extra + QLatin1Char('\n')) +
               options.join(QLatin1Char('\n'));
  }
}

void readJobOptions(QDataStream &stream, JobOptions &jo,
                    const QString &prefetchedName = QString(),
                    RecordLayout layout = RecordLayout::Ng,
                    qint32 *recordVersion = nullptr) {
  QString actualName = prefetchedName;
  if (actualName.isEmpty()) {
    stream >> actualName;
  }
  if (QString::compare(actualName, jo.myName()) != 0) {
    throw SerializationException("incorrect class");
  }

  qint32 actualVersion = 0;
  stream >> actualVersion;
  if (actualVersion > (layout == RecordLayout::Classic
                           ? kClassicMaxVersion
                           : JobOptions::classVersion)) {
    throw SerializationException("stored version is newer");
  }
  if (recordVersion) {
    *recordVersion = actualVersion;
  }

  stream >> jo.description >> jo.jobType >> jo.operation >> jo.sync >>
      jo.syncTiming >> jo.skipNewer >> jo.skipExisting >> jo.compare >>
      jo.compareOption >> jo.verbose >> jo.sameFilesystem >>
      jo.dontUpdateModified >> jo.transfers >> jo.checkers >> jo.bandwidth >>
      jo.minSize >> jo.minAge >> jo.maxAge >> jo.maxDepth >>
      jo.connectTimeout >> jo.idleTimeout >> jo.retries >>
      jo.lowLevelRetries >> jo.deleteExcluded >> jo.excluded >> jo.extra >>
      jo.DriveSharedWithMe >> jo.source >> jo.dest;

  if (layout == RecordLayout::Classic) {
    if (actualVersion >= 2) {
      stream >> jo.isFolder;
    }
    if (actualVersion >= 3) {
      stream >> jo.uniqueId;
    }
    readClassicFields(stream, jo, actualVersion);
  } else if (actualVersion >= 2) {
    stream >> jo.isFolder;
    if (actualVersion >= 3) {
      stream >> jo.uniqueId;
      if (actualVersion >= 4) {
        stream >> jo.heartbeatUrl;
        if (actualVersion >= 5) {
          stream >> jo.nameTransform;
          if (actualVersion >= 6) {
            stream >> jo.preCommand >> jo.postCommand;
            if (actualVersion >= 7) {
              stream >> jo.webhookUrl;
              if (actualVersion >= 8) {
                stream >> jo.watchFolder;
                if (actualVersion >= 9) {
                  stream >> jo.backupDir >> jo.backupRetainCount >>
                      jo.conflictResolve;
                }
              }
            }
          }
        }
      }
    }
  }
  if (jo.uniqueId.isNull()) {
    jo.uniqueId = QUuid::createUuid();
  }

  if (stream.status() != QDataStream::Ok) {
    throw SerializationException("truncated task data");
  }
}

bool readOneTask(QDataStream &stream, JobOptionsStoreLoadResult *result,
                 RecordLayout layout,
                 const QString &prefetchedName = QString()) {
  auto jo = new JobOptions();
  qint32 version = 0;
  try {
    readJobOptions(stream, *jo, prefetchedName, layout, &version);
  } catch (SerializationException &e) {
    delete jo;
    result->error = e.Message;
    return false;
  }
  if (layout == RecordLayout::Classic) {
    result->classicRecordVersion = qMax(result->classicRecordVersion, version);
    if (jo->operation > JobOptions::Sync) {
      // Classic's mount and check tasks. NG has no task of either kind.
      delete jo;
      ++result->skippedClassicTasks;
      return true;
    }
  }
  result->tasks.append(jo);
  return true;
}
} // namespace

JobOptionsStoreLoadResult ReadJobOptionsStore(QIODevice *device) {
  JobOptionsStoreLoadResult result;
  QDataStream stream(device);
  stream.setVersion(QDataStream::Qt_5_2);

  if (stream.atEnd()) {
    return result;
  }

  QString first;
  stream >> first;
  if (stream.status() != QDataStream::Ok) {
    result.error = "failed to read task store header";
    return result;
  }

  if (first == kStoreMagic) {
    qint32 schemaVersion = 0;
    qint32 taskCount = 0;
    stream >> schemaVersion >> taskCount;
    if (stream.status() != QDataStream::Ok) {
      result.error = "failed to read task store schema";
      return result;
    }
    if (schemaVersion > kStoreSchemaVersion) {
      result.error = "stored task schema is newer";
      return result;
    }
    if (taskCount < 0 || taskCount > kMaxTaskCount) {
      result.error = "stored task count is invalid";
      return result;
    }

    for (qint32 i = 0; i < taskCount; i++) {
      if (!readOneTask(stream, &result, RecordLayout::Ng)) {
        ClearJobOptionsList(&result.tasks);
        return result;
      }
    }
    return result;
  }

  result.migratedFromLegacy = true;
  if (!readOneTask(stream, &result, RecordLayout::Classic, first)) {
    ClearJobOptionsList(&result.tasks);
    return result;
  }

  while (!stream.atEnd()) {
    if (!readOneTask(stream, &result, RecordLayout::Classic)) {
      ClearJobOptionsList(&result.tasks);
      return result;
    }
  }

  return result;
}

bool WriteJobOptionsStore(QIODevice *device, const QList<JobOptions *> &tasks,
                          QString *error) {
  if (error) {
    error->clear();
  }
  QDataStream stream(device);
  stream.setVersion(QDataStream::Qt_5_2);

  stream << kStoreMagic << kStoreSchemaVersion
         << static_cast<qint32>(tasks.size());
  for (const JobOptions *it : tasks) {
    stream << *it;
  }

  if (stream.status() != QDataStream::Ok) {
    if (error) {
      *error = "failed to write task store";
    }
    return false;
  }
  return true;
}

void ClearJobOptionsList(QList<JobOptions *> *tasks) {
  qDeleteAll(*tasks);
  tasks->clear();
}

QString JobOptionsStoreSecurityNotice() {
#if defined(Q_OS_WIN32)
  return QStringLiteral(
      "Saved tasks protect these URLs and commands with your Windows account "
      "(DPAPI). If that isn't available, they're saved in a reversible form "
      "(not encryption), so keep tasks.json private. Support exports hide "
      "them.");
#else
  return QStringLiteral(
      "Saved tasks keep these URLs and commands in a reversible form (not "
      "encryption) on this system, so keep tasks.json private. Support "
      "exports hide them.");
#endif
}

QString ProtectJobOptionSensitiveValue(const QString &value) {
  return protectSensitiveValue(value);
}

QString UnprotectJobOptionSensitiveValue(const QString &value) {
  return unprotectSensitiveValue(value);
}

namespace {
// Version 2 keeps a task's destinations as one ordered list, "dests", so a
// task can fan out to several. Version 1 has the single "dest" and reads as
// a list of one. A file with no task that fans out is still written as
// version 1, which every older build opens.
constexpr int kStoreVersion = 2;

int StoreVersionFor(const QList<JobOptions *> &tasks) {
  for (const JobOptions *jo : tasks) {
    if (!jo->moreDests.isEmpty()) {
      return kStoreVersion;
    }
  }
  return 1;
}

QJsonObject jobOptionsToJson(const JobOptions &jo, int version) {
  QJsonObject obj;
  obj["description"] = jo.description;
  obj["jobType"] = static_cast<int>(jo.jobType);
  obj["operation"] = static_cast<int>(jo.operation);
  obj["sync"] = jo.sync;
  obj["syncTiming"] = static_cast<int>(jo.syncTiming);
  obj["skipNewer"] = jo.skipNewer;
  obj["skipExisting"] = jo.skipExisting;
  obj["compare"] = jo.compare;
  obj["compareOption"] = static_cast<int>(jo.compareOption);
  obj["verbose"] = jo.verbose;
  obj["sameFilesystem"] = jo.sameFilesystem;
  obj["dontUpdateModified"] = jo.dontUpdateModified;
  obj["transfers"] = jo.transfers;
  obj["checkers"] = jo.checkers;
  obj["bandwidth"] = jo.bandwidth;
  obj["minSize"] = jo.minSize;
  obj["minAge"] = jo.minAge;
  obj["maxAge"] = jo.maxAge;
  obj["maxDepth"] = jo.maxDepth;
  obj["connectTimeout"] = jo.connectTimeout;
  obj["idleTimeout"] = jo.idleTimeout;
  obj["retries"] = jo.retries;
  obj["lowLevelRetries"] = jo.lowLevelRetries;
  obj["deleteExcluded"] = jo.deleteExcluded;
  obj["serverSideAcrossConfigs"] = jo.serverSideAcrossConfigs;
  obj["excluded"] = jo.excluded;
  obj["extra"] = jo.extra;
  obj["source"] = jo.source;
  if (version >= 2) {
    QStringList dests{jo.dest};
    dests << jo.moreDests;
    obj["dests"] = QJsonArray::fromStringList(dests);
  } else {
    obj["dest"] = jo.dest;
  }
  obj["isFolder"] = jo.isFolder;
  obj["uniqueId"] = jo.uniqueId.toString();
  obj["DriveSharedWithMe"] = jo.DriveSharedWithMe;
  obj["heartbeatUrl"] = protectSensitiveValue(jo.heartbeatUrl);
  obj["nameTransform"] = jo.nameTransform;
  obj["preCommand"] = protectSensitiveValue(jo.preCommand);
  obj["postCommand"] = protectSensitiveValue(jo.postCommand);
  obj["webhookUrl"] = protectSensitiveValue(jo.webhookUrl);
  obj["hooksTrusted"] = jo.hooksTrusted;
  obj["watchFolder"] = jo.watchFolder;
  obj["backupDir"] = jo.backupDir;
  obj["backupRetainCount"] = jo.backupRetainCount;
  obj["conflictResolve"] = jo.conflictResolve;
  obj["verifyAfterTransfer"] = jo.verifyAfterTransfer;
  obj["vssSnapshot"] = jo.vssSnapshot;
  obj["maxDelete"] = jo.maxDelete;
  obj["checkFirst"] = jo.checkFirst;
  obj["trackRenames"] = jo.trackRenames;
  obj["orderBy"] = jo.orderBy;
  obj["maxDuration"] = jo.maxDuration;
  obj["maxTransfer"] = jo.maxTransfer;
  obj["cutoffMode"] = jo.cutoffMode;
  obj["partialSuffix"] = jo.partialSuffix;
  obj["inplace"] = jo.inplace;
  obj["preserveMetadata"] = jo.preserveMetadata;
  return obj;
}

template <typename E>
static E clampEnum(int v, int maxVal) {
  if (v < 0 || v > maxVal)
    return static_cast<E>(0);
  return static_cast<E>(v);
}

JobOptions *jobOptionsFromJson(const QJsonObject &obj) {
  auto *jo = new JobOptions();
  jo->description = obj["description"].toString();
  jo->jobType = clampEnum<JobOptions::JobType>(obj["jobType"].toInt(), JobOptions::Download);
  jo->operation = clampEnum<JobOptions::Operation>(obj["operation"].toInt(), JobOptions::Bisync);
  jo->sync = obj["sync"].toBool();
  jo->syncTiming =
      clampEnum<JobOptions::SyncTiming>(obj["syncTiming"].toInt(), JobOptions::UnknownTiming);
  jo->skipNewer = obj["skipNewer"].toBool();
  jo->skipExisting = obj["skipExisting"].toBool();
  jo->compare = obj["compare"].toBool();
  jo->compareOption =
      clampEnum<JobOptions::CompareOption>(obj["compareOption"].toInt(), JobOptions::ChecksumIgnoreSize);
  jo->verbose = obj["verbose"].toBool();
  jo->sameFilesystem = obj["sameFilesystem"].toBool();
  jo->dontUpdateModified = obj["dontUpdateModified"].toBool();
  jo->transfers = obj["transfers"].toString();
  jo->checkers = obj["checkers"].toString();
  jo->bandwidth = obj["bandwidth"].toString();
  jo->minSize = obj["minSize"].toString();
  jo->minAge = obj["minAge"].toString();
  jo->maxAge = obj["maxAge"].toString();
  jo->maxDepth = obj["maxDepth"].toInt();
  jo->connectTimeout = obj["connectTimeout"].toString();
  jo->idleTimeout = obj["idleTimeout"].toString();
  jo->retries = obj["retries"].toString();
  jo->lowLevelRetries = obj["lowLevelRetries"].toString();
  jo->deleteExcluded = obj["deleteExcluded"].toBool();
  // Absent in tasks saved before this option existed, which
  // toBool() reads as false: the safe default.
  jo->serverSideAcrossConfigs =
      obj["serverSideAcrossConfigs"].toBool();
  jo->excluded = obj["excluded"].toString();
  jo->extra = obj["extra"].toString();
  jo->source = obj["source"].toString();
  const QJsonArray dests = obj["dests"].toArray();
  if (dests.isEmpty()) {
    jo->dest = obj["dest"].toString(); // version 1
  } else {
    jo->dest = dests.first().toString();
    for (qsizetype i = 1; i < dests.size(); ++i) {
      const QString more = dests.at(i).toString().trimmed();
      if (!more.isEmpty()) {
        jo->moreDests << more;
      }
    }
  }
  jo->isFolder = obj["isFolder"].toBool();
  jo->uniqueId = QUuid::fromString(obj["uniqueId"].toString());
  if (jo->uniqueId.isNull())
    jo->uniqueId = QUuid::createUuid();
  jo->DriveSharedWithMe = obj["DriveSharedWithMe"].toBool();
  jo->heartbeatUrl = unprotectSensitiveValue(obj["heartbeatUrl"].toString());
  jo->nameTransform = obj["nameTransform"].toString();
  jo->preCommand = unprotectSensitiveValue(obj["preCommand"].toString());
  jo->postCommand = unprotectSensitiveValue(obj["postCommand"].toString());
  jo->webhookUrl = unprotectSensitiveValue(obj["webhookUrl"].toString());
  jo->hooksTrusted = obj["hooksTrusted"].toBool(false);
  jo->watchFolder = obj["watchFolder"].toBool();
  jo->backupDir = obj["backupDir"].toString();
  jo->backupRetainCount = obj["backupRetainCount"].toInt();
  jo->conflictResolve = obj["conflictResolve"].toString();
  jo->verifyAfterTransfer = obj["verifyAfterTransfer"].toBool(false);
  jo->vssSnapshot = obj["vssSnapshot"].toBool(false);
  // Tasks saved before the cap existed have no key and keep running
  // without one, as they always did. A value below -1 means nothing to
  // rclone, so it reads as off too.
  jo->maxDelete = qMax(-1, obj["maxDelete"].toInt(-1));
  // A task saved before these existed has none of the keys and runs with
  // rclone's defaults, as it always did. They're new keys rather than a
  // new schema version, so an older build still opens tasks.json.
  jo->checkFirst = obj["checkFirst"].toBool(false);
  jo->trackRenames = obj["trackRenames"].toBool(false);
  jo->orderBy = obj["orderBy"].toString().trimmed();
  jo->maxDuration = obj["maxDuration"].toString().trimmed();
  jo->maxTransfer = obj["maxTransfer"].toString().trimmed();
  jo->cutoffMode = obj["cutoffMode"].toString().trimmed();
  jo->partialSuffix = obj["partialSuffix"].toString().trimmed();
  jo->inplace = obj["inplace"].toBool(false);
  jo->preserveMetadata = obj["preserveMetadata"].toBool(false);
  return jo;
}
} // namespace

JobOptionsStoreLoadResult ReadJobOptionsStoreJson(QIODevice *device) {
  JobOptionsStoreLoadResult result;
  QByteArray data = device->readAll();
  QJsonParseError parseError;
  QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
  if (parseError.error != QJsonParseError::NoError) {
    result.error = QString("invalid JSON task store at offset %1: %2")
                       .arg(parseError.offset)
                       .arg(parseError.errorString());
    return result;
  }
  if (!doc.isObject()) {
    result.error = "invalid JSON task store";
    return result;
  }
  QJsonObject root = doc.object();
  int version = root["version"].toInt(0);
  if (version > kStoreVersion) {
    result.error = QString("JSON task store schema version %1 is newer than "
                           "supported (%2); upgrade Rclone Browser NG")
                       .arg(version)
                       .arg(kStoreVersion);
    return result;
  }
  const QJsonValue tasksValue = root.value("tasks");
  if (!tasksValue.isArray()) {
    result.error = "JSON task store is missing a tasks array";
    return result;
  }
  QJsonArray arr = tasksValue.toArray();
  for (int i = 0; i < arr.size(); ++i) {
    const QJsonValue val = arr.at(i);
    if (!val.isObject()) {
      ClearJobOptionsList(&result.tasks);
      result.error = QString("JSON task store task %1 is not an object").arg(i);
      return result;
    }
    result.tasks.append(jobOptionsFromJson(val.toObject()));
  }
  return result;
}

bool WriteJobOptionsStoreJson(QIODevice *device,
                              const QList<JobOptions *> &tasks,
                              QString *error) {
  const int version = StoreVersionFor(tasks);
  QJsonArray arr;
  for (const JobOptions *jo : tasks) {
    arr.append(jobOptionsToJson(*jo, version));
  }
  QJsonObject root;
  root["version"] = version;
  root["tasks"] = arr;
  QJsonDocument doc(root);
  QByteArray data = doc.toJson(QJsonDocument::Indented);
  if (device->write(data) != data.size()) {
    if (error)
      *error = "failed to write JSON task store";
    return false;
  }
  return true;
}

bool WriteTaskExport(QIODevice *device, const QList<JobOptions *> &tasks,
                     QString *error) {
  const int version = StoreVersionFor(tasks);
  QJsonArray arr;
  for (const JobOptions *jo : tasks) {
    QJsonObject obj = jobOptionsToJson(*jo, version);
    for (const char *key :
         {"heartbeatUrl", "preCommand", "postCommand", "webhookUrl"}) {
      obj.remove(QLatin1String(key));
    }
    obj["hooksTrusted"] = false;
    arr.append(obj);
  }
  QJsonObject root;
  root["version"] = version;
  root["tasks"] = arr;
  const QByteArray data = QJsonDocument(root).toJson(QJsonDocument::Indented);
  if (device->write(data) != data.size()) {
    if (error)
      *error = "failed to write the exported tasks";
    return false;
  }
  return true;
}

JobOptionsStoreLoadResult ReadTaskExport(QIODevice *device) {
  JobOptionsStoreLoadResult result = ReadJobOptionsStoreJson(device);
  for (JobOptions *jo : result.tasks) {
    jo->uniqueId = QUuid::createUuid();
    jo->watchFolder = false;
    jo->hooksTrusted = false;
  }
  return result;
}

QString TaskRemoteName(const QString &path) {
  if (path.startsWith(':')) {
    return QString();
  }
  const qsizetype colon = path.indexOf(':');
  if (colon <= 0) {
    return QString();
  }
  const QString name = path.left(colon);
  if (name.contains('/') || name.contains('\\')) {
    return QString();
  }
#ifdef Q_OS_WIN
  if (name.size() == 1 && name.at(0).isLetter()) {
    return QString(); // a drive letter
  }
#endif
  return name;
}

QStringList UnknownTaskRemotes(const QList<JobOptions *> &tasks,
                               const QStringList &known) {
  QStringList unknown;
  for (const JobOptions *jo : tasks) {
    for (const QString &path : QStringList{jo->source, jo->dest} + jo->moreDests) {
      const QString name = TaskRemoteName(path);
      if (!name.isEmpty() && !known.contains(name) &&
          !unknown.contains(name)) {
        unknown.append(name);
      }
    }
  }
  unknown.sort(Qt::CaseInsensitive);
  return unknown;
}

void RenameTaskRemotes(const QList<JobOptions *> &tasks,
                       const QHash<QString, QString> &renames) {
  const auto renamed = [&renames](const QString &path) {
    const QString name = TaskRemoteName(path);
    const auto it = renames.constFind(name);
    if (name.isEmpty() || it == renames.constEnd()) {
      return path;
    }
    return it.value() + path.mid(name.size());
  };
  for (JobOptions *jo : tasks) {
    jo->source = renamed(jo->source);
    jo->dest = renamed(jo->dest);
    for (QString &more : jo->moreDests) {
      more = renamed(more);
    }
  }
}

namespace {
// Keeps a copy of a task file NG could not read, next to it, before NG saves
// over it. Starting again with the same broken file reuses the copy instead
// of making another one.
QString keepCopyOf(const QString &path) {
  QFile source(path);
  if (!source.open(QIODevice::ReadOnly)) {
    return QString();
  }
  const QByteArray bytes = source.readAll();
  source.close();
  for (int n = 1; n < 100; ++n) {
    QString candidate =
        path + ".unreadable" + (n > 1 ? QString::number(n) : QString());
    QFile existing(candidate);
    if (!existing.exists()) {
      return QFile::copy(path, candidate) ? candidate : QString();
    }
    if (existing.open(QIODevice::ReadOnly) && existing.readAll() == bytes) {
      return candidate;
    }
  }
  return QString();
}
} // namespace

SavedTasksLoadResult LoadSavedTasks(const QString &jsonPath,
                                    const QString &binPath) {
  SavedTasksLoadResult result;
  QStringList problems;

  QFile jsonFile(jsonPath);
  if (jsonFile.open(QIODevice::ReadOnly)) {
    JobOptionsStoreLoadResult loaded = ReadJobOptionsStoreJson(&jsonFile);
    jsonFile.close();
    if (loaded.error.isEmpty()) {
      result.tasks = loaded.tasks;
      result.loaded = true;
      return result;
    }
    ClearJobOptionsList(&loaded.tasks);
    const QString copy = keepCopyOf(jsonPath);
    problems << (copy.isEmpty()
                     ? QString("%1 could not be read (%2).")
                           .arg(QDir::toNativeSeparators(jsonPath),
                                loaded.error)
                     : QString("%1 could not be read (%2). A copy of it was "
                               "kept as %3.")
                           .arg(QDir::toNativeSeparators(jsonPath),
                                loaded.error,
                                QDir::toNativeSeparators(copy)));
  }

  QFile binFile(binPath);
  if (binFile.open(QIODevice::ReadOnly)) {
    JobOptionsStoreLoadResult loaded = ReadJobOptionsStore(&binFile);
    binFile.close();
    if (loaded.error.isEmpty()) {
      result.tasks = loaded.tasks;
      result.loaded = true;
      result.fromLegacyFile = true;
    } else {
      // Left exactly as it is. Classic Rclone Browser, or the build that
      // wrote it, may still be able to read it (#17).
      ClearJobOptionsList(&loaded.tasks);
      problems << QString("%1 could not be read (%2). It was left as it is, "
                          "and tasks you save from now on go to tasks.json. "
                          "Move the file somewhere else to stop this notice.")
                      .arg(QDir::toNativeSeparators(binPath), loaded.error);
    }
  }

  if (!problems.isEmpty()) {
    result.error = "Some saved tasks could not be loaded.\n\n" +
                   problems.join("\n\n");
  }
  return result;
}
