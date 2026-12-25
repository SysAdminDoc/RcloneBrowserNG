#pragma once
#include <QListWidget>
#include <qexception.h>
#include <quuid.h>

class JobOptions {
public:
  explicit JobOptions(bool isDownload);
  JobOptions();

  ~JobOptions();

  enum Operation { UnknownOp, Copy, Move, Sync, Bisync };
  enum JobType { UnknownJobType, Upload, Download };

  /*
   * The following enums have their int values synchronized with the
   * list indexes on the gui.  Changes needed to be synchronized.
   */
  enum SyncTiming { During, After, Before, UnknownTiming };
  enum CompareOption {
    SizeAndModTime,
    Checksum,
    IgnoreSize,
    SizeOnly,
    ChecksumIgnoreSize
  };

  QString description;

  JobType jobType;
  Operation operation;
  bool dryRun; // not persisted
  bool sync;
  SyncTiming syncTiming;
  bool skipNewer;
  bool skipExisting;
  bool compare;
  CompareOption compareOption;
  bool verbose;
  bool sameFilesystem;
  bool dontUpdateModified;
  QString transfers;
  QString checkers;
  QString bandwidth;
  QString minSize;
  QString minAge;
  QString maxAge;
  int maxDepth;
  QString connectTimeout;
  QString idleTimeout;
  QString retries;
  QString lowLevelRetries;
  bool deleteExcluded;
  // --server-side-across-configs: let the provider move the bytes between
  // two of its own remotes instead of pulling them through this machine.
  bool serverSideAcrossConfigs;
  QString excluded;
  QString extra;
  QString source;
  QString dest;
  // A saved Copy or Sync task can fan out: these destinations come after
  // dest, in order, and each gets its own job with the same source and
  // options. Move and Bisync ignore them (a Move empties the source, and a
  // Bisync writes back to it).
  QStringList moreDests;
  bool isFolder;
  QUuid uniqueId;
  bool DriveSharedWithMe = false;
  QString heartbeatUrl;
  QString nameTransform;
  QString preCommand;
  QString postCommand;
  QString webhookUrl;
  bool hooksTrusted = false;
  bool watchFolder;
  QString backupDir;
  int backupRetainCount = 0;
  QString conflictResolve;
  bool verifyAfterTransfer = false;
  // Windows: read a local source through a Volume Shadow Copy, so files
  // another program holds open still copy.
  bool vssSnapshot = false;
  // Sync only: --max-delete. rclone deletes this many files, then stops
  // the run with exit 7, so a source that comes back empty can't wipe the
  // destination. -1 is off. Bisync reads --max-delete as a percentage, so
  // it never gets this.
  int maxDelete = -1;
  // How long a big run takes and how it stops (the Transfer tab). Empty
  // or false leaves rclone's own default.
  bool checkFirst = false;   // --check-first
  bool trackRenames = false; // --track-renames, Sync only
  QString orderBy;           // --order-by, like "size,descending"
  QString maxDuration;       // --max-duration, rclone's duration form
  QString maxTransfer;       // --max-transfer, a size
  // --cutoff-mode for a stop by either cap above: soft or cautious. Empty
  // is rclone's hard.
  QString cutoffMode;
  QString partialSuffix; // --partial-suffix, unused with --inplace
  bool inplace = false;  // --inplace
  // --metadata: carry permissions, owner and extra timestamps across on
  // backends that read and write them. The dialog offers it only when both
  // ends say they can.
  bool preserveMetadata = false;

  // Copy and Sync only read the source. Move deletes from it and Bisync
  // writes to it, and a snapshot can't be changed.
  bool snapshotApplies() const {
    return vssSnapshot && (operation == Copy || operation == Sync);
  }

  void setJobType(bool isDownload) {
    jobType = (isDownload) ? Download : Upload;
  }

  QString myName() const {
    return "JobOptions"; // this->staticQtMetaObject.myName();
  }
  QStringList getOptions() const;
  // Every destination a run of this task goes to, in order: dest, then the
  // other destinations for Copy and Sync, blanks and repeats dropped.
  QStringList destinations() const;
  // This task aimed at one destination, for building that job's arguments.
  JobOptions forDestination(const QString &destination) const;
  // In the app the status bar Limit is one limit shared by every running
  // transfer (SharedBandwidth), so getOptions() leaves it out while this is
  // on. A scheduled run started by the system is one rclone, and keeps it.
  static void SetGlobalLimitShared(bool shared);
  static bool IsGlobalLimitShared();
  // getOptions() with the status bar Limit in it whatever the switch says,
  // for a command that runs outside the app (Copy Command, script export).
  QStringList getCommandLineOptions() const;
  // getOptions() for a preview: a dry run with no --max-delete. rclone counts
  // a dry run's deletes against the cap, so a capped preview stops partway
  // and lists only some of what the sync would do.
  QStringList getPreviewOptions() const;
  // The same for arguments already built, such as a history row's: adds
  // --dry-run after the command, keeps it on (KeepDryRunOn), and drops every
  // --max-delete and --max-delete-size unless the command is bisync (whose
  // dry run stops at a cap exactly where the real run would).
  static QStringList DryRunArguments(QStringList args);
  // Makes sure nothing in the arguments turns a dry run back off: every
  // --dry-run=<false> and -n=<false> (also inside a cluster such as
  // -vn=false) becomes the plain flag, and every global.dry_run option in a
  // connection string is renamed so rclone ignores it. getOptions() runs it
  // for a dry run too.
  static QStringList KeepDryRunOn(QStringList args);

  // The delete caps built arguments carry, read the way rclone reads them:
  // the last --max-delete and --max-delete-size win, and -1 means none.
  struct DeleteCaps {
    qint64 count = -1;
    qint64 bytes = -1;
  };
  static DeleteCaps DeleteCapsIn(const QStringList &args);

  // A size as rclone's SizeSuffix reads it, in bytes (a bare number is
  // KiB); -1 for "off" or text rclone refuses.
  static qint64 SizeSuffixBytes(const QString &text);

  bool operator==(const JobOptions &other) const {
    return uniqueId == other.uniqueId;
  }

  // A copy to save as a new task: every option the same, a new id, a name
  // none of `takenNames` has ("<name> (copy)", then "(copy 2)" and so on),
  // and no folder watch. System schedules go by task name, so it has none.
  JobOptions Duplicate(const QStringList &takenNames) const;

  /*
   * This allows the de-serialization method to accomodate changes
   * to the class structure, especially (most easily) added members.
   *
   * Increment the value each time a change is made, emit the new field(s)
   * in the operator<< function, and in operator>> add conditional logic
   * based on the version for reading in the new field(s)
   */
  static const qint32 classVersion;

private:
  QStringList buildOptions(bool withGlobalLimit) const;
};

class JobOptionsListWidgetItem : public QListWidgetItem {
public:
  JobOptionsListWidgetItem(JobOptions *jo, const QIcon &icon,
                           const QString &text)
      : QListWidgetItem(icon, text), mJobData(jo) {}

  void SetData(JobOptions *jo) { mJobData = jo; }
  JobOptions *GetData() { return mJobData; }

private:
  JobOptions *mJobData;
};

class SerializationException : public QException {
public:
  QString Message;
  explicit SerializationException(QString msg);
};
