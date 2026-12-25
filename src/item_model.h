#pragma once

#include "pch.h"

struct Item {
  Item() {}

  ~Item() {
    for (auto child : childs) {
      if (child->isLoading() || child->state == LoadingIcon) {
        // still referenced by a pending rclone process or the icon-cache
        // worker; mark for deferred deletion to avoid use-after-free
        child->isDeleted = true;
      } else {
        delete child;
      }
    }
  }

  bool isLoading() const { return state == Loading1 || state == Loading2; }

  int num() const {
    Q_ASSERT(parent);
    return static_cast<int>(parent->childs.indexOf(const_cast<Item *>(this)));
  }

  Item *parent = nullptr;

  enum State { Unknown, Loading1, Loading2, Ready, Special, LoadingIcon };

  State state = Unknown;
  bool isFolder = false;
  bool isDeleted = false;
  QString name;
  QDir path;
  QString modified;
  quint64 size = 0;
  // False for a file rclone gives no size for (a Google Doc). Shown blank and
  // sorted below an empty file.
  bool sizeKnown = true;
  // The ID rclone listed for it, empty when the backend has none.
  QString id;

  QVector<Item *> childs;
};

class IconCache;
class ItemSorter;

// "500 MLSD command not understood" and the like, from an FTP server that
// can't list a folder with MLSD.
bool IsMlsdRefusal(const QString &error);
// Turns the bar in a loading row's name, "... loading [-]", one step.
void AdvanceSpinner(QString &text);

class ItemModel : public QAbstractItemModel {
  Q_OBJECT
public:
  ItemModel(IconCache *icons, const QString &remote, bool googlePhotos,
            QObject *parent);
  ~ItemModel() override;

  const QDir &path(const QModelIndex &index) const;
  bool isLoading(const QModelIndex &index) const;
  void refresh(const QModelIndex &index);
  void rename(const QModelIndex &index, const QString &name);
  // Changes what a row shows and leaves its path alone.
  void setLabel(const QModelIndex &index, const QString &label);
  void setDriveShared(bool shared);
  // Lists Shared with Me by the date each item was shared, and titles the
  // date column "Shared". Only the listing uses it, never a transfer.
  void setSharedDate(bool sharedDate);
  // The Drive flags a listing of this tab passes on the command line.
  QStringList driveListingFlags() const;
  // Paths in this remote dragged from this tab, empty for anything else.
  QStringList ownDraggedPaths(const QMimeData *data) const;
  // The names in a folder once it has been listed. False before that.
  bool childNamesIfListed(const QModelIndex &folder, QStringList *names) const;
  // The row already in the tree for a path, invalid when none is.
  QModelIndex indexOfLoadedPath(const QString &path) const;
  bool isTopLevel(const QModelIndex &index) const;
  bool isFolder(const QModelIndex &index) const;
  bool hasDuplicateSiblingName(const QModelIndex &index) const;
  // The ID rclone listed for the row, empty when the backend gave none.
  QString objectId(const QModelIndex &index) const;

  QModelIndex addRoot(const QString &name, const QString &path);

  QModelIndex index(int row, int column,
                    const QModelIndex &parent) const override;
  QModelIndex parent(const QModelIndex &index) const override;
  bool hasChildren(const QModelIndex &parent) const override;
  int rowCount(const QModelIndex &parent) const override;
  int columnCount(const QModelIndex &parent) const override;
  void sort(int column, Qt::SortOrder order) override;
  QVariant data(const QModelIndex &index, int role) const override;
  QVariant headerData(int section, Qt::Orientation orientation,
                      int role) const override;

  bool removeRows(int row, int count, const QModelIndex &parent) override;

  Qt::ItemFlags flags(const QModelIndex &index) const override;
  QMimeData *mimeData(const QModelIndexList &indexes) const override;
  QStringList mimeTypes() const override;
  Qt::DropActions supportedDragActions() const override;

  bool canDropMimeData(const QMimeData *data, Qt::DropAction action, int row,
                       int column, const QModelIndex &parent) const override;
  bool dropMimeData(const QMimeData *data, Qt::DropAction action, int row,
                    int column, const QModelIndex &parent) override;

signals:
  void getIcon(Item *item, const QPersistentModelIndex &index);
  void drop(const QDir &path, const QModelIndex &parent);
  // Files and folders dropped together from one local folder.
  void dropMany(const QStringList &paths, const QModelIndex &parent);
  // Rows of this tab dropped on one of its folders: their paths in the
  // remote and the folder they were dropped on.
  void moveRequested(const QStringList &paths, const QModelIndex &target);
  void loadFailed(const QString &path, const QString &error);
  // A folder's listing finished and its rows are in. `error` is empty when
  // the listing worked.
  void loaded(const QModelIndex &parent, const QString &error);

private:
  Item *mRoot;

  QString mRemote;

  QHash<QString, QIcon> mLoadedIcons;

  bool mFolderIcons;
  bool mFileIcons;

  QIcon mDriveIcon;
  QIcon mFolderIcon;
  QIcon mFileIcon;

  int mSortColumn = 0;
  Qt::SortOrder mSortOrder = Qt::AscendingOrder;
  bool mDriveShared = false;
  bool mSharedDate = false;
  bool mGooglePhotos = false;

  QFont mFixedFont;

public:
  Item *get(const QModelIndex &index) const;
private:
  void load(const QPersistentModelIndex &parentIndex, Item *parent);
  void loadFromDaemon(const QPersistentModelIndex &parentIndex, Item *parent,
                      Item *loading, QTimer *timer);
  // Merges a finished listing into parent and takes ownership of items.
  void finishLoad(const QPersistentModelIndex &parentIndex, Item *parent,
                  Item *loading, QTimer *timer, QVector<Item *> items,
                  const QStringList &loadErrors);
  // Lists the top row again from "/" when an FTP server refused MLSD for its
  // login folder. True when it did.
  bool retryRootAtSlash(const QPersistentModelIndex &parentIndex, Item *parent,
                        Item *loading, QTimer *timer, const QString &error);

  void sortRecursive(Item *item, const ItemSorter &sorter);
  void sort(const QModelIndex &parent, Item *item);
};
