#pragma once

#include "pch.h"
#include "mount_health.h"
#include "ui_mount_widget.h"
#include "vfs_upload_state.h"
#include <functional>

struct VfsUploadState;

class MountWidget : public QWidget {
  Q_OBJECT

public:
  MountWidget(QProcess *process, const QString &remote, const QString &folder,
              const QString &rcAddr = QString(),
              const QString &rcUser = QString(),
              const QString &rcPass = QString(), bool keepMounted = true,
              QWidget *parent = nullptr);
  ~MountWidget() override;

  bool isRunning() const { return mRunning; }
  bool keepMounted() const;
  bool remountRequested() const;
  // The last line rclone printed, which names the problem when a mount fails.
  QString lastOutputLine() const;
  // A line under the card's output, such as how to turn on a better backend.
  void addNote(const QString &text);
  void setRemountScheduled(int delayMs, int attempt);
  bool remountScheduled() const { return mRemountScheduled; }
  // Called when the remount is due, or to call it off. False when there's
  // none left to do.
  bool takeScheduledRemount();
  // What the card says it is, "remote: on X:".
  QString label() const;
  // Unmounts without asking anything. A mount with files still uploading, or
  // one that can't be asked, stays up and kept gets the reason.
  void unmountUnlessUploading(std::function<void(const QString &)> kept);

public slots:
  void cancel();
  void requestRemount();

signals:
  void finished();
  void stopped(bool requestedUnmount, bool cleanExit);
  void staleDetected(const QString &detail);
  void unmountFailed(const QString &reason);
  void closed();

private:
  Ui::MountWidget ui;

  bool mRunning = true;
  bool mStopping = false;
  bool mUserRequestedUnmount = false;
  bool mRemountRequested = false;
  bool mRemountScheduled = false;
  bool mHealthProbeInFlight = false;
  bool mStaleNotified = false;
  int mHealthFailures = 0;
  // Bumped per unmount attempt so a stale force-stop timer from an
  // attempt that already failed cannot kill a mount that is still up.
  int mUnmountAttempt = 0;
  QProcess *mProcess;
  QTimer *mHealthTimer = nullptr;

  // The mount's remote-control endpoint and per-mount credentials, for the
  // cache line, Refresh listing, the upload check before an unmount and the
  // Windows core/quit (empty for a mount started without an rc)
  QString mRcAddr;
  QString mRcUser;
  QString mRcPass;

  QString rcAddr() const;
  using RcCommandCallback =
      std::function<void(bool, const QByteArray &, const QString &)>;
  // params are rc's key=value arguments, like "recursive=true".
  void runRcCommandAsync(const QString &command, RcCommandCallback callback,
                         const QStringList &params = QStringList(),
                         int timeoutMs = 5000);
  void confirmNoPendingVfsUploads(std::function<void(bool)> callback);

  // The cache line in the details, where the mount has an rc:
  // the uploads waiting and the cache's size, read again every few seconds
  // while the details are open, and a button that re-reads the listing.
  QLabel *mVfsStatus = nullptr;
  QToolButton *mRefreshListing = nullptr;
  QTimer *mVfsTimer = nullptr;
  bool mVfsReadInFlight = false;
  using VfsReadCallback =
      std::function<void(const VfsCacheReading &, const QString &)>;
  // vfs/stats, then vfs/queue. The error is empty when either answered.
  void readVfsCache(VfsReadCallback callback);
  void showVfsCache();
  void refreshListing();
  void pollRefresh(qint64 jobId);
  void finishRefresh(const QString &result);
  bool mRefreshing = false;
  using UploadsCallback =
      std::function<void(const VfsUploadState &, const QString &)>;
  // The pending uploads from readVfsCache, for the tray's Unmount All.
  void readVfsUploads(UploadsCallback callback);
  void showCheckingUploads();
  void stayMounted();
  void beginUnmount();
  void runUnmountHelper(const QString &program, const QStringList &arguments);
  void reportUnmountFailure(const QString &reason);
  void startHealthProbe();
  void finishHealthProbe(const MountHealthProbeResult &result);
};
