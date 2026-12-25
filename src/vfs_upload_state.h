#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

struct VfsUploadState {
  bool valid = false;
  int pendingFiles = 0;
  quint64 pendingBytes = 0;
  bool bytesKnown = true;
  QString error;

  bool hasPendingUploads() const { return pendingFiles > 0; }
};

VfsUploadState ParseVfsQueueState(const QByteArray &json);
VfsUploadState ParseVfsStatsUploadState(const QByteArray &json);
QString FormatUploadByteSize(quint64 size);

// What a mount card reads from its mount's rc: the uploads still waiting
// (vfs/queue, or the counts in vfs/stats when the queue can't be read) and
// how much the disk cache holds (vfs/stats). The card's cache line and the
// unmount warning both quote these, so they always agree.
struct VfsCacheReading {
  VfsUploadState pending;
  // diskCache.bytesUsed, -1 when the mount has no disk cache
  // (--vfs-cache-mode off) or vfs/stats couldn't be read, or
  // kVfsCacheNotCounted before rclone's first count.
  qint64 cacheBytes = -1;
};

// rclone counts the cache's size on its clean pass (--vfs-cache-poll-interval,
// a minute by default) and reports 0 bytes before that, even holding files.
constexpr qint64 kVfsCacheNotCounted = -2;

// diskCache.bytesUsed from a vfs/stats answer, -1 when there's none, or
// kVfsCacheNotCounted when it holds files rclone hasn't counted yet.
qint64 ParseVfsCacheBytes(const QByteArray &statsJson);
// "2 files (14.0 M)", "1 file (size unknown)" or "nothing".
QString DescribePendingUploads(const VfsUploadState &state);
// The card's line: "Waiting to upload: 2 files (14.0 M). Cache: 1.2 G".
QString DescribeVfsCache(const VfsCacheReading &reading);

// "Refresh listing" sends vfs/refresh with these: every folder, as a
// background rc job, so a big remote can't run past the call's timeout.
// job/status then says when it's done.
QStringList VfsRefreshParams();
// The "jobid" an _async rc call answers with, or -1.
qint64 ParseRcJobId(const QByteArray &json);
struct RcJobStatus {
  bool valid = false;
  bool finished = false;
  bool success = false;
  QString error;
  double seconds = 0;
};
RcJobStatus ParseRcJobStatus(const QByteArray &json);
