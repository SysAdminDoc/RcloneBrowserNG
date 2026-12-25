#pragma once

#include "bisync_conflicts.h"
#include "icon_cache.h"
#include "job_history.h"
#include "job_options.h"
#include "pch.h"
#include "queue_finished_action.h"
#include "rc_delete_batch.h"
#include "remote_list_parser.h"
#include "remote_provider.h"
#include "serve_args.h"
#include "login_item.h"
#include "sleep_inhibitor.h"
#include <QQueue>
#include "staged_transfer.h"
#include "ui_main_window.h"

class JobWidget;
class RcJobWidget;
class RcloneRcEngine;
class SharedBandwidth;
class RemoteWidget;
class StreamWidget;
class VssSession;

class MainWindow : public QMainWindow {
  Q_OBJECT

public:
  explicit MainWindow(bool initializeRuntime = true);
  ~MainWindow() override;

  // Shows the tray icon even when "Always show in tray" is off. Called
  // before the window is hidden at startup so a minimized start always
  // leaves a visible way to reach the application.
  void ensureTrayIconVisible();

  // Runs a saved task's post-transfer command. Public so the failure
  // path can be driven directly by tests: it used to be a detached
  // process whose exit code nobody looked at.
  void runPostCommand(const QString &command, const QString &taskLabel);
  void recordHookFailure(const QString &taskLabel, const QString &command,
                         const QString &message, int exitCode,
                         const QDateTime &startedAt);
  int backgroundErrorCount() const { return static_cast<int>(mErrorQueue.size()); }
  QString lastBackgroundErrorMessage() const {
    return mErrorQueue.isEmpty() ? QString() : mErrorQueue.last().message;
  }

public slots:
  void bringToFront();
  void handleSendToFiles(const QStringList &files);
  // The Jobs tab's two buttons (kapitainsky#118). Retry failed starts each
  // transfer that failed again, through the concurrent-transfer cap, and
  // closes its old card. A cancelled run doesn't count as failed. Clear
  // finished closes the cards of transfers that succeeded.
  void retryFailedJobs();
  void clearFinishedJobs();
  // Enables each of them only when it has something to do.
  void updateJobsBar();
  // Keeps a remote out of the Remotes list for this config file, across
  // restarts. It still works as a source for other remotes.
  void hideRemoteFromList(const QString &name);
  // Brings back every remote hidden that way.
  void showHiddenRemotes();
  // Puts a remote under a heading in the Remotes list, or takes it out with
  // an empty group (kapitainsky#19). Kept per config file, never written to
  // rclone.conf.
  void setRemoteGroup(const QString &remote, const QString &group);
  // Folds a group's heading, or unfolds it.
  void toggleRemoteGroup(const QString &group);
  // Saves the Tasks tab's order, after a task was dragged.
  void saveTaskOrderFromList();
  // Clears the up and down totals, the session's and the all-time ones.
  void resetTransferTotals();
  // What happens once the last transfer has finished (kapitainsky#80).
  void setQueueFinishedAction(QueueFinishedAction action,
                              const QString &command = QString());
  // Fires the chosen action when no transfer runs or waits for a slot.
  void checkQueueFinished();
  // Writes the selected tasks, or all of them, without their secrets.
  bool exportTasksTo(const QString &path);
  // Adds the tasks in an exported file beside the ones here, and returns how
  // many. Remotes not configured here are mapped by `renames` when given,
  // else the user picks one for each.
  int importTasksFrom(const QString &path,
                      const QHash<QString, QString> *renames = nullptr);
  // Lets job cards with their output open fill the Jobs tab's free height.
  // Every card goes through watchCardOutput before it joins the tab.
  void updateJobsStretch();
  void watchCardOutput(QWidget *card);
  // True while a transfer runs and the keep-awake preference is on.
  bool isKeepingAwake() const;

private slots:
  void rcloneGetVersion();
  void offerRcloneDownload();
  void rcloneConfig();
  void createRemote();
  void rcloneListRemotes();
  void listTasks();

  void addTransfer(const QString &message, const QString &source,
                   const QString &dest, const QStringList &args,
                   const QString &backupDirTemplate = QString(),
                   int backupRetainCount = 0,
                   bool verifyAfterTransfer = false,
                   bool vssSnapshot = false);
  void deleteItems(const RcDeleteBatch::Plan &plan);
  void addMount(const QString &remote, const QString &folder);
  void addStream(const QString &remote, const QString &stream);
  void addServe(const QString &remote, const ServeArgs::Plan &plan);
  void addStreamCard(StreamWidget *widget);

private:
  Ui::MainWindow ui;

  QSystemTrayIcon mSystemTray;
  QMenu *mWatchMenu = nullptr;
  JobWidget *mLastFinished = nullptr;
  RcloneRcEngine *mRcEngine = nullptr;
  SharedBandwidth *mSharedBandwidth = nullptr;

  bool mAlwaysShowInTray;
  bool mCloseToTray;
  bool mNotifyFinishedTransfers;
  // Set once Quit has stopped the jobs and written their history.
  bool mQuitting = false;
  bool mTaskOrderSavePending = false;

  QLabel *mStatusMessage;
  QLabel *mStatsLabel = nullptr;
  qint64 mSessionUploaded = 0;
  qint64 mSessionDownloaded = 0;
  QLineEdit *mBandwidthLimit = nullptr;
  QPlainTextEdit *mErrorLog = nullptr;
  QToolButton *mErrorLogToggle = nullptr;
  QLineEdit *mRemotesFilter = nullptr;
  QLabel *mRemotesEmptyState = nullptr;
  QLabel *mRemotesHiddenNotice = nullptr;
  int mHiddenCryptBackends = 0;
  int mHiddenByUser = 0;
  QLabel *mDriveClientIdNotice = nullptr;
  bool mListRemotesJson = false;
  QLineEdit *mTasksFilter = nullptr;
  QLabel *mTasksEmptyState = nullptr;

  IconCache mIcons;

  bool mFirstTime = true;
  bool mInitializeRuntime = true;
  bool mTabsRestored = false;
  int mJobCount = 0;
  int mRunningTransfers = 0;
  bool mLastJobFailed = false;
  bool mScheduleCheckInFlight = false;

  QQueue<StagedTransfer> mTransferQueue;
  QListWidget *mStagingList = nullptr;
  QLabel *mStagingEmptyState = nullptr;
  QToolButton *mStagingDisclosure = nullptr;
  QWidget *mStagingBar = nullptr;
  QPushButton *mRunStagedButton = nullptr;
  QPushButton *mClearStagedButton = nullptr;
  QPushButton *mRetryFailedButton = nullptr;
  QToolButton *mQueueFinishedButton = nullptr;
  QueueFinishedAction mQueueFinishedAction = QueueFinishedAction::Nothing;
  QString mQueueFinishedCommand;
  // Held from the first transfer start to the last transfer end. Mounts and
  // streams don't count.
  SleepInhibitor *mSleepInhibitor = nullptr;
  int mActiveTransfers = 0;
  void updateSleepInhibitor();
  void runQueueFinishedAction(QueueFinishedAction action,
                              const QString &command);
  QPushButton *mClearFinishedButton = nullptr;
  QHash<QUuid, QFileSystemWatcher *> mWatchers;
  QHash<QUuid, QTimer *> mWatchTimers;
  QSet<QUuid> mPausedWatchTasks;

  // What the tray's stop entries do: act at once, then say how it went in the
  // status bar and a tray message.
  void stopAllJobs();
  void unmountAll();
  void reportFromTray(const QString &title, const QString &message);

  Q_INVOKABLE bool canClose();
  void closeEvent(QCloseEvent *ev) override;
  bool eventFilter(QObject *obj, QEvent *event) override;
  bool getConfigPassword(QProcess *p);
  bool confirmConfigMutation(const QString &action);
  QDateTime rcloneConfigLastModified() const;
  void noteConfigReloadIfChanged(const QDateTime &before);
  RemoteWidget *createRemoteWidgetInstance(const QString &name,
                                           const QString &type,
                                           QWidget *parent);
  // The tooltip shows detail when given, else the message itself.
  void setStatusMessage(const QString &message,
                        const QString &detail = QString());
  void showCreateRemoteDialog(const QVector<RemoteProvider> &providers);
  // Sets up a new remote from a form built from config/providers, or hands
  // off to rclone's setup in a terminal when asked to.
  void createRemoteWithForm(const QString &remoteName,
                            const RemoteProvider &provider);
  void createCombineRemote(const QString &initialName,
                           const QString &preselected);
  void showRemotesEmptyState(const QString &title, const QString &detail);
  // Fills the remotes list, from rclone listremotes or from the remote
  // rclone's config/dump.
  void showRemotes(const QVector<RemoteListParser::Remote> &parsed);
  void layoutRemotes();
  bool shouldHideCryptBackends();
  void hideCryptBackends(const QJsonObject &dump);
  // Remotes hidden with "Hide from List", per config file (kapitainsky#178).
  QString hiddenRemotesKey() const;
  QStringList hiddenRemotes() const;
  void setHiddenRemotes(const QStringList &names);
  void applyHiddenRemotes();
  // Remote groups and which are folded, under the same per-config key.
  QHash<QString, QString> remoteGroups() const;
  QStringList collapsedRemoteGroups() const;
  void setRemoteGroupCollapsed(const QString &group, bool collapsed);
  // Orders the list into its groups under headings.
  void applyRemoteGroups();
  // Folds collapsed groups (unless the filter has text) and counts each
  // heading's remotes.
  void refreshRemoteGroupsVisibility();
  // As tiles, headings span the row. True when a size changed.
  bool sizeRemoteGroupHeadings();
  void updateDriveClientIdNotice(const QJsonObject &dump);
  // The engine, made on first use and pointed at the remote rclone when one
  // is set in Preferences.
  RcloneRcEngine *rcEngine();
  // Shares the status bar Limit across every running transfer.
  SharedBandwidth *sharedBandwidth();
  void applyRemoteDaemonSettings();
  // Puts the window in or out of remote rclone mode: the config buttons and
  // the browser tabs belong to whichever rclone was in use before.
  void updateRemoteDaemonMode(bool closeBrowserTabs);
  void hideRemotesEmptyState();
  void updateRemotesHiddenNotice();
  void showTasksEmptyState(const QString &title, const QString &detail);
  void hideTasksEmptyState();
  void updateStagingEmptyState();
  void runStagedTransfer(const StagedTransfer &transfer);
  QString terminalRcloneConfigCommand(const QStringList &args) const;
  bool startDetachedTerminalCommand(const QStringList &args,
                                    const QDateTime &configBefore,
                                    const QString &errorTitle);
  void startMount(const QString &remote, const QString &folder,
                  bool keepMounted, int restartAttempt);
  void launchMount(const QString &remote, const QString &folder,
                   bool keepMounted, int restartAttempt,
                   const QStringList &mountOptions, const QString &mountCommand,
                   const QStringList &mountBackendArgs,
                   const QString &backendNote = QString());

  void addEmptyJobsMessage();
  // With a remote rclone every job runs there as an rc job. There is no
  // rclone here to fall back to, so a job it refuses is reported instead.
  void startRemoteDaemonTransfer(const QString &message, const QString &source,
                                 const QString &dest, const QStringList &args,
                                 const QString &heartbeatUrl,
                                 const QString &postCommand,
                                 const QString &webhookUrl,
                                 const QString &taskName,
                                 const QString &backupDirTemplate,
                                 int backupRetainCount,
                                 bool verifyAfterTransfer, bool vssSnapshot);
  void addTransferViaProcess(const QString &message, const QString &source,
                             const QString &dest, const QStringList &args,
                             const QString &heartbeatUrl = QString(),
                             const QString &postCommand = QString(),
                             const QString &webhookUrl = QString(),
                             const QString &taskName = QString(),
                             const QString &backupDirTemplate = QString(),
                             int backupRetainCount = 0,
                             bool verifyAfterTransfer = false,
                             bool vssSnapshot = false,
                             // Called, when set, for a dry run DryRunCheck
                             // won't run as a process, in place of refusing.
                             const std::function<void()> &insteadOfRefusing = {});
  // addTransferViaProcess once DryRunCheck has passed a dry run.
  void launchTransferViaProcess(const QString &message, const QString &source,
                                const QString &dest, const QStringList &args,
                                const QString &heartbeatUrl,
                                const QString &postCommand,
                                const QString &webhookUrl,
                                const QString &taskName,
                                const QString &backupDirTemplate,
                                int backupRetainCount,
                                bool verifyAfterTransfer, bool vssSnapshot);
  // The part of addTransferViaProcess after the concurrency check. With a
  // snapshot, args already read through it and the job's card owns it.
  void startTransferProcess(const QString &message, const QString &source,
                            const QString &dest, const QStringList &args,
                            const QString &heartbeatUrl,
                            const QString &postCommand,
                            const QString &webhookUrl,
                            const QString &taskName,
                            const QString &backupDirTemplate,
                            int backupRetainCount, bool verifyAfterTransfer,
                            VssSession *snapshot);
  void snapshotFailed(const QString &message, const QString &source,
                      const QString &dest, const QString &error,
                      const QString &heartbeatUrl,
                      const QString &webhookUrl, const QString &taskName);
  void addRcJobWidget(RcJobWidget *widget,
                      const QString &heartbeatUrl = QString(),
                      const QString &webhookUrl = QString(),
                      const QString &taskName = QString(),
                      const QString &backupDirTemplate = QString(),
                      int backupRetainCount = 0);
  // Opens the list of files a bisync between path1 and path2 found changed
  // on both sides, whose choices run as transfers.
  void reviewBisyncConflicts(const QString &path1, const QString &path2,
                             const QList<BisyncConflicts::Conflict> &conflicts);
  void showJobHistory();
  Q_INVOKABLE void noteJobStarted();
  void noteJobFinished(bool success);
  void updateJobIndicators();
  void persistJobHistory(const JobHistoryEntry &entry);
  void updateGlobalStats();
  void pruneBackupRetention(const QString &backupDirTemplate,
                            int backupRetainCount);
  void drainTransferQueue();
  void checkStaleness();
  void sendHeartbeat(const QString &url, bool success);
  void sendWebhook(const QString &url, const QString &taskName, bool success,
                   const QString &error = QString());
  void checkRcloneUpdate(const QString &currentVersion);
  void useRclone(const QString &path);
  void mapRcloneConfig();
  // asked: from Help > Check for Updates, which ignores the preference and
  // the once-a-day limit and reports every outcome.
  void checkBrowserUpdate(bool asked = false);
  QNetworkAccessManager *mNetworkManager = nullptr;

  struct BackgroundError {
    QDateTime timestamp;
    QString jobName;
    QString message;
    bool reviewed = false;
  };
  QList<BackgroundError> mErrorQueue;
  QToolButton *mErrorBadge = nullptr;
  void appendBackgroundError(const QString &jobName, const QString &message);
  void showErrorQueue();

  void runItem(JobOptionsListWidgetItem *item, bool dryrun = false);
  void runJobOptions(JobOptions *jo, bool dryrun = false,
                     bool confirmSync = true);
  void refreshTaskWatchers();
  void rebuildWatchTrayMenu();
  void editSelectedTask();
  void saveStagedTransfers();
  void restoreStagedTransfers();
  QIcon mUploadIcon;
  QIcon mDownloadIcon;
};
