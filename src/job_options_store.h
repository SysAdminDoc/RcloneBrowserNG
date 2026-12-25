#pragma once

#include "job_options.h"
#include "pch.h"

struct JobOptionsStoreLoadResult {
  QList<JobOptions *> tasks;
  QString error;
  bool migratedFromLegacy = false;
  // For a header-less (classic) tasks.bin: the highest record version in it,
  // 4 and up meaning a classic fork's own fields (Alkl58's), and the mount
  // and check tasks left out because NG has no task of that kind.
  qint32 classicRecordVersion = 0;
  int skippedClassicTasks = 0;
};

JobOptionsStoreLoadResult ReadJobOptionsStore(QIODevice *device);
bool WriteJobOptionsStore(QIODevice *device, const QList<JobOptions *> &tasks,
                          QString *error = nullptr);

JobOptionsStoreLoadResult ReadJobOptionsStoreJson(QIODevice *device);
bool WriteJobOptionsStoreJson(QIODevice *device,
                              const QList<JobOptions *> &tasks,
                              QString *error = nullptr);

struct SavedTasksLoadResult {
  QList<JobOptions *> tasks;
  // A file was read. False with an empty error just means no saved tasks.
  bool loaded = false;
  // The tasks came from tasks.bin, so the caller should save them as
  // tasks.json.
  bool fromLegacyFile = false;
  // Shown to the user. Set whenever a file was there but could not be read.
  QString error;
};

// Reads tasks.json, or tasks.bin when tasks.json is missing or unreadable.
// A file that cannot be read is never renamed or deleted: an unreadable
// tasks.json gets a copy kept next to it (NG saves over it later) and an
// unreadable tasks.bin is left exactly as it is.
// Saved tasks carried to another computer (kapitainsky#176, #157). The file
// is a tasks.json without the saved secrets: the heartbeat and webhook URLs
// and the pre and post commands are left out, and no hook is trusted.
bool WriteTaskExport(QIODevice *device, const QList<JobOptions *> &tasks,
                     QString *error = nullptr);
// Each task read gets a new id and no folder watch, so an import sits beside
// the tasks already here and starts nothing on its own.
JobOptionsStoreLoadResult ReadTaskExport(QIODevice *device);
// The configured remote a task path names: "nas" for "nas:backup", empty
// for a path on this computer or an on-the-fly backend (":s3:bucket").
QString TaskRemoteName(const QString &path);
// The remotes these tasks use that aren't in `known`, sorted.
QStringList UnknownTaskRemotes(const QList<JobOptions *> &tasks,
                               const QStringList &known);
// Points each source and destination on a remote named in `renames` at the
// remote it maps to, keeping the path.
void RenameTaskRemotes(const QList<JobOptions *> &tasks,
                       const QHash<QString, QString> &renames);

SavedTasksLoadResult LoadSavedTasks(const QString &jsonPath,
                                    const QString &binPath);

QString JobOptionsStoreSecurityNotice();
QString ProtectJobOptionSensitiveValue(const QString &value);
QString UnprotectJobOptionSensitiveValue(const QString &value);

void ClearJobOptionsList(QList<JobOptions *> *tasks);
