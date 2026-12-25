#pragma once

#include "pch.h"

#include "bisync_conflicts.h"

#include <functional>

// Lists the files a bisync run found changed on both sides, with each
// side's version's size, modification time and hash, and settles the ones
// picked by queueing the moves and deletes BisyncConflicts::Commands gives.
class BisyncConflictDialog : public QDialog {
public:
  using EnqueueTransferCallback = std::function<void(
      const QString &message, const QString &source, const QString &dest,
      const QStringList &args)>;

  BisyncConflictDialog(const QString &path1, const QString &path2,
                       const QList<BisyncConflicts::Conflict> &conflicts,
                       EnqueueTransferCallback enqueueTransfer,
                       QWidget *parent = nullptr);

private:
  struct Version {
    int row = 0;
    int column = 0;
    QString path;
  };

  QString mPath1;
  QString mPath2;
  QList<BisyncConflicts::Conflict> mConflicts;
  QVector<bool> mSettled;
  EnqueueTransferCallback mEnqueueTransfer;
  QTableWidget *mTable = nullptr;
  QLabel *mSummary = nullptr;
  QPushButton *mKeepPath1 = nullptr;
  QPushButton *mKeepPath2 = nullptr;
  QPushButton *mKeepBoth = nullptr;
  // Versions still to read, two rclone processes at a time.
  QList<Version> mToRead;
  int mReading = 0;
  int mQueued = 0;

  void readNextVersions();
  void showVersion(const Version &version, int exitCode,
                   const QByteArray &output);
  void keep(BisyncConflicts::Keep keep);
  void updateButtons();
  QList<int> selectedRows() const;
};
