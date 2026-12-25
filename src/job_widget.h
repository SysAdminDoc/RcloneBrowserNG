#pragma once

#include "pch.h"
#include "job_history.h"
#include "ui_job_widget.h"

class SparklineWidget : public QWidget {
  Q_OBJECT
public:
  explicit SparklineWidget(QWidget *parent = nullptr);
  void addSample(double value);

protected:
  void paintEvent(QPaintEvent *event) override;

private:
  QVector<double> mSamples;
  static constexpr int kMaxSamples = 60;
};

class JobWidget : public QWidget {
  Q_OBJECT

public:
  JobWidget(QProcess *process, const QString &info, const QStringList &args,
            const QString &source, const QString &dest,
            QWidget *parent = nullptr);
  ~JobWidget() override;

  void showDetails();
  // Appends every line rclone prints to path, which rclone would have
  // written itself with --log-file. Call before the process starts.
  void setLogFile(const QString &path);
  bool wasSuccessful() const { return mSuccess; }
  bool isRunning() const { return mRunning; }
  bool wasCancelled() const { return mUserCancelled; }
  // What the card's own Retry and Close buttons do, for the Jobs tab's
  // "Retry failed" and "Clear finished".
  void requestRetry() { emit retryRequested(); }
  void dismiss() { emit closed(); }
  // Stricter than wasSuccessful(): a run stopped at --max-transfer or
  // --max-duration is a success but is NOT a complete copy, so nothing
  // destructive and nothing that assumes completeness may use the
  // looser flag.
  bool completedFully() const { return mCompletedFully; }
  JobHistoryEntry historyEntry() const;
  int serverSideCopies() const { return mServerSideCopies; }

public slots:
  void cancel();
  void togglePause();

  QStringList retryArgs() const { return mTransferArgs; }
  QString retrySource() const { return mSource; }
  QString retryDest() const { return mDest; }
  QString retryInfo() const { return mInfo; }

signals:
  void finished(const QString &info);
  void retryRequested();
  void resyncRequested();
  void closed();

private:
  Ui::JobWidget ui;

  bool mRunning = true;
  bool mStopping = false;
  bool mUserCancelled = false;
  bool mPaused = false;
  bool mSuccess = false;
  bool mCompletedFully = false;
  // rclone logged that --max-delete stopped it.
  bool mDeleteCapHit = false;
  QString mStatusLabel;
  QProcess *mProcess;
  QDateTime mStartedAt;
  QDateTime mFinishedAt;

  QStringList mArgs;
  QStringList mTransferArgs;
  QString mInfo;
  QString mSource;
  QString mDest;
  qint64 mBytes = 0;
  int mFiles = 0;
  int mErrors = 0;
  int mServerSideCopies = 0;
  int mExitCode = 0;
  QStringList mTransferDetail;
  QHash<QString, QLabel *> mActive;
  // Rows whose file finished, kept for the next file until the job ends.
  QList<QLabel *> mIdleRows;
  QLabel *mOverflowLabel = nullptr;
  SparklineWidget *mSparkline = nullptr;
  QFile *mLogFile = nullptr;

  void setProgressOverflow(int hiddenCount);
  void clearFileProgress();
};
