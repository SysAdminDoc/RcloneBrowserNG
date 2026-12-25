#include "transfer_dialog.h"
#include "bwlimit_timetable.h"
#include "dry_run_check.h"
#include "sync_preview.h"
#include "remote_list_parser.h"
#include "filter_pattern.h"
#include "list_of_job_options.h"
#include "job_options_store.h"
#include "interface_polish.h"
#include "rclone_capabilities.h"
#include "remote_daemon.h"
#include "selection_arguments.h"
#include "remote_preview.h"
#include "utils.h"
#include "vss_snapshot.h"
#include "rclone_number.h"

struct TransferDialog::EfficiencyControls {
  QCheckBox *checkFirst = nullptr;
  QCheckBox *trackRenames = nullptr;
  QComboBox *orderBy = nullptr;
  QLineEdit *maxDuration = nullptr;
  QLineEdit *maxTransfer = nullptr;
  QComboBox *cutoffMode = nullptr;
  QLineEdit *partialSuffix = nullptr;
  QCheckBox *inplace = nullptr;
};

TransferDialog::TransferDialog(bool isDownload, bool isDrop,
                               const QString &remote, const QDir &path,
                               bool isFolder, QWidget *parent, JobOptions *task,
                               bool editMode)
    : QDialog(parent), mIsDownload(isDownload), mIsFolder(isFolder),
      mIsEditMode(editMode), mJobOptions(task) {
  ui.setupUi(this);
  if (layout()) {
    layout()->setSizeConstraint(QLayout::SetDefaultConstraint);
    layout()->setSpacing(10);
    layout()->setContentsMargins(12, 12, 12, 12);
  }
  UiPolish::SetWindowDefaults(this, QSize(780, 580));
  resize(840, 620);
  setWindowTitle(isDownload ? "Download from remote" : "Upload to remote");
  ui.tabWidget->setDocumentMode(true);
  UiPolish::SetToolbarSurface(ui.pathGroup);
  UiPolish::SetPathField(ui.textSource, "Transfer source");
  UiPolish::SetPathField(ui.textDest, "Transfer destination");
  UiPolish::SetOutputView(ui.textExclude, "Exclude patterns");
  auto *securityNotice = new QLabel(this);
  UiPolish::SetNotice(securityNotice, JobOptionsStoreSecurityNotice());
  securityNotice->setAccessibleName("Saved task security notice");
  ui.textSource->setPlaceholderText(isDownload ? "remote:path" : "Local file or folder");
  ui.textDest->setPlaceholderText(isDownload ? "Local destination folder"
                                             : "remote:path");
  ui.textExtra->setPlaceholderText("Additional rclone flags for this transfer");
  ui.textDescription->setPlaceholderText("Name this task if you want to save it");
  ui.textBandwidth->setPlaceholderText("off or 10M");
  auto *bwEditBtn = ui.buttonBandwidthEdit;
  bwEditBtn->setIcon(
      qApp->style()->standardIcon(QStyle::SP_FileDialogDetailedView));
  bwEditBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
  // Compact padding, or the 34 px button leaves the icon a 4 px dot. It also
  // sat in the stretch column, far from the field it edits, so the two now
  // share one row.
  UiPolish::SetCompactToolButton(bwEditBtn, "Edit bandwidth timetable",
                                 "Open the bandwidth timetable editor.");
  ui.gridLayout_6->removeWidget(ui.textBandwidth);
  ui.gridLayout_6->removeWidget(bwEditBtn);
  auto *bandwidthRow = new QHBoxLayout();
  bandwidthRow->setContentsMargins(0, 0, 0, 0);
  bandwidthRow->setSpacing(6);
  bandwidthRow->addWidget(ui.textBandwidth);
  bandwidthRow->addWidget(bwEditBtn);
  bandwidthRow->addStretch(1);
  ui.gridLayout_6->addLayout(bandwidthRow, 2, 2, 1, 2);
  QObject::connect(bwEditBtn, &QToolButton::clicked, this, [this]() {
    QDialog dlg(this);
    dlg.setWindowTitle("Bandwidth Timetable");
    dlg.resize(500, 350);
    UiPolish::SetWindowDefaults(&dlg, QSize(500, 350));
    auto *layout = new QVBoxLayout(&dlg);
    layout->setSpacing(8);
    auto *hint = new QLabel(
        "Each row sets the limit from that time on: HH:MM, or a day and a "
        "time like Mon-08:00. The rate is a size like 512k or 10M, "
        "upload:download like 10M:1M, or off for no limit.", &dlg);
    hint->setWordWrap(true);
    UiPolish::SetMuted(hint);
    layout->addWidget(hint);

    auto *table = new QTableWidget(0, 2, &dlg);
    table->setHorizontalHeaderLabels({"Time (HH:MM)", "Bandwidth"});
    UiPolish::SetTableView(table, "Bandwidth timetable entries");
    table->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(table, 1);

    const auto addRow = [table](const QString &time, const QString &rate) {
      const int row = table->rowCount();
      table->insertRow(row);
      table->setItem(row, 0, new QTableWidgetItem(time));
      table->setItem(row, 1, new QTableWidgetItem(rate));
    };
    const QString current = ui.textBandwidth->text().trimmed();
    if (BwlimitTimetable::IsSingleRate(current)) {
      // A plain rate holds all day, the same as one row at 00:00. No limit
      // gets no rows.
      if (!current.isEmpty()) {
        addRow(QStringLiteral("00:00"), current);
      }
    } else {
      // An entry rclone would refuse still gets a row, marked, so it can be
      // fixed here instead of disappearing.
      for (const QString &entry : BwlimitTimetable::Entries(current)) {
        const qsizetype comma = entry.indexOf(QLatin1Char(','));
        addRow(comma < 0 ? entry : entry.left(comma),
               comma < 0 ? QString() : entry.mid(comma + 1));
      }
    }

    auto *btnRow = new QHBoxLayout();
    auto *addBtn = new QPushButton("Add Row", &dlg);
    auto *removeBtn = new QPushButton("Remove Row", &dlg);
    UiPolish::SetDestructiveButton(removeBtn);
    btnRow->addWidget(addBtn);
    btnRow->addWidget(removeBtn);
    btnRow->addStretch();
    layout->addLayout(btnRow);

    auto *preview = new QLabel(&dlg);
    preview->setObjectName("bandwidthPreview");
    preview->setWordWrap(true);
    UiPolish::SetMuted(preview);
    layout->addWidget(preview);
    auto *problem = new QLabel(&dlg);
    problem->setObjectName("bandwidthProblem");
    problem->setWordWrap(true);
    UiPolish::SetValidationMessage(problem, QString(), QString());
    layout->addWidget(problem);

    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    UiPolish::SetDialogButtonBox(buttons);
    QPushButton *ok = buttons->button(QDialogButtonBox::Ok);
    if (ok) {
      UiPolish::SetPrimaryButton(ok);
    }
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg,
                     &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg,
                     &QDialog::reject);
    layout->addWidget(buttons);

    // rclone 1.76.0 refuses a whole timetable over one bad entry, and only
    // when the job starts. Each cell it would refuse is marked here, OK
    // stays off until they're fixed, and the value is built from the rows
    // that pass, so neither the preview nor the field gets a bad one.
    const QColor bad = UiPolish::BestContrastingColor(
        table->palette().color(QPalette::Base),
        {QColor("#cc0000"), QColor("#ff5f5f"), QColor("#7a0000")});
    const auto validate = [table, preview, problem, ok, bad]() {
      const QSignalBlocker blocker(table);
      QStringList parts;
      QString first;
      int badRows = 0;
      for (int row = 0; row < table->rowCount(); ++row) {
        QTableWidgetItem *cells[2] = {table->item(row, 0),
                                      table->item(row, 1)};
        QString text[2];
        for (int col = 0; col < 2; ++col) {
          if (!cells[col]) {
            cells[col] = new QTableWidgetItem();
            table->setItem(row, col, cells[col]);
          }
          text[col] = cells[col]->text().trimmed();
        }
        // A row left empty is skipped, not refused.
        QString problems[2];
        if (!text[0].isEmpty() || !text[1].isEmpty()) {
          problems[0] = BwlimitTimetable::TimeProblem(text[0]);
          problems[1] = BwlimitTimetable::RateProblem(text[1]);
        }
        for (int col = 0; col < 2; ++col) {
          cells[col]->setData(Qt::ForegroundRole,
                              problems[col].isEmpty() ? QVariant()
                                                      : QVariant(QBrush(bad)));
          cells[col]->setToolTip(problems[col]);
          cells[col]->setData(Qt::AccessibleDescriptionRole, problems[col]);
        }
        if (!problems[0].isEmpty() || !problems[1].isEmpty()) {
          if (++badRows == 1) {
            first = QStringLiteral("Row %1: %2")
                        .arg(row + 1)
                        .arg(problems[0].isEmpty() ? problems[1]
                                                   : problems[0]);
          }
        } else if (!text[0].isEmpty()) {
          parts << text[0] + QLatin1Char(',') + text[1];
        }
      }
      // One row at 00:00 is the same limit as a plain rate.
      const QString value =
          parts.size() == 1 && parts.first().startsWith(QLatin1String("00:00,"))
              ? parts.first().mid(6)
              : parts.join(QLatin1Char(' '));
      preview->setText(value.isEmpty()
                           ? QStringLiteral("Preview: no limit")
                           : QStringLiteral("Preview: --bwlimit \"%1\"")
                                 .arg(value));
      UiPolish::SetValidationMessage(
          problem, badRows > 0 ? QStringLiteral("error") : QString(),
          badRows > 1 ? QStringLiteral("%1 %2 rows need fixing.")
                            .arg(first)
                            .arg(badRows)
                      : first);
      if (ok) {
        ok->setEnabled(badRows == 0);
      }
      return value;
    };
    QObject::connect(table, &QTableWidget::cellChanged, &dlg,
                     [validate](int, int) { validate(); });
    QObject::connect(addBtn, &QPushButton::clicked, &dlg,
                     [table, addRow, validate]() {
                       addRow(QStringLiteral("00:00"), QStringLiteral("off"));
                       table->setCurrentCell(table->rowCount() - 1, 0);
                       validate();
                     });
    QObject::connect(removeBtn, &QPushButton::clicked, &dlg,
                     [table, validate]() {
                       const int row = table->currentRow();
                       if (row >= 0) {
                         table->removeRow(row);
                       }
                       validate();
                     });
    validate();

    if (dlg.exec() == QDialog::Accepted) {
      ui.textBandwidth->setText(validate());
    }
  });

  // Only worth offering when both ends live on the same provider:
  // --server-side-across-configs is what lets it move the bytes
  // itself instead of streaming them through this machine.
  ui.checkServerSide->setVisible(false);
  ui.checkServerSide->setAccessibleName(
      "Copy on the server where possible");
  QObject::connect(ui.textSource, &QLineEdit::textChanged, this,
                   &TransferDialog::refreshServerSideOption);
  QObject::connect(ui.textDest, &QLineEdit::textChanged, this,
                   &TransferDialog::refreshServerSideOption);

  // Named, so the last choice is kept like the server-side one.
  mPreserveMetadata = new QCheckBox("Preserve metadata", this);
  mPreserveMetadata->setObjectName("checkMetadata");
  mPreserveMetadata->setAccessibleName("Preserve metadata");
  mPreserveMetadata->setEnabled(false);
  ui.gridLayout_6->addWidget(mPreserveMetadata, 13, 0, 1, 3);
  QObject::connect(ui.textSource, &QLineEdit::textChanged, this,
                   &TransferDialog::refreshMetadataOption);
  QObject::connect(ui.textDest, &QLineEdit::textChanged, this,
                   &TransferDialog::refreshMetadataOption);
  refreshMetadataOption();

  // A saved Copy or Sync task can go to more destinations than the one
  // above. Unnamed, so one task's list never becomes the next one's default.
  {
    auto *label = new QLabel("Also to:", ui.pathGroup);
    mMoreDests = new QPlainTextEdit(ui.pathGroup);
    mMoreDests->setPlaceholderText(
        "More destinations for a saved task, one per line");
    mMoreDests->setAccessibleName("More destinations");
    const QString tip =
        "A saved Copy or Sync task runs once for each destination here, "
        "after the one above, with the same source and options. Each run "
        "gets its own job card and history row, and the post-job command, "
        "heartbeat and webhook go with each one.";
    mMoreDests->setToolTip(tip);
    mMoreDests->setAccessibleDescription(tip);
    mMoreDests->setTabChangesFocus(true);
    mMoreDests->setFixedHeight(mMoreDests->fontMetrics().lineSpacing() * 3 +
                               12);
    label->setBuddy(mMoreDests);
    const int row = ui.gridLayout_3->rowCount();
    ui.gridLayout_3->addWidget(label, row, 0);
    ui.gridLayout_3->addWidget(mMoreDests, row, 1, 1, 2);
    // A Move empties the source after the first run, and a Bisync writes
    // back to it, so only Copy and Sync fan out.
    const auto refresh = [this, label]() {
      const bool fansOut = ui.rbCopy->isChecked() || ui.rbSync->isChecked();
      mMoreDests->setEnabled(fansOut);
      label->setEnabled(fansOut);
    };
    QObject::connect(ui.rbCopy, &QRadioButton::toggled, this, refresh);
    QObject::connect(ui.rbSync, &QRadioButton::toggled, this, refresh);
    QObject::connect(mMoreDests, &QPlainTextEdit::textChanged, this,
                     &TransferDialog::clearValidation);
    refresh();
  }

  auto *presetCombo = ui.cbPreset;
  presetCombo->addItem("Custom");
  presetCombo->addItem("Default (4 transfers, 8 checkers)");
  presetCombo->addItem("Large files (2 transfers, 4 checkers, 256M buffer)");
  presetCombo->addItem("Many small files (16 transfers, 32 checkers)");
  presetCombo->addItem("Low bandwidth (2 transfers, 4 checkers, 1M limit)");
  presetCombo->setToolTip("Apply a performance preset to auto-fill transfers, "
                          "checkers, and bandwidth settings.");
  presetCombo->setAccessibleName("Performance preset");
  QObject::connect(presetCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                   this, [this, presetCombo](int idx) {
    if (idx == 0) return;
    switch (idx) {
    case 1: // Default
      ui.spinTransfers->setValue(4);
      ui.spinCheckers->setValue(8);
      ui.textBandwidth->clear();
      break;
    case 2: // Large files
      ui.spinTransfers->setValue(2);
      ui.spinCheckers->setValue(4);
      ui.textBandwidth->clear();
      ui.textExtra->setText(
          (ui.textExtra->text().trimmed().isEmpty() ? "" :
           ui.textExtra->text().trimmed() + " ") + "--buffer-size 256M");
      break;
    case 3: // Many small files
      ui.spinTransfers->setValue(16);
      ui.spinCheckers->setValue(32);
      ui.textBandwidth->clear();
      break;
    case 4: // Low bandwidth
      ui.spinTransfers->setValue(2);
      ui.spinCheckers->setValue(4);
      ui.textBandwidth->setText("1M");
      break;
    default:
      break;
    }
    presetCombo->setCurrentIndex(0);
  });

  // The labels used to carry the unit grammar ("KiB or b|k|M|G suffix"). It
  // lives in the tooltip and the accessible description now.
  const QString sizeUnits =
      " A plain number is KiB. Add b, k, M or G for other units.";
  const QString ageUnits =
      " A plain number is seconds. Add ms, s, m, h, d, w, M or y.";
  const auto describe = [](QLineEdit *edit, const QString &text) {
    edit->setToolTip(text);
    edit->setAccessibleDescription(text);
  };
  describe(ui.textBandwidth,
           "rclone --bwlimit. A plain number is KiB/s. Add b, k, M or G for "
           "other units, or use the timetable button for limits by time.");
  describe(ui.textMinSize, "rclone --min-size." + sizeUnits);
  describe(ui.textMinAge, "rclone --min-age." + ageUnits);
  describe(ui.textMaxAge, "rclone --max-age." + ageUnits);
  ui.textMinSize->setPlaceholderText("100M or 512k");
  ui.textMinAge->setPlaceholderText("1d or 12h");
  ui.textMaxAge->setPlaceholderText("30d or 1y");
  ui.textExclude->setPlaceholderText("One --exclude pattern per line");

  auto *excludeQuickBar = new QWidget(this);
  auto *quickLayout = new QHBoxLayout(excludeQuickBar);
  quickLayout->setContentsMargins(0, 0, 0, 0);
  quickLayout->setSpacing(4);
  auto *quickLabel = new QLabel("Quick add:", excludeQuickBar);
  UiPolish::SetMuted(quickLabel);
  quickLayout->addWidget(quickLabel);
  struct QuickPattern {
    const char *label;
    const char *pattern;
  };
  const QuickPattern quickPatterns[] = {
      {"Temp files", "*.tmp\n~*\n*.bak"},
      {"OS junk", ".DS_Store\nThumbs.db\ndesktop.ini\n.Spotlight-V100/**"},
      {"Git", ".git/**"},
      {"Node", "node_modules/**"},
      {"Hidden", ".*"},
  };
  for (const auto &qp : quickPatterns) {
    auto *btn = new QPushButton(qp.label, excludeQuickBar);
    btn->setMaximumHeight(24);
    btn->setToolTip(QString("Add: %1").arg(QString(qp.pattern).replace('\n', ", ")));
    const QString pattern = qp.pattern;
    QObject::connect(btn, &QPushButton::clicked, this, [this, pattern]() {
      QString existing = ui.textExclude->toPlainText().trimmed();
      if (!existing.isEmpty() && !existing.endsWith('\n'))
        existing += '\n';
      ui.textExclude->setPlainText(existing + pattern);
    });
    quickLayout->addWidget(btn);
  }
  quickLayout->addStretch();
  // Shown while a line is wrapped in quotes (kapitainsky#179).
  mRemoveQuotes = new QPushButton("Remove quotes", excludeQuickBar);
  mRemoveQuotes->setObjectName("removeExcludeQuotes");
  mRemoveQuotes->setMaximumHeight(24);
  mRemoveQuotes->setToolTip(
      "Take the quotes off quoted lines. rclone gets these patterns without "
      "a shell, so quotes would be matched as part of the name.");
  mRemoveQuotes->setVisible(false);
  QObject::connect(mRemoveQuotes, &QPushButton::clicked, this, [this]() {
    ui.textExclude->setPlainText(
        FilterPattern::WithoutQuotes(ui.textExclude->toPlainText()));
  });
  quickLayout->addWidget(mRemoveQuotes);
  mExcludeExplanation = new QLabel(this);
  mExcludeExplanation->setObjectName("excludeExplanation");
  mExcludeExplanation->setWordWrap(true);
  mExcludeExplanation->setTextFormat(Qt::PlainText);
  mExcludeExplanation->setAccessibleName("Exclude pattern explanation");
  UiPolish::SetMuted(mExcludeExplanation);
  if (auto *parentLayout =
          qobject_cast<QVBoxLayout *>(ui.textExclude->parentWidget()->layout())) {
    int idx = parentLayout->indexOf(ui.textExclude);
    if (idx >= 0) {
      parentLayout->insertWidget(idx + 1, excludeQuickBar);
      parentLayout->insertWidget(idx + 2, mExcludeExplanation);
    }
  }
  QObject::connect(ui.textExclude, &QPlainTextEdit::textChanged, this,
                   &TransferDialog::refreshExcludeExplanation);
  QObject::connect(ui.checkDeleteExcluded, &QCheckBox::toggled, this,
                   &TransferDialog::refreshExcludeExplanation);
  for (QRadioButton *mode : {ui.rbSync, ui.rbBisync}) {
    QObject::connect(mode, &QRadioButton::toggled, this,
                     &TransferDialog::refreshExcludeExplanation);
  }
  refreshExcludeExplanation();

  // Everything past the basics lives on two more tabs. These rows used to be
  // added to the dialog's own grid, from row 8 down, where the Webhook row
  // shared row 9 with the button box and the rest piled up underneath it.
  auto makeFormPage = [this](const QString &objectName,
                             const QString &title) {
    auto *page = new QWidget;
    page->setObjectName(objectName);
    auto *form = new QFormLayout(page);
    form->setContentsMargins(12, 12, 12, 12);
    form->setHorizontalSpacing(12);
    form->setVerticalSpacing(8);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::DontWrapRows);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    ui.tabWidget->addTab(page, title);
    return form;
  };
  QFormLayout *advancedForm = makeFormPage("tabAdvanced", "Advanced");
  QFormLayout *automationForm = makeFormPage("tabAutomation", "Automation");
  automationForm->addRow(securityNotice);

  auto *heartbeatLabel = new QLabel("Heartbeat URL:", this);
  heartbeatLabel->setToolTip(
      "Healthchecks.io, ntfy.sh, or any URL to ping on job completion.\n"
      "Use http:// or https:// only. On success the app sends GET to this "
      "URL; on failure it appends /fail.");
  mHeartbeatUrl = new QLineEdit(this);
  mHeartbeatUrl->setPlaceholderText("https://hc-ping.com/your-uuid or https://ntfy.sh/your-topic");
  mHeartbeatUrl->setAccessibleName("Heartbeat URL for monitoring");
  automationForm->addRow(heartbeatLabel, mHeartbeatUrl);
  auto *webhookLabel = new QLabel("Webhook URL:", this);
  webhookLabel->setToolTip(
      "Discord, Gotify, Shoutrrr, or any URL to POST a JSON status on "
      "job completion.\nUse http:// or https:// only. Payload includes task "
      "name, status, duration, bytes transferred, and error message (if any).");
  mWebhookUrl = new QLineEdit(this);
  mWebhookUrl->setPlaceholderText("https://discord.com/api/webhooks/... or https://gotify.example.com/message");
  mWebhookUrl->setAccessibleName("Webhook URL for notifications");
  automationForm->addRow(webhookLabel, mWebhookUrl);
  auto *nameTransformLabel = new QLabel("Name transform:", this);
  nameTransformLabel->setToolTip(
      "rclone --name-transform pattern (requires rclone >= 1.74).\n"
      "Example: lowercase or s/regex/replacement/");
  mNameTransform = new QLineEdit(this);
  mNameTransform->setPlaceholderText("lowercase, s/regex/replacement/, or blank to skip");
  mNameTransform->setAccessibleName("Name transform pattern");
  {
    auto caps = RcloneCapabilities::detect();
    if (!caps.hasNameTransform()) {
      mNameTransform->setDisabled(true);
      mNameTransform->setPlaceholderText("Requires rclone >= 1.74");
      nameTransformLabel->setEnabled(false);
    }
  }
  advancedForm->addRow(nameTransformLabel, mNameTransform);
  auto *preCommandLabel = new QLabel("Run before:", this);
  preCommandLabel->setToolTip("Shell command to run before the transfer starts.");
  mPreCommand = new QLineEdit(this);
  mPreCommand->setPlaceholderText("Command to run before the transfer");
  mPreCommand->setAccessibleName("Pre-job command");
  automationForm->addRow(preCommandLabel, mPreCommand);

  auto *postCommandLabel = new QLabel("Run after:", this);
  postCommandLabel->setToolTip("Shell command to run after the transfer finishes.");
  mPostCommand = new QLineEdit(this);
  mPostCommand->setPlaceholderText("Command to run after the transfer");
  mPostCommand->setAccessibleName("Post-job command");
  automationForm->addRow(postCommandLabel, mPostCommand);

  mRbBisync = ui.rbBisync;
  mRbBisync->setToolTip("Bidirectional sync between source and destination.");
  mRbBisync->setAccessibleName("Bisync operation");
  {
    auto caps = RcloneCapabilities::detect();
    if (!caps.hasBisync()) {
      mRbBisync->setDisabled(true);
      mRbBisync->setToolTip("Requires rclone >= 1.58 with bisync support.");
    }
  }
  auto *conflictLabel = new QLabel("On conflict:", this);
  conflictLabel->setToolTip(
      "How bisync should resolve conflicts when the same file changed "
      "on both sides.");
  mConflictResolve = new QComboBox(this);
  mConflictResolve->addItem("none (report only)", "none");
  mConflictResolve->addItem("newer wins", "newer");
  mConflictResolve->addItem("older wins", "older");
  mConflictResolve->addItem("larger wins", "larger");
  mConflictResolve->addItem("smaller wins", "smaller");
  mConflictResolve->addItem("path1 wins", "path1");
  mConflictResolve->addItem("path2 wins", "path2");
  mConflictResolve->setAccessibleName("Bisync conflict resolution strategy");
  conflictLabel->setVisible(false);
  mConflictResolve->setVisible(false);
  // Bisync's one extra choice sits beside the Bisync radio.
  auto *conflictRow = new QHBoxLayout();
  conflictRow->setContentsMargins(0, 0, 0, 0);
  conflictRow->addWidget(conflictLabel);
  conflictRow->addWidget(mConflictResolve, 1);
  conflictLabel->setBuddy(mConflictResolve);
  ui.gridLayout_5->addLayout(conflictRow, 3, 1);
  QObject::connect(mRbBisync, &QRadioButton::toggled, this,
                   [conflictLabel, this](bool checked) {
                     conflictLabel->setVisible(checked);
                     mConflictResolve->setVisible(checked);
                   });

  auto *backupDirLabel = new QLabel("Backup folder:", this);
  backupDirLabel->setToolTip(
      "rclone --backup-dir path. Use {date} for auto-dated folders.\n"
      "Example: remote:backups/{date}");
  mBackupDir = new QLineEdit(this);
  mBackupDir->setPlaceholderText("remote:backups/{date} or blank to skip");
  mBackupDir->setAccessibleName("Backup directory pattern");
  advancedForm->addRow(backupDirLabel, mBackupDir);

  auto *retainLabel = new QLabel("Keep backups:", this);
  retainLabel->setToolTip(
      "Maximum number of {date} backup-dir snapshots to keep after a "
      "successful transfer. 0 = keep all.");
  mBackupRetain = new QSpinBox(this);
  mBackupRetain->setMinimum(0);
  mBackupRetain->setMaximum(9999);
  mBackupRetain->setSpecialValueText("Keep all");
  mBackupRetain->setAccessibleName("Backup retention count");
  // A count doesn't need the full width of the path fields above it.
  mBackupRetain->setMinimumWidth(160);
  mBackupRetain->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  advancedForm->addRow(retainLabel, mBackupRetain);

  mWatchFolder = new QCheckBox("Watch local source and rerun on changes", this);
  mWatchFolder->setToolTip(
      "Saved upload tasks can watch the local source folder and rerun after "
      "filesystem changes settle.");
  mWatchFolder->setAccessibleName("Watch local source folder");
  if (mIsDownload) {
    mWatchFolder->setDisabled(true);
    mWatchFolder->setToolTip(
        "Watch-folder mode is available for upload tasks with a local source.");
  }
  automationForm->addRow(QString(), mWatchFolder);

  mVerifyAfter = new QCheckBox("Verify integrity after transfer", this);
  mVerifyAfter->setToolTip(
      "Run rclone check (or cryptcheck for crypt remotes) after a "
      "successful transfer to verify file integrity.");
  mVerifyAfter->setAccessibleName("Verify integrity after transfer");
  mVssSnapshot = new QCheckBox("Read locked files from a snapshot", this);
  mVssSnapshot->setAccessibleName("Read locked files from a snapshot");
#if !defined(Q_OS_WIN32)
  mVssSnapshot->hide();
#endif
  // One per row. Side by side, the second box touched the first one's label.
  advancedForm->addRow(QString(), mVerifyAfter);
  advancedForm->addRow(QString(), mVssSnapshot);
  QObject::connect(ui.textSource, &QLineEdit::textChanged, this,
                   &TransferDialog::updateSnapshotOption);
  for (QRadioButton *mode : {ui.rbCopy, ui.rbMove, ui.rbSync, ui.rbBisync}) {
    QObject::connect(mode, &QRadioButton::toggled, this,
                     &TransferDialog::updateSnapshotOption);
  }
  updateSnapshotOption();

  // The delete cap sits under the delete timing, the other Sync-only row.
  mDeleteCap = new QCheckBox("Delete at most", this);
  mDeleteCap->setAccessibleName("Cap how many files Sync deletes");
  mDeleteCapCount = new QSpinBox(this);
  mDeleteCapCount->setRange(0, 9999999);
  mDeleteCapCount->setAccessibleName("Most files Sync may delete");
  auto *capUnit = new QLabel("files, then stop", this);
  capUnit->setBuddy(mDeleteCapCount);
  auto *capRow = new QHBoxLayout();
  capRow->setContentsMargins(0, 0, 0, 0);
  capRow->addWidget(mDeleteCap);
  capRow->addWidget(mDeleteCapCount);
  capRow->addWidget(capUnit);
  capRow->addStretch();
  ui.gridLayout_5->removeWidget(ui.cbSyncDelete);
  auto *syncColumn = new QVBoxLayout();
  syncColumn->setContentsMargins(0, 0, 0, 0);
  syncColumn->addWidget(ui.cbSyncDelete);
  syncColumn->addLayout(capRow);
  ui.gridLayout_5->addLayout(syncColumn, 2, 1);
  QObject::connect(ui.rbSync, &QRadioButton::toggled, this,
                   &TransferDialog::updateDeleteCapOption);
  QObject::connect(mDeleteCap, &QCheckBox::toggled, this,
                   &TransferDialog::updateDeleteCapOption);
  updateDeleteCapOption();

  // The flags that decide how long a big run takes and how it stops, under
  // the counts and timeouts on the Transfer tab.
  {
    mEfficiency = std::make_unique<EfficiencyControls>();
    EfficiencyControls &e = *mEfficiency;
    auto *group = new QGroupBox("Efficiency", this);
    group->setObjectName("efficiencyGroup");
    auto *form = new QFormLayout(group);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    const auto describeField = [](QWidget *field, const QString &name,
                             const QString &tip) {
      field->setAccessibleName(name);
      field->setToolTip(tip);
      field->setAccessibleDescription(tip);
    };
    e.checkFirst =
        new QCheckBox("Check every file before transferring any", group);
    describeField(e.checkFirst, "Check every file first",
             "rclone --check-first. Everything to transfer is found before "
             "the first file starts, so checks don't compete with transfers "
             "and the time left is right from the start.");
    e.trackRenames = new QCheckBox(
        "Move renamed files on the destination instead of sending them again",
        group);
    describeField(e.trackRenames, "Track renames",
             "rclone --track-renames, for Sync. Needs a hash both ends share "
             "and a destination that can move or copy on the server.");
    e.orderBy = new QComboBox(group);
    e.orderBy->addItem("rclone's own order", QString());
    e.orderBy->addItem("Smallest first", "size,ascending");
    e.orderBy->addItem("Largest first", "size,descending");
    e.orderBy->addItem("By name", "name,ascending");
    e.orderBy->addItem("Oldest first", "modtime,ascending");
    e.orderBy->addItem("Newest first", "modtime,descending");
    describeField(e.orderBy, "Transfer order",
             "rclone --order-by. Sorting works best with every file checked "
             "first, since only files already found can be sorted.");
    e.maxDuration = new QLineEdit(group);
    e.maxDuration->setPlaceholderText("No limit, or 1h30m or 8h");
    describeField(e.maxDuration, "Stop after this long",
             "rclone --max-duration. No new file starts after this long. "
             "Write it in hours, minutes or seconds, such as 36h or 1h30m. "
             "This flag takes no days.");
    e.maxTransfer = new QLineEdit(group);
    e.maxTransfer->setPlaceholderText("No limit, or 750G");
    describeField(e.maxTransfer, "Stop after this much data",
             "rclone --max-transfer, such as Google Drive's 750G a day. A "
             "plain number is KiB. Add b, k, M or G for other units.");
    e.cutoffMode = new QComboBox(group);
    e.cutoffMode->addItem("Stop at once", QString());
    e.cutoffMode->addItem("Finish the files under way", "soft");
    e.cutoffMode->addItem("Don't start a file that won't fit", "cautious");
    describeField(e.cutoffMode, "How to stop at a limit",
             "rclone --cutoff-mode, for a stop by the time or data limit "
             "above.");
    e.partialSuffix = new QLineEdit(group);
    e.partialSuffix->setPlaceholderText(".partial");
    describeField(e.partialSuffix, "Partial file suffix",
             "rclone --partial-suffix: what a file's name ends in until it's "
             "fully written. Blank keeps rclone's own.");
    e.inplace =
        new QCheckBox("Write files in place, without a temporary name", group);
    describeField(e.inplace, "Write files in place",
             "rclone --inplace. Saves a rename, but a transfer that stops "
             "leaves a half-written file under the real name.");
    form->addRow(e.checkFirst);
    form->addRow(e.trackRenames);
    form->addRow("Order:", e.orderBy);
    form->addRow("Stop after:", e.maxDuration);
    form->addRow("Stop after data:", e.maxTransfer);
    form->addRow("At a limit:", e.cutoffMode);
    form->addRow("Partial suffix:", e.partialSuffix);
    form->addRow(e.inplace);
    ui.gridLayout_6->removeItem(ui.verticalSpacer_4);
    ui.gridLayout_6->addWidget(group, 14, 0, 1, 5);
    ui.gridLayout_6->addItem(ui.verticalSpacer_4, 15, 4);

    const auto refresh = [this]() {
      EfficiencyControls &c = *mEfficiency;
      c.trackRenames->setEnabled(ui.rbSync->isChecked());
      c.cutoffMode->setEnabled(!c.maxDuration->text().trimmed().isEmpty() ||
                               !c.maxTransfer->text().trimmed().isEmpty());
      c.partialSuffix->setEnabled(!c.inplace->isChecked());
    };
    QObject::connect(ui.rbSync, &QRadioButton::toggled, this, refresh);
    QObject::connect(e.maxDuration, &QLineEdit::textChanged, this, refresh);
    QObject::connect(e.maxTransfer, &QLineEdit::textChanged, this, refresh);
    QObject::connect(e.inplace, &QCheckBox::toggled, this, refresh);
    QObject::connect(e.maxDuration, &QLineEdit::textChanged, this,
                     &TransferDialog::clearValidation);
    QObject::connect(e.maxTransfer, &QLineEdit::textChanged, this,
                     &TransferDialog::clearValidation);
    refresh();
  }

  auto *profileLabel = new QLabel("Profile:", this);
  profileLabel->setToolTip(
      "Load saved rclone option defaults for this remote.");
  auto *profileCombo = new QComboBox(this);
  profileCombo->setAccessibleName("Operation profile");
  profileCombo->setToolTip(
      "Select a saved profile to auto-fill rclone flags for this remote.");
  profileCombo->addItem("(none)");
  {
    auto settings = GetSettings();
    settings->beginGroup("RemoteProfiles");
    for (const QString &key : settings->childKeys()) {
      profileCombo->addItem(key);
    }
    settings->endGroup();
  }
  auto *profileSaveBtn = new QPushButton("Save", this);
  profileSaveBtn->setToolTip(
      "Save the current Extra Options as a named profile.");
  profileSaveBtn->setAccessibleName("Save operation profile");
  auto *profileDeleteBtn = new QPushButton("Delete", this);
  profileDeleteBtn->setToolTip("Delete the selected profile.");
  profileDeleteBtn->setAccessibleName("Delete operation profile");
  profileDeleteBtn->setEnabled(false);

  auto *profileRow = new QHBoxLayout();
  profileRow->addWidget(profileLabel);
  profileRow->addWidget(profileCombo, 1);
  profileRow->addWidget(profileSaveBtn);
  profileRow->addWidget(profileDeleteBtn);
  // A profile fills Extra options, so it sits right under that field.
  profileRow->setContentsMargins(0, 0, 0, 0);
  profileLabel->setBuddy(profileCombo);
  ui.verticalLayout->insertLayout(ui.verticalLayout->indexOf(ui.textExtra) + 1,
                                  profileRow);

  QObject::connect(profileCombo, &QComboBox::currentTextChanged, this,
                   [this, profileCombo, profileDeleteBtn](const QString &name) {
                     profileDeleteBtn->setEnabled(
                         profileCombo->currentIndex() > 0);
                     if (profileCombo->currentIndex() <= 0)
                       return;
                     auto settings = GetSettings();
                     QString extra = settings
                                         ->value("RemoteProfiles/" + name)
                                         .toString();
                     if (!extra.isEmpty()) {
                       ui.textExtra->setText(extra);
                     }
                   });

  QObject::connect(profileSaveBtn, &QPushButton::clicked, this,
                   [this, profileCombo]() {
                     bool ok = false;
                     QString name = QInputDialog::getText(
                         this, "Save Profile", "Profile name:",
                         QLineEdit::Normal, profileCombo->currentText(), &ok);
                     if (!ok || name.trimmed().isEmpty())
                       return;
                     name = name.trimmed();
                     auto settings = GetSettings();
                     settings->setValue("RemoteProfiles/" + name,
                                        ui.textExtra->text().trimmed());
                     if (profileCombo->findText(name) < 0) {
                       profileCombo->addItem(name);
                     }
                     profileCombo->setCurrentText(name);
                   });

  QObject::connect(profileDeleteBtn, &QPushButton::clicked, this,
                   [profileCombo]() {
                     QString name = profileCombo->currentText();
                     if (name.isEmpty() || profileCombo->currentIndex() <= 0)
                       return;
                     auto settings = GetSettings();
                     settings->remove("RemoteProfiles/" + name);
                     profileCombo->removeItem(profileCombo->currentIndex());
                   });

  mValidation = new QLabel(this);
  UiPolish::SetValidationMessage(mValidation, QString(), QString());
  ui.gridLayout->addWidget(mValidation, 4, 0, 1, 2);
  QObject::connect(ui.textSource, &QLineEdit::textChanged, this,
                   &TransferDialog::clearValidation);
  QObject::connect(ui.textDest, &QLineEdit::textChanged, this,
                   &TransferDialog::clearValidation);
  QObject::connect(ui.textDescription, &QLineEdit::textChanged, this,
                   &TransferDialog::clearValidation);
  QObject::connect(ui.textBandwidth, &QLineEdit::textChanged, this,
                   &TransferDialog::clearValidation);

  QStyle *style = qApp->style();
  ui.buttonSourceFile->setIcon(UiPolish::FileIcon());
  ui.buttonSourceFolder->setIcon(style->standardIcon(QStyle::SP_DirIcon));
  ui.buttonDest->setIcon(style->standardIcon(QStyle::SP_DirIcon));

  ui.buttonDefaultSource->setIcon(style->standardIcon(QStyle::SP_DirHomeIcon));
  ui.buttonDefaultDest->setIcon(style->standardIcon(QStyle::SP_DirHomeIcon));
  ui.buttonSourceFile->setStyleSheet(QString());
  ui.buttonSourceFolder->setStyleSheet(QString());
  ui.buttonDefaultSource->setStyleSheet(QString());
  ui.buttonDest->setStyleSheet(QString());
  ui.buttonDefaultDest->setStyleSheet(QString());
  UiPolish::SetCompactToolButton(ui.buttonSourceFile, "Choose source file");
  UiPolish::SetCompactToolButton(ui.buttonSourceFolder, "Choose source folder");
  UiPolish::SetCompactToolButton(ui.buttonDefaultSource,
                                 "Use default source folder");
  UiPolish::SetCompactToolButton(ui.buttonDest, "Choose destination folder");
  UiPolish::SetCompactToolButton(ui.buttonDefaultDest,
                                 "Use default destination folder");

  if (!mIsEditMode) {
    QPushButton *dryRun =
        ui.buttonBox->addButton("Dry Run", QDialogButtonBox::AcceptRole);
    QPushButton *run =
        ui.buttonBox->addButton("Run", QDialogButtonBox::AcceptRole);
    UiPolish::SetPrimaryButton(run);
    dryRun->setToolTip(
        "Preview the transfer with --dry-run; no files are changed.");
    run->setToolTip("Start the transfer and apply changes.");
    dryRun->setAccessibleName("Preview transfer with dry run");
    run->setAccessibleName("Run transfer");
    QObject::connect(dryRun, &QPushButton::clicked, this,
                     [=]() { mDryRun = true; });
    // reset the flag in case a prior "Dry run" click was rejected by
    // validation and the user then clicks "Run"
    QObject::connect(run, &QPushButton::clicked, this,
                     [=]() { mDryRun = false; });
  }

  if (!mIsEditMode) {
    QPushButton *enqueue =
        ui.buttonBox->addButton("Enqueue", QDialogButtonBox::AcceptRole);
    enqueue->setToolTip(
        "Add to the staging queue for batch review instead of running now.");
    enqueue->setAccessibleName("Enqueue transfer for later");
    QObject::connect(enqueue, &QPushButton::clicked, this,
                     [this]() { mEnqueued = true; });
  }

  QPushButton *saveTask = ui.buttonBox->addButton(
      "Save Task", QDialogButtonBox::ButtonRole::ActionRole);
  mSaveTask = saveTask;
  saveTask->setToolTip("Save these settings as a reusable task.");
  saveTask->setAccessibleName("Save transfer as task");
  if (auto restore = ui.buttonBox->button(QDialogButtonBox::RestoreDefaults)) {
    restore->setToolTip("Restore recommended transfer defaults.");
  }

  UiPolish::SetDialogButtonBox(ui.buttonBox);

  QObject::connect(
      ui.buttonBox->button(QDialogButtonBox::RestoreDefaults),
      &QPushButton::clicked, this, [=]() {
        ui.cbSyncDelete->setCurrentIndex(0);
        // set combobox tooltips
        ui.cbSyncDelete->setItemData(0, "--delete-during", Qt::ToolTipRole);
        ui.cbSyncDelete->setItemData(1, "--delete-after", Qt::ToolTipRole);
        ui.cbSyncDelete->setItemData(2, "--delete-before", Qt::ToolTipRole);
        ui.checkSkipNewer->setChecked(false);
        ui.checkSkipExisting->setChecked(false);
        ui.checkCompare->setChecked(true);
        ui.cbCompare->setCurrentIndex(0);
        // set combobox tooltips
        ui.cbCompare->setItemData(0, "default", Qt::ToolTipRole);
        ui.cbCompare->setItemData(1, "--checksum", Qt::ToolTipRole);
        ui.cbCompare->setItemData(2, "--ignore-size", Qt::ToolTipRole);
        ui.cbCompare->setItemData(3, "--size-only", Qt::ToolTipRole);
        ui.cbCompare->setItemData(4, "--checksum --ignore-size",
                                  Qt::ToolTipRole);
        //      ui.checkVerbose->setChecked(false);
        ui.checkSameFilesystem->setChecked(false);
        ui.checkDontUpdateModified->setChecked(false);
        ui.spinTransfers->setValue(4);
        ui.spinCheckers->setValue(8);
        ui.textBandwidth->clear();
        ui.textMinSize->clear();
        ui.textMinAge->clear();
        ui.textMaxAge->clear();
        ui.spinMaxDepth->setValue(0);
        ui.spinConnectTimeout->setValue(60);
        ui.spinIdleTimeout->setValue(300);
        ui.spinRetries->setValue(3);
        ui.spinLowLevelRetries->setValue(10);
        ui.checkDeleteExcluded->setChecked(false);
        // On for new syncs: a scheduled sync whose source comes back empty
        // would otherwise delete the whole destination with nobody there.
        mDeleteCap->setChecked(true);
        mDeleteCapCount->setValue(100);
        ui.textExclude->clear();
        auto settings = GetSettings();
        if (isDownload) {
          // download
          ui.textExtra->setText(
              settings->value("Settings/defaultDownloadOptions").toString());
        } else {
          // upload
          ui.textExtra->setText(
              settings->value("Settings/defaultUploadOptions").toString());
        }
      });

  ui.buttonBox->button(QDialogButtonBox::RestoreDefaults)->click();

  QObject::connect(saveTask, &QPushButton::clicked, this, [=]() {
    // validate before saving task...
    if (ui.textDescription->text().trimmed().isEmpty()) {
      showValidation(ui.textDescription,
                     "Add a task name before saving this reusable transfer.");
      return;
    }
    // even though the below does not match the condition on the Run buttons
    // it SEEMS like blanking either one would be a problem, right?
    if (ui.textSource->text().trimmed().isEmpty()) {
      showValidation(ui.textSource, "Saved tasks need a source path.");
      return;
    }
    if (ui.textDest->text().trimmed().isEmpty()) {
      showValidation(ui.textDest, "Saved tasks need a destination path.");
      return;
    }
    if (!checkBandwidth(true) || !checkEfficiency() ||
        !checkMoreDestinations(true)) {
      return;
    }
    JobOptions *jobo = getJobOptions();
    ListOfJobOptions::getInstance()->Persist(jobo);
    // always close on save
    // if (mIsEditMode)
    this->close();
  });

  if (!mIsEditMode) {
    mPreview = new QPlainTextEdit(this);
    mPreview->setReadOnly(true);
    mPreview->setVisible(false);
    mPreview->setMaximumHeight(200);
    mPreview->setAccessibleName("Dry-run preview output");
    UiPolish::SetOutputView(mPreview, "Transfer preview");
    mPreviewButton = new QPushButton("Preview Changes", this);
    mPreviewButton->setToolTip(
        "Run with --dry-run to see what would change, without modifying "
        "any files.");
    auto *previewRow = new QHBoxLayout();
    previewRow->setContentsMargins(0, 0, 0, 0);
    previewRow->addWidget(mPreviewButton);
    previewRow->addStretch();
    ui.gridLayout->addLayout(previewRow, 5, 0, 1, 2);
    ui.gridLayout->addWidget(mPreview, 6, 0, 1, 2);
    QObject::connect(mPreviewButton, &QPushButton::clicked, this, [=]() {
      if (mIsDownload) {
        if (ui.textDest->text().trimmed().isEmpty()) {
          showValidation(ui.textDest,
                         "Choose a destination before previewing.");
          return;
        }
      } else {
        if (ui.textSource->text().trimmed().isEmpty()) {
          showValidation(ui.textSource,
                         "Choose a source before previewing.");
          return;
        }
      }
      if (!checkBandwidth(true) || !checkEfficiency()) {
        return;
      }
      mPreview->clear();
      mPreview->setVisible(true);
      mPreview->setPlainText("Running dry-run preview...");
      mPreviewButton->setEnabled(false);

      const QStringList command = getJobOptions()->getPreviewOptions();
      QStringList args = GetRcloneConf() + command;

      auto showOutput = [=](int code, const QByteArray &raw) {
            mPreviewButton->setEnabled(true);
            QStringList output;
            for (const QByteArray &line : raw.split('\n')) {
              QByteArray trimmed = line.trimmed();
              if (trimmed.isEmpty())
                continue;
              QJsonDocument doc = QJsonDocument::fromJson(trimmed);
              if (doc.isObject()) {
                QString msg = doc.object().value("msg").toString();
                if (!msg.isEmpty())
                  output << msg;
              } else {
                output << QString::fromUtf8(trimmed);
              }
            }
            if (output.isEmpty() && code == 0) {
              mPreview->setPlainText("No changes detected.");
            } else {
              mPreview->setPlainText(output.join('\n'));
            }
          };

      if (RemoteDaemon::IsEnabled()) {
        RemotePreview::Run(command, this, showOutput);
        return;
      }

      // The preview is a separate rclone, where a section's global.dry_run
      // would turn it into a real run.
      DryRunCheck::Run(
          command, QProcessEnvironment(), this,
          [this, args, showOutput](const QString &refusal) {
            if (!refusal.isEmpty()) {
              mPreviewButton->setEnabled(true);
              mPreview->setPlainText(refusal);
              return;
            }

            auto *proc = new QProcess(this);
            proc->setProcessChannelMode(QProcess::MergedChannels);
            UseRclonePassword(proc);
            proc->start(GetRclone(), args, QIODevice::ReadOnly);

            QObject::connect(
                proc,
                static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                    &QProcess::finished),
                this, [proc, showOutput](int code, QProcess::ExitStatus) {
                  proc->deleteLater();
                  showOutput(code, proc->readAll());
                });
          });
    });
  }

  QObject::connect(ui.buttonBox, &QDialogButtonBox::accepted, this,
                   &TransferDialog::acceptWithDeletionPreview);
  QObject::connect(ui.buttonBox, &QDialogButtonBox::rejected, this,
                   &QDialog::reject);

  QObject::connect(ui.buttonSourceFile, &QToolButton::clicked, this, [=]() {
    const QStringList files =
        QFileDialog::getOpenFileNames(this, "Choose files to upload");
    if (files.size() == 1) {
      clearSourceSelection();
      ui.textSource->setText(QDir::toNativeSeparators(files.first()));
    } else if (files.size() > 1 && !setSourceSelection(files)) {
      return;
    }
    if (!files.isEmpty()) {
      ui.textDest->setText(remote + ":" + path.path());
    }
  });

  QObject::connect(ui.buttonSourceFolder, &QToolButton::clicked, this, [=]() {
    auto settings = GetSettings();
    QString last_used_source_folder =
        (settings->value("Settings/lastUsedSourceFolder").toString());
    QString folder = QFileDialog::getExistingDirectory(
        this, "Choose folder to upload", last_used_source_folder,
        QFileDialog::ShowDirsOnly);
    if (!folder.isEmpty()) {
      // store new folder in lastUsedSourceFolder
      settings->setValue("Settings/lastUsedSourceFolder", folder);
      clearSourceSelection();
      ui.textSource->setText(QDir::toNativeSeparators(folder));
      if (!mIsEditMode) {
        ui.textDest->setText(remote + ":" +
                             path.filePath(QFileInfo(folder).fileName()));
      }
    }
  });

  QObject::connect(ui.buttonDefaultSource, &QToolButton::clicked, this, [=]() {
    auto settings = GetSettings();
    QString default_folder =
        (settings->value("Settings/defaultUploadDir").toString());
    // store default folder in lastUsedSourceFolder
    settings->setValue("Settings/lastUsedSourceFolder", default_folder);
    clearSourceSelection();
    ui.textSource->setText(QDir::toNativeSeparators(default_folder));
    if (!default_folder.isEmpty()) {
      ui.textDest->setText(remote + ":" +
                           path.filePath(QFileInfo(default_folder).fileName()));
    } else {
      ui.textDest->setText(remote + ":" + path.path());
    };
  });

  QObject::connect(ui.buttonDest, &QToolButton::clicked, this, [=]() {
    auto settings = GetSettings();
    QString last_used_dest_folder =
        (settings->value("Settings/lastUsedDestFolder").toString());
    QString folder = QFileDialog::getExistingDirectory(
        this, "Choose destination folder", last_used_dest_folder,
        QFileDialog::ShowDirsOnly);
    if (!folder.isEmpty()) {
      // store new folder in lastUsedDestFolder
      settings->setValue("Settings/lastUsedDestFolder", folder);
      if (isFolder && !mIsEditMode) {
        ui.textDest->setText(
            QDir::toNativeSeparators(folder + "/" + path.dirName()));
      } else {
        ui.textDest->setText(QDir::toNativeSeparators(folder));
      }
    }
  });

  QObject::connect(ui.buttonDefaultDest, &QToolButton::clicked, this, [=]() {
    auto settings = GetSettings();
    QString default_folder =
        (settings->value("Settings/defaultDownloadDir").toString());
    // store default_folder in lastUsedDestFolder
    settings->setValue("Settings/lastUsedDestFolder", default_folder);
    if (!default_folder.isEmpty()) {
      if (isFolder) {
        ui.textDest->setText(
            QDir::toNativeSeparators(default_folder + "/" + path.dirName()));
      } else {
        ui.textDest->setText(QDir::toNativeSeparators(default_folder));
      }
    } else {
      ui.textDest->setText("");
    };
  });

  auto settings = GetSettings();
  settings->beginGroup("Transfer");
  // The performance preset is an action, not a remembered setting: restoring a
  // stored index would fire the handler and overwrite the transfers, checkers
  // and bandwidth values ReadSettings is putting back.
  const bool presetBlocked = ui.cbPreset->blockSignals(true);
  ReadSettings(settings.get(), this);
  ui.cbPreset->setCurrentIndex(0);
  ui.cbPreset->blockSignals(presetBlocked);
  settings->endGroup();

  ui.buttonSourceFile->setVisible(!isDownload);
  ui.buttonSourceFolder->setVisible(!isDownload);
  ui.buttonDefaultSource->setVisible(!isDownload);

  ui.buttonDest->setVisible(isDownload);
  ui.buttonDefaultDest->setVisible(isDownload);

  if (RemoteDaemon::IsEnabled()) {
    // The local side of the transfer is the remote rclone's computer. The
    // folder pickers, the check afterwards and the folder watcher only see
    // this one.
    const QString typePath = QStringLiteral(
        "Type a path on the remote rclone's computer. The folder pickers "
        "only see this one.");
    for (QToolButton *button :
         {ui.buttonSourceFile, ui.buttonSourceFolder, ui.buttonDefaultSource,
          ui.buttonDest, ui.buttonDefaultDest}) {
      button->setEnabled(false);
      button->setToolTip(typePath);
    }
    for (QCheckBox *option : {mVerifyAfter, mWatchFolder}) {
      option->setEnabled(false);
      option->setToolTip(RemoteDaemon::LocalOnlyReason());
    }
  }

  // Info only - should not be edited
  // would be nice to display it only for Google Drive - todo
  ui.checkisDriveSharedWithMe->setDisabled(true);
  ui.checkisDriveSharedWithMe->setToolTip(
      "Inherited from the current Google Drive tab.");

  ui.checkisDriveSharedWithMe->setChecked(
      settings->value("Settings/driveShared", false).toBool());
  // always clear for new jobs
  ui.textDescription->clear();

  if (mIsEditMode && mJobOptions != nullptr) {
    // Both paths can be typed over, remote name included, and the folder
    // button on the local side picks that side only. The task keeps its id,
    // and its schedule runs it by name, so the schedule, the folder watch
    // and the history stay with it (kapitainsky#87, #143). The file and
    // default buttons are hidden: they build the other side from the
    // remote and folder a new transfer starts from, which an edit doesn't
    // have.
    ui.buttonSourceFile->setVisible(false);
    ui.buttonDefaultSource->setVisible(false);
    ui.buttonDefaultDest->setVisible(false);
    if (RemoteDaemon::IsEnabled()) {
      ui.buttonSourceFolder->setVisible(false);
      ui.buttonDest->setVisible(false);
    }
    putJobOptions();
    // A task saved before rclone 1.76.0 can hold a time it now refuses.
    checkBandwidth(false);
  } else {

    // set source and destination using defaults
    if (isDownload) {
      // download
      ui.textExtra->setText(
          settings->value("Settings/defaultDownloadOptions").toString());
      ui.textSource->setText(remote + ":" + path.path());
      QString folder;
      QString default_folder =
          (settings->value("Settings/defaultDownloadDir").toString());
      QString last_used_dest_folder =
          (settings->value("Settings/lastUsedDestFolder").toString());

      if (last_used_dest_folder.isEmpty()) {
        folder = default_folder;
      } else {
        folder = last_used_dest_folder;
      };

      if (!folder.isEmpty()) {
        if (isFolder) {
          ui.textDest->setText(
              QDir::toNativeSeparators(folder + "/" + path.dirName()));
        } else {
          ui.textDest->setText(QDir::toNativeSeparators(folder));
        }
      }

    } else {
      // upload
      ui.textExtra->setText(
          settings->value("Settings/defaultUploadOptions").toString());
      QString folder;
      QString default_folder =
          (settings->value("Settings/defaultUploadDir").toString());
      QString last_used_source_folder =
          (settings->value("Settings/lastUsedSourceFolder").toString());

      if (last_used_source_folder.isEmpty()) {
        folder = default_folder;
      } else {
        folder = last_used_source_folder;
      };

      // if upload initiated from drag and drop we dont use default upload
      // folder
      if (!isDrop) {
        ui.textSource->setText(QDir::toNativeSeparators(folder));
        if (!folder.isEmpty()) {
          ui.textDest->setText(remote + ":" +
                               path.filePath(QFileInfo(folder).fileName()));
        } else {
          ui.textDest->setText(remote + ":" + path.path());
        }
      } else {
        // when dropping to root folder
        if (path.path() == ".") {
          ui.textDest->setText(remote + ":");
        } else {
          ui.textDest->setText(remote + ":" + path.path());
        }
      };
    };
  }

  // Tall tabs scroll instead of stretching the dialog past the screen.
  UiPolish::MakeTabPagesScrollable(ui.tabWidget);
}

TransferDialog::~TransferDialog() {
  if (result() == QDialog::Accepted) {
    auto settings = GetSettings();
    settings->beginGroup("Transfer");
    WriteSettings(settings.get(), this);
    settings->remove("textSource");
    settings->remove("textDest");
    settings->remove("textDescription");
    settings->endGroup();
  }
  // a JobOptions created for a plain run is owned by nobody once the
  // dialog closes; saved tasks live in (and are owned by) the task list
  if (mJobOptions != nullptr && !mIsEditMode &&
      !ListOfJobOptions::getInstance()->getTasks().contains(mJobOptions)) {
    delete mJobOptions;
  }
}

void TransferDialog::setSource(const QString &path) {
  ui.textSource->setText(QDir::toNativeSeparators(path));
}

bool TransferDialog::setSourceSelection(const QStringList &localPaths) {
  QString parent;
  QVector<SelectionArguments::SelectionEntry> entries;
  if (!SelectionArguments::SplitLocalSelection(localPaths, &parent,
                                               &entries)) {
    showValidation(ui.textSource,
                   "Pick files and folders from one folder to upload them "
                   "together.");
    return false;
  }
  const SelectionArguments::FilterRules rules =
      SelectionArguments::BuildSelectionFilter(entries);
  if (!rules.valid) {
    showValidation(ui.textSource, rules.error);
    return false;
  }
  mSelectionArguments = rules.arguments;
  ui.textSource->setText(QDir::toNativeSeparators(parent));
  ui.textSource->setReadOnly(true);

  QStringList names;
  for (const auto &entry : entries) {
    names << (entry.isDirectory ? entry.name + "/" : entry.name);
  }
  if (!mSelectionLabel) {
    mSelectionLabel = new QLabel(ui.pathGroup);
    mSelectionLabel->setObjectName("sourceSelection");
    mSelectionLabel->setWordWrap(true);
    mSelectionLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    UiPolish::SetMuted(mSelectionLabel);
    ui.gridLayout_3->addWidget(mSelectionLabel, ui.gridLayout_3->rowCount(), 0,
                               1, ui.gridLayout_3->columnCount());
  }
  mSelectionLabel->setText(
      QString("%1 items from this folder: %2. Choose a folder to upload a "
              "whole folder instead.")
          .arg(entries.size())
          .arg(names.join(", ")));
  mSelectionLabel->setToolTip(names.join('\n'));
  mSelectionLabel->show();
  // A saved task would hold the folder without the picked items.
  if (mSaveTask) {
    mSaveTask->setEnabled(false);
    mSaveTask->setToolTip("A task saves a whole folder. Choose a folder to "
                          "save this as a task.");
  }
  return true;
}

void TransferDialog::clearSourceSelection() {
  if (mSelectionArguments.isEmpty()) {
    return;
  }
  mSelectionArguments.clear();
  ui.textSource->setReadOnly(false);
  if (mSelectionLabel) {
    mSelectionLabel->hide();
  }
  if (mSaveTask) {
    mSaveTask->setEnabled(true);
    mSaveTask->setToolTip("Save these settings as a reusable task.");
  }
}

bool TransferDialog::wouldDeleteAtDestination() const {
  // rclone sync removes destination files the source no longer has, and
  // with --delete-excluded whatever a filter skipped. Copy and Move take
  // that flag and delete nothing at the destination for it (measured on
  // v1.76.1).
  return ui.rbSync->isChecked() ||
         (ui.rbBisync->isChecked() && ui.checkDeleteExcluded->isChecked());
}

void TransferDialog::acceptWithDeletionPreview() {
  // The deletion preview runs rclone with this value too.
  if (!checkBandwidth(true) || !checkEfficiency()) {
    return;
  }
  // A dry run changes nothing, an edit is not a run, and a queued transfer
  // gets reviewed in the staging list before it goes anywhere.
  if (mDryRun || mIsEditMode || mEnqueued || mPreviewInFlight) {
    accept();
    return;
  }

  const bool remoteDaemon = RemoteDaemon::IsEnabled();
  const SyncPreview::Command previewed =
      ui.rbMove->isChecked()     ? SyncPreview::Command::Move
      : ui.rbCopy->isChecked()   ? SyncPreview::Command::Copy
      : ui.rbBisync->isChecked() ? SyncPreview::Command::Bisync
                                 : SyncPreview::Command::Sync;
  // rclone also reads options from its environment and from global.
  // options in a path. A remote rclone's environment isn't known here.
  // Files picked from one folder: the preview reads the same filter.
  const auto withSelection = [this](const QStringList &arguments) {
    return mSelectionArguments.isEmpty() || arguments.isEmpty()
               ? arguments
               : arguments.mid(0, 1) + mSelectionArguments + arguments.mid(1);
  };
  const QStringList options = withSelection(getJobOptions()->getOptions());
  const QProcessEnvironment around =
      remoteDaemon ? QProcessEnvironment()
                   : QProcessEnvironment::systemEnvironment();
  const QStringList given = SyncPreview::EffectiveArguments(options, around);
  // A Copy or Move is checked only for a delete cap, which can stand in a
  // remote's section of rclone.conf as well, so that waits for the config.
  const bool deletes = wouldDeleteAtDestination();
  if (!deletes && previewed != SyncPreview::Command::Copy &&
      previewed != SyncPreview::Command::Move) {
    accept();
    return;
  }

  // The preview lists every delete, cap or not, and the summary says when
  // the cap will stop the real run.
  // The summary reads the caps and flags from the options the check runs
  // with. Its Run button runs what the dialog holds then, so nothing that
  // changes them stays live while the check runs.
  QStringList command = withSelection(getJobOptions()->getPreviewOptions());
  if (!command.contains("--use-json-log")) {
    command << "--use-json-log";
  }
  command = command.mid(0, 1) + SyncPreview::DryRunExtras(previewed, given) +
            command.mid(1);
  const QStringList args = GetRcloneConf() + command;

  mPreviewInFlight = true;
  ui.buttonBox->setEnabled(false);
  auto locked = std::make_shared<QList<QPointer<QWidget>>>();
  for (QWidget *input : findChildren<QWidget *>()) {
    if (input->isEnabled() &&
        (qobject_cast<QAbstractButton *>(input) != nullptr ||
         qobject_cast<QLineEdit *>(input) != nullptr ||
         qobject_cast<QComboBox *>(input) != nullptr ||
         qobject_cast<QAbstractSpinBox *>(input) != nullptr ||
         qobject_cast<QPlainTextEdit *>(input) != nullptr ||
         qobject_cast<QTextEdit *>(input) != nullptr)) {
      input->setEnabled(false);
      locked->append(input);
    }
  }
  const auto unlock = [this, locked]() {
    mPreviewInFlight = false;
    ui.buttonBox->setEnabled(true);
    for (const QPointer<QWidget> &input : std::as_const(*locked)) {
      if (input) {
        input->setEnabled(true);
      }
    }
    locked->clear();
  };

  auto finish = [this, remoteDaemon, previewed, unlock](
                    int code, const QByteArray &raw,
                    const QStringList &planned) {
    unlock();

    const SyncPreview::Summary summary = SyncPreview::Parse(
        raw, 20, previewed, SyncPreview::FlagsIn(planned));
    if (code != 0 && !summary.deletesAnything()) {
      QString reason = summary.error;
      if (reason.isEmpty() && remoteDaemon) {
        // A remote rclone that couldn't be reached answers in plain text.
        reason = QString::fromUtf8(raw).trimmed().section(QChar('\n'), -1);
      }
      showValidation(ui.textSource,
                     reason.isEmpty()
                         ? QString("rclone could not check what would be "
                                   "deleted (exit %1).").arg(code)
                         : reason);
      return;
    }

    // The caps the run will use, from the cap field, the extra options or
    // the default options. The count is files: rclone logs a directory it
    // would remove as "remove directory", which the summary doesn't count.
    const JobOptions::DeleteCaps caps = JobOptions::DeleteCapsIn(planned);
    QStringList warnings = SyncPreview::CapWarnings(
        summary, caps.count, caps.bytes, [](qint64 bytes) {
          return GetNiceSize(static_cast<quint64>(bytes));
        });
    // A check that ended on an error may not have reached every file. A
    // bisync's dry run stops at --max-delete-size and its --max-delete
    // percentage the way the real run does.
    if (code != 0 && !summary.error.isEmpty()) {
      warnings.prepend(QString("The check ended early with an error, so it "
                               "may not list everything. rclone said \"%1\".")
                           .arg(summary.error));
    }

    // Nothing is removed and no cap can stop the run, so there is nothing
    // to warn about. A run that only replaces, renames or moves files can
    // still trip a cap with those moves.
    if (!summary.deletesAnything() && warnings.isEmpty()) {
      accept();
      return;
    }

    if (showDeletionSummary(summary, warnings)) {
      accept();
    }
  };

  const auto runPreview = [this, remoteDaemon, previewed, command, args,
                           options, around, finish,
                           unlock](const QJsonObject &config) {
    // The remotes' sections in the run's own rclone.conf count too.
    const QStringList planned =
        SyncPreview::EffectiveArguments(options, around, config);
    if (remoteDaemon) {
      // The paths are on the remote rclone's machine, so it runs the dry
      // run.
      RemotePreview::Run(
          command, this, [finish, planned](int code, const QByteArray &raw) {
            finish(code, raw, planned);
          });
      return;
    }

    auto *proc = new QProcess(this);
    proc->setProcessChannelMode(QProcess::MergedChannels);
    UseRclonePassword(proc);
    QProcessEnvironment environment = proc->processEnvironment();
    if (environment.isEmpty()) {
      environment = QProcessEnvironment::systemEnvironment();
    }
    proc->setProcessEnvironment(
        SyncPreview::DryRunEnvironment(environment, previewed, config));

    QObject::connect(proc, &QProcess::errorOccurred, this,
                     [this, proc, unlock](QProcess::ProcessError error) {
                       if (error != QProcess::FailedToStart) {
                         return;
                       }
                       proc->deleteLater();
                       unlock();
                       // Do not run a deleting sync we could not preview.
                       showValidation(ui.textSource,
                                      "Could not start rclone to check what "
                                      "would be deleted.");
                     });

    QObject::connect(
        proc,
        static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
            &QProcess::finished),
        this, [proc, finish, planned](int code, QProcess::ExitStatus) {
          const QByteArray raw = proc->readAll();
          proc->deleteLater();
          finish(code, raw, planned);
        });

    proc->start(GetRclone(), args, QIODevice::ReadOnly);
  };

  // The check is a separate rclone too, where a section's global.dry_run
  // would turn it into the real run with its delete caps taken off.
  const QString source = getJobOptions()->source;
  const QString dest = getJobOptions()->dest;
  DryRunCheck::RunWithConfig(
      command,
      remoteDaemon ? QProcessEnvironment()
                   : SyncPreview::DryRunEnvironment(
                         QProcessEnvironment::systemEnvironment(), previewed),
      this,
      [this, unlock, runPreview, deletes, previewed, options, around,
       remoteDaemon, source, dest](const QString &refusal,
                                   const QJsonObject &config) {
        // Copy and Move get the check for a delete cap in the options, the
        // environment or the config. A Move deletes a file it replaces and
        // counts it, and either can delete an older copy in the backup, so
        // a cap can stop them partway (measured on v1.76.1). A Move that
        // only renames files can't reach one. A config rclone can't read
        // leaves only the caps it was given.
        if (!deletes) {
          const JobOptions::DeleteCaps caps = JobOptions::DeleteCapsIn(
              SyncPreview::EffectiveArguments(options, around, config));
          const bool capped =
              (caps.count >= 0 || caps.bytes >= 0) &&
              (previewed != SyncPreview::Command::Move || remoteDaemon ||
               !SyncPreview::MoveOnlyRenames(source, dest, config));
          if (!capped) {
            unlock();
            accept();
            return;
          }
        }
        if (refusal.isEmpty()) {
          runPreview(config);
          return;
        }
        unlock();
        showValidation(ui.textSource, refusal);
      });
}

bool TransferDialog::showDeletionSummary(const SyncPreview::Summary &summary,
                                         const QStringList &warnings) {
  // --backup-dir or --suffix moves removed files aside instead. Usually
  // that's all of them, but a sync can do both. With neither, the summary
  // is only here for a cap warning about moves the run makes.
  const bool moves = summary.toBackup > 0;
  const bool deletes = summary.toDelete > summary.toBackup;
  const bool removes = summary.deletesAnything();
  QDialog dialog(this);
  dialog.setWindowTitle(SyncPreview::DeletionTitle(summary));
  UiPolish::SetWindowDefaults(&dialog, QSize(560, 380));
  auto *layout = new QVBoxLayout(&dialog);
  layout->setContentsMargins(12, 12, 12, 12);
  layout->setSpacing(8);

  auto *headline = new QLabel(SyncPreview::Headline(summary), &dialog);
  headline->setTextFormat(Qt::PlainText);
  headline->setWordWrap(true);
  layout->addWidget(headline);

  auto *detail = new QLabel(&dialog);
  detail->setTextFormat(Qt::PlainText);
  detail->setWordWrap(true);
  detail->setText(
      removes ? SyncPreview::RemovalDetail(
                    summary, GetNiceSize(
                                 static_cast<quint64>(summary.deleteBytes)))
              : SyncPreview::NoDeleteDetail(summary));
  UiPolish::SetMuted(detail);
  layout->addWidget(detail);

  if (removes) {
    auto *list = new QPlainTextEdit(&dialog);
    list->setReadOnly(true);
    list->setPlainText(summary.deletions.join('\n'));
    UiPolish::SetOutputView(list, SyncPreview::RemovalListTitle(summary));
    layout->addWidget(list, 1);
  }

  if (summary.moreDeletions > 0) {
    auto *more = new QLabel(
        QString("...and %1 more.").arg(summary.moreDeletions), &dialog);
    UiPolish::SetMuted(more);
    layout->addWidget(more);
  }

  for (const QString &warning : warnings) {
    auto *label = new QLabel(&dialog);
    label->setTextFormat(Qt::PlainText);
    UiPolish::SetValidationMessage(label, "warning", warning);
    layout->addWidget(label);
  }
  if (!removes) {
    layout->addStretch(1); // no list to take up the height
  }

  auto *buttons = new QDialogButtonBox(&dialog);
  QPushButton *cancel =
      buttons->addButton("Cancel", QDialogButtonBox::RejectRole);
  const QString command = SyncPreview::CommandName(summary.command);
  QPushButton *run =
      buttons->addButton("Run " + command, QDialogButtonBox::AcceptRole);
  UiPolish::SetDialogButtonBox(buttons);
  UiPolish::SetPrimaryButton(run);
  cancel->setToolTip("Go back to the transfer options without running.");
  const QString theRun = "Run the " + command.toLower();
  run->setToolTip(!removes   ? theRun + "."
                  : !moves   ? theRun + ", deleting the files listed above."
                  : !deletes ? theRun + ", moving the files listed above "
                                        "into the backup."
                             : theRun + ", deleting or moving the files "
                                        "listed above.");
  layout->addWidget(buttons);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog,
                   &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog,
                   &QDialog::reject);

  return dialog.exec() == QDialog::Accepted;
}

namespace {
// Remote name to backend type, shared by every transfer dialog in the
// process. Populated once, and only from a probe that actually succeeded.
QHash<QString, QString> gRemoteTypes;
bool gRemoteTypesLoaded = false;
bool gRemoteTypesLoading = false;

// "remote:path" -> "remote". Empty for a local path, which can never be a
// server-side copy.
QString RemoteNameOf(const QString &path) {
  const QString trimmed = path.trimmed();
  const int colon = trimmed.indexOf(QChar(':'));
  if (colon <= 0) {
    return QString();
  }
#ifdef Q_OS_WIN
  // A Windows drive letter is not a remote. Elsewhere a one-character remote
  // name is perfectly legal, so this must not apply.
  if (colon == 1) {
    return QString();
  }
#endif
  return trimmed.left(colon);
}

// The backend `rclone backend features` is asked about for a path: the
// remote's name, an on-the-fly ":type,option=value" backend, or ":local".
QString MetadataBackendOf(const QString &path) {
  const QString trimmed = path.trimmed();
  if (trimmed.startsWith(QChar(':'))) {
    const qsizetype end = trimmed.indexOf(QChar(':'), 1);
    return end > 1 ? trimmed.left(end) : QStringLiteral(":local");
  }
  const QString remote = RemoteNameOf(trimmed);
  return remote.isEmpty() ? QStringLiteral(":local") : remote;
}

QString MetadataBackendLabel(const QString &backend) {
  return backend == QLatin1String(":local") ? QStringLiteral("The local disk")
                                            : backend;
}

// Backends with a features query on the way, so typing more of a path
// doesn't start another rclone for the same one.
QSet<QString> gMetadataProbes;
} // namespace

void TransferDialog::refreshServerSideOption() {
  mServerSideOffered = false;
  const QString sourceRemote = RemoteNameOf(ui.textSource->text());
  const QString destRemote = RemoteNameOf(ui.textDest->text());
  if (sourceRemote.isEmpty() || destRemote.isEmpty() ||
      sourceRemote == destRemote) {
    // One end is local, or both are the same remote: rclone handles that
    // server-side already without the flag.
    ui.checkServerSide->setVisible(false);
    return;
  }

  if (!gRemoteTypesLoaded) {
    startRemoteTypesProbe();
    ui.checkServerSide->setVisible(false);
    return;
  }

  const QString sourceType = gRemoteTypes.value(sourceRemote);
  const QString destType = gRemoteTypes.value(destRemote);
  const bool sameProvider = !sourceType.isEmpty() && sourceType == destType;
  mServerSideOffered = sameProvider;
  ui.checkServerSide->setVisible(sameProvider);
  if (sameProvider) {
    ui.checkServerSide->setToolTip(
        QString("Both ends are %1 remotes, so the provider can copy between "
                "them directly instead of pulling every byte through this "
                "machine.")
            .arg(sourceType));
  }
}

void TransferDialog::startRemoteTypesProbe() {
  if (gRemoteTypesLoaded || gRemoteTypesLoading) {
    return;
  }
  gRemoteTypesLoading = true;

  // This used to be a blocking waitForFinished(5000) called straight from the
  // textChanged handler, so the first keystroke in a path field could freeze
  // the window for five seconds.
  auto *probe = new QProcess();
  UseRclonePassword(probe);
  const QPointer<TransferDialog> dialog(this);

  QObject::connect(
      probe, &QProcess::finished, probe,
      [probe, dialog](int exitCode, QProcess::ExitStatus exitStatus) {
        gRemoteTypesLoading = false;
        if (exitStatus == QProcess::NormalExit && exitCode == 0) {
          for (const RemoteListParser::Remote &remote :
               RemoteListParser::ParseJson(probe->readAllStandardOutput())) {
            gRemoteTypes.insert(remote.name, remote.type);
          }
          // Only a successful read is remembered. Marking it loaded before
          // the probe ran meant one slow or password-locked config hid the
          // option for the rest of the session, with nothing said.
          gRemoteTypesLoaded = true;
        }
        probe->deleteLater();
        if (dialog) {
          dialog->refreshServerSideOption();
        }
      });

  QObject::connect(probe, &QProcess::errorOccurred, probe,
                   [probe, dialog](QProcess::ProcessError processError) {
                     if (processError != QProcess::FailedToStart) {
                       return; // finished() still arrives for the rest
                     }
                     gRemoteTypesLoading = false;
                     probe->deleteLater();
                     if (dialog) {
                       dialog->refreshServerSideOption();
                     }
                   });

  QStringList args;
  args << "listremotes" << GetRcloneConf() << "--json"
       << "--ask-password=false";
  probe->start(GetRclone(), args, QIODevice::ReadOnly);
}

void TransferDialog::refreshMetadataOption() {
  const QString what = "Copies permissions, owner and extra timestamps with "
                       "each file (rclone --metadata).";
  const QString source = ui.textSource->text().trimmed();
  const QString dest = ui.textDest->text().trimmed();
  if (source.isEmpty() || dest.isEmpty()) {
    mMetadataProbe.clear();
    mPreserveMetadata->setEnabled(false);
    mPreserveMetadata->setToolTip(what +
                                  " Pick a source and destination first.");
    return;
  }

  const QString from = MetadataBackendOf(source);
  const QString to = MetadataBackendOf(dest);
  const QString probe = from + QChar('\n') + to;
  mMetadataProbe = probe;
  BackendFeatureCache &cache = BackendFeatureCache::instance();
  if (!cache.has(from) || !cache.has(to)) {
    // Disabled while rclone is asked, but a tick from a saved task stays.
    mPreserveMetadata->setEnabled(false);
    mPreserveMetadata->setToolTip(what +
                                  " Checking whether both ends support it.");
    const QPointer<TransferDialog> dialog(this);
    for (const QString &backend : {from, to}) {
      if (cache.has(backend) || gMetadataProbes.contains(backend)) {
        continue;
      }
      gMetadataProbes.insert(backend);
      BackendFeatureCache::queryAsync(
          backend, [dialog, backend](const BackendFeatures &) {
            gMetadataProbes.remove(backend);
            if (dialog) {
              dialog->refreshMetadataOption();
            }
          });
    }
    return;
  }

  const BackendFeatures reads = cache.get(from);
  const BackendFeatures writes = cache.get(to);
  if (!reads.queried || !writes.queried) {
    mPreserveMetadata->setEnabled(false);
    mPreserveMetadata->setToolTip(
        what + QString(" rclone couldn't say whether %1 supports it.")
                   .arg(MetadataBackendLabel(reads.queried ? to : from)));
    return;
  }
  QString missing;
  if (!reads.readMetadata) {
    missing = QString(" %1 can't read metadata.").arg(MetadataBackendLabel(from));
  } else if (!writes.writeMetadata) {
    missing = QString(" %1 can't write metadata.").arg(MetadataBackendLabel(to));
  }
  if (!missing.isEmpty()) {
    mPreserveMetadata->setChecked(false);
    mPreserveMetadata->setEnabled(false);
    mPreserveMetadata->setToolTip(what + missing);
    return;
  }
  mPreserveMetadata->setEnabled(true);
  mPreserveMetadata->setToolTip(what + " Both ends support it.");
}

void TransferDialog::refreshExcludeExplanation() {
  if (!mExcludeExplanation) {
    return;
  }

  const QString patterns = ui.textExclude->toPlainText();
  if (mRemoveQuotes) {
    mRemoveQuotes->setVisible(FilterPattern::AnyQuoted(patterns));
  }
  const QStringList lines = FilterPattern::DescribeAll(patterns);
  const bool deleting =
      ui.checkDeleteExcluded->isChecked() && wouldDeleteAtDestination();

  if (lines.isEmpty()) {
    mExcludeExplanation->setText(
        deleting ? QString("Delete excluded is on, but no patterns are set, "
                           "so nothing extra will be removed.")
                 : QString("Patterns match at any depth unless they start "
                           "with a slash."));
    UiPolish::SetMuted(mExcludeExplanation);
    return;
  }

  QString text;
  if (deleting) {
    // Not a warning about the exclude itself: about what it now deletes.
    text = QString("Delete excluded is on, so anything these patterns match "
                   "is REMOVED from the destination, not just skipped:\n");
  }
  text += lines.join(QChar('\n'));

  mExcludeExplanation->setText(text);
  if (deleting) {
    UiPolish::SetNotice(mExcludeExplanation, text);
  } else {
    UiPolish::SetMuted(mExcludeExplanation);
  }
}

QString TransferDialog::getMode() const {
  if (ui.rbCopy->isChecked()) {
    return "Copy";
  } else if (ui.rbMove->isChecked()) {
    return "Move";
  } else if (ui.rbSync->isChecked()) {
    return "Sync";
  } else if (mRbBisync->isChecked()) {
    return "Bisync";
  }

  return QString();
}

QString TransferDialog::getSource() const { return ui.textSource->text(); }

void TransferDialog::updateSnapshotOption() {
  if (!mVssSnapshot) {
    return;
  }
  const QString about = QStringLiteral(
      "Windows makes a shadow copy of the source drive before the job "
      "starts, so files another program has open, like an Outlook data "
      "file or a database, still get copied. Windows asks for "
      "administrator approval each time the job starts, and the snapshot "
      "is deleted when the job ends.");
  QString reason =
      RemoteDaemon::IsEnabled()
          ? RemoteDaemon::LocalOnlyReason()
          : VssSnapshot::UnavailableReason(ui.textSource->text().trimmed());
  if (reason.isEmpty() && !ui.rbCopy->isChecked() &&
      !ui.rbSync->isChecked()) {
    reason = QStringLiteral(
        "Snapshots work with Copy and Sync. Move and Bisync change the "
        "source, and a snapshot can't be changed.");
  }
  mVssSnapshot->setEnabled(reason.isEmpty());
  mVssSnapshot->setToolTip(reason.isEmpty() ? about
                                            : reason + "\n\n" + about);
}

void TransferDialog::updateDeleteCapOption() {
  if (!mDeleteCap) {
    return;
  }
  const bool sync = ui.rbSync->isChecked();
  mDeleteCap->setEnabled(sync);
  mDeleteCapCount->setEnabled(sync && mDeleteCap->isChecked());
  const QString about = QStringLiteral(
      "--max-delete: rclone deletes up to this many files at the "
      "destination, then stops the sync with an error. It keeps a source "
      "that comes back empty, like an unplugged drive or an expired login, "
      "from wiping the destination while nobody is watching.");
  mDeleteCap->setToolTip(
      sync ? about
           : QStringLiteral(
                 "This sets the cap for Sync. For Copy or Move, put "
                 "--max-delete in the extra options. rclone counts the files "
                 "a Move replaces, and older copies that either one replaces "
                 "in a backup.\n\n") +
                 about);
  mDeleteCapCount->setToolTip(about);
}

int TransferDialog::deleteCapValue() const {
  if (!mDeleteCap || !ui.rbSync->isChecked() || !mDeleteCap->isChecked()) {
    return -1;
  }
  return mDeleteCapCount->value();
}

QString TransferDialog::getDest() const { return ui.textDest->text(); }

void TransferDialog::clearValidation() {
  UiPolish::SetValidationMessage(mValidation, QString(), QString());
  UiPolish::SetFieldState(ui.textSource, QString());
  UiPolish::SetFieldState(ui.textDest, QString());
  UiPolish::SetFieldState(ui.textDescription, QString());
  UiPolish::SetFieldState(ui.textBandwidth, QString());
  if (mEfficiency) {
    UiPolish::SetFieldState(mEfficiency->maxDuration, QString());
    UiPolish::SetFieldState(mEfficiency->maxTransfer, QString());
  }
  if (mMoreDests) {
    UiPolish::SetFieldState(mMoreDests, QString());
  }
}

QStringList TransferDialog::moreDestinations() const {
  QStringList more;
  for (const QString &line : mMoreDests->toPlainText().split(QChar('\n'))) {
    const QString trimmed = line.trimmed();
    if (!trimmed.isEmpty()) {
      more << trimmed;
    }
  }
  return more;
}

bool TransferDialog::checkMoreDestinations(bool saving) {
  const QStringList more = moreDestinations();
  if (more.isEmpty() || !mMoreDests->isEnabled()) {
    return true;
  }
  if (!saving) {
    showValidation(mMoreDests,
                   "More destinations run from a saved task. Save this as a "
                   "task, then run it from the task list.");
    return false;
  }
  // rclone only takes a backup folder on the same remote as the
  // destination, so that run would fail before it started.
  const QString backup = mBackupDir ? mBackupDir->text().trimmed() : QString();
  if (!backup.isEmpty()) {
    for (const QString &destination : more) {
      if (TaskRemoteName(destination) != TaskRemoteName(backup)) {
        showValidation(
            mMoreDests,
            QString("rclone keeps a backup folder on the same remote as the "
                    "destination, so %1 can't use %2.")
                .arg(destination, backup));
        return false;
      }
    }
  }
  return true;
}

bool TransferDialog::checkEfficiency() {
  // --max-duration is a plain time.Duration in rclone, not the fs.Duration
  // that takes 1d or a bare number of seconds.
  const QString duration = mEfficiency->maxDuration->text().trimmed();
  qint64 nanoseconds = 0;
  if (!duration.isEmpty() &&
      !RcloneNumber::ParseGoDuration(duration, &nanoseconds)) {
    showValidation(mEfficiency->maxDuration,
                   QStringLiteral("rclone won't accept \"%1\" as a time "
                                  "limit. Use something like 90m, 8h or 36h.")
                       .arg(duration));
    return false;
  }
  const QString size = mEfficiency->maxTransfer->text().trimmed();
  qint64 bytes = 0;
  if (!size.isEmpty() &&
      RcloneNumber::ParseSize(size, &bytes) != RcloneNumber::SizeError::None) {
    showValidation(mEfficiency->maxTransfer,
                   QStringLiteral("rclone won't accept \"%1\" as a data "
                                  "limit. Use a size like 750G or 10M.")
                       .arg(size));
    return false;
  }
  return true;
}

bool TransferDialog::checkBandwidth(bool focus) {
  const QString problem =
      BwlimitTimetable::Problem(ui.textBandwidth->text().trimmed());
  if (problem.isEmpty()) {
    return true;
  }
  const QString message =
      QStringLiteral("rclone won't accept this bandwidth limit. %1")
          .arg(problem);
  if (focus) {
    showValidation(ui.textBandwidth, message);
  } else {
    clearValidation();
    UiPolish::SetFieldState(ui.textBandwidth, "error");
    UiPolish::SetValidationMessage(mValidation, "error", message);
  }
  return false;
}

void TransferDialog::showValidation(QWidget *field, const QString &message) {
  clearValidation();
  UiPolish::SetFieldState(field, "error");
  UiPolish::SetValidationMessage(mValidation, "error", message);
  if (field) {
    // A field on a tab the user isn't looking at gets its tab shown first.
    UiPolish::ShowTabContaining(ui.tabWidget, field);
    field->setFocus(Qt::OtherFocusReason);
  }
}

QStringList TransferDialog::getOptions() {
  JobOptions *jobo = getJobOptions();
  QStringList newWay = jobo->getOptions();
  return newWay;
}

/*
 * Apply the displayed/edited values on the UI to the
 * JobOptions object.
 *
 * This needs to be edited whenever options are added or changed.
 */
JobOptions *TransferDialog::getJobOptions() {
  if (mJobOptions == nullptr)
    mJobOptions = new JobOptions(mIsDownload);

  if (ui.rbCopy->isChecked()) {
    mJobOptions->operation = JobOptions::Copy;
    mJobOptions->sync = false;
  } else if (ui.rbMove->isChecked()) {
    mJobOptions->operation = JobOptions::Move;
    mJobOptions->sync = false;
  } else if (ui.rbSync->isChecked()) {
    mJobOptions->operation = JobOptions::Sync;
  } else if (mRbBisync->isChecked()) {
    mJobOptions->operation = JobOptions::Bisync;
    mJobOptions->sync = false;
  }

  mJobOptions->dryRun = mDryRun;

  if (ui.rbSync->isChecked()) {
    mJobOptions->sync = true;
    switch (ui.cbSyncDelete->currentIndex()) {
    case 0:
      mJobOptions->syncTiming = JobOptions::During;
      break;
    case 1:
      mJobOptions->syncTiming = JobOptions::After;
      break;
    case 2:
      mJobOptions->syncTiming = JobOptions::Before;
      break;
    default:
      break;
    }
  }

  mJobOptions->skipNewer = ui.checkSkipNewer->isChecked();
  mJobOptions->skipExisting = ui.checkSkipExisting->isChecked();

  if (ui.checkCompare->isChecked()) {
    mJobOptions->compare = true;
    switch (ui.cbCompare->currentIndex()) {
    case 0:
      mJobOptions->compareOption = JobOptions::SizeAndModTime;
      break;
    case 1:
      mJobOptions->compareOption = JobOptions::Checksum;
      break;
    case 2:
      mJobOptions->compareOption = JobOptions::IgnoreSize;
      break;
    case 3:
      mJobOptions->compareOption = JobOptions::SizeOnly;
      break;
    case 4:
      mJobOptions->compareOption = JobOptions::ChecksumIgnoreSize;
      break;
    default:
      break;
    }
  } else {
    mJobOptions->compare = false;
  };

  //    mJobOptions->verbose = ui.checkVerbose->isChecked();
  mJobOptions->sameFilesystem = ui.checkSameFilesystem->isChecked();
  mJobOptions->dontUpdateModified = ui.checkDontUpdateModified->isChecked();

  mJobOptions->transfers = ui.spinTransfers->text();
  mJobOptions->checkers = ui.spinCheckers->text();
  mJobOptions->bandwidth = ui.textBandwidth->text().trimmed();
  mJobOptions->minSize = ui.textMinSize->text();
  mJobOptions->minAge = ui.textMinAge->text();
  mJobOptions->maxAge = ui.textMaxAge->text();
  mJobOptions->maxDepth = ui.spinMaxDepth->value();

  mJobOptions->connectTimeout = ui.spinConnectTimeout->text();
  mJobOptions->idleTimeout = ui.spinIdleTimeout->text();
  mJobOptions->retries = ui.spinRetries->text();
  mJobOptions->lowLevelRetries = ui.spinLowLevelRetries->text();
  mJobOptions->deleteExcluded = ui.checkDeleteExcluded->isChecked();
  // Not isVisible(): exec() hides the dialog before returning, and the
  // control lives on a tab that is usually not the current one, so both make
  // isVisible() false while the option is genuinely on offer. This tracks
  // whether it was offered, which is also what makes a tick stale when the
  // user edits a path afterwards.
  mJobOptions->serverSideAcrossConfigs =
      mServerSideOffered && ui.checkServerSide->isChecked();
  mJobOptions->preserveMetadata = mPreserveMetadata->isChecked();

  mJobOptions->excluded = ui.textExclude->toPlainText().trimmed();
  mJobOptions->extra = ui.textExtra->text().trimmed();

  mJobOptions->source = ui.textSource->text();
  mJobOptions->dest = ui.textDest->text();
  mJobOptions->moreDests = moreDestinations();
  mJobOptions->isFolder = mIsFolder;

  mJobOptions->description = ui.textDescription->text();
  //   auto settings = GetSettings();
  //   mJobOptions->DriveSharedWithMe = settings->value("Settings/driveShared",
  //   false).toBool();

  mJobOptions->DriveSharedWithMe = ui.checkisDriveSharedWithMe->isChecked();
  mJobOptions->heartbeatUrl = mHeartbeatUrl->text().trimmed();
  mJobOptions->nameTransform = mNameTransform->text().trimmed();
  mJobOptions->preCommand = mPreCommand->text().trimmed();
  mJobOptions->postCommand = mPostCommand->text().trimmed();
  mJobOptions->webhookUrl = mWebhookUrl->text().trimmed();
  bool hasHooks = !mJobOptions->preCommand.isEmpty() ||
                  !mJobOptions->postCommand.isEmpty();
  if (hasHooks) {
    mJobOptions->hooksTrusted = true;
  }
  mJobOptions->watchFolder =
      mWatchFolder->isChecked() && mJobOptions->jobType == JobOptions::Upload;
  mJobOptions->backupDir = mBackupDir->text().trimmed();
  mJobOptions->backupRetainCount = mBackupRetain->value();
  mJobOptions->conflictResolve =
      mConflictResolve->currentData().toString();
  mJobOptions->verifyAfterTransfer = mVerifyAfter->isChecked();
  mJobOptions->vssSnapshot =
      mVssSnapshot->isChecked() && mVssSnapshot->isEnabled();
  mJobOptions->maxDelete = deleteCapValue();
  mJobOptions->checkFirst = mEfficiency->checkFirst->isChecked();
  mJobOptions->trackRenames = mEfficiency->trackRenames->isChecked();
  mJobOptions->orderBy = mEfficiency->orderBy->currentData().toString();
  mJobOptions->maxDuration = mEfficiency->maxDuration->text().trimmed();
  mJobOptions->maxTransfer = mEfficiency->maxTransfer->text().trimmed();
  mJobOptions->cutoffMode = mEfficiency->cutoffMode->currentData().toString();
  mJobOptions->partialSuffix = mEfficiency->partialSuffix->text().trimmed();
  mJobOptions->inplace = mEfficiency->inplace->isChecked();

  return mJobOptions;
}

/*
 * Apply the JobOptions object to the displayed widget values.
 *
 * It could be "better" to use a two-way binding mechanism, but
 * if used that should be global to the app; and anyway doing
 * it this old primitive way makes it easier when the user wants
 * to not save changes...
 */
void TransferDialog::putJobOptions() {
  // A task with no operation saved falls back to Copy, since unchecking
  // the others leaves the mode remembered from the last transfer selected.
  ui.rbCopy->setChecked(mJobOptions->operation == JobOptions::Copy ||
                        mJobOptions->operation == JobOptions::UnknownOp);
  ui.rbMove->setChecked(mJobOptions->operation == JobOptions::Move);
  ui.rbSync->setChecked(mJobOptions->operation == JobOptions::Sync);
  mRbBisync->setChecked(mJobOptions->operation == JobOptions::Bisync);

  mDryRun = mJobOptions->dryRun;
  ui.rbSync->setChecked(mJobOptions->sync);

  ui.cbSyncDelete->setCurrentIndex((int)mJobOptions->syncTiming);
  // set combobox tooltips
  ui.cbSyncDelete->setItemData(0, "--delete-during", Qt::ToolTipRole);
  ui.cbSyncDelete->setItemData(1, "--delete-after", Qt::ToolTipRole);
  ui.cbSyncDelete->setItemData(2, "--delete-before", Qt::ToolTipRole);

  ui.checkSkipNewer->setChecked(mJobOptions->skipNewer);
  ui.checkSkipExisting->setChecked(mJobOptions->skipExisting);

  ui.checkCompare->setChecked(mJobOptions->compare);

  ui.cbCompare->setCurrentIndex(mJobOptions->compareOption);
  // set combobox tooltips
  ui.cbCompare->setItemData(0, "default", Qt::ToolTipRole);
  ui.cbCompare->setItemData(1, "--checksum", Qt::ToolTipRole);
  ui.cbCompare->setItemData(2, "--ignore-size", Qt::ToolTipRole);
  ui.cbCompare->setItemData(3, "--size-only", Qt::ToolTipRole);
  ui.cbCompare->setItemData(4, "--checksum --ignore-size", Qt::ToolTipRole);
  // ui.checkVerbose->setChecked(mJobOptions->verbose);
  ui.checkSameFilesystem->setChecked(mJobOptions->sameFilesystem);
  ui.checkDontUpdateModified->setChecked(mJobOptions->dontUpdateModified);

  ui.spinTransfers->setValue(mJobOptions->transfers.toInt());
  ui.spinCheckers->setValue(mJobOptions->checkers.toInt());
  ui.textBandwidth->setText(mJobOptions->bandwidth);
  ui.textMinSize->setText(mJobOptions->minSize);
  ui.textMinAge->setText(mJobOptions->minAge);
  ui.textMaxAge->setText(mJobOptions->maxAge);
  ui.spinMaxDepth->setValue(mJobOptions->maxDepth);

  ui.spinConnectTimeout->setValue(mJobOptions->connectTimeout.toInt());
  ui.spinIdleTimeout->setValue(mJobOptions->idleTimeout.toInt());
  ui.spinRetries->setValue(mJobOptions->retries.toInt());
  ui.spinLowLevelRetries->setValue(mJobOptions->lowLevelRetries.toInt());
  ui.checkDeleteExcluded->setChecked(mJobOptions->deleteExcluded);
  ui.checkServerSide->setChecked(mJobOptions->serverSideAcrossConfigs);
  refreshServerSideOption();
  mPreserveMetadata->setChecked(mJobOptions->preserveMetadata);
  refreshMetadataOption();

  ui.textExclude->setPlainText(mJobOptions->excluded);
  ui.textExtra->setText(mJobOptions->extra);

  ui.textSource->setText(mJobOptions->source);
  ui.textDest->setText(mJobOptions->dest);
  mMoreDests->setPlainText(mJobOptions->moreDests.join(QChar('\n')));
  ui.textDescription->setText(mJobOptions->description);
  // DDBB
  ui.checkisDriveSharedWithMe->setChecked(mJobOptions->DriveSharedWithMe);
  mHeartbeatUrl->setText(mJobOptions->heartbeatUrl);
  mNameTransform->setText(mJobOptions->nameTransform);
  mPreCommand->setText(mJobOptions->preCommand);
  mPostCommand->setText(mJobOptions->postCommand);
  mWebhookUrl->setText(mJobOptions->webhookUrl);
  mWatchFolder->setChecked(mJobOptions->watchFolder);
  mVerifyAfter->setChecked(mJobOptions->verifyAfterTransfer);
  mVssSnapshot->setChecked(mJobOptions->vssSnapshot);
  updateSnapshotOption();
  // A task saved without a cap opens without one. The count keeps its
  // default so ticking the box offers a sensible number.
  mDeleteCap->setChecked(mJobOptions->maxDelete >= 0);
  if (mJobOptions->maxDelete >= 0) {
    mDeleteCapCount->setValue(mJobOptions->maxDelete);
  }
  updateDeleteCapOption();
  mBackupDir->setText(mJobOptions->backupDir);
  mBackupRetain->setValue(mJobOptions->backupRetainCount);
  int conflictIdx =
      mConflictResolve->findData(mJobOptions->conflictResolve);
  if (conflictIdx >= 0)
    mConflictResolve->setCurrentIndex(conflictIdx);

  EfficiencyControls &e = *mEfficiency;
  e.checkFirst->setChecked(mJobOptions->checkFirst);
  e.trackRenames->setChecked(mJobOptions->trackRenames);
  // An order typed into tasks.json by hand stays as it is.
  if (e.orderBy->findData(mJobOptions->orderBy) < 0) {
    e.orderBy->addItem(mJobOptions->orderBy, mJobOptions->orderBy);
  }
  e.orderBy->setCurrentIndex(e.orderBy->findData(mJobOptions->orderBy));
  e.maxDuration->setText(mJobOptions->maxDuration);
  e.maxTransfer->setText(mJobOptions->maxTransfer);
  const QString cutoff = mJobOptions->cutoffMode == QLatin1String("hard")
                             ? QString()
                             : mJobOptions->cutoffMode;
  if (e.cutoffMode->findData(cutoff) < 0) {
    e.cutoffMode->addItem(cutoff, cutoff);
  }
  e.cutoffMode->setCurrentIndex(e.cutoffMode->findData(cutoff));
  e.partialSuffix->setText(mJobOptions->partialSuffix);
  e.inplace->setChecked(mJobOptions->inplace);
}

void TransferDialog::done(int r) {
  if (r == QDialog::Accepted) {
    if (mIsDownload) {
      if (ui.textDest->text().trimmed().isEmpty()) {
        showValidation(ui.textDest,
                       "Choose a local destination before running.");
        return;
      }
    } else {
      if (ui.textSource->text().trimmed().isEmpty()) {
        showValidation(ui.textSource,
                       "Choose a local file or folder before running.");
        return;
      }
    }
    if (!checkBandwidth(true) || !checkEfficiency() ||
        !checkMoreDestinations(mIsEditMode)) {
      return;
    }
  }
  QDialog::done(r);
}
