#include "item_model.h"
#include "icon_cache.h"
#include "lsjson_parser.h"
#include "remote_daemon.h"
#include "remote_path.h"
#include "selection_arguments.h"
#include "utils.h"
#include <algorithm>

void AdvanceSpinner(QString &text) {
  if (text.length() < 2) {
    return;
  }
  static const QString spinner = QStringLiteral("-\\|/");
  const qsizetype position = text.length() - 2;
  // Anything else there is found at -1, so it becomes the first step.
  const qsizetype next =
      (spinner.indexOf(text.at(position)) + 1) % spinner.length();
  text[position] = spinner.at(next);
}

namespace {
Item *itemFromEntry(Item *parent, const QJsonObject &object) {
  const LsjsonParser::Entry entry =
      LsjsonParser::DecodeEntry(object, parent->path.path());
  Item *child = new Item();
  child->parent = parent;
  child->isFolder = entry.isFolder;
  child->name = entry.name;
  child->path.setPath(entry.path);
  child->size = entry.size;
  child->sizeKnown = entry.sizeKnown;
  child->modified = entry.modified;
  child->id = entry.id;
  return child;
}

// A listing of a very large folder over the network can take minutes, the
// same as `rclone lsjson` would, but a server that stopped answering shouldn't
// leave the spinner going forever.
constexpr int kDaemonListTimeoutMs = 5 * 60 * 1000;

} // namespace

class ItemSorter {
public:
  inline ItemSorter(int column, Qt::SortOrder order)
      : mColumn(column), mOrder(order) {
    mCompare.setNumericMode(true);
  }

  bool operator()(const Item *a, const Item *b) const {
    switch (mColumn) {
    case 0:
      if (a->isFolder != b->isFolder) {
        return a->isFolder;
      }
      return mOrder == Qt::AscendingOrder
                 ? mCompare.compare(a->name, b->name) < 0
                 : mCompare.compare(b->name, a->name) < 0;

    case 1:
      if (a->isFolder != b->isFolder) {
        return a->isFolder;
      }
      if (a->sizeKnown != b->sizeKnown) {
        // No size sorts below an empty file.
        return mOrder == Qt::AscendingOrder ? !a->sizeKnown : !b->sizeKnown;
      }
      if (a->size == b->size) {
        return mOrder == Qt::AscendingOrder
                   ? mCompare.compare(a->name, b->name) < 0
                   : mCompare.compare(b->name, a->name) < 0;
      }
      return mOrder == Qt::AscendingOrder ? a->size < b->size
                                          : b->size < a->size;

    case 2:
      if (a->isFolder != b->isFolder) {
        return a->isFolder;
      }
      if (a->modified == b->modified) {
        return mOrder == Qt::AscendingOrder
                   ? mCompare.compare(a->name, b->name) < 0
                   : mCompare.compare(b->name, a->name) < 0;
      }
      return mOrder == Qt::AscendingOrder ? a->modified < b->modified
                                          : b->modified < a->modified;

    default:
      Q_ASSERT(false);
      return false;
    }
  }

private:
  QCollator mCompare;
  int mColumn;
  Qt::SortOrder mOrder;
};

ItemModel::ItemModel(IconCache *icons, const QString &remote, bool googlePhotos,
                     QObject *parent)
    : QAbstractItemModel(parent), mRemote(remote), mGooglePhotos(googlePhotos),
      mFixedFont(QFontDatabase::systemFont(QFontDatabase::FixedFont)) {
  QStyle *style = qApp->style();
  mDriveIcon = style->standardIcon(QStyle::SP_DriveNetIcon);
  mFolderIcon = style->standardIcon(QStyle::SP_DirIcon);
  mFileIcon = style->standardIcon(QStyle::SP_FileIcon);

  auto settings = GetSettings();
  mFolderIcons = settings->value("Settings/showFolderIcons", true).toBool();
  mFileIcons = settings->value("Settings/showFileIcons", true).toBool();

  mRoot = new Item();
  mRoot->isFolder = true;
  mRoot->state = Item::Ready;

  QObject::connect(this, &ItemModel::getIcon, icons, &IconCache::getIcon);
  QObject::connect(
      icons, &IconCache::iconReady, this,
      [=](Item *item, const QPersistentModelIndex &parent, const QIcon &icon) {
        item->state = Item::Ready;
        QString ext = QFileInfo(item->name).suffix();
        if (!mLoadedIcons.contains(ext)) {
          if (mLoadedIcons.size() >= 1024)
            mLoadedIcons.clear();
          mLoadedIcons.insert(ext, icon);
        }

        if (item->isDeleted) {
          delete item;
          return;
        }

        QModelIndex idx = index(item->num(), 0, parent);
        emit dataChanged(idx, idx, QVector<int>{Qt::DecorationRole});
      });
}

ItemModel::~ItemModel() { delete mRoot; }

const QDir &ItemModel::path(const QModelIndex &index) const {
  return get(index)->path;
}

bool ItemModel::isLoading(const QModelIndex &index) const {
  return get(index)->parent->isLoading();
}

void ItemModel::refresh(const QModelIndex &index) {
  Item *item = get(index);
  Item *folderItem = item->isFolder ? item : item->parent;
  if (folderItem->isLoading()) {
    return;
  }
  load(item->isFolder ? index : index.parent(), folderItem);
}

void ItemModel::rename(const QModelIndex &index, const QString &name) {
  Item *item = get(index);
  item->name = name;
  item->path.setPath(JoinRemotePath(item->parent->path.path(), item->name));
  emit dataChanged(index, index, QVector<int>{Qt::DisplayRole});
}

void ItemModel::setLabel(const QModelIndex &index, const QString &label) {
  Item *item = get(index);
  item->name = label;
  emit dataChanged(index, index, QVector<int>{Qt::DisplayRole});
}

bool ItemModel::isTopLevel(const QModelIndex &index) const {
  return get(index)->parent == mRoot;
}

bool ItemModel::isFolder(const QModelIndex &index) const {
  return get(index)->isFolder;
}

bool ItemModel::hasDuplicateSiblingName(const QModelIndex &index) const {
  if (!index.isValid()) {
    return false;
  }

  Item *item = get(index);
  if (!item || !item->parent) {
    return false;
  }

  int matches = 0;
  for (Item *sibling : item->parent->childs) {
    if (sibling->name == item->name) {
      matches++;
      if (matches > 1) {
        return true;
      }
    }
  }
  return false;
}

QString ItemModel::objectId(const QModelIndex &index) const {
  return index.isValid() ? get(index)->id : QString();
}

QModelIndex ItemModel::addRoot(const QString &name, const QString &path) {
  emit layoutAboutToBeChanged();

  Item *item = new Item();
  item->isFolder = true;
  item->name = name;
  item->path.setPath(path);
  item->parent = mRoot;
  mRoot->childs.append(item);

  emit layoutChanged();

  return createIndex(item->num(), 0, item);
}

QModelIndex ItemModel::index(int row, int column,
                             const QModelIndex &parent) const {
  if (!hasIndex(row, column, parent)) {
    return QModelIndex();
  }

  Item *item = get(parent);
  return createIndex(row, column, item->childs[row]);
}

QModelIndex ItemModel::parent(const QModelIndex &index) const {
  if (!index.isValid()) {
    return QModelIndex();
  }

  Item *child = get(index);
  if (child->parent == mRoot) {
    return QModelIndex();
  }

  return createIndex(child->parent->num(), 0, child->parent);
}

bool ItemModel::hasChildren(const QModelIndex &parent) const {
  Item *item = get(parent);
  if (item->isFolder) {
    if (item->state == Item::Ready) {
      return !item->childs.isEmpty();
    }
    return true;
  }
  return false;
}

int ItemModel::rowCount(const QModelIndex &parent) const {
  Item *item = get(parent);
  if (item->isFolder) {
    if (item->state == Item::Unknown) {
      const_cast<ItemModel *>(this)->load(parent, item);
    }
  }
  return static_cast<int>(item->childs.count());
}

int ItemModel::columnCount(const QModelIndex &parent) const {
  Q_UNUSED(parent);
  return 3;
}

void ItemModel::sort(int column, Qt::SortOrder order) {
  mSortColumn = column;
  mSortOrder = order;
  sort(QModelIndex(), mRoot);
}

QVariant ItemModel::data(const QModelIndex &index, int role) const {
  if (!index.isValid()) {
    return QVariant();
  }

  const Item *item = get(index);

  if (role == Qt::DecorationRole && index.column() == 0) {
    if (item->state == Item::Special) {
      return QIcon();
    }

    if (item->isFolder) {
      if (mFolderIcons) {
        return item->parent == mRoot ? mDriveIcon : mFolderIcon;
      }
      return QIcon();
    }

    if (mFileIcons) {
      QString ext = QFileInfo(item->name).suffix();
      auto it = mLoadedIcons.find(ext);
      if (it == mLoadedIcons.end()) {
        return mFileIcon;
      }

      return it.value();
    }

    return QIcon();
  }

  if (role == Qt::TextAlignmentRole) {
    if (index.column() == 1) {
      return int(Qt::AlignRight | Qt::AlignVCenter);
    }
    return QVariant();
  }

  if (role == Qt::DisplayRole) {
    switch (index.column()) {
    case 0:
      return item->name;
    case 1:
      if (item->isFolder || item->state == Item::Special || !item->sizeKnown) {
        return QString();
      } else {
        return GetNiceSize(item->size);
      }
    case 2:
      return item->modified;
    default:
      Q_ASSERT(false);
      break;
    }
  }
  return QVariant();
}

QVariant ItemModel::headerData(int section, Qt::Orientation orientation,
                               int role) const {
  if (orientation == Qt::Horizontal && role == Qt::DisplayRole) {
    switch (section) {
    case 0:
      return "Name";
    case 1:
      return "Size";
    case 2:
      return mDriveShared && mSharedDate ? "Shared" : "Modified";
    default:
      break;
    }
  }

  return QVariant();
}

void ItemModel::setDriveShared(bool shared) {
  mDriveShared = shared;
  emit headerDataChanged(Qt::Horizontal, 2, 2);
}

void ItemModel::setSharedDate(bool sharedDate) {
  mSharedDate = sharedDate;
  emit headerDataChanged(Qt::Horizontal, 2, 2);
}

QStringList ItemModel::driveListingFlags() const {
  QStringList flags;
  if (mDriveShared) {
    flags << "--drive-shared-with-me";
    if (mSharedDate) {
      flags << "--drive-use-shared-date";
    }
  }
  return flags;
}

bool ItemModel::removeRows(int row, int count, const QModelIndex &parent) {
  if (!hasIndex(row, 0, parent)) {
    return false;
  }

  Item *item = get(parent);
  if (row + count > item->childs.count()) {
    return false;
  }

  emit beginRemoveRows(parent, row, row + count - 1);

  for (int i = row; i < row + count; i++) {
    Item *node = item->childs.at(i);
    if (node->isLoading() || node->state == Item::LoadingIcon) {
      node->isDeleted = true;
    } else {
      delete node;
    }
  }
  item->childs.remove(row, count);

  emit endRemoveRows();

  return true;
}

Qt::ItemFlags ItemModel::flags(const QModelIndex &index) const {
  Qt::ItemFlags defaultFlags = QAbstractItemModel::flags(index);

  if (!index.isValid()) {
    return defaultFlags;
  }

  return Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled | defaultFlags;
}

QStringList ItemModel::mimeTypes() const {
  return QStringList() << "text/uri-list"
                       << "application/x-rclone-remote-path";
}

Qt::DropActions ItemModel::supportedDragActions() const {
  return Qt::CopyAction;
}

QMimeData *ItemModel::mimeData(const QModelIndexList &indexes) const {
  if (indexes.isEmpty())
    return nullptr;
  auto *data = new QMimeData();
  QStringList paths;
  for (const auto &idx : indexes) {
    if (idx.column() != 0)
      continue;
    Item *item = get(idx);
    if (item && item != mRoot) {
      paths << mRemote + ":" + item->path.path();
    }
  }
  data->setData("application/x-rclone-remote-path",
                paths.join('\n').toUtf8());
  return data;
}

QStringList ItemModel::ownDraggedPaths(const QMimeData *data) const {
  if (!data->hasFormat("application/x-rclone-remote-path") || data->hasUrls()) {
    return {};
  }
  const QString prefix = mRemote + ":";
  QStringList paths;
  for (const QString &line :
       QString::fromUtf8(data->data("application/x-rclone-remote-path"))
           .split('\n', Qt::SkipEmptyParts)) {
    if (!line.startsWith(prefix)) {
      return {};
    }
    paths << line.mid(prefix.size());
  }
  return paths;
}

bool ItemModel::childNamesIfListed(const QModelIndex &folder,
                                   QStringList *names) const {
  const Item *item = get(folder);
  if (!item->isFolder || item->state != Item::Ready) {
    return false;
  }
  for (const Item *child : item->childs) {
    if (child->state != Item::Special) {
      names->append(child->name);
    }
  }
  return true;
}

QModelIndex ItemModel::indexOfLoadedPath(const QString &path) const {
  QVector<Item *> pending = mRoot->childs;
  while (!pending.isEmpty()) {
    Item *item = pending.takeFirst();
    if (item->state == Item::Special) {
      continue;
    }
    if (item->path.path() == path) {
      return createIndex(static_cast<int>(item->parent->childs.indexOf(item)),
                         0, item);
    }
    pending += item->childs;
  }
  return {};
}

bool ItemModel::canDropMimeData(const QMimeData *data, Qt::DropAction action,
                                int row, int column,
                                const QModelIndex &parent) const {
  Q_UNUSED(row);
  Q_UNUSED(column);
  Q_UNUSED(parent);

  if (action != Qt::CopyAction && action != Qt::MoveAction) {
    return false;
  }

  // Rows dragged from this tab move inside the remote. RemoteWidget says
  // why when a drop can't be done.
  if (!ownDraggedPaths(data).isEmpty()) {
    return true;
  }

  // Files from another program are only ever copied. Taking one as a move
  // would tell Explorer it may delete the originals.
  if (action != Qt::CopyAction || !data->hasUrls()) {
    return false;
  }
  // A dropped file is on this computer, where a remote rclone can't read it.
  if (RemoteDaemon::IsEnabled()) {
    return false;
  }

  auto urls = data->urls();
  if (urls.isEmpty())
    return false;
  for (const auto &url : urls) {
    if (!url.isLocalFile())
      return false;
  }
  return true;
}

bool ItemModel::dropMimeData(const QMimeData *data, Qt::DropAction action,
                             int row, int column, const QModelIndex &parent) {
  if (!canDropMimeData(data, action, row, column, parent)) {
    return false;
  }

  Item *item = get(parent);
  QModelIndex dropTarget = item->isFolder ? parent : parent.parent();
  // Rows dragged inside this tab move (kapitainsky#28).
  const QStringList own = ownDraggedPaths(data);
  if (!own.isEmpty()) {
    emit moveRequested(own, dropTarget);
    return false;
  }
  // Several items from one folder go up in one transfer (kapitainsky#42).
  // Items from different folders still get a dialog each.
  QStringList paths;
  for (const auto &url : data->urls()) {
    paths << url.toLocalFile();
  }
  if (paths.size() > 1 &&
      SelectionArguments::SplitLocalSelection(paths, nullptr, nullptr)) {
    emit dropMany(paths, dropTarget);
    return false;
  }
  for (const QString &path : paths) {
    emit drop(QDir(path), dropTarget);
  }

  // The model only takes copies, so this never tells the program the files
  // came from that they moved and can be deleted.
  return true;
}

Item *ItemModel::get(const QModelIndex &index) const {
  return index.isValid() ? static_cast<Item *>(index.internalPointer()) : mRoot;
}

void ItemModel::load(const QPersistentModelIndex &parentIndex, Item *parent) {
  Item *loading = new Item();
  loading->state = Item::Special;
  loading->name = "... loading [-]";
  loading->parent = parent;

  QTimer *timer = new QTimer(this);

  QObject::connect(timer, &QTimer::timeout, this, [=]() {
    AdvanceSpinner(loading->name);
    auto loadingIndex = createIndex(loading->num(), 0, loading);
    emit dataChanged(loadingIndex, loadingIndex, QVector<int>{Qt::DisplayRole});
  });

  parent->state = Item::Loading1;

  emit beginInsertRows(parentIndex, 0, 0);
  parent->childs.prepend(loading);
  emit endInsertRows();

  timer->start(100);

  if (RemoteDaemon::IsEnabled()) {
    loadFromDaemon(parentIndex, parent, loading, timer);
    return;
  }

  auto proc = new QProcess(this);

  // Thin adapter over LsjsonParser so the splitting and field decoding live
  // somewhere a test can reach them.
  struct StreamParser {
    LsjsonParser::StreamSplitter splitter;
    QVector<Item *> items;

    bool hadData() const { return splitter.hadData(); }

    void feed(const QByteArray &data, Item *p) {
      for (const QJsonObject &object : splitter.feed(data)) {
        items.append(itemFromEntry(p, object));
      }
    }
  };

  auto *parser = new StreamParser();

  QObject::connect(proc, &QProcess::readyReadStandardOutput, this, [=]() {
    parser->feed(proc->readAllStandardOutput(), parent);
  });

  QObject::connect(
      proc,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      this, [=](int code, QProcess::ExitStatus) {
        parser->feed(proc->readAllStandardOutput(), parent);
        proc->deleteLater();

        QStringList loadErrors;
        if (code != 0) {
          QString error =
              QString::fromUtf8(proc->readAllStandardError()).trimmed();
          loadErrors.append(error.isEmpty()
                                ? QString("rclone exited with status %1").arg(code)
                                : error);
        }

        if (parser->items.isEmpty() && code == 0 && parser->hadData()) {
          loadErrors.append("Failed to parse listing");
        }

        const QVector<Item *> items = parser->items;
        delete parser;
        if (code != 0 && items.isEmpty() &&
            retryRootAtSlash(parentIndex, parent, loading, timer,
                             loadErrors.join('\n'))) {
          return;
        }
        finishLoad(parentIndex, parent, loading, timer, items, loadErrors);
      });

  UseRclonePassword(proc);

  QStringList args;
  args << "lsjson" << GetRcloneConf() << driveListingFlags();
  args << GetShowHidden() << "--no-mimetype";
  if (mGooglePhotos &&
      IsGooglePhotosRecursiveAlbumPath(parent->path.path())) {
    args << "--recursive" << "--files-only";
  } else {
    args << "--max-depth" << "1";
  }
  {
    auto settings = GetSettings();
    QString ver = settings->value("Settings/rcloneVersion").toString();
    if (!ver.isEmpty() && compareVersion(ver.toStdString(), "1.74") != 2) {
      args << "--list-cutoff" << "100000";
    }
  }
  args << GetDefaultRcloneOptionsList()
       << mRemote + ":" + parent->path.path();
  proc->start(GetRclone(), args, QIODevice::ReadOnly);
}

void ItemModel::loadFromDaemon(const QPersistentModelIndex &parentIndex,
                               Item *parent, Item *loading, QTimer *timer) {
  // The default rclone options in Preferences are command line flags for the
  // rclone on this computer, so they don't come along here.
  const QJsonObject payload = RemoteDaemon::ListPayload(
      mRemote + ":" + parent->path.path(), GetShowHidden().isEmpty(),
      mDriveShared,
      mGooglePhotos && IsGooglePhotosRecursiveAlbumPath(parent->path.path()),
      mSharedDate);
  RemoteDaemon::Call(
      "operations/list", payload, this,
      [this, parentIndex, parent, loading, timer](const QJsonObject &result,
                                                  const QString &error) {
        QVector<Item *> items;
        QStringList loadErrors;
        if (!error.isEmpty()) {
          loadErrors.append(error);
        }
        const QJsonArray list = result.value("list").toArray();
        for (const QJsonValue &value : list) {
          if (value.isObject()) {
            items.append(itemFromEntry(parent, value.toObject()));
          }
        }
        if (!error.isEmpty() && items.isEmpty() &&
            retryRootAtSlash(parentIndex, parent, loading, timer, error)) {
          return;
        }
        finishLoad(parentIndex, parent, loading, timer, items, loadErrors);
      },
      kDaemonListTimeoutMs);
}

bool IsMlsdRefusal(const QString &error) {
  return error.contains(QLatin1String("MLSD"), Qt::CaseInsensitive) &&
         (error.contains(QLatin1String("not understood"), Qt::CaseInsensitive) ||
          error.contains(QLatin1String("500 ")) ||
          error.contains(QLatin1String("502 ")));
}

bool ItemModel::retryRootAtSlash(const QPersistentModelIndex &parentIndex,
                                 Item *parent, Item *loading, QTimer *timer,
                                 const QString &error) {
  // Some NAS FTP servers (Synology, TerraMaster) answer "500 MLSD command
  // not understood" for "ftp:" and list "ftp:/" (kapitainsky#119, #128).
  // The tab then reads the whole server from "/", so its transfers and
  // mounts use "ftp:/..." too. Only the top row is moved, and only once.
  if (parent->isDeleted || parent->parent != mRoot ||
      parent->path.path().startsWith('/') || !IsMlsdRefusal(error)) {
    return false;
  }
  finishLoad(parentIndex, parent, loading, timer, {}, {});
  parent->path.setPath(QStringLiteral("/"));
  load(parentIndex, parent);
  return true;
}

void ItemModel::finishLoad(const QPersistentModelIndex &parentIndex,
                           Item *parent, Item *loading, QTimer *timer,
                           QVector<Item *> items,
                           const QStringList &loadErrors) {
  QVector<Item *> &cache = items;

  parent->state = Item::Ready;

  timer->stop();
  timer->deleteLater();

  if (!loadErrors.isEmpty()) {
    emit loadFailed(parent->path.path(), loadErrors.join('\n'));
  }

  if (parent->isDeleted) {
    qDeleteAll(cache);
    delete parent;
    return;
  }

  // Rows are matched by name, and by ID among rows that share one: Google
  // Drive can list two files of the same name in a folder, and matching by
  // name alone added a row for the second one on every refresh. A row with
  // no ID yet (a folder made here) takes the listed one's.
  QMultiHash<QString, int> existing;
  for (int i = 0; i < parent->childs.count(); i++) {
    if (parent->childs[i] != loading) {
      existing.insert(parent->childs[i]->name, i);
    }
  }

  QVector<Item *> todo;
  bool modified = false;
  for (auto &item : cache) {
    auto it = existing.end();
    for (auto candidate = existing.find(item->name);
         candidate != existing.end() && candidate.key() == item->name;
         ++candidate) {
      const QString &oldId = parent->childs[candidate.value()]->id;
      if (oldId == item->id) {
        it = candidate;
        break;
      }
      if (it == existing.end() && (oldId.isEmpty() || item->id.isEmpty())) {
        it = candidate;
      }
    }
    if (it == existing.end()) {
      if (!item->isFolder && mFileIcons) {
        QString ext = QFileInfo(item->name).suffix();
        if (!mLoadedIcons.contains(ext)) {
          item->state = Item::LoadingIcon;
          emit getIcon(item, parentIndex);
        }
      }
      todo.append(item);
      item = nullptr;
    } else {
      Item *old = parent->childs[it.value()];
      if (old->isFolder != item->isFolder ||
          old->modified != item->modified || old->size != item->size ||
          old->sizeKnown != item->sizeKnown) {
        old->state = Item::Unknown;
        old->isFolder = item->isFolder;
        old->modified = item->modified;
        old->size = item->size;
        old->sizeKnown = item->sizeKnown;
        modified = true;
        emit dataChanged(createIndex(it.value(), 0, parent),
                         createIndex(it.value(), 2, parent),
                         QVector<int>{Qt::DisplayRole});
      }
      if (!item->id.isEmpty()) {
        old->id = item->id;
      }
      existing.erase(it);
    }
  }

  qDeleteAll(cache);

  // What's left in existing wasn't in the listing.
  QSet<Item *> gone;
  for (const int row : std::as_const(existing)) {
    gone.insert(parent->childs[row]);
  }
  for (int i = 0; i < parent->childs.count(); i++) {
    if (parent->childs[i] == loading || gone.contains(parent->childs[i])) {
      emit beginRemoveRows(parentIndex, i, i);
      delete parent->childs.takeAt(i);
      emit endRemoveRows();
      i--;
    }
  }

  if (!todo.isEmpty()) {
    modified = true;
    emit beginInsertRows(parentIndex, static_cast<int>(parent->childs.count()),
                         static_cast<int>(parent->childs.count() + todo.count() - 1));
    parent->childs += todo;
    emit endInsertRows();
  }

  if (modified) {
    sort(parentIndex, parent);
  }
  emit loaded(QModelIndex(parentIndex), loadErrors.join('\n'));
}

void ItemModel::sortRecursive(Item *item, const ItemSorter &sorter) {
  std::sort(item->childs.begin(), item->childs.end(), sorter);

  for (auto child : item->childs) {
    sortRecursive(child, sorter);
  }
}

void ItemModel::sort(const QModelIndex &parent, Item *item) {
  if (item->childs.isEmpty()) {
    return;
  }

  QList<QPersistentModelIndex> parents;
  parents << parent;
  emit layoutAboutToBeChanged(parents, QAbstractItemModel::VerticalSortHint);

  QModelIndexList oldList = persistentIndexList();
  QVector<QPair<Item *, int>> oldNodes;
  oldNodes.reserve(oldList.count());
  for (const auto &index : oldList) {
    oldNodes.append(qMakePair(get(index), index.column()));
  }

  ItemSorter sorter(mSortColumn, mSortOrder);
  sortRecursive(item, sorter);

  QModelIndexList newList;
  newList.reserve(oldNodes.size());
  for (const auto &node : oldNodes) {
    Item *child = node.first;
    int column = node.second;
    int row = child->num();
    newList.append(createIndex(row, column, child));
  }

  changePersistentIndexList(oldList, newList);

  emit layoutChanged(parents, QAbstractItemModel::VerticalSortHint);
}
