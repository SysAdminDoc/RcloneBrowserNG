#include "bisync_conflict_dialog.h"

#include "interface_polish.h"
#include "remote_daemon.h"
#include "utils.h"

#include <algorithm>

namespace {

constexpr int kFileColumn = 0;
constexpr int kPath1Column = 1;
constexpr int kPath2Column = 2;
constexpr int kStatusColumn = 3;
constexpr int kReadAtOnce = 2;

// lsjson's object for one file, out of output that can carry log lines too
// (a remote daemon's core/command hands back its combined output).
QJsonObject StatObject(const QByteArray &output) {
  const qsizetype start = output.indexOf('{');
  const qsizetype end = output.lastIndexOf('}');
  if (start < 0 || end < start) {
    return QJsonObject();
  }
  return QJsonDocument::fromJson(output.mid(start, end - start + 1)).object();
}

} // namespace

BisyncConflictDialog::BisyncConflictDialog(
    const QString &path1, const QString &path2,
    const QList<BisyncConflicts::Conflict> &conflicts,
    EnqueueTransferCallback enqueueTransfer, QWidget *parent)
    : QDialog(parent), mPath1(path1), mPath2(path2), mConflicts(conflicts),
      mSettled(conflicts.size(), false),
      mEnqueueTransfer(std::move(enqueueTransfer)) {
  setWindowTitle("Bisync Conflicts");
  resize(1000, 520);
  UiPolish::SetWindowDefaults(this, QSize(760, 400));

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(12, 12, 12, 12);
  layout->setSpacing(8);

  auto *intro = new QLabel(
      "bisync found these files changed on both sides. It kept both "
      "versions under new names, on both paths. Pick the version that "
      "keeps the file's name: the other one is deleted from both paths. "
      "Keep both leaves the two copies as they are. The next bisync counts "
      "each copy removed here as a delete, and if that's more than half "
      "the files it lists it stops with \"too many deletes\" until it runs "
      "once with --force.",
      this);
  intro->setWordWrap(true);
  intro->setTextInteractionFlags(Qt::TextSelectableByMouse);
  layout->addWidget(intro);

  auto *paths = new QFormLayout();
  auto *path1Label = new QLabel(path1, this);
  auto *path2Label = new QLabel(path2, this);
  for (QLabel *label : {path1Label, path2Label}) {
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    UiPolish::SetMuted(label);
  }
  paths->addRow("Path1", path1Label);
  paths->addRow("Path2", path2Label);
  layout->addLayout(paths);

  mTable = new QTableWidget(static_cast<int>(conflicts.size()), 4, this);
  mTable->setHorizontalHeaderLabels(QStringList() << "File"
                                                  << "Path1 version"
                                                  << "Path2 version"
                                                  << "Status");
  UiPolish::SetTableView(mTable, "Bisync conflicts");
  mTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  mTable->setSelectionMode(QAbstractItemView::ExtendedSelection);
  mTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  mTable->horizontalHeader()->setSectionResizeMode(kFileColumn,
                                                   QHeaderView::Stretch);
  for (int column : {kPath1Column, kPath2Column, kStatusColumn}) {
    mTable->horizontalHeader()->setSectionResizeMode(
        column, QHeaderView::ResizeToContents);
  }
  for (int row = 0; row < mConflicts.size(); row++) {
    const BisyncConflicts::Conflict &conflict = mConflicts.at(row);
    mTable->setItem(row, kFileColumn, new QTableWidgetItem(conflict.name));
    mTable->setItem(row, kStatusColumn, new QTableWidgetItem("Not settled"));
    const QList<QPair<int, QString>> sides = {
        {kPath1Column, BisyncConflicts::Join(mPath1, conflict.path1Copy)},
        {kPath2Column, BisyncConflicts::Join(mPath2, conflict.path2Copy)}};
    for (const auto &side : sides) {
      auto *item = new QTableWidgetItem("Reading...");
      item->setToolTip(side.second);
      mTable->setItem(row, side.first, item);
      mToRead.append(Version{row, side.first, side.second});
    }
  }
  layout->addWidget(mTable, 1);

  mSummary = new QLabel(this);
  mSummary->setTextInteractionFlags(Qt::TextSelectableByMouse);
  UiPolish::SetMuted(mSummary);
  layout->addWidget(mSummary);

  auto *actionBar = new QWidget(this);
  UiPolish::SetActionBar(actionBar);
  auto *actions = new QHBoxLayout(actionBar);
  actions->setContentsMargins(4, 4, 4, 4);
  actions->setSpacing(4);
  mKeepPath1 = new QPushButton("Keep Path1", this);
  mKeepPath2 = new QPushButton("Keep Path2", this);
  mKeepBoth = new QPushButton("Keep both", this);
  auto *closeButton = new QPushButton("Close", this);
  mKeepPath1->setAccessibleName("Keep the Path1 version of the selected files");
  mKeepPath2->setAccessibleName("Keep the Path2 version of the selected files");
  mKeepBoth->setAccessibleName("Keep both copies of the selected files");
  mKeepPath1->setToolTip(
      "Give Path1's version the file's name on both paths and delete Path2's "
      "copy from both.");
  mKeepPath2->setToolTip(
      "Give Path2's version the file's name on both paths and delete Path1's "
      "copy from both.");
  mKeepBoth->setToolTip("Leave both renamed copies on both paths.");
  actions->addWidget(mKeepPath1);
  actions->addWidget(mKeepPath2);
  actions->addWidget(mKeepBoth);
  actions->addStretch(1);
  actions->addWidget(closeButton);
  layout->addWidget(actionBar);

  QObject::connect(mTable, &QTableWidget::itemSelectionChanged, this,
                   [this]() { updateButtons(); });
  QObject::connect(mKeepPath1, &QPushButton::clicked, this,
                   [this]() { keep(BisyncConflicts::Keep::Path1); });
  QObject::connect(mKeepPath2, &QPushButton::clicked, this,
                   [this]() { keep(BisyncConflicts::Keep::Path2); });
  QObject::connect(mKeepBoth, &QPushButton::clicked, this,
                   [this]() { keep(BisyncConflicts::Keep::Both); });
  QObject::connect(closeButton, &QPushButton::clicked, this, &QDialog::accept);

  if (!mConflicts.isEmpty()) {
    mTable->selectRow(0);
  }
  updateButtons();
  readNextVersions();
}

void BisyncConflictDialog::readNextVersions() {
  while (mReading < kReadAtOnce && !mToRead.isEmpty()) {
    const Version version = mToRead.takeFirst();
    mReading++;
    const QStringList stat{"lsjson", "--stat", "--hash", version.path};
    if (RemoteDaemon::IsEnabled()) {
      RemoteDaemon::RunCommand(
          stat, this,
          [this, version](int exitCode, const QByteArray &output) {
            mReading--;
            showVersion(version, exitCode, output);
            readNextVersions();
          });
      continue;
    }
    auto *process = new QProcess(this);
    UseRclonePassword(process);
    process->setProgram(GetRclone());
    process->setArguments(QStringList()
                          << stat.first() << GetRcloneConf()
                          << GetDefaultRcloneOptionsList() << stat.mid(1));
    process->setProcessChannelMode(QProcess::SeparateChannels);
    QObject::connect(
        process,
        static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
            &QProcess::finished),
        this,
        [this, process, version](int code, QProcess::ExitStatus status) {
          const QByteArray output = process->readAllStandardOutput();
          const QByteArray errors = process->readAllStandardError();
          process->deleteLater();
          mReading--;
          const int exitCode = status == QProcess::NormalExit ? code : -1;
          showVersion(version, exitCode, exitCode == 0 ? output : errors);
          readNextVersions();
        });
    process->start();
  }
}

void BisyncConflictDialog::showVersion(const Version &version, int exitCode,
                                       const QByteArray &output) {
  QTableWidgetItem *item = mTable->item(version.row, version.column);
  if (item == nullptr) {
    return;
  }
  const QJsonObject stat = exitCode == 0 ? StatObject(output) : QJsonObject();
  if (stat.isEmpty()) {
    const QStringList lines = QString::fromUtf8(output).trimmed().split(
        QLatin1Char('\n'), Qt::SkipEmptyParts);
    item->setText(exitCode == 0 ? QStringLiteral("Not there any more")
                                : QStringLiteral("Couldn't read it"));
    item->setToolTip(version.path +
                     (lines.isEmpty() ? QString()
                                      : "\n" + lines.last().trimmed()));
    return;
  }
  QStringList parts;
  parts << GetNiceSize(
      static_cast<quint64>(qMax<qint64>(0, stat.value("Size").toInteger())));
  // rclone writes nanoseconds, which Qt doesn't read.
  static const QRegularExpression fraction(
      QStringLiteral("(\\.\\d{3})\\d+"));
  const QDateTime modified = QDateTime::fromString(
      stat.value("ModTime").toString().replace(fraction,
                                               QStringLiteral("\\1")),
      Qt::ISODateWithMs);
  if (modified.isValid()) {
    parts << QLocale().toString(modified.toLocalTime(), QLocale::ShortFormat);
  }
  // MD5 where the backend has it, as rclone check compares by.
  const QJsonObject hashes = stat.value("Hashes").toObject();
  QString hashType;
  for (const QString &preferred : {QStringLiteral("md5"),
                                   QStringLiteral("sha1")}) {
    if (hashes.contains(preferred)) {
      hashType = preferred;
      break;
    }
  }
  if (hashType.isEmpty() && !hashes.isEmpty()) {
    hashType = hashes.keys().first();
  }
  QStringList tip{version.path};
  if (!hashType.isEmpty()) {
    parts << QString("%1 %2").arg(hashType,
                                  hashes.value(hashType).toString().left(12));
    for (auto it = hashes.constBegin(); it != hashes.constEnd(); ++it) {
      tip << QString("%1: %2").arg(it.key(), it.value().toString());
    }
  } else {
    parts << QStringLiteral("no hash");
  }
  item->setText(parts.join(QStringLiteral(", ")));
  item->setToolTip(tip.join(QLatin1Char('\n')));
}

void BisyncConflictDialog::keep(BisyncConflicts::Keep keep) {
  int queued = 0;
  for (int row : selectedRows()) {
    if (mSettled.at(row)) {
      continue;
    }
    const BisyncConflicts::Conflict &conflict = mConflicts.at(row);
    const QList<QStringList> commands =
        BisyncConflicts::Commands(conflict, keep, mPath1, mPath2);
    for (const QStringList &command : commands) {
      const bool move = command.first() == QLatin1String("moveto");
      QStringList args;
      args << command.first() << GetDefaultRcloneOptionsList() << "--verbose"
           << "--use-json-log"
           << "--stats" << "1s"
           << "--stats-file-name-length" << "0" << command.mid(1);
      const QString message =
          move ? QString("Keep %1's %2")
                     .arg(keep == BisyncConflicts::Keep::Path1 ? "Path1"
                                                               : "Path2",
                          conflict.name)
               : QString("Delete the other copy of %1").arg(conflict.name);
      if (mEnqueueTransfer) {
        mEnqueueTransfer(message, command.value(1),
                         move ? command.value(2) : QString(), args);
      }
      queued++;
    }
    mSettled[row] = true;
    const QString status =
        keep == BisyncConflicts::Keep::Both
            ? QString("Both kept, as %1 and %2")
                  .arg(conflict.path1Copy, conflict.path2Copy)
            : QString("Keeping %1's version, %2 job(s) queued")
                  .arg(keep == BisyncConflicts::Keep::Path1 ? "Path1"
                                                            : "Path2")
                  .arg(commands.size());
    for (int column = 0; column < mTable->columnCount(); column++) {
      if (QTableWidgetItem *item = mTable->item(row, column)) {
        item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
        if (column == kStatusColumn) {
          item->setText(status);
        }
      }
    }
  }
  mQueued += queued;
  updateButtons();
}

void BisyncConflictDialog::updateButtons() {
  bool open = false;
  for (int row : selectedRows()) {
    open = open || !mSettled.at(row);
  }
  for (QPushButton *button : {mKeepPath1, mKeepPath2, mKeepBoth}) {
    button->setEnabled(open);
  }
  int left = 0;
  for (bool settled : mSettled) {
    left += settled ? 0 : 1;
  }
  QString summary = QString("%1 of %2 file(s) still to settle.")
                        .arg(left)
                        .arg(mSettled.size());
  if (mQueued > 0) {
    summary += QString(" %1 job(s) queued, shown in the Jobs tab.")
                   .arg(mQueued);
  }
  mSummary->setText(summary);
}

QList<int> BisyncConflictDialog::selectedRows() const {
  QList<int> rows;
  for (const QModelIndex &index : mTable->selectionModel()->selectedRows()) {
    rows << index.row();
  }
  std::sort(rows.begin(), rows.end());
  return rows;
}
