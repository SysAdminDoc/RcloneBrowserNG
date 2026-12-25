#include "job_history.h"
#include "rclone_capabilities.h"
#include "utils.h"

#include <QLockFile>

#include <algorithm>
#include <functional>

namespace {
const QString kHistoryFileName = "job-history.json";

QString toIso(const QDateTime &value) {
  return value.toUTC().toString(Qt::ISODateWithMs);
}

QDateTime fromIso(const QJsonValue &value) {
  return QDateTime::fromString(value.toString(), Qt::ISODateWithMs);
}

QJsonObject toObject(const JobHistoryEntry &entry) {
  QJsonObject obj;
  obj.insert("startedAt", toIso(entry.startedAt));
  obj.insert("finishedAt", toIso(entry.finishedAt));
  obj.insert("name", entry.name);
  obj.insert("source", entry.source);
  obj.insert("dest", entry.dest);
  obj.insert("success", entry.success);
  obj.insert("bytes", QString::number(entry.bytes));
  obj.insert("files", entry.files);
  obj.insert("errors", entry.errors);
  obj.insert("exitCode", entry.exitCode);
  obj.insert("statusLabel", entry.statusLabel);
  if (!entry.transferDetail.isEmpty()) {
    QJsonArray detail;
    for (const QString &line : entry.transferDetail) {
      detail.append(line);
    }
    obj.insert("transferDetail", detail);
  }
  if (!entry.args.isEmpty()) {
    QJsonArray argsArr;
    for (const QString &arg : entry.args) {
      argsArr.append(Diagnostics::redactSecrets(arg));
    }
    obj.insert("args", argsArr);
  }
  if (!entry.reportPath.isEmpty()) {
    obj.insert("reportPath", entry.reportPath);
  }
  return obj;
}

JobHistoryEntry fromObject(const QJsonObject &obj) {
  JobHistoryEntry entry;
  entry.startedAt = fromIso(obj.value("startedAt"));
  entry.finishedAt = fromIso(obj.value("finishedAt"));
  entry.name = obj.value("name").toString();
  entry.source = obj.value("source").toString();
  entry.dest = obj.value("dest").toString();
  entry.success = obj.value("success").toBool();
  entry.bytes = obj.value("bytes").toVariant().toLongLong();
  entry.files = obj.value("files").toInt();
  entry.errors = obj.value("errors").toInt();
  entry.exitCode = obj.value("exitCode").toInt();
  entry.statusLabel = obj.value("statusLabel").toString();
  QJsonArray detail = obj.value("transferDetail").toArray();
  for (const auto &val : detail) {
    entry.transferDetail.append(val.toString());
  }
  QJsonArray argsArr = obj.value("args").toArray();
  for (const auto &val : argsArr) {
    entry.args.append(val.toString());
  }
  entry.reportPath = obj.value("reportPath").toString();
  return entry;
}

QDir historyDir() {
  if (IsPortableMode()) {
#ifdef Q_OS_MACOS
    return QDir(qApp->applicationDirPath() + "/../../..");
#elif defined(Q_OS_WIN)
    return QDir(qApp->applicationDirPath());
#else
    const QString xdgConfigHome = qgetenv("XDG_CONFIG_HOME");
    return QDir(xdgConfigHome.isEmpty() ? qApp->applicationDirPath()
                                        : xdgConfigHome + "/rclone-browser");
#endif
  }

  return QDir(
      QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation));
}

QString reportsFolder() {
  return historyDir().absoluteFilePath(QStringLiteral("run-reports"));
}

// Loads the history, hands it to `change` and saves what's left.
bool changeHistory(
    const std::function<void(QVector<JobHistoryEntry> *entries)> &change,
    QString *error) {
  // The app and a scheduled --run-task can finish at the same moment, and
  // each loads, changes and saves the whole file, so without the lock one of
  // the two changes is lost. A holder that died leaves a stale lock, which
  // QLockFile takes over.
  QLockFile lock(JobHistoryStore::GetPersistenceFilePath() +
                 QStringLiteral(".lock"));
  if (!lock.tryLock(10000)) {
    if (error) {
      *error = "Job history is busy in another Rclone Browser.";
    }
    return false;
  }
  QVector<JobHistoryEntry> entries = JobHistoryStore::Load(error);
  if (error && !error->isEmpty()) {
    return false;
  }

  QSet<QString> reports;
  for (const JobHistoryEntry &entry : std::as_const(entries)) {
    if (!entry.reportPath.isEmpty()) {
      reports.insert(entry.reportPath);
    }
  }

  change(&entries);

  QSaveFile file(JobHistoryStore::GetPersistenceFilePath());
  if (!file.open(QIODevice::WriteOnly)) {
    if (error) {
      *error = "Could not open job history for writing.";
    }
    return false;
  }
  if (!WriteJobHistory(&file, entries, error)) {
    return false;
  }
  if (!file.commit()) {
    if (error) {
      *error = "Could not commit job history.";
    }
    return false;
  }
  // The rows that went take their lists of changes along. Only a file in
  // the reports folder is ever deleted, whatever the history file says.
  for (const JobHistoryEntry &entry : std::as_const(entries)) {
    reports.remove(entry.reportPath);
  }
  const QString folder = QDir(reportsFolder()).canonicalPath();
  for (const QString &path : std::as_const(reports)) {
    const QFileInfo info(path);
    if (!folder.isEmpty() && info.isFile() &&
        QDir(info.absolutePath()).canonicalPath() == folder) {
      QFile::remove(path);
    }
  }
  return true;
}
} // namespace

bool IsLocalTransferPath(const QString &path) {
  if (path.startsWith(QLatin1String(":local:"))) {
    return true;
  }
  if (path.startsWith(':')) {
    return false;
  }
  const qsizetype colon = path.indexOf(':');
  if (colon < 0) {
    return true;
  }
  const QString before = path.left(colon);
  if (before.contains('/') || before.contains('\\')) {
    return true;
  }
#ifdef Q_OS_WIN
  if (before.size() == 1 && before.at(0).isLetter()) {
    return true;
  }
#endif
  return false;
}

TransferDirection DirectionOf(const QString &source, const QString &dest) {
  const bool localSource = IsLocalTransferPath(source);
  const bool localDest = IsLocalTransferPath(dest);
  if (localSource && localDest) {
    return TransferDirection::Local;
  }
  if (localSource) {
    return TransferDirection::Upload;
  }
  if (localDest) {
    return TransferDirection::Download;
  }
  return TransferDirection::RemoteToRemote;
}

QVector<JobHistoryEntry> ReadJobHistory(QIODevice *device, QString *error) {
  if (error) {
    error->clear();
  }

  QVector<JobHistoryEntry> entries;
  const QByteArray data = device->readAll();
  if (data.trimmed().isEmpty()) {
    return entries;
  }

  QJsonParseError parseError;
  const QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
  if (parseError.error != QJsonParseError::NoError) {
    if (error) {
      *error = QString("Failed to parse job history at offset %1: %2")
                   .arg(parseError.offset)
                   .arg(parseError.errorString());
    }
    return {};
  }
  if (!doc.isArray()) {
    if (error) {
      *error = "Job history root was not a JSON array.";
    }
    return {};
  }

  for (const auto &value : doc.array()) {
    if (!value.isObject()) {
      if (error) {
        *error = "Job history contained a non-object entry.";
      }
      return {};
    }
    entries.append(fromObject(value.toObject()));
  }
  return entries;
}

bool WriteJobHistory(QIODevice *device, const QVector<JobHistoryEntry> &entries,
                     QString *error) {
  if (error) {
    error->clear();
  }

  QJsonArray array;
  for (const JobHistoryEntry &entry : entries) {
    array.append(toObject(entry));
  }

  const QByteArray data = QJsonDocument(array).toJson(QJsonDocument::Indented);
  if (device->write(data) != data.size()) {
    if (error) {
      *error = "Failed to write complete job history.";
    }
    return false;
  }
  return true;
}

QString JobHistoryStore::GetPersistenceFilePath() {
  QDir dir = historyDir();
  if (!dir.exists()) {
    dir.mkpath(".");
  }
  return dir.absoluteFilePath(kHistoryFileName);
}

QString JobHistoryStore::NewReportPath() {
  const QDir dir(reportsFolder());
  dir.mkpath(QStringLiteral("."));
  return dir.absoluteFilePath(
      QString("%1-%2.txt")
          .arg(QDateTime::currentDateTimeUtc().toString("yyyyMMdd-HHmmss-zzz"))
          .arg(QRandomGenerator::global()->generate(), 8, 16, QChar('0')));
}

QVector<JobHistoryEntry> JobHistoryStore::Load(QString *error) {
  QFile file(GetPersistenceFilePath());
  if (!file.exists()) {
    if (error) {
      error->clear();
    }
    return {};
  }
  if (!file.open(QIODevice::ReadOnly)) {
    if (error) {
      *error = "Could not open job history.";
    }
    return {};
  }
  return ReadJobHistory(&file, error);
}

bool JobHistoryStore::Append(const JobHistoryEntry &entry, QString *error,
                             int maxEntries) {
  return changeHistory(
      [&entry, maxEntries](QVector<JobHistoryEntry> *entries) {
        entries->append(entry);
        while (entries->size() > maxEntries) {
          entries->removeFirst();
        }
      },
      error);
}

bool JobHistoryStore::Remove(const JobHistoryEntry &entry, QString *error) {
  const QJsonObject wanted = toObject(entry);
  return changeHistory(
      [&wanted](QVector<JobHistoryEntry> *entries) {
        const auto row = std::find_if(
            entries->begin(), entries->end(),
            [&wanted](const JobHistoryEntry &saved) {
              return toObject(saved) == wanted;
            });
        // Gone already when another Rclone Browser removed it first.
        if (row != entries->end()) {
          entries->erase(row);
        }
      },
      error);
}

bool JobHistoryStore::Clear(QString *error) {
  return changeHistory(
      [](QVector<JobHistoryEntry> *entries) { entries->clear(); }, error);
}

bool CanRerun(const JobHistoryEntry &entry) {
  const QStringList &args = entry.args;
  if (args.isEmpty()) {
    return false;
  }
  // A real row starts with the rclone command ("sync"), never a program
  // path followed by "rc --url".
  return !(args.size() > 2 && args.at(1) == QLatin1String("rc") &&
           args.at(2) == QLatin1String("--url"));
}

QString RedactedJobDetail(const JobHistoryEntry &entry) {
  QStringList lines;
  lines << QString("Job: %1").arg(entry.name);
  lines << QString("Source: %1").arg(
      Diagnostics::redactSecrets(entry.source));
  lines << QString("Dest: %1").arg(
      Diagnostics::redactSecrets(entry.dest));
  lines << QString("Started: %1").arg(
      entry.startedAt.toLocalTime().toString(Qt::ISODate));
  lines << QString("Finished: %1").arg(
      entry.finishedAt.toLocalTime().toString(Qt::ISODate));
  lines << QString("Result: %1 (exit %2)")
               .arg(entry.success ? "success" : "failed")
               .arg(entry.exitCode);
  lines << QString("Files: %1  Bytes: %2  Errors: %3")
               .arg(entry.files)
               .arg(GetNiceSize(static_cast<quint64>(entry.bytes)))
               .arg(entry.errors);
  lines << "";
  if (entry.transferDetail.isEmpty()) {
    lines << "(No per-file detail recorded for this job.)";
  } else {
    lines << QString("Transfer detail (%1 entries):")
                 .arg(entry.transferDetail.size());
    for (const QString &line : entry.transferDetail) {
      lines << "  " + Diagnostics::redactSecrets(line);
    }
  }
  return lines.join('\n');
}
