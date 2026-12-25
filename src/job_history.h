#pragma once

#include "pch.h"

struct JobHistoryEntry {
  QDateTime startedAt;
  QDateTime finishedAt;
  QString name;
  QString source;
  QString dest;
  bool success = false;
  qint64 bytes = 0;
  int files = 0;
  int errors = 0;
  int exitCode = 0;
  // What the job card called this run. Stored rather than recomputed so
  // the history cannot describe a cancelled job as an rclone exit code.
  QString statusLabel;
  QStringList transferDetail;
  QStringList args;
  // The run's list of changed files (RunReport), in the reports folder.
  // Dropping the row deletes it.
  QString reportPath;
};

QString RedactedJobDetail(const JobHistoryEntry &entry);

// Whether Restart and Dry Run can run this row again. Daemon runs used to
// record the card's "rclone rc --url ..." display line instead of their
// arguments, and those rows have nothing to rerun.
bool CanRerun(const JobHistoryEntry &entry);

// Which way a finished job moved its bytes, for the up and down totals in the
// status bar. A remote to remote job counts as both, and a job between two
// folders on this computer counts as neither.
enum class TransferDirection { Local, Upload, Download, RemoteToRemote };

// rclone's own rule: no colon, a slash or backslash before the first colon,
// a Windows drive letter, or the on-the-fly local backend means a path on
// this computer.
bool IsLocalTransferPath(const QString &path);
TransferDirection DirectionOf(const QString &source, const QString &dest);

QVector<JobHistoryEntry> ReadJobHistory(QIODevice *device, QString *error);
bool WriteJobHistory(QIODevice *device, const QVector<JobHistoryEntry> &entries,
                     QString *error);

class JobHistoryStore {
public:
  static QString GetPersistenceFilePath();
  // A new file name in the reports folder beside the history, for a run's
  // list of changed files.
  static QString NewReportPath();
  static QVector<JobHistoryEntry> Load(QString *error = nullptr);
  static bool Append(const JobHistoryEntry &entry, QString *error = nullptr,
                     int maxEntries = 200);
  // Drops the row that was read as `entry`. Rows another Rclone Browser
  // added since stay.
  static bool Remove(const JobHistoryEntry &entry, QString *error = nullptr);
  static bool Clear(QString *error = nullptr);
};
