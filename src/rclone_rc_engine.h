#pragma once

#include "pch.h"
#include "rc_delete_batch.h"
#include "rc_sync_request.h"
#include <functional>

class RcloneRcEngine : public QObject {
  Q_OBJECT

public:
  using RcCallback =
      std::function<void(const QJsonObject &result, const QString &error)>;

  explicit RcloneRcEngine(QObject *parent = nullptr);
  ~RcloneRcEngine() override;

  using StartCallback = std::function<void(bool ok, const QString &error)>;

  // Brings the rcd daemon up, or confirms the running one still answers, then
  // calls back. Never blocks: this runs on the click that starts a transfer,
  // and the old synchronous version could hold the window for fifteen seconds
  // with no progress and nothing to cancel.
  void ensureStartedAsync(QObject *context, StartCallback callback);

  // Drives an rcd that is already running somewhere else instead of starting
  // one. An empty url goes back to starting a local daemon. A local daemon
  // this engine started is stopped, because its jobs couldn't be reached
  // through the new address anyway. certificateSha256 is a TLS certificate
  // fingerprint the user trusted (RcCertificate), and an https daemon with any
  // other certificate is refused.
  void useRemoteDaemon(const QString &url, const QString &user,
                       const QString &password,
                       const QString &certificateSha256 = QString());
  bool isRemote() const { return !mRemoteUrl.isEmpty(); }

  // Has every sync/* call but a bisync name the files it changes in its
  // job's output ("combined"). core/transferred stops at the last 100.
  void setReportChanges(bool on) { mReportChanges = on; }
  // Hands out the file a sync, copy or move that goes to core/command on
  // this PC writes its combined report to (--combined), so its card lists
  // the changes as a sync/* job's does. Unset, or on a remote daemon, whose
  // file would sit on another machine, the child writes none.
  void setCommandReportPaths(std::function<QString()> next) {
    mCommandReportPaths = std::move(next);
  }
  // Sends a remote daemon's transfers and batch deletes to core/command, a
  // dry run excepted (RemoteDaemon::Settings::separateProcesses).
  void setSeparateProcesses(bool on) { mSeparateProcesses = on; }

  struct StartedJob {
    int jobId = -1;
    // The stats group to poll. The two routes name their groups differently:
    // a sync/* call is given an explicit one, while core/command inherits
    // rclone's automatic "job/<id>".
    QString group;
    // What was actually posted, for the job card's details pane. Built here
    // rather than by the caller so it cannot describe the route that was not
    // taken.
    QStringList displayCommand;
    QString error;
    // For a job/batch delete, one label per input in input order, so the
    // job card can name the items rclone couldn't delete.
    QStringList batchLabels;
    // A sync/* call doesn't retry the way the CLI does, so the job card
    // reposts endpoint and payload until attempts runs out, waiting
    // retrySleepMs between runs. Empty on core/command, where the CLI does
    // its own retrying.
    QString endpoint;
    QJsonObject payload;
    int attempts = 1;
    qint64 retrySleepMs = 0;
    // Why a transfer couldn't take sync/*. Empty when it did.
    QString routeNote;
    // Where a core/command child writes this run's combined report
    // (setCommandReportPaths). Empty when it writes none.
    QString reportPath;
    // The daemon's own settings (options/get's "main") when it connected,
    // which a sync/* call takes for anything its _config leaves out, the
    // caps included. Empty when the daemon didn't answer options/get. The
    // job card asks again before each retry (daemonSettings).
    QJsonObject daemonMain;
    // The engine kept the job from starting on purpose (a dry run the CLI
    // would run for real, or a daemon with core/command turned off), so the
    // caller must not run it another way.
    bool refused = false;
    // Nothing was started: the run can't take sync/* and the caller asked
    // for such a run back (Fallback::OwnProcess). routeNote says why.
    bool ownProcess = false;
    // A core/command task's own --log-file, which takes the child rclone's
    // whole log, so the job's result comes back empty. logFileOffset is
    // the file's size before the run on a daemon this app started, where
    // the job card reads this run's part of it, and -1 on a remote one,
    // whose files this app can't read.
    QString logFile;
    qint64 logFileOffset = -1;
  };

  using JobCallback = std::function<void(const StartedJob &job)>;
  using ResubmitCallback =
      std::function<void(int jobId, const QString &error)>;

  // Where a transfer that can't take sync/* goes.
  enum class Fallback {
    // core/command: a separate rclone the daemon starts, whose results
    // show only once it's done.
    DaemonCommand,
    // Back to the caller unstarted, to run as a process of this app that
    // it can watch as it goes. A remote daemon's runs can't come back to
    // this PC, so they take core/command either way.
    OwnProcess,
    // Back to the caller unstarted, whichever daemon it is.
    Caller,
  };

  void runCommand(const QStringList &args, QObject *context,
                  JobCallback callback,
                  Fallback fallback = Fallback::DaemonCommand);
  // Deletes every item in the plan through one job/batch call. A job id of
  // -1 means the batch couldn't be used (an older rclone, or an option it
  // can't carry), and error says why, so the caller can fall back to one
  // job per item.
  void runDeleteBatch(const RcDeleteBatch::Plan &plan, QObject *context,
                      JobCallback callback);
  // Posts a StartedJob's endpoint and a payload for the next attempt, which
  // the job card builds (RcJobResult::PlanNextAttempt).
  void resubmit(const QString &endpoint, const QJsonObject &payload,
                QObject *context, const ResubmitCallback &callback);
  // The job card's next try of a sync/* job, args being the task's command.
  // The config is read again first, since rclone.conf can have changed
  // since the last try. A section that now sets a global. option sends the
  // tries left to core/command, whose child makes them itself, and the
  // StartedJob then has a routeNote and no endpoint. Otherwise endpoint and
  // payload are posted again (resubmit). A dry run takes sync/* either way.
  void retry(const QString &endpoint, const QJsonObject &payload,
             const QStringList &args, int triesLeft, QObject *context,
             const JobCallback &callback);
  // A job that finished with an error comes back as a status with an empty
  // call error; the job's failure is in status["success"] and ["error"].
  void jobStatus(int jobId, QObject *context, const RcCallback &callback);
  void coreStats(const QString &group, QObject *context,
                 const RcCallback &callback);
  // core/transferred for one group: about the last 100 files it finished,
  // deletes included, each with its size.
  void transferred(const QString &group, QObject *context,
                   const RcCallback &callback);
  // options/get, whose "main" holds the daemon's caps as they are now.
  // Another client can change them while a run is going (options/set).
  void daemonSettings(QObject *context, const RcCallback &callback);

  // Reads the daemon's bandwidth limit, or sets it when rate is not empty.
  // This is daemon-wide rather than per job: every transfer running on this
  // daemon shares one limit, and rclone normalises what it is given, so "1M"
  // comes back as "1Mi". Callers should show what came back rather than what
  // they sent.
  void bandwidthLimit(const QString &rate, QObject *context,
                      const RcCallback &callback);
  // The status bar Limit's share for this daemon's jobs (SharedBandwidth):
  // one rate, or empty or "off" for none. A local daemon starts with it and
  // is moved to a new one while it runs. A remote daemon's own limit is left
  // alone.
  void setSharedLimit(const QString &rate);
  QString sharedLimit() const { return mSharedLimit; }
  void stopJob(int jobId, QObject *context,
               const std::function<void(bool ok, const QString &error)> &callback);
  // Where a remote's setup stands after config/create or one answer: done,
  // a question for the person (rclone's Option, with the State to send
  // back) or a failure. rclone saves the section before it asks anything,
  // so the remote exists, half made, from the create until the setup
  // finishes. A failure has already removed it.
  struct RemoteSetupStep {
    QString error;
    // Empty once rclone has finished.
    QString state;
    // The question, an fs.Option. Empty for a step that only carries a note.
    QJsonObject option;
    // rclone's message for this step (ConfigOut.Error), shown with it.
    QString note;
    // Sent back as the answer when the step has no question.
    QString result;
    bool finished() const { return error.isEmpty() && state.isEmpty(); }
  };
  using RemoteSetupCallback = std::function<void(const RemoteSetupStep &)>;

  // Makes a new remote with config/create. A name config/listremotes
  // already has is refused, because a create over an existing remote
  // replaces it and one that fails leaves only its type behind (measured on
  // rclone 1.76.1). The parameters travel in the request body, so a
  // password never reaches a command line or a log, and rclone obscures it
  // in the config file. Only rclone's error is ever kept from a failed
  // call: its answer repeats the request, passwords included.
  void createRemote(const QString &name, const QString &type,
                    const QJsonObject &parameters, QObject *context,
                    const RemoteSetupCallback &callback);
  // Answers the question a step asked with config/update's continue. The
  // answer to a password question is obscured with core/obscure first, as
  // rclone's own setup does. Answering yes to rclone's browser sign-in
  // question makes rclone open the browser and hold this call until the
  // sign-in is done, so it waits up to 15 minutes.
  void answerRemoteQuestion(const QString &name, const QString &state,
                            const QString &answer, bool isPassword,
                            QObject *context,
                            const RemoteSetupCallback &callback);
  // Stops a setup partway: ends a browser sign-in rclone is waiting on and
  // deletes the half-made remote. It carries on after its caller is gone,
  // and a create or answer still on its way is undone when it lands.
  void cancelRemoteSetup(const QString &name, QObject *context = nullptr,
                         const std::function<void()> &done = {});

  QStringList rcCommandForDisplay(const QStringList &args) const;

private:
  // Remote setups by name: still checking the name before the create,
  // owning a section on the daemon (from the create until rclone finishes
  // or the section is deleted), with a call on its way, and cancelled while
  // one was.
  QSet<QString> mSetupStarting;
  QSet<QString> mSetupOwned;
  QSet<QString> mSetupInFlight;
  QSet<QString> mSetupCancelled;
  void postRemoteSetup(const QString &name, const QString &path,
                       const QJsonObject &payload, int timeoutMs,
                       const RemoteSetupCallback &deliver);
  void discardRemote(const QString &name, const std::function<void()> &done);

  QProcess *mProcess = nullptr;
  QNetworkAccessManager mNetwork;
  QString mUrl;
  QString mUser;
  QString mPass;
  QString mRemoteUrl;
  QString mRemoteUser;
  QString mRemotePass;
  QString mRemoteTrusted;
  // The config file the remote daemon reads, from config/paths.
  QString mRemoteConfigPath;
  // Callers that arrive while the daemon is still coming up wait here rather
  // than each starting one of their own.
  QVector<StartCallback> mPendingStarts;
  bool mStarting = false;

  // Read from the daemon's own rc/list and options/info once it is up. Empty
  // means every transfer takes the core/command route, which is what the app
  // always did and is always correct.
  QSet<QString> mEndpoints;
  RcSyncRequest::OptionIndex mOptionIndex;
  QJsonObject mDaemonMain;
  // options/get said rc.EnableCommand is false: rclone 1.77 or later without
  // --rc-enable-command, which refuses every core/command.
  bool mCommandDisabled = false;
  bool mReportChanges = false;
  std::function<QString()> mCommandReportPaths;
  bool mSeparateProcesses = false;
  // The shared limit wanted, and the one the local daemon last took (on
  // its command line or over core/bwlimit). Stale after a refused post.
  QString mSharedLimit;
  QString mAppliedSharedLimit;
  bool mSharedLimitStale = false;
  void applySharedLimit();
  // rclone keeps a stats group for as long as the daemon runs, and a daemon
  // can outlive this engine or serve two copies of the app. A tag of this
  // engine's own keeps its group names from meeting another's.
  QString mGroupTag;
  int mGroupCounter = 0;
  // Bumped whenever the tables are cleared for a different daemon, so the
  // answers of one that's gone can't fill them.
  int mCapabilityGeneration = 0;

  QString nextGroup();
  void startCommand(const QStringList &args, const QString &routeNote,
                    QObject *context, const JobCallback &callback);
  // startCommand for a transfer that can't take sync/*, first checking a dry
  // run for a global.dry_run the CLI would apply over --dry-run.
  void startCommandRoute(const QStringList &args, const QString &routeNote,
                         QObject *context, const JobCallback &callback,
                         Fallback fallback);
  // Hands back a run that must not start, with why.
  void refuse(const QStringList &args, const QString &routeNote,
              const QString &refusal, const JobCallback &callback);
  void startTransfer(const QStringList &args, QObject *context,
                     JobCallback callback, Fallback fallback);
  void startSync(const QStringList &args,
                 const RcSyncRequest::Request &request, QObject *context,
                 const JobCallback &callback);
  // sync/* takes a directory Fs. The CLI splits a single file into a
  // directory plus a leaf and copies just that file, while sync/copy fails
  // the job with "is a file not a directory", so a file source has to stay
  // on the core/command route. Unknown comes with rclone's error, when the
  // daemon couldn't say which it is.
  enum class SourceKind { Folder, File, Unknown };
  using SourceKindCallback =
      std::function<void(SourceKind kind, const QString &error)>;
  void resolveSourceKind(const QString &source, QObject *context,
                         const SourceKindCallback &callback);
  // The start itself, for the local or remote daemon that's current.
  void beginStart();
  // True when a start answer is to be dropped: the start already ended, or
  // the daemon changed since generation, in which case the start begins
  // again against the current one.
  bool restartIfStale(int generation);
  // Reads rc/list and the options tables, then ends the start.
  void loadCapabilities();
  void connectRemote();
  void finishRemoteConnect();
  // The --config pair a core/command run needs to see the daemon's remotes.
  QStringList commandConfig() const;
  void spawnDaemon();
  void pollUntilReady(const QElapsedTimer &deadline, int generation);
  void finishStart(bool ok, const QString &error);

  // Only for destructor teardown, where there is no event loop left to
  // return to. Never call this from a path a user click can reach.
  QJsonObject postSync(const QString &path, const QJsonObject &payload,
                       QString *error);
  // timeoutMs of 0 is the usual wait for an rc call.
  void postAsync(const QString &path, const QJsonObject &payload,
                 QObject *context, const RcCallback &callback,
                 int timeoutMs = 0);
  // The rclone rc command line equivalent to posting payload to endpoint,
  // with the password left out.
  QStringList rcCallForDisplay(const QString &endpoint,
                               const QJsonObject &payload) const;
  QNetworkRequest request(const QString &path) const;
};
