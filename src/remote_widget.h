#pragma once

#include "pch.h"
#include "ui_remote_widget.h"

class IconCache;
class ItemModel;
#include "rc_delete_batch.h"
#include "rclone_capabilities.h"
#include "serve_args.h"

#include <functional>

// Reads a remote file's version (size, time and hash from rclone lsjson)
// behind a window-modal progress dialog with Cancel and a timeout. It returns
// at once and hands the result to done, which never runs after context is
// gone. An empty fingerprint means the check failed, and error says why.
void CheckRemoteFingerprint(
    QWidget *dialogParent, QObject *context, const QString &operation,
    const QStringList &arguments, int timeoutMs,
    std::function<void(const QString &fingerprint, const QString &error)>
        done);

class RemoteWidget : public QWidget {
  Q_OBJECT

public:
  RemoteWidget(IconCache *icons, const QString &remote, bool isLocal,
               bool isGoogle, bool isGooglePhotos, QWidget *parent = nullptr);
  ~RemoteWidget() override;

  QStringList getDriveSharedArgs() const;
  void refreshCurrentDir();
  void focusPathBar();
  void applyBackendFeatures(const BackendFeatures &features);

  // Opens a folder by path, listing each folder on the way that isn't
  // loaded yet, and selects it. A path the tree can't reach stays in the
  // path field with the reason. Used by the path field and by bookmarks.
  void openPath(const QString &path);
  QString remoteName() const { return mRemote; }
  // "remote:path" of the selected folder, or of the folder holding the
  // selected file. Files dropped on the tab go there.
  QString currentFolderTarget() const;
  // On SFTP and FTP a path starting with "/" is from the server's root and
  // anything else is from the login folder, which the tree shows as "~".
  void setLeadingSlashIsAbsolute(bool absolute);
  // Rows of this tab dropped on one of its folders move there.
  void moveWithin(const QStringList &paths, const QModelIndex &target);
  // Moves the rows of the last drag back where they were.
  void undoLastMove();

signals:
  void addTransfer(const QString &message, const QString &source,
                   const QString &remote, const QStringList &args,
                   const QString &backupDirTemplate = QString(),
                   int backupRetainCount = 0,
                   bool verifyAfterTransfer = false,
                   bool vssSnapshot = false);
  // Several items selected and deleted together.
  void deleteItems(const RcDeleteBatch::Plan &plan);
  void enqueueTransfer(const QString &message, const QString &source,
                       const QString &dest, const QStringList &args,
                       const QString &backupDirTemplate = QString(),
                       int backupRetainCount = 0,
                       const QString &heartbeatUrl = QString(),
                       const QString &preCommand = QString(),
                       const QString &postCommand = QString(),
                       const QString &webhookUrl = QString(),
                       const QString &taskName = QString(),
                       bool verifyAfterTransfer = false,
                       bool hooksTrusted = false,
                       bool vssSnapshot = false);
  void addMount(const QString &remote, const QString &folder);
  void addStream(const QString &remote, const QString &stream);
  void addServe(const QString &remote, const ServeArgs::Plan &plan);
  void requestReconnect(const QString &remote);

private:
  Ui::RemoteWidget ui;
  ItemModel *mModel = nullptr;
  QWidget *mBreadcrumbBar = nullptr;
  QLineEdit *mFileFilter = nullptr;
  QHBoxLayout *mBreadcrumbLayout = nullptr;
  bool mIsLocal = false;
  QString mRemote;
  bool mLeadingSlashIsAbsolute = false;
  // A typed path being opened one folder at a time.
  bool mWalking = false;
  QPersistentModelIndex mWalkAt;
  QStringList mWalkRest;
  QString mWalkText;
  BackendFeatures mFeatures;
  QPushButton *mTrashButton = nullptr;

  QList<QPersistentModelIndex> mNavHistory;
  int mNavPos = -1;
  bool mNavInProgress = false;
  QToolButton *mBackButton = nullptr;
  QToolButton *mForwardButton = nullptr;

  // One row of a drag inside the tab, kept so Undo can put it back.
  struct MoveStep {
    QString from;
    QString to;
    QString fromFolder;
    QString toFolder;
    QString name;
    bool folder = false;
  };
  QVector<MoveStep> mLastMove;
  QWidget *mMoveNotice = nullptr;
  QLabel *mMoveNoticeText = nullptr;
  QTimer *mMoveNoticeTimer = nullptr;
  // Moves each step in turn and stops at the first one that fails or is
  // cancelled. `finished` gets how many went through.
  void runMoves(const QVector<MoveStep> &steps, int at,
                const std::function<void(int)> &finished);
  void refreshFolders(const QStringList &folders);
  void showMoveNotice(const QString &text, bool canUndo);

  bool eventFilter(QObject *obj, QEvent *event) override;
  void showBreadcrumbForIndex(const QModelIndex &index);
  void showPathMessage(const QString &message);
  void showPathEditor(const QString &text = QString());
  void hidePathEditor();
  void selectIndex(const QModelIndex &index);
  void navigateTo(const QModelIndex &index);
  void goBack();
  void goForward();
  void pushNavHistory(const QModelIndex &index);
  void updateNavButtons();
  void continueWalk();
  void stopWalk(const QString &problem);
  QString displayPath(const QString &path) const;
  void showFileProperties(const QString &path, const QString &target);
};
