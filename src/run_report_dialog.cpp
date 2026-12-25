#include "run_report_dialog.h"

#include "interface_polish.h"

RunReportDialog::RunReportDialog(const QString &title, const QString &path,
                                 const QString &command, const QString &note,
                                 QWidget *parent)
    : QDialog(parent) {
  setWindowTitle(QString("Changes: %1").arg(title));
  resize(820, 520);
  UiPolish::SetWindowDefaults(this, QSize(620, 380));

  QString readError;
  if (!path.isEmpty()) {
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
      mEntries = RunReport::Read(QString::fromUtf8(file.readAll()), command);
    } else {
      readError = QString("The list of changes at %1 couldn't be read: %2")
                      .arg(path, file.errorString());
    }
  }

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(12, 12, 12, 12);
  layout->setSpacing(8);

  QMap<int, int> counts;
  for (const RunReport::Entry &entry : std::as_const(mEntries)) {
    counts[static_cast<int>(entry.change)]++;
  }
  const QList<RunReport::Change> kinds = {
      RunReport::Change::Added, RunReport::Change::Replaced,
      command == QLatin1String("sync") ? RunReport::Change::Deleted
                                       : RunReport::Change::LeftAtDestination,
      RunReport::Change::Failed};
  QStringList summary;
  for (RunReport::Change kind : kinds) {
    summary << QString("%1 %2")
                   .arg(counts.value(static_cast<int>(kind)))
                   .arg(RunReport::Label(kind).toLower());
  }
  auto *totals = new QLabel(summary.join(QStringLiteral(", ")), this);
  totals->setTextInteractionFlags(Qt::TextSelectableByMouse);
  UiPolish::SetMuted(totals);
  layout->addWidget(totals);
  if (!path.isEmpty() && !note.isEmpty()) {
    auto *notice = new QLabel(this);
    UiPolish::SetNotice(notice, note);
    layout->addWidget(notice);
  }

  auto *filters = new QHBoxLayout();
  mKind = new QComboBox(this);
  mKind->setAccessibleName("Show changes of this kind");
  mKind->addItem("All changes", -1);
  for (RunReport::Change kind : kinds) {
    mKind->addItem(RunReport::Label(kind), static_cast<int>(kind));
  }
  mText = new QLineEdit(this);
  mText->setPlaceholderText("Filter paths");
  mText->setClearButtonEnabled(true);
  UiPolish::SetPathField(mText, "Filter changed paths");
  filters->addWidget(mKind);
  filters->addWidget(mText, 1);
  layout->addLayout(filters);

  mEmpty = new QLabel(this);
  if (!readError.isEmpty()) {
    UiPolish::SetEmptyState(mEmpty, "No list of changes", readError);
  } else if (path.isEmpty()) {
    UiPolish::SetEmptyState(mEmpty, "No list of changes", note);
  } else {
    UiPolish::SetEmptyState(mEmpty, "Nothing changed",
                            "Every file was already the same on both sides.");
  }
  layout->addWidget(mEmpty, 1);

  mTable = new QTableWidget(this);
  mTable->setColumnCount(2);
  mTable->setHorizontalHeaderLabels(QStringList() << "Change"
                                                  << "Path");
  UiPolish::SetTableView(mTable, "Changed files");
  mTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
  mTable->setSelectionBehavior(QAbstractItemView::SelectRows);
  mTable->horizontalHeader()->setSectionResizeMode(
      0, QHeaderView::ResizeToContents);
  mTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
  layout->addWidget(mTable, 1);

  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  UiPolish::SetDialogButtonBox(buttons);
  QObject::connect(buttons, &QDialogButtonBox::rejected, this,
                   &QDialog::reject);
  layout->addWidget(buttons);

  QObject::connect(mKind, QOverload<int>::of(&QComboBox::currentIndexChanged),
                   this, [this]() { refresh(); });
  QObject::connect(mText, &QLineEdit::textChanged, this,
                   [this]() { refresh(); });
  refresh();
}

void RunReportDialog::refresh() {
  const int kind = mKind->currentData().toInt();
  const QString text = mText->text().trimmed();
  QVector<const RunReport::Entry *> shown;
  for (const RunReport::Entry &entry : std::as_const(mEntries)) {
    if ((kind < 0 || static_cast<int>(entry.change) == kind) &&
        (text.isEmpty() || entry.path.contains(text, Qt::CaseInsensitive))) {
      shown.append(&entry);
    }
  }
  mTable->setRowCount(static_cast<int>(shown.size()));
  for (int row = 0; row < shown.size(); row++) {
    mTable->setItem(row, 0,
                    new QTableWidgetItem(RunReport::Label(shown.at(row)->change)));
    mTable->setItem(row, 1, new QTableWidgetItem(shown.at(row)->path));
  }
  const bool any = mTable->rowCount() > 0;
  mTable->setVisible(any);
  mEmpty->setVisible(!any);
  if (!any && !mEntries.isEmpty()) {
    UiPolish::SetEmptyState(mEmpty, "No matches",
                            "No change matches the filter.");
  }
}
