#include "main_window.h"
#include "bisync_conflict_dialog.h"
#include "bwlimit_timetable.h"
#include "run_report.h"

#include <algorithm>
#include "dry_run_check.h"
#include "http1_request.h"
#include "job_options.h"
#include "job_stats.h"
#include "job_widget.h"
#include "terminal_launch.h"
#include "mount_backend.h"
#include "mount_health.h"
#include "mount_options.h"
#include "list_of_job_options.h"
#include "mount_widget.h"
#include "preferences_dialog.h"
#include "rc_job_widget.h"
#include "rclone_rc_engine.h"
#include "shared_bandwidth.h"
#include "app_log.h"
#include "rclone_exit_code.h"
#include "rclone_installer.h"
#include "rclone_security_floor.h"
#include "task_notify.h"
#include "remote_daemon.h"
#include "remote_list_parser.h"
#include "remote_path.h"
#include "remote_provider.h"
#include "provider_form.h"
#include "combine_remote.h"
#include "combine_remote_dialog.h"
#include "cross_remote_search.h"
#include "schedule_manager.h"
#include "remote_widget.h"
#include "stream_widget.h"
#include "transfer_dialog.h"
#include "interface_polish.h"
#include "job_history.h"
#include "job_options_store.h"
#include "rclone_capabilities.h"
#include "shell_quote.h"
#include "utils.h"
#include "schedule_dialog.h"
#include "vss_snapshot.h"
#include "winfsp_floor.h"
#include "winfsp_installer.h"
#include "app_update.h"
#include "drive_client_id.h"
#ifdef Q_OS_MACOS
#include "osx_helper.h"
#endif

namespace {

// Every card of one kind. A serve's card isn't in the Jobs tab, so this goes
// through all the widgets there are.
template <typename Card> QList<Card *> AllCards() {
  QList<Card *> cards;
  const QWidgetList widgets = QApplication::allWidgets();
  for (QWidget *widget : widgets) {
    if (auto *card = qobject_cast<Card *>(widget)) {
      cards << card;
    }
  }
  return cards;
}

template <typename Card> QList<Card *> RunningCards() {
  QList<Card *> cards = AllCards<Card>();
  cards.removeIf([](const Card *card) { return !card->isRunning(); });
  return cards;
}

// "3 mounts", or "2 of 3 mounts" when some are left.
QString CountOf(qsizetype done, qsizetype total, const QString &thing) {
  const QString things = total == 1 ? thing : thing + 's';
  return done == total ? QString("%1 %2").arg(total).arg(things)
                       : QString("%1 of %2 %3").arg(done).arg(total).arg(things);
}

#if defined(Q_OS_WIN32)
QString findWinFspDll() {
  // The folder the installer recorded comes first, so a custom install
  // location is found instead of being reported as no WinFsp at all.
  for (const QString &path : WinFspFloor::DllCandidates(
           WinFspFloor::InstallDirFromRegistry())) {
    if (QFileInfo::exists(path)) {
      return path;
    }
  }
  return QString();
}

QString windowsFileVersion(const QString &path) {
  const std::wstring nativePath = QDir::toNativeSeparators(path).toStdWString();
  DWORD handle = 0;
  const DWORD size = GetFileVersionInfoSizeW(nativePath.c_str(), &handle);
  if (size == 0) {
    return QString();
  }

  QByteArray data(static_cast<int>(size), Qt::Uninitialized);
  if (!GetFileVersionInfoW(nativePath.c_str(), 0, size, data.data())) {
    return QString();
  }

  VS_FIXEDFILEINFO *info = nullptr;
  UINT infoSize = 0;
  if (!VerQueryValueW(data.data(), L"\\", reinterpret_cast<LPVOID *>(&info),
                      &infoSize) ||
      !info || infoSize == 0 || info->dwSignature != 0xfeef04bd) {
    return QString();
  }

  return QString("%1.%2.%3.%4")
      .arg(HIWORD(info->dwFileVersionMS))
      .arg(LOWORD(info->dwFileVersionMS))
      .arg(HIWORD(info->dwFileVersionLS))
      .arg(LOWORD(info->dwFileVersionLS));
}
#endif

QString shellQuote(QString arg) {
  return "'" + arg.replace("'", "'\"'\"'") + "'";
}

// The tray icon. Not qApp->windowIcon(), which macOS leaves unset so the
// Dock keeps the bundle's icon.
static QIcon appIcon() { return QIcon(QStringLiteral(":/icons/icon.png")); }

namespace {

// The transfer cards on the Jobs tab, newest first. A card that was closed
// is out of the layout at once, though it's deleted later.
QList<QWidget *> transferCards(QLayout *jobs) {
  QList<QWidget *> cards;
  for (int i = 0; i < jobs->count(); ++i) {
    QWidget *widget = jobs->itemAt(i)->widget();
    if (qobject_cast<JobWidget *>(widget) ||
        qobject_cast<RcJobWidget *>(widget)) {
      cards << widget;
    }
  }
  return cards;
}

bool cardFailed(QWidget *card) {
  if (auto *job = qobject_cast<JobWidget *>(card)) {
    return !job->isRunning() && !job->wasSuccessful() && !job->wasCancelled();
  }
  auto *rc = qobject_cast<RcJobWidget *>(card);
  // A card with no arguments to run again (a batch delete) can't be retried.
  return rc && !rc->isRunning() && !rc->wasSuccessful() &&
         !rc->wasCancelled() && !rc->historyEntry().args.isEmpty();
}

bool cardSucceeded(QWidget *card) {
  if (auto *job = qobject_cast<JobWidget *>(card)) {
    return !job->isRunning() && job->wasSuccessful();
  }
  auto *rc = qobject_cast<RcJobWidget *>(card);
  return rc && !rc->isRunning() && rc->wasSuccessful();
}

} // namespace

constexpr int kStagedSourceRole = Qt::UserRole + 1;
constexpr int kStagedDestRole = Qt::UserRole + 2;
constexpr int kStagedArgsRole = Qt::UserRole + 3;
constexpr int kStagedBackupDirRole = Qt::UserRole + 4;
constexpr int kStagedBackupRetainRole = Qt::UserRole + 5;
constexpr int kStagedHeartbeatRole = Qt::UserRole + 6;
constexpr int kStagedPreCommandRole = Qt::UserRole + 7;
constexpr int kStagedPostCommandRole = Qt::UserRole + 8;
constexpr int kStagedWebhookRole = Qt::UserRole + 9;
constexpr int kStagedTaskNameRole = Qt::UserRole + 10;
constexpr int kStagedVerifyRole = Qt::UserRole + 11;
constexpr int kStagedHooksTrustedRole = Qt::UserRole + 12;
constexpr int kStagedVssRole = Qt::UserRole + 13;
// On items of the Remotes list. Qt::UserRole + 1 marks any remote kept out
// of the list, which the filter box leaves hidden; these say why.
constexpr int kHiddenByUserRole = Qt::UserRole + 20;
constexpr int kCryptBackendRole = Qt::UserRole + 21;
// A group heading in the Remotes list, holding the group's name. Headings
// aren't enabled, so every loop that skips disabled items skips them too.
constexpr int kGroupHeadingRole = Qt::UserRole + 22;
// The group a remote sits in, empty for none.
constexpr int kRemoteGroupRole = Qt::UserRole + 23;

StagedTransfer stagedTransferFromItem(const QListWidgetItem *item) {
  StagedTransfer transfer;
  if (!item) {
    return transfer;
  }
  transfer.message = item->data(Qt::UserRole).toString();
  transfer.source = item->data(kStagedSourceRole).toString();
  transfer.dest = item->data(kStagedDestRole).toString();
  transfer.args = item->data(kStagedArgsRole).toStringList();
  transfer.backupDirTemplate = item->data(kStagedBackupDirRole).toString();
  transfer.backupRetainCount = item->data(kStagedBackupRetainRole).toInt();
  transfer.heartbeatUrl = item->data(kStagedHeartbeatRole).toString();
  transfer.preCommand = item->data(kStagedPreCommandRole).toString();
  transfer.postCommand = item->data(kStagedPostCommandRole).toString();
  transfer.webhookUrl = item->data(kStagedWebhookRole).toString();
  transfer.taskName = item->data(kStagedTaskNameRole).toString();
  transfer.verifyAfterTransfer = item->data(kStagedVerifyRole).toBool();
  transfer.hooksTrusted = item->data(kStagedHooksTrustedRole).toBool();
  transfer.vssSnapshot = item->data(kStagedVssRole).toBool();
  return transfer;
}

void setStagedTransferItem(QListWidgetItem *item,
                           const StagedTransfer &transfer) {
  if (!item) {
    return;
  }
  item->setText(transfer.message);
  item->setData(Qt::UserRole, transfer.message);
  item->setData(kStagedSourceRole, transfer.source);
  item->setData(kStagedDestRole, transfer.dest);
  item->setData(kStagedArgsRole, transfer.args);
  item->setData(kStagedBackupDirRole, transfer.backupDirTemplate);
  item->setData(kStagedBackupRetainRole, transfer.backupRetainCount);
  item->setData(kStagedHeartbeatRole, transfer.heartbeatUrl);
  item->setData(kStagedPreCommandRole, transfer.preCommand);
  item->setData(kStagedPostCommandRole, transfer.postCommand);
  item->setData(kStagedWebhookRole, transfer.webhookUrl);
  item->setData(kStagedTaskNameRole, transfer.taskName);
  item->setData(kStagedVerifyRole, transfer.verifyAfterTransfer);
  item->setData(kStagedHooksTrustedRole, transfer.hooksTrusted);
  item->setData(kStagedVssRole, transfer.vssSnapshot);
  item->setToolTip(QString("%1 -> %2").arg(transfer.source, transfer.dest));
}

} // namespace

MainWindow::MainWindow(bool initializeRuntime)
    : mInitializeRuntime(initializeRuntime) {
  ui.setupUi(this);

  if (IsPortableMode()) {
    this->setWindowTitle("Rclone Browser NG - portable mode");
  } else {
    this->setWindowTitle("Rclone Browser NG");
  }

#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
  // Remote-provider artwork is supplied as separate light and dark assets.
  // Refresh existing items when macOS changes appearance; rebuilding the
  // remote list would unnecessarily discard its current selection/state.
  QObject::connect(QGuiApplication::styleHints(),
                   &QStyleHints::colorSchemeChanged, this,
                   [this](Qt::ColorScheme scheme) {
                     const QString suffix =
                         scheme == Qt::ColorScheme::Dark ? "_inv" : "";
                     for (int i = 0; i < ui.remotes->count(); ++i) {
                       QListWidgetItem *item = ui.remotes->item(i);
                       const QString type = item->data(Qt::UserRole).toString();
                       const QString iconType = QString(type).replace(' ', '_');
                       const QString path = ":/remotes/images/" + iconType +
                                            suffix + ".png";
                       const QString fallback = ":/remotes/images/unknown" +
                                                suffix + ".png";
                       item->setIcon(QIcon(QFile::exists(path) ? path : fallback));
                     }
                   });
#endif

  {
    auto settings = GetSettings();
    bool explicitDark = settings->value("Settings/darkMode").toBool();
    bool systemDark = false;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    systemDark = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
#else
    systemDark = QGuiApplication::palette().color(QPalette::Window).lightness() < 128;
#endif
#if defined(Q_OS_MACOS)
    // Keep native controls while matching app-owned surfaces to macOS.
    Q_UNUSED(explicitDark);
    UiPolish::ApplyApplicationStyle(systemDark);
#else
    // One path for both themes: Fusion, a palette and a stylesheet built
    // from the same tokens (see interface_polish.cpp).
    UiPolish::ApplyApplicationStyle(explicitDark || systemDark);
#endif
  }

  UiPolish::SetWindowDefaults(this, QSize(720, 460));
  ui.tabs->setDocumentMode(true);
  ui.jobsArea->setFrameShape(QFrame::NoFrame);
  ui.tasksArea->setFrameShape(QFrame::NoFrame);
#if defined(Q_OS_MACOS)
  // Only the macOS stylesheet paints these; elsewhere the palette already
  // gives the scroll areas their surface.
  UiPolish::SetContentSurface(ui.jobsArea);
  UiPolish::SetContentSurface(ui.jobsArea->viewport());
  UiPolish::SetContentSurface(ui.jobsArea->widget());
  UiPolish::SetContentSurface(ui.tasksArea);
  UiPolish::SetContentSurface(ui.tasksArea->viewport());
  UiPolish::SetContentSurface(ui.tasksArea->widget());
  UiPolish::SetContentSurface(ui.tasksListWidget);
  UiPolish::SetContentSurface(ui.tasksListWidget->viewport());
#endif
  ui.verticalLayout->setContentsMargins(12, 12, 12, 12);
  ui.verticalLayout_2->setContentsMargins(12, 12, 12, 12);
  ui.verticalLayout_4->setContentsMargins(0, 0, 0, 0);
  ui.verticalLayout_5->setContentsMargins(12, 12, 12, 12);
  ui.verticalLayout_6->setSpacing(10);
  ui.jobs->setSpacing(8);
  // No height of its own: it only pushes closed cards to the top, and gives
  // way to a card with its output open (updateJobsStretch).
  ui.verticalSpacer->changeSize(20, 0, QSizePolicy::Minimum,
                                QSizePolicy::Expanding);
  ui.jobs->invalidate();
  ui.tasksActionBar->setMaximumHeight(QWIDGETSIZE_MAX);
  // Its own height only. With the list empty it used to take half the tab
  // and float the buttons in the middle.
  ui.tasksActionBar->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  if (auto *bar = qobject_cast<QBoxLayout *>(ui.tasksActionBar->layout())) {
    bar->addStretch(1);
    // Tasks can be dragged into any order, and this sorts them once
    // (kapitainsky#21).
    auto *sortTasks = new QPushButton("Sort by Name", ui.tasksActionBar);
    sortTasks->setObjectName("sortTasksByName");
    sortTasks->setToolTip("Put the saved tasks in name order. Drag a task "
                          "to move it anywhere after that.");
    bar->addWidget(sortTasks);
    QObject::connect(sortTasks, &QPushButton::clicked, this, [this]() {
      ListOfJobOptions::getInstance()->SortByName();
      setStatusMessage("Saved tasks sorted by name.");
    });
    // Carry tasks to another computer or through a reset (kapitainsky#176).
    auto *exportTasks = new QPushButton("Export...", ui.tasksActionBar);
    exportTasks->setObjectName("exportTasks");
    exportTasks->setToolTip("Save the selected tasks, or all of them, to a "
                            "file. Saved secrets such as webhook URLs and "
                            "pre and post commands are left out.");
    bar->addWidget(exportTasks);
    QObject::connect(exportTasks, &QPushButton::clicked, this, [this]() {
      const QString path = QFileDialog::getSaveFileName(
          this, "Export Tasks",
          QDir::home().filePath("rclone-browser-tasks.json"),
          "Task files (*.json)");
      if (!path.isEmpty()) {
        exportTasksTo(path);
      }
    });
    auto *importTasks = new QPushButton("Import...", ui.tasksActionBar);
    importTasks->setObjectName("importTasks");
    importTasks->setToolTip("Add the tasks from an exported file beside the "
                            "ones here.");
    bar->addWidget(importTasks);
    QObject::connect(importTasks, &QPushButton::clicked, this, [this]() {
      const QString path = QFileDialog::getOpenFileName(
          this, "Import Tasks", QDir::homePath(), "Task files (*.json)");
      if (!path.isEmpty()) {
        importTasksFrom(path);
      }
    });
  }
  UiPolish::SetEmptyState(
      ui.noJobsAvailable, "No active work",
      "Transfers, mounts and streams will appear here with live progress.");
  {
    auto *jobsBar = new QWidget(ui.tab);
    jobsBar->setObjectName("jobsBar");
    auto *jobsBarLayout = new QHBoxLayout(jobsBar);
    jobsBarLayout->setContentsMargins(0, 0, 0, 0);
    jobsBarLayout->setSpacing(6);
    // Once the last transfer ends (kapitainsky#80).
    mQueueFinishedButton = new QToolButton(jobsBar);
    mQueueFinishedButton->setObjectName("queueFinishedAction");
    mQueueFinishedButton->setPopupMode(QToolButton::InstantPopup);
    auto *queueMenu = new QMenu(mQueueFinishedButton);
    for (QueueFinishedAction action :
         {QueueFinishedAction::Nothing, QueueFinishedAction::Quit,
          QueueFinishedAction::Sleep, QueueFinishedAction::ShutDown,
          QueueFinishedAction::RunCommand}) {
      const QString label =
          action == QueueFinishedAction::RunCommand
              ? QString("Run command...")
              : QueueFinishedActionLabel(action);
      QObject::connect(queueMenu->addAction(label), &QAction::triggered, this,
                       [this, action]() {
                         if (action != QueueFinishedAction::RunCommand) {
                           setQueueFinishedAction(action);
                           return;
                         }
                         bool ok = false;
                         const QString command = QInputDialog::getText(
                             this, "When Everything Finishes",
                             "Command to run once every transfer has "
                             "finished:",
                             QLineEdit::Normal, mQueueFinishedCommand, &ok);
                         if (ok && !command.trimmed().isEmpty()) {
                           setQueueFinishedAction(action, command.trimmed());
                         }
                       });
    }
    mQueueFinishedButton->setMenu(queueMenu);
    jobsBarLayout->addWidget(mQueueFinishedButton);
    jobsBarLayout->addStretch(1);
    mRetryFailedButton = new QPushButton("Retry failed", jobsBar);
    mRetryFailedButton->setObjectName("retryFailedJobs");
    mRetryFailedButton->setToolTip(
        "Start every transfer that failed again and close its old card.");
    mClearFinishedButton = new QPushButton("Clear finished", jobsBar);
    mClearFinishedButton->setObjectName("clearFinishedJobs");
    mClearFinishedButton->setToolTip(
        "Close the cards of transfers that finished without errors.");
    jobsBarLayout->addWidget(mRetryFailedButton);
    jobsBarLayout->addWidget(mClearFinishedButton);
    ui.verticalLayout_2->insertWidget(0, jobsBar);
    QObject::connect(mRetryFailedButton, &QPushButton::clicked, this,
                     &MainWindow::retryFailedJobs);
    QObject::connect(mClearFinishedButton, &QPushButton::clicked, this,
                     &MainWindow::clearFinishedJobs);
    updateJobsBar();
    setQueueFinishedAction(QueueFinishedAction::Nothing);
  }
  UiPolish::SetMuted(ui.statusBar);
  UiPolish::SetActionBar(ui.tasksActionBar);

  auto *remotesTools = new QWidget(this);
  auto *remotesToolsLayout = new QHBoxLayout(remotesTools);
  remotesToolsLayout->setContentsMargins(0, 0, 0, 0);
  remotesToolsLayout->setSpacing(6);
  mRemotesFilter = new QLineEdit(this);
  mRemotesFilter->setPlaceholderText("Filter remotes…");
  mRemotesFilter->setClearButtonEnabled(true);
  mRemotesFilter->setAccessibleName("Filter remotes");
  UiPolish::SetPathField(mRemotesFilter, "Filter remotes");
  remotesToolsLayout->addWidget(mRemotesFilter, 1);
  QObject::connect(mRemotesFilter, &QLineEdit::textChanged, this,
                   [=](const QString &text) {
                     bool hasAnyRemote = false;
                     bool hasVisibleMatch = false;
                     for (int i = 0; i < ui.remotes->count(); ++i) {
                       auto *item = ui.remotes->item(i);
                       if (!(item->flags() & Qt::ItemIsEnabled)) {
                         continue;
                       }
                       hasAnyRemote = true;
                       if (item->data(Qt::UserRole + 1).toBool()) {
                         continue;
                       }
                       const bool matches =
                           text.isEmpty() ||
                           item->text().contains(text, Qt::CaseInsensitive);
                       item->setHidden(!matches);
                       hasVisibleMatch = hasVisibleMatch || matches;
                     }
                     // Matches in a collapsed group show while the filter
                     // has text, under their heading.
                     refreshRemoteGroupsVisibility();
                     if (!hasAnyRemote) {
                       showRemotesEmptyState(
                           "No remotes yet",
                           "Create a remote or open rclone config to connect "
                           "storage.");
                     } else if (!text.isEmpty() && !hasVisibleMatch) {
                       showRemotesEmptyState(
                           "No matching remotes",
                           "Clear the filter or try another remote name.");
                     } else {
                       hideRemotesEmptyState();
                     }
                   });
  UiPolish::SetNavigationView(ui.remotes, "Configured rclone remotes");
  ui.remotes->setSpacing(4);
  // Group headings fold on a click, and span the row as tiles.
  ui.remotes->viewport()->installEventFilter(this);
  {
    auto *viewToggle = new QToolButton(this);
    viewToggle->setIcon(
        QApplication::style()->standardIcon(QStyle::SP_FileDialogDetailedView));
    viewToggle->setCheckable(true);
    viewToggle->setToolTip("Toggle between list and tile view for remotes.");
    viewToggle->setAccessibleName("Toggle remotes view mode");
    UiPolish::SetCompactToolButton(viewToggle, "View mode",
                                   "Switch between list and tile layout.");
    remotesToolsLayout->addWidget(viewToggle);
    auto settings = GetSettings();
    bool tileMode = settings->value("Settings/remotesTileView", false).toBool();
    viewToggle->setChecked(tileMode);
    ui.remotes->setViewMode(tileMode ? QListView::IconMode
                                     : QListView::ListMode);
    layoutRemotes();
    QObject::connect(viewToggle, &QToolButton::toggled, this, [this](bool checked) {
      auto s = GetSettings();
      s->setValue("Settings/remotesTileView", checked);
      ui.remotes->setViewMode(checked ? QListView::IconMode
                                      : QListView::ListMode);
      layoutRemotes();
    });
  }
  mRemotesEmptyState = new QLabel(this);
  UiPolish::SetEmptyState(
      mRemotesEmptyState, "No remotes yet",
      "Create a remote or open rclone config to connect storage.");
  mRemotesEmptyState->hide();
  mRemotesHiddenNotice = new QLabel(this);
  mRemotesHiddenNotice->setObjectName("remotesHiddenNotice");
  mRemotesHiddenNotice->setWordWrap(true);
  // Rich text for the "Show hidden" link. Every remote name in it is escaped.
  mRemotesHiddenNotice->setTextFormat(Qt::RichText);
  mRemotesHiddenNotice->setTextInteractionFlags(Qt::LinksAccessibleByMouse |
                                                Qt::LinksAccessibleByKeyboard);
  UiPolish::SetMuted(mRemotesHiddenNotice);
  mRemotesHiddenNotice->hide();
  QObject::connect(mRemotesHiddenNotice, &QLabel::linkActivated, this,
                   [this](const QString &) { showHiddenRemotes(); });
  mDriveClientIdNotice = new QLabel(this);
  mDriveClientIdNotice->setObjectName("driveClientIdNotice");
  mDriveClientIdNotice->setWordWrap(true);
  mDriveClientIdNotice->setTextFormat(Qt::RichText);
  mDriveClientIdNotice->setTextInteractionFlags(Qt::TextBrowserInteraction);
  mDriveClientIdNotice->setOpenExternalLinks(true);
  UiPolish::SetMuted(mDriveClientIdNotice);
  mDriveClientIdNotice->hide();
  if (auto *layout =
          qobject_cast<QVBoxLayout *>(ui.remotes->parentWidget()->layout())) {
    layout->insertWidget(0, remotesTools);
    layout->insertWidget(1, mRemotesEmptyState);
    layout->insertWidget(2, mRemotesHiddenNotice);
    layout->insertWidget(3, mDriveClientIdNotice);
  }
  ui.remotes->setUniformItemSizes(true);
  ui.remotes->setTextElideMode(Qt::ElideMiddle);
  ui.remotes->setContextMenuPolicy(Qt::CustomContextMenu);
  QObject::connect(
      ui.remotes, &QWidget::customContextMenuRequested, this,
      [this](const QPoint &pos) {
        auto *item = ui.remotes->itemAt(pos);
        if (!item || !(item->flags() & Qt::ItemIsEnabled)) {
          return;
        }
        QString remoteName = item->text();
        QMenu menu(this);
        auto *testConn = menu.addAction("Test Connection");
        auto *storageUsage = menu.addAction("Storage Usage");
        storageUsage->setToolTip(
            "Show storage consumption for this remote.");
        auto *duplicate = menu.addAction("Duplicate Remote...");
        auto *combine = menu.addAction("Combine With Other Remotes...");
        combine->setToolTip("Make a new remote that shows this one and others "
                            "as folders, so they can be mounted as one drive.");
        menu.addSeparator();
        auto *autoMount = menu.addAction("Auto-mount on launch");
        autoMount->setCheckable(true);
        {
          auto s = GetSettings();
          QStringList autoMounts =
              s->value("Settings/autoMountRemotes").toStringList();
          autoMount->setChecked(autoMounts.contains(remoteName));
        }
        autoMount->setToolTip(
            "Mount this remote automatically when the app starts.");
        menu.addSeparator();
        auto *moveToGroup = menu.addAction("Move to Group...");
        moveToGroup->setToolTip("Put this remote under a heading in the "
                                "list. Kept here only, never in rclone.conf.");
        auto *hideFromList = menu.addAction("Hide from List");
        hideFromList->setToolTip(
            "Leave this remote out of the list. It still works inside a "
            "union, combine, alias or crypt remote.");
        if (RemoteDaemon::IsEnabled()) {
          // Each of these starts rclone on this computer.
          for (QAction *action :
               {testConn, storageUsage, duplicate, combine, autoMount}) {
            action->setEnabled(false);
            action->setToolTip(RemoteDaemon::LocalOnlyReason());
          }
          menu.setToolTipsVisible(true);
        }
        auto *chosen = menu.exec(ui.remotes->viewport()->mapToGlobal(pos));
        if (chosen == testConn) {
          setStatusMessage(QString("Testing %1...").arg(remoteName));
          auto *proc = new QProcess(this);
          proc->setProcessChannelMode(QProcess::MergedChannels);
          UseRclonePassword(proc);
          QStringList args;
          args << "lsjson" << GetRcloneConf() << "--max-depth" << "1"
               << remoteName + ":";
          proc->start(GetRclone(), args, QIODevice::ReadOnly);
          QTimer::singleShot(15000, proc, [proc]() {
            if (proc->state() != QProcess::NotRunning) {
              proc->kill();
            }
          });
          QObject::connect(
              proc,
              static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                  &QProcess::finished),
              this, [=](int code, QProcess::ExitStatus) {
                proc->deleteLater();
                if (code == 0) {
                  setStatusMessage(
                      QString("%1: connection OK").arg(remoteName));
                } else {
                  QString err =
                      QString::fromUtf8(proc->readAll()).trimmed();
                  QMessageBox::warning(
                      this, "Connection test failed",
                      QString("Could not list \"%1:\".\n\n%2")
                          .arg(remoteName, err.left(500)));
                  setStatusMessage(
                      QString("%1: connection failed").arg(remoteName));
                }
              });
        } else if (chosen == storageUsage) {
          setStatusMessage(
              QString("Querying storage for %1...").arg(remoteName));
          auto *proc = new QProcess(this);
          proc->setProcessChannelMode(QProcess::MergedChannels);
          UseRclonePassword(proc);
          QStringList args;
          args << "about" << GetRcloneConf() << "--json"
               << remoteName + ":";
          proc->start(GetRclone(), args, QIODevice::ReadOnly);
          QTimer::singleShot(30000, proc, [proc]() {
            if (proc->state() != QProcess::NotRunning) {
              proc->kill();
            }
          });
          QObject::connect(
              proc,
              static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                  &QProcess::finished),
              this, [=](int code, QProcess::ExitStatus) {
                proc->deleteLater();
                if (code != 0) {
                  QString err =
                      QString::fromUtf8(proc->readAll()).trimmed();
                  QMessageBox::information(
                      this, "Storage Usage",
                      QString("Storage info not available for \"%1\".\n\n%2")
                          .arg(remoteName, err.left(500)));
                  setStatusMessage(QString());
                  return;
                }
                QJsonDocument doc =
                    QJsonDocument::fromJson(proc->readAll());
                QJsonObject obj = doc.object();
                QStringList lines;
                lines << QString("<b>%1</b>").arg(remoteName);
                auto fmt = [](qint64 bytes) -> QString {
                  if (bytes < 0)
                    return "N/A";
                  return GetNiceSize(static_cast<quint64>(bytes));
                };
                if (obj.contains("total"))
                  lines << "Total: " + fmt(obj.value("total").toVariant().toLongLong());
                if (obj.contains("used"))
                  lines << "Used: " + fmt(obj.value("used").toVariant().toLongLong());
                if (obj.contains("free"))
                  lines << "Free: " + fmt(obj.value("free").toVariant().toLongLong());
                if (obj.contains("trashed"))
                  lines << "Trash: " + fmt(obj.value("trashed").toVariant().toLongLong());
                if (obj.contains("other"))
                  lines << "Other: " + fmt(obj.value("other").toVariant().toLongLong());
                QMessageBox::information(
                    this, "Storage Usage",
                    lines.join("<br>"));
                setStatusMessage(QString());
              });
        } else if (chosen == duplicate) {
          QString newName = QInputDialog::getText(
              this, "Duplicate Remote",
              QString("New name for the copy of \"%1\":").arg(remoteName));
          if (newName.isEmpty()) {
            return;
          }
          auto *proc = new QProcess(this);
          proc->setProcessChannelMode(QProcess::MergedChannels);
          UseRclonePassword(proc);
          QStringList args;
          args << "config" << "copy" << remoteName << newName
               << GetRcloneConf();
          proc->start(GetRclone(), args, QIODevice::ReadOnly);
          QObject::connect(
              proc,
              static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                  &QProcess::finished),
              this, [=](int code, QProcess::ExitStatus) {
                proc->deleteLater();
                if (code == 0) {
                  rcloneListRemotes();
                  setStatusMessage(
                      QString("Duplicated %1 as %2")
                          .arg(remoteName, newName));
                } else {
                  QString err =
                      QString::fromUtf8(proc->readAll()).trimmed();
                  QMessageBox::warning(
                      this, "Duplicate failed",
                      QString("Could not duplicate \"%1\".\n\n%2")
                          .arg(remoteName, err.left(500)));
                }
              });
        } else if (chosen == combine) {
          if (confirmConfigMutation("Creating a combined remote")) {
            createCombineRemote(QString(), remoteName);
          }
        } else if (chosen == autoMount) {
          auto s = GetSettings();
          QStringList autoMounts =
              s->value("Settings/autoMountRemotes").toStringList();
          if (autoMount->isChecked()) {
            if (!autoMounts.contains(remoteName)) {
              autoMounts.append(remoteName);
            }
            setStatusMessage(
                QString("%1 will auto-mount on launch.").arg(remoteName));
          } else {
            autoMounts.removeAll(remoteName);
            setStatusMessage(
                QString("%1 removed from auto-mount.").arg(remoteName));
          }
          s->setValue("Settings/autoMountRemotes", autoMounts);
        } else if (chosen == hideFromList) {
          hideRemoteFromList(remoteName);
        } else if (chosen == moveToGroup) {
          const QHash<QString, QString> groups = remoteGroups();
          QStringList names = groups.values();
          names.removeDuplicates();
          names.sort(Qt::CaseInsensitive);
          const QString none = QStringLiteral("(No group)");
          names.prepend(none);
          const QString current = groups.value(remoteName);
          bool ok = false;
          const QString group = QInputDialog::getItem(
              this, "Move to Group",
              QString("Group for %1 (type a new name to add one):")
                  .arg(remoteName),
              names, current.isEmpty() ? 0 : int(names.indexOf(current)),
              true, &ok);
          if (ok) {
            setRemoteGroup(remoteName,
                           group.trimmed() == none ? QString() : group);
          }
        }
      });
  UiPolish::SetNavigationView(ui.tasksListWidget, "Saved tasks");
  ui.tasksListWidget->setSpacing(4);
  ui.tasksListWidget->setUniformItemSizes(true);
  ui.tasksListWidget->setTextElideMode(Qt::ElideRight);
  ui.config->setAccessibleName("Open rclone configuration");
  ui.newRemote->setAccessibleName("Create a new rclone remote");
  ui.refresh->setAccessibleName("Refresh remotes");
  ui.open->setAccessibleName("Open selected remote");
  ui.config->setToolTip("Open rclone config in a terminal.");
  ui.newRemote->setToolTip("Create a remote using the provider list from the installed rclone.");
  ui.refresh->setToolTip("Reload remotes from rclone.conf.");
  updateRemoteDaemonMode(false);
  ui.open->setToolTip("Open the selected remote in a browser tab.");
  UiPolish::SetPrimaryButton(ui.open);

  mSystemTray.setIcon(appIcon());
  updateJobIndicators();
  {
    auto settings = GetSettings();
    if (settings->contains("MainWindow/geometry")) {
      restoreGeometry(settings->value("MainWindow/geometry").toByteArray());
    }
    LoadRcloneSettings();

    mAlwaysShowInTray =
        settings->value("Settings/alwaysShowInTray", false).toBool();
    mCloseToTray = settings->value("Settings/closeToTray", false).toBool();
    mNotifyFinishedTransfers =
        settings->value("Settings/notifyFinishedTransfers", true).toBool();

    // Start minimized requires the tray icon, or the app starts hidden with
    // no way to reach it. The Preferences dialog enforces this pair, but
    // settings written by older builds or edited outside the dialog can
    // still disagree, so normalize the stored values here as well.
    if (!mAlwaysShowInTray && QSystemTrayIcon::isSystemTrayAvailable() &&
        settings->value("Settings/startMinimized", false).toBool()) {
      mAlwaysShowInTray = true;
      settings->setValue("Settings/alwaysShowInTray", true);
    }

    mSystemTray.setVisible(mAlwaysShowInTray);

    // during first run the lastUsed keys might not exist
    if (!(settings->contains("Settings/lastUsedSourceFolder"))) {
      // if lastUsedSourceFolder does not exist create new empty key
      settings->setValue("Settings/lastUsedSourceFolder", "");
    };
    if (!(settings->contains("Settings/lastUsedDestFolder"))) {
      // if lastUsedDestFolder does not exist create new empty key
      settings->setValue("Settings/lastUsedDestFolder", "");
    };
    if (!(settings->contains("Settings/defaultDownloadOptions"))) {
      // if defaultDownloadOptions does not exist create new empty key
      settings->setValue("Settings/defaultDownloadOptions", "");
    };
#ifdef Q_OS_MACOS
    // for macOS by default exclude .DS_Store files from uploads
    if (!(settings->contains("Settings/defaultUploadOptions"))) {
      // if defaultDownloadOptions does not exist create new empty key
      settings->setValue("Settings/defaultUploadOptions",
                         "--exclude .DS_Store");
    };
#else
    if (!(settings->contains("Settings/defaultUploadOptions"))) {
      // if defaultDownloadOptions does not exist create new empty key
      settings->setValue("Settings/defaultUploadOptions", "");
    };
#endif
    if (!(settings->contains("Settings/defaultRcloneOptions"))) {
      // if defaultRcloneOptions does not exist create new empty key
      settings->setValue("Settings/defaultRcloneOptions", "--fast-list");
    };
  }

  QObject::connect(ui.preferences, &QAction::triggered, this, [=]() {
    auto settings = GetSettings();
    const QString oldRclone = settings->value("Settings/rclone").toString();
    const QString oldRcloneConf =
        settings->value("Settings/rcloneConf").toString();

    PreferencesDialog dialog(this);
    if (dialog.exec() == QDialog::Accepted) {
      const QString newRclone = dialog.getRclone().trimmed();
      const QString newRcloneConf = dialog.getRcloneConf().trimmed();
      const RemoteDaemon::Settings oldRemote = RemoteDaemon::Load();
      const RemoteDaemon::Settings newRemote = dialog.getRemoteDaemon();
      const QString newRemoteUrl = RemoteDaemon::NormalizeUrl(newRemote.url);
      const bool newRemoteEnabled =
          newRemote.enabled && !newRemoteUrl.isEmpty();
      // Which rclone answers changes, so open tabs and running jobs belong
      // to the old one.
      const bool remoteChanged =
          oldRemote.enabled != newRemoteEnabled ||
          (newRemoteEnabled &&
           (oldRemote.url != newRemoteUrl || oldRemote.user != newRemote.user ||
            oldRemote.password != newRemote.password ||
            oldRemote.certificateSha256 != newRemote.certificateSha256));
      if (mJobCount > 0 &&
          (newRclone != oldRclone || newRcloneConf != oldRcloneConf) &&
          !confirmConfigMutation("Changing the rclone executable or config path")) {
        return;
      }
      if (mJobCount > 0 && remoteChanged &&
          !confirmConfigMutation("Switching to another rclone")) {
        return;
      }
      if (newRemote.enabled && newRemoteUrl.isEmpty()) {
        QMessageBox::warning(
            this, "Remote rclone",
            QString("%1 isn't an address the app can use, so the remote "
                    "rclone stays off. Use one like http://nas.local:5572.")
                .arg(newRemote.url));
      }

      settings->setValue("Settings/rclone", newRclone);
      settings->setValue("Settings/rcloneConf", newRcloneConf);
      settings->setValue("Settings/stream", dialog.getStream());
      settings->setValue("Settings/mount", dialog.getMount());
      settings->setValue("Settings/mountPreset", dialog.getMountPreset());
      settings->setValue("Settings/defaultDownloadDir",
                         dialog.getDefaultDownloadDir().trimmed());
      settings->setValue("Settings/defaultUploadDir",
                         dialog.getDefaultUploadDir().trimmed());
      settings->setValue("Settings/defaultDownloadOptions",
                         dialog.getDefaultDownloadOptions().trimmed());
      settings->setValue("Settings/defaultUploadOptions",
                         dialog.getDefaultUploadOptions().trimmed());
      settings->setValue("Settings/defaultRcloneOptions",
                         dialog.getDefaultRcloneOptions().trimmed());
      settings->setValue("Settings/defaultExclude",
                         dialog.getDefaultExclude());

      settings->setValue("Settings/checkRcloneBrowserUpdates",
                         dialog.getCheckRcloneBrowserUpdates());
      settings->setValue("Settings/checkRcloneUpdates",
                         dialog.getCheckRcloneUpdates());

      settings->setValue("Settings/alwaysShowInTray",
                         dialog.getAlwaysShowInTray());
      settings->setValue("Settings/closeToTray", dialog.getCloseToTray());
      settings->setValue("Settings/notifyFinishedTransfers",
                         dialog.getNotifyFinishedTransfers());
      settings->setValue("Settings/startMinimized",
                         dialog.getStartMinimized());
      LoginItem login;
      if (dialog.getStartAtLogin() != login.isEnabled()) {
        QString loginError;
        if (!login.setEnabled(dialog.getStartAtLogin(),
                              LoginItem::CurrentBinary(), &loginError)) {
          QMessageBox::warning(this, "Start at login", loginError);
        }
      }
      settings->setValue("Settings/maxConcurrentTransfers",
                         dialog.getMaxConcurrentTransfers());

      settings->setValue("Settings/showFolderIcons",
                         dialog.getShowFolderIcons());
      settings->setValue("Settings/showFileIcons", dialog.getShowFileIcons());
      settings->setValue("Settings/rowColors", dialog.getRowColors());
      settings->setValue("Settings/showHidden", dialog.getShowHidden());
      settings->setValue("Settings/hideCryptBackends",
                         dialog.getHideCryptBackends());
      settings->setValue("Settings/quitWithoutAsking",
                         dialog.getQuitWithoutAsking());
      settings->setValue("Settings/keepAwake", dialog.getKeepAwake());
      updateSleepInhibitor();
      settings->setValue("Settings/logLevel", dialog.getLogLevel());
      AppLog::SetLevel(AppLog::LevelFromName(dialog.getLogLevel()));
      settings->setValue("Settings/darkMode", dialog.getDarkMode());
      settings->setValue("Settings/iconSize", dialog.getIconSize().trimmed());

      settings->setValue("Settings/useProxy", dialog.getUseProxy());
      settings->setValue("Settings/http_proxy",
                         dialog.getHttpProxy().trimmed());
      settings->setValue("Settings/https_proxy",
                         dialog.getHttpsProxy().trimmed());
      settings->setValue("Settings/no_proxy", dialog.getNoProxy().trimmed());
      settings->setValue("Settings/socksProxy",
                         dialog.getSocksProxy().trimmed());
      const bool oldUsePasswordCommand = IsRclonePasswordCommandEnabled();
      settings->setValue("Settings/usePasswordCommand",
                         dialog.getUsePasswordCommand());

      SetRclone(newRclone);
      SetRcloneConf(newRcloneConf);
      SetRclonePasswordCommandEnabled(dialog.getUsePasswordCommand());
      if (oldUsePasswordCommand && !dialog.getUsePasswordCommand()) {
        ClearRcloneConfigPassword();
      }
      RemoteDaemon::Save(newRemote);
      applyRemoteDaemonSettings();
      updateRemoteDaemonMode(remoteChanged);
      mFirstTime = true;
      rcloneGetVersion();

      mAlwaysShowInTray = dialog.getAlwaysShowInTray();
      mCloseToTray = dialog.getCloseToTray();
      mNotifyFinishedTransfers = dialog.getNotifyFinishedTransfers();

      mSystemTray.setVisible(mAlwaysShowInTray);
    }
  });

  QObject::connect(ui.quit, &QAction::triggered, this, [=]() {
    mCloseToTray = false;
    close();
  });

  QObject::connect(ui.about, &QAction::triggered, this, [=]() {
    auto caps = RcloneCapabilities::detect();
    QString env = QString(
        R"(<p style="font-size:small; color:gray;">)"
        R"(rclone %1 &middot; Qt %2 &middot; %3 %4 (%5)</p>)")
        .arg(caps.rcloneVersion.isEmpty() ? "?" : "v" + caps.rcloneVersion,
             qVersion(),
             QSysInfo::productType(),
             QSysInfo::productVersion(),
             QSysInfo::currentCpuArchitecture());
    QMessageBox::about(
        this, qApp->applicationDisplayName(),
        QString(
            R"(<h3>Rclone Browser NG, v)" RCLONE_BROWSER_VERSION "</h3>"
            R"(<p>GUI for <a href="https://rclone.org/">rclone</a></p>)"

            R"(<p>Community continuation<br /><a href="https://github.com/SysAdminDoc/RcloneBrowserNG">RcloneBrowserNG</a></p>)"

            R"(<p>Previous maintenance and features<br /><a href="https://github.com/kapitainsky/RcloneBrowser">kapitainsky</a> and <a href="https://github.com/kapitainsky/RcloneBrowser/graphs/contributors">contributors</a></p>)"

            R"(<p>Original version<br /><a href="https://mmozeiko.github.io/RcloneBrowser">Martins Mozeiko</a></p>)")
        + env);
  });

  auto *copyDiagnostics = new QAction("Copy Diagnostics", this);
  copyDiagnostics->setToolTip(
      "Copy environment and capability info to the clipboard for bug reports.");
  auto *saveSupportBundle = new QAction("Save Support Bundle...", this);
  saveSupportBundle->setToolTip(
      "Save a detailed support bundle with environment info and recent job "
      "output (secrets redacted) for bug reports.");
  auto *remoteHealth = new QAction("Remote Health...", this);
  remoteHealth->setToolTip(
      "Check rclone version, remote connectivity, quota, and mount "
      "readiness for all configured remotes.");
  // The daily check at start runs once a day at most and can be off, so this
  // is the way to ask (kapitainsky#195).
  auto *checkUpdates = new QAction("Check for Updates", this);
  checkUpdates->setObjectName("checkForUpdates");
  checkUpdates->setToolTip(
      "Look for a newer Rclone Browser NG on GitHub now.");
  QObject::connect(checkUpdates, &QAction::triggered, this,
                   [this]() { checkBrowserUpdate(true); });
  ui.menuHelp->addSeparator();
  ui.menuHelp->addAction(checkUpdates);
  ui.menuHelp->addAction(remoteHealth);
  ui.menuHelp->addAction(copyDiagnostics);
  ui.menuHelp->addAction(saveSupportBundle);

#if defined(Q_OS_WIN32)
  auto *installSendTo = new QAction("Install Explorer Send To...", this);
  installSendTo->setToolTip(
      "Create a Windows Explorer 'Send to' shortcut for uploading "
      "files to a remote via right-click.");
  ui.menuHelp->addAction(installSendTo);
  QObject::connect(installSendTo, &QAction::triggered, this, [this]() {
    QString sendToDir =
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
        "/Microsoft/Windows/SendTo";
    QDir().mkpath(sendToDir);
    QString linkPath = sendToDir + "/Upload to Remote (RcloneBrowserNG).lnk";

    IShellLinkW *psl = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IShellLinkW, reinterpret_cast<void **>(&psl));
    if (SUCCEEDED(hr) && psl) {
      psl->SetPath(reinterpret_cast<LPCWSTR>(
          QDir::toNativeSeparators(qApp->applicationFilePath()).utf16()));
      psl->SetArguments(L"--send-to");
      psl->SetDescription(L"Upload to a remote via Rclone Browser NG");

      IPersistFile *ppf = nullptr;
      hr = psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void **>(&ppf));
      if (SUCCEEDED(hr) && ppf) {
        hr = ppf->Save(reinterpret_cast<LPCOLESTR>(linkPath.utf16()), TRUE);
        ppf->Release();
      }
      psl->Release();
    }

    if (SUCCEEDED(hr)) {
      setStatusMessage("Send To shortcut installed.");
      QMessageBox::information(
          this, "Send To",
          "The 'Upload to Remote' shortcut has been added to your "
          "Explorer right-click > Send to menu.\n\n"
          "Right-click any file in Explorer and choose Send to > "
          "Upload to Remote (RcloneBrowserNG) to start an upload.");
    } else {
      QMessageBox::warning(this, "Send To",
                           "Could not create the Send To shortcut.");
    }
  });
#endif

  QObject::connect(copyDiagnostics, &QAction::triggered, this, [=]() {
    auto caps = RcloneCapabilities::detect();
    QGuiApplication::clipboard()->setText(caps.summary());
    ui.statusBar->showMessage("Diagnostics copied to clipboard.", 4000);
  });
  QObject::connect(saveSupportBundle, &QAction::triggered, this, [=]() {
    QString path = QFileDialog::getSaveFileName(
        this, "Save Support Bundle", "rclonebrowserng-support.txt",
        "Text files (*.txt)");
    if (path.isEmpty()) {
      return;
    }
    auto caps = RcloneCapabilities::detect();
    QString log = Diagnostics::recentLog();
    QString bundle = caps.summary();
    if (!log.isEmpty()) {
      bundle += "\n\n--- Recent output (secrets redacted) ---\n";
      bundle += Diagnostics::redactSecrets(log);
    }
    bundle += "\n\n--- Tip ---\n";
    bundle += "To capture HTTP requests as curl commands, re-run the failing "
              "transfer with --dump curl added to the Extra flags field. The "
              "output will appear in the transfer log and can be included in "
              "bug reports.\n";
    bundle +=
        "Example: add --dump curl to Extra in the Transfer dialog, or use "
        "the global Default rclone options in Preferences.\n";
    QFile file(path);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
      file.write(bundle.toUtf8());
      file.close();
      ui.statusBar->showMessage(
          "Support bundle saved to " + QFileInfo(path).fileName(), 4000);
    }
  });

  QObject::connect(remoteHealth, &QAction::triggered, this, [this]() {
    auto caps = RcloneCapabilities::detect();
    QDialog dialog(this);
    dialog.setWindowTitle("Remote Health");
    dialog.resize(700, 500);
    UiPolish::SetWindowDefaults(&dialog, QSize(560, 400));
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);

    auto *envLabel = new QLabel(&dialog);
    envLabel->setText(
        QString("<b>rclone:</b> %1 &nbsp; <b>Qt:</b> %2 &nbsp; <b>Mount:</b> %3")
            .arg(caps.rcloneVersion.isEmpty() ? "not detected"
                                              : "v" + caps.rcloneVersion,
                 qVersion(), caps.mountBackend));
    layout->addWidget(envLabel);

    auto *table = new QTableWidget(&dialog);
    table->setColumnCount(4);
    table->setHorizontalHeaderLabels(
        QStringList() << "Remote" << "Type" << "Status" << "Quota");
    UiPolish::SetTableView(table, "Remote health");
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->horizontalHeader()->setStretchLastSection(true);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    layout->addWidget(table);

    auto *refreshBtn = new QPushButton("Check All", &dialog);
    refreshBtn->setToolTip("Test connectivity for all configured remotes.");

    QPointer<QTableWidget> safeTable(table);
    QPointer<QPushButton> safeRefresh(refreshBtn);
    auto runChecks = [this, safeTable, safeRefresh]() {
      if (!safeRefresh || !safeTable) return;
      safeRefresh->setEnabled(false);
      safeRefresh->setText("Checking...");

      auto *proc = new QProcess();
      UseRclonePassword(proc);
      proc->setProgram(GetRclone());
      proc->setArguments(QStringList() << "listremotes" << "--long"
                                       << GetRcloneConf());
      proc->setProcessChannelMode(QProcess::SeparateChannels);
      QObject::connect(
          proc,
          static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
              &QProcess::finished),
          this, [proc, safeTable, safeRefresh](int code, QProcess::ExitStatus) {
            proc->deleteLater();
            if (!safeRefresh || !safeTable) return;
            safeRefresh->setEnabled(true);
            safeRefresh->setText("Check All");
            if (code != 0) return;

            QString output = QString::fromUtf8(proc->readAllStandardOutput());
            QStringList lines = output.split('\n', Qt::SkipEmptyParts);
            safeTable->setRowCount(static_cast<int>(lines.size()));
            for (int i = 0; i < lines.size(); ++i) {
              QString line = lines[i].trimmed();
              const qsizetype colonIdx = line.indexOf(':');
              QString name = colonIdx > 0 ? line.left(colonIdx).trimmed()
                                          : line;
              QString type = colonIdx > 0
                                 ? line.mid(colonIdx + 1).trimmed()
                                 : "";
              safeTable->setItem(i, 0, new QTableWidgetItem(name));
              safeTable->setItem(i, 1, new QTableWidgetItem(type));
              safeTable->setItem(i, 2, new QTableWidgetItem("Checking..."));
              safeTable->setItem(i, 3, new QTableWidgetItem("-"));

              auto *check = new QProcess();
              UseRclonePassword(check);
              check->setProgram(GetRclone());
              check->setArguments(QStringList()
                                  << "about" << GetRcloneConf()
                                  << "--json" << name + ":");
              check->setProcessChannelMode(QProcess::SeparateChannels);
              QObject::connect(
                  check,
                  static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                      &QProcess::finished),
                  [check, safeTable, i](int rc, QProcess::ExitStatus) {
                    check->deleteLater();
                    if (!safeTable) return;
                    if (i >= safeTable->rowCount()) return;
                    if (rc == 0) {
                      safeTable->item(i, 2)->setText("OK");
                      QJsonDocument doc = QJsonDocument::fromJson(
                          check->readAllStandardOutput());
                      QJsonObject obj = doc.object();
                      qint64 total = obj.value("total").toVariant().toLongLong();
                      qint64 used = obj.value("used").toVariant().toLongLong();
                      if (total > 0) {
                        safeTable->item(i, 3)->setText(
                            QString("%1 / %2")
                                .arg(GetNiceSize(static_cast<quint64>(used)),
                                     GetNiceSize(static_cast<quint64>(total))));
                      } else {
                        safeTable->item(i, 3)->setText("N/A");
                      }
                    } else {
                      QString err = QString::fromUtf8(
                          check->readAllStandardError()).trimmed();
                      if (err.contains("not supported")) {
                        safeTable->item(i, 2)->setText("OK (quota N/A)");
                      } else {
                        // The column is narrow, and 80 characters of stderr
                        // were cut to "Error:...e Driv". The cell says Error
                        // and the hover gives rclone's last line without its
                        // date and level.
                        QString detail = err.section('\n', -1).trimmed();
                        if (detail.size() > 20 && detail.at(4) == '/' &&
                            detail.at(7) == '/' && detail.at(13) == ':') {
                          detail = detail.mid(20).trimmed();
                        }
                        for (const char *level : {"ERROR", "CRITICAL", "NOTICE"}) {
                          if (detail.startsWith(QLatin1String(level)) &&
                              detail.indexOf(':') > 0) {
                            detail = detail.mid(detail.indexOf(':') + 1).trimmed();
                            break;
                          }
                        }
                        if (detail.isEmpty()) {
                          detail = "rclone stopped without saying why.";
                        }
                        QTableWidgetItem *cell = safeTable->item(i, 2);
                        cell->setText("Error");
                        cell->setToolTip(detail);
                        cell->setData(Qt::AccessibleDescriptionRole, detail);
                      }
                    }
                  });
              QTimer::singleShot(15000, check, [check]() {
                if (check->state() != QProcess::NotRunning)
                  check->kill();
              });
              check->start();
            }
          });
      QTimer::singleShot(10000, proc, [proc]() {
        if (proc->state() != QProcess::NotRunning)
          proc->kill();
      });
      proc->start();
    };

    QObject::connect(refreshBtn, &QPushButton::clicked, &dialog, runChecks);

    auto *btnRow = new QHBoxLayout();
    btnRow->addWidget(refreshBtn);

    auto *copyBtn = new QPushButton("Copy Report", &dialog);
    QObject::connect(copyBtn, &QPushButton::clicked, &dialog, [table, &caps, &dialog]() {
      QStringList lines;
      lines << caps.summary() << "" << "Remote Health:";
      for (int r = 0; r < table->rowCount(); ++r) {
        // The report keeps the error text the cell only shows on hover.
        QString status = table->item(r, 2)->text();
        if (!table->item(r, 2)->toolTip().isEmpty()) {
          status += " (" + table->item(r, 2)->toolTip() + ")";
        }
        lines << QString("  %1 (%2): %3  Quota: %4")
                     .arg(table->item(r, 0)->text(), table->item(r, 1)->text(),
                          status, table->item(r, 3)->text());
      }
      auto *diskTable = dialog.findChild<QTableWidget *>("diskTable");
      if (diskTable && diskTable->rowCount() > 0) {
        lines << "" << "Local Disks:";
        for (int r = 0; r < diskTable->rowCount(); ++r) {
          lines << QString("  %1 (%2): %3 / %4")
                       .arg(diskTable->item(r, 0)->text(),
                            diskTable->item(r, 1)->text(),
                            diskTable->item(r, 2)->text(),
                            diskTable->item(r, 3)->text());
        }
      }
      QGuiApplication::clipboard()->setText(
          Diagnostics::redactSecrets(lines.join('\n')));
    });
    btnRow->addWidget(copyBtn);
    btnRow->addStretch();
    layout->addLayout(btnRow);

    {
      auto *diskLabel = new QLabel("<b>Local Disks</b>", &dialog);
      layout->addWidget(diskLabel);
      auto *diskTable = new QTableWidget(&dialog);
      diskTable->setColumnCount(4);
      diskTable->setHorizontalHeaderLabels(
          QStringList() << "Path" << "Filesystem" << "Used" << "Total");
      diskTable->setObjectName("diskTable");
      UiPolish::SetTableView(diskTable, "Local disks");
      diskTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
      diskTable->horizontalHeader()->setStretchLastSection(true);
      diskTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
      diskTable->setMaximumHeight(120);
      layout->addWidget(diskTable);

      // Read from the system itself. The rclone core/disks call this used
      // to make returns names only, so the table never got a row. Off the
      // GUI thread, since a disconnected network drive can stall the read.
      QPointer<QTableWidget> safeDiskTable(diskTable);
      QCoreApplication *application = QCoreApplication::instance();
      QThread *diskThread =
          QThread::create([safeDiskTable, application]() {
            const QList<LocalDiskInfo> disks = ListLocalDisks();
            if (!application) {
              return;
            }
            QMetaObject::invokeMethod(
                application,
                [safeDiskTable, disks]() {
                  if (!safeDiskTable) {
                    return;
                  }
                  safeDiskTable->setRowCount(static_cast<int>(disks.size()));
                  for (int i = 0; i < disks.size(); ++i) {
                    const LocalDiskInfo &disk = disks.at(i);
                    safeDiskTable->setItem(i, 0,
                                           new QTableWidgetItem(disk.path));
                    safeDiskTable->setItem(
                        i, 1, new QTableWidgetItem(disk.fileSystem));
                    safeDiskTable->setItem(
                        i, 2,
                        new QTableWidgetItem(GetNiceSize(
                            static_cast<quint64>(disk.used))));
                    safeDiskTable->setItem(
                        i, 3,
                        new QTableWidgetItem(GetNiceSize(
                            static_cast<quint64>(disk.total))));
                  }
                },
                Qt::QueuedConnection);
          });
      QObject::connect(diskThread, &QThread::finished, diskThread,
                       &QObject::deleteLater);
      diskThread->start();
    }

    auto *close = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    UiPolish::SetDialogButtonBox(close);
    QObject::connect(close, &QDialogButtonBox::rejected, &dialog,
                     &QDialog::reject);
    layout->addWidget(close);

    runChecks();
    dialog.exec();
  });

  QObject::connect(ui.aboutQt, &QAction::triggered, qApp,
                   &QApplication::aboutQt);

  QObject::connect(
      ui.remotes, &QListWidget::currentItemChanged, this,
      [=](QListWidgetItem *current) {
        ui.open->setEnabled(current != nullptr &&
                            (current->flags() & Qt::ItemIsEnabled));
      });
  QObject::connect(ui.remotes, &QListWidget::itemActivated, ui.open,
                   &QPushButton::clicked);

  QObject::connect(ui.config, &QPushButton::clicked, this,
                   &MainWindow::rcloneConfig);
  QObject::connect(ui.newRemote, &QPushButton::clicked, this,
                   &MainWindow::createRemote);
  QObject::connect(ui.refresh, &QPushButton::clicked, this,
                   &MainWindow::rcloneListRemotes);

  auto makeRemoteWidget = [this](const QString &name, const QString &type,
                                  QWidget *parent) -> RemoteWidget * {
    return createRemoteWidgetInstance(name, type, parent);
  };

  QObject::connect(ui.open, &QPushButton::clicked, this, [=]() {
    auto selection = ui.remotes->selectedItems();
    if (selection.isEmpty()) {
      return;
    }
    auto item = selection.front();
    auto *remote = makeRemoteWidget(item->text(),
                                     item->data(Qt::UserRole).toString(),
                                     ui.tabs);
    int index = ui.tabs->addTab(remote, item->text());
    ui.tabs->setCurrentIndex(index);
  });

  auto *dualPaneBtn = new QPushButton("Dual Pane", this);
  dualPaneBtn->setToolTip(
      "Open a side-by-side split view with two remote browsers.");
  dualPaneBtn->setAccessibleName("Open dual-pane view");
  dualPaneBtn->setEnabled(false);
  // Beside Open, in the button row. The tab's own layout is the column above
  // it, where Open isn't an item, so inserting there put Dual Pane on top.
  ui.horizontalLayout->insertWidget(ui.horizontalLayout->indexOf(ui.open),
                                    dualPaneBtn);
  QObject::connect(ui.remotes, &QListWidget::itemSelectionChanged, this,
                   [this, dualPaneBtn]() {
                     dualPaneBtn->setEnabled(
                         !ui.remotes->selectedItems().isEmpty());
                   });
  QObject::connect(dualPaneBtn, &QPushButton::clicked, this, [=]() {
    auto selection = ui.remotes->selectedItems();
    if (selection.isEmpty())
      return;
    auto *leftItem = selection.front();
    QString leftName = leftItem->text();
    QString leftType = leftItem->data(Qt::UserRole).toString();

    QStringList remoteNames;
    remoteNames << "(Local filesystem)";
    for (int i = 0; i < ui.remotes->count(); ++i) {
      auto *ri = ui.remotes->item(i);
      if ((ri->flags() & Qt::ItemIsEnabled) && !ri->isHidden())
        remoteNames << ri->text();
    }
    bool ok = false;
    QString rightName = QInputDialog::getItem(
        this, "Dual Pane",
        QString("Right panel remote (left is %1):").arg(leftName),
        remoteNames, 0, false, &ok);
    if (!ok)
      return;

    QString rightType = "local";
    QString rightLabel = rightName;
    if (rightName != "(Local filesystem)") {
      for (int i = 0; i < ui.remotes->count(); ++i) {
        auto *ri = ui.remotes->item(i);
        if (ri->text() == rightName) {
          rightType = ri->data(Qt::UserRole).toString();
          break;
        }
      }
    } else {
      rightName = LocalFilesystemRemote();
      rightType = "local";
      rightLabel = "Local filesystem";
    }

    auto *splitter = new QSplitter(Qt::Horizontal, ui.tabs);
    splitter->addWidget(makeRemoteWidget(leftName, leftType, splitter));
    splitter->addWidget(makeRemoteWidget(rightName, rightType, splitter));
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 1);

    int index = ui.tabs->addTab(
        splitter, QString("%1 | %2").arg(leftName, rightLabel));
    ui.tabs->setCurrentIndex(index);
  });

  QObject::connect(ui.tabs, &QTabWidget::tabCloseRequested, ui.tabs,
                   &QTabWidget::removeTab);

  ui.tabs->tabBar()->setAcceptDrops(true);
  ui.tabs->tabBar()->installEventFilter(this);

  mStagingDisclosure = new QToolButton(this);
  mStagingDisclosure->setCheckable(true);
  mStagingDisclosure->setChecked(false);
  mStagingDisclosure->setArrowType(Qt::RightArrow);
  mStagingDisclosure->setText("Staging Queue");
  mStagingDisclosure->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  mStagingDisclosure->setAutoRaise(true);
  UiPolish::SetDisclosureButton(mStagingDisclosure, "Toggle staging queue");
  mStagingList = new QListWidget(this);
  mStagingList->setVisible(false);
  mStagingList->setMaximumHeight(120);
  mStagingList->setAccessibleName("Staged transfers awaiting review");
  mStagingList->setSelectionMode(QAbstractItemView::ExtendedSelection);
  mStagingList->setDragDropMode(QAbstractItemView::InternalMove);
  mStagingList->setDefaultDropAction(Qt::MoveAction);
  mStagingEmptyState = new QLabel(this);
  UiPolish::SetEmptyState(
      mStagingEmptyState, "No staged transfers",
      "Use Enqueue in Upload or Download to collect work before running it.");
  mStagingEmptyState->hide();
  mStagingBar = new QWidget(this);
  auto *stagingBarLayout = new QHBoxLayout(mStagingBar);
  stagingBarLayout->setContentsMargins(0, 0, 0, 0);
  stagingBarLayout->setSpacing(4);
  mRunStagedButton = new QPushButton("Run All", mStagingBar);
  mRunStagedButton->setToolTip("Execute all staged transfers now.");
  mRunStagedButton->setAccessibleName("Run all staged transfers");
  UiPolish::SetPrimaryButton(mRunStagedButton);
  mClearStagedButton = new QPushButton("Clear", mStagingBar);
  mClearStagedButton->setToolTip(
      "Remove all staged transfers without running them.");
  mClearStagedButton->setAccessibleName("Clear staging queue");
  stagingBarLayout->addWidget(mRunStagedButton);
  stagingBarLayout->addWidget(mClearStagedButton);
  stagingBarLayout->addStretch();
  mStagingBar->setVisible(false);

  QObject::connect(mStagingDisclosure, &QToolButton::toggled, this,
                   [=](bool checked) {
                     mStagingDisclosure->setArrowType(
                         checked ? Qt::DownArrow : Qt::RightArrow);
                     updateStagingEmptyState();
                   });
  QObject::connect(mRunStagedButton, &QPushButton::clicked, this, [this]() {
    if (mStagingList->count() == 0) {
      setStatusMessage("Staging queue is empty.");
      updateStagingEmptyState();
      return;
    }
    int count = mStagingList->count();
    while (mStagingList->count() > 0) {
      auto *item = mStagingList->item(0);
      runStagedTransfer(stagedTransferFromItem(item));
      delete mStagingList->takeItem(0);
    }
    setStatusMessage(
        QString("%1 staged transfer(s) started.").arg(count));
    updateStagingEmptyState();
    saveStagedTransfers();
  });
  QObject::connect(mClearStagedButton, &QPushButton::clicked, this, [this]() {
    mStagingList->clear();
    setStatusMessage("Staging queue cleared.");
    updateStagingEmptyState();
    saveStagedTransfers();
  });

  if (auto *layout =
          qobject_cast<QVBoxLayout *>(ui.tasksListWidget->parentWidget()->layout())) {
    layout->insertWidget(0, mStagingDisclosure);
    layout->insertWidget(1, mStagingList);
    layout->insertWidget(2, mStagingEmptyState);
    layout->insertWidget(3, mStagingBar);
  }
  if (mInitializeRuntime) {
    restoreStagedTransfers();
    // A copy that moved since Start at login was turned on takes the entry
    // over, so the next login doesn't point at a missing file.
    LoginItem().repair(LoginItem::CurrentBinary());
  }
  updateStagingEmptyState();

  mTasksFilter = new QLineEdit(this);
  mTasksFilter->setPlaceholderText("Filter saved tasks...");
  mTasksFilter->setClearButtonEnabled(true);
  mTasksFilter->setAccessibleName("Filter saved tasks");
  UiPolish::SetPathField(mTasksFilter, "Filter saved tasks");
  if (auto *layout =
          qobject_cast<QVBoxLayout *>(ui.tasksListWidget->parentWidget()->layout())) {
    layout->insertWidget(0, mTasksFilter);
    mTasksEmptyState = new QLabel(this);
    UiPolish::SetEmptyState(
        mTasksEmptyState, "No saved tasks yet",
        "Save a transfer from Upload or Download to run it again later.");
    mTasksEmptyState->hide();
    const int listIndex = layout->indexOf(ui.tasksListWidget);
    layout->insertWidget(qMax(0, listIndex), mTasksEmptyState);
  }
  QObject::connect(mTasksFilter, &QLineEdit::textChanged, this,
                   [this](const QString &text) {
                     bool hasAnyTask = false;
                     bool hasVisibleMatch = false;
                     for (int i = 0; i < ui.tasksListWidget->count(); ++i) {
                       auto *item = ui.tasksListWidget->item(i);
                       auto *task =
                           static_cast<JobOptionsListWidgetItem *>(item);
                       if (!task->GetData()) {
                         item->setHidden(false);
                         continue;
                       }
                       hasAnyTask = true;
                       const bool matches =
                           text.isEmpty() ||
                           task->GetData()->description.contains(
                               text, Qt::CaseInsensitive) ||
                           task->GetData()->source.contains(
                               text, Qt::CaseInsensitive) ||
                           task->GetData()->dest.contains(
                               text, Qt::CaseInsensitive);
                       item->setHidden(!matches);
                       hasVisibleMatch = hasVisibleMatch || matches;
                     }
                     if (!hasAnyTask) {
                       showTasksEmptyState(
                           "No saved tasks yet",
                           "Save a transfer from Upload or Download to run it "
                           "again later.");
                     } else if (!text.isEmpty() && !hasVisibleMatch) {
                       showTasksEmptyState(
                           "No matching saved tasks",
                           "Clear the filter or search by task, source, or "
                           "destination.");
                     } else {
                       hideTasksEmptyState();
                     }
                   });

  ui.tasksListWidget->setSelectionMode(QAbstractItemView::ExtendedSelection);
  // A dragged task stays where it's dropped, across restarts. Off while the
  // filter hides some tasks, where a drop's place would be ambiguous.
  ui.tasksListWidget->setDragDropMode(QAbstractItemView::InternalMove);
  ui.tasksListWidget->setDefaultDropAction(Qt::MoveAction);
  QObject::connect(mTasksFilter, &QLineEdit::textChanged, this,
                   [this](const QString &text) {
                     ui.tasksListWidget->setDragDropMode(
                         text.isEmpty() ? QAbstractItemView::InternalMove
                                        : QAbstractItemView::NoDragDrop);
                   });
  // A drag of several tasks moves them one row at a time, and saving rebuilds
  // the list, so the order is read once the drop is over.
  QObject::connect(ui.tasksListWidget->model(), &QAbstractItemModel::rowsMoved,
                   this, [this]() {
                     if (mTaskOrderSavePending) {
                       return;
                     }
                     mTaskOrderSavePending = true;
                     QTimer::singleShot(0, this, [this]() {
                       mTaskOrderSavePending = false;
                       saveTaskOrderFromList();
                     });
                   });

  QObject::connect(ui.tasksListWidget, &QListWidget::itemSelectionChanged, this,
                   [=]() {
                     QList<QListWidgetItem *> sel =
                         ui.tasksListWidget->selectedItems();
                     int validCount = 0;
                     for (auto *item : sel) {
                       auto *task =
                           static_cast<JobOptionsListWidgetItem *>(item);
                       if (task && task->GetData())
                         ++validCount;
                     }
                     const bool hasOne = validCount == 1;
                     const bool hasAny = validCount > 0;
                     ui.buttonDeleteTask->setEnabled(hasAny);
                     ui.buttonEditTask->setEnabled(hasOne);
                     ui.buttonRunTask->setEnabled(hasAny);
                     ui.buttonDryrunTask->setEnabled(hasAny);
                     ui.buttonCopyTaskCmd->setEnabled(hasOne);
                   });

  QObject::connect(ui.buttonRunTask, &QPushButton::clicked, this, [=]() {
    for (auto *item : ui.tasksListWidget->selectedItems()) {
      auto *task = static_cast<JobOptionsListWidgetItem *>(item);
      if (task && task->GetData())
        runItem(task);
    }
  });
  QObject::connect(ui.buttonDryrunTask, &QPushButton::clicked, this, [=]() {
    for (auto *item : ui.tasksListWidget->selectedItems()) {
      auto *task = static_cast<JobOptionsListWidgetItem *>(item);
      if (task && task->GetData())
        runItem(task, true);
    }
  });

  //    QObject::connect(ui.tasksListWidget, &QListWidget::itemDoubleClicked,
  //    this, [=]()
  //    {
  //        editSelectedTask();
  //    });

  QObject::connect(ui.buttonEditTask, &QPushButton::clicked, this,
                   [=]() { editSelectedTask(); });

  QObject::connect(ui.buttonCopyTaskCmd, &QPushButton::clicked, this, [=]() {
    auto *item = static_cast<JobOptionsListWidgetItem *>(
        ui.tasksListWidget->currentItem());
    if (!item || !item->GetData())
      return;
    JobOptions *jo = item->GetData();
    // One line per destination for a task that fans out.
    QStringList lines;
    for (const QString &legDest : jo->destinations()) {
      QStringList cmd;
      cmd << QDir::toNativeSeparators(GetRclone());
      cmd << GetRcloneConf();
      // Run outside the app, so the status bar Limit is its own flag.
      cmd << jo->forDestination(legDest).getCommandLineOptions();
      lines << ShellQuote::CommandLine(cmd, ShellQuote::Native());
    }
    QGuiApplication::clipboard()->setText(lines.join(QChar('\n')));
  });

  ui.tasksListWidget->setContextMenuPolicy(Qt::CustomContextMenu);
  QObject::connect(
      ui.tasksListWidget, &QWidget::customContextMenuRequested, this,
      [=](const QPoint &pos) {
        auto *item = static_cast<JobOptionsListWidgetItem *>(
            ui.tasksListWidget->itemAt(pos));
        if (!item || !item->GetData())
          return;
        QMenu menu;
        QAction *duplicateAction = menu.addAction("Duplicate");
        QAction *exportAction = menu.addAction("Export as script...");
        QAction *chosen = menu.exec(ui.tasksListWidget->mapToGlobal(pos));
        if (chosen == duplicateAction) {
          // Saving rebuilds the list, so the copy's row is found afterwards.
          JobOptions *copy =
              ListOfJobOptions::getInstance()->Duplicate(item->GetData());
          for (int row = 0; copy && row < ui.tasksListWidget->count(); ++row) {
            auto *candidate = static_cast<JobOptionsListWidgetItem *>(
                ui.tasksListWidget->item(row));
            if (candidate->GetData() == copy) {
              ui.tasksListWidget->setCurrentItem(candidate);
              break;
            }
          }
          if (copy) {
            setStatusMessage(QString("Saved \"%1\".").arg(copy->description));
          }
          return;
        }
        if (chosen != exportAction)
          return;

        JobOptions *jo = item->GetData();
        QList<QStringList> commands;
        for (const QString &legDest : jo->destinations()) {
          QStringList cmd;
          cmd << QDir::toNativeSeparators(GetRclone());
          cmd << GetRcloneConf();
          cmd << jo->forDestination(legDest).getCommandLineOptions();
          commands << cmd;
        }

#ifdef Q_OS_WIN
        QString filter = "PowerShell (*.ps1);;Batch (*.bat);;All (*)";
#else
        QString filter = "Shell (*.sh);;All (*)";
#endif
        QString path = QFileDialog::getSaveFileName(
            this, "Export Task Script", jo->description, filter);
        if (path.isEmpty())
          return;

        // The script text carries its own line endings (a .sh keeps LF even
        // when it's written on Windows), so the file isn't opened as text.
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly)) {
          QMessageBox::warning(this, "Export", "Cannot write to " + path);
          return;
        }
        QTextStream out(&f);
        // The file's extension picks the shell, and the platform's own
        // script type is the default for any other name.
#ifdef Q_OS_WIN
        ShellQuote::Shell shell = ShellQuote::Shell::PowerShell;
#else
        ShellQuote::Shell shell = ShellQuote::Shell::Posix;
#endif
        if (path.endsWith(".bat", Qt::CaseInsensitive) ||
            path.endsWith(".cmd", Qt::CaseInsensitive)) {
          shell = ShellQuote::Shell::Batch;
        } else if (path.endsWith(".ps1", Qt::CaseInsensitive)) {
          shell = ShellQuote::Shell::PowerShell;
        } else if (path.endsWith(".sh", Qt::CaseInsensitive)) {
          shell = ShellQuote::Shell::Posix;
        }
        if (shell == ShellQuote::Shell::PowerShell) {
          // Windows PowerShell reads a script with no byte order mark in the
          // system code page, which breaks names outside it.
          out.setGenerateByteOrderMark(true);
        }
        out << ShellQuote::ScriptOf(commands, shell);
      });

  QObject::connect(ui.buttonDeleteTask, &QPushButton::clicked, this, [=]() {
    QList<QListWidgetItem *> sel = ui.tasksListWidget->selectedItems();
    QList<JobOptions *> toDelete;
    for (auto *item : sel) {
      auto *task = static_cast<JobOptionsListWidgetItem *>(item);
      if (task && task->GetData())
        toDelete << task->GetData();
    }
    if (toDelete.isEmpty())
      return;
    QString prompt =
        toDelete.size() == 1
            ? QString("Delete saved task \"%1\"?\n\nThis cannot be undone.")
                  .arg(toDelete.first()->description)
            : QString("Delete %1 saved tasks?\n\nThis cannot be undone.")
                  .arg(toDelete.size());
    int button = QMessageBox::question(this, "Delete Task", prompt,
                                       QMessageBox::Yes | QMessageBox::No,
                                       QMessageBox::No);
    if (button == QMessageBox::Yes) {
      auto *store = ListOfJobOptions::getInstance();
      for (auto *jo : toDelete)
        store->Forget(jo);
    }
  });

  auto *taskStore = ListOfJobOptions::getInstance();
  if (!taskStore->lastLoadError().isEmpty()) {
    QMessageBox::warning(this, "Saved Tasks",
                         taskStore->lastLoadError());
  }
  QObject::connect(taskStore, &ListOfJobOptions::tasksListUpdated, this,
                   [this]() {
                     listTasks();
                     refreshTaskWatchers();
                   });

  QStyle *style = QApplication::style();
  ui.config->setIcon(style->standardIcon(QStyle::SP_FileDialogDetailedView));
  ui.newRemote->setIcon(style->standardIcon(QStyle::SP_FileDialogNewFolder));
  ui.refresh->setIcon(style->standardIcon(QStyle::SP_BrowserReload));
  ui.open->setIcon(style->standardIcon(QStyle::SP_DialogOpenButton));
  ui.buttonDeleteTask->setIcon(style->standardIcon(QStyle::SP_TrashIcon));
  ui.buttonEditTask->setIcon(UiPolish::FileIcon());
  ui.buttonRunTask->setIcon(style->standardIcon(QStyle::SP_CommandLink));
  ui.buttonCopyTaskCmd->setIcon(UiPolish::CopyIcon());
  ui.buttonDryrunTask->setIcon(style->standardIcon(QStyle::SP_FileDialogContentsView));
  ui.buttonDryrunTask->setText("Dry Run");
  ui.buttonCopyTaskCmd->setText("Copy Command");
  ui.buttonDryrunTask->setToolTip("Dry-run selected task(s) with --dry-run.");
  ui.buttonRunTask->setToolTip("Run selected saved task(s). Shift/Ctrl-click to select multiple.");
  ui.buttonEditTask->setToolTip("Edit task options (single selection only).");
  ui.buttonDeleteTask->setToolTip("Delete selected saved task(s).");
  ui.buttonCopyTaskCmd->setToolTip(
      QString("Copy the selected task's rclone command, quoted for %1 "
              "(single selection only).")
          .arg(ShellQuote::Name(ShellQuote::Native())));
  ui.buttonDryrunTask->setAccessibleName("Dry run selected tasks");
  ui.buttonRunTask->setAccessibleName("Run selected tasks");
  ui.buttonEditTask->setAccessibleName("Edit selected task");
  ui.buttonDeleteTask->setAccessibleName("Delete selected tasks");
  ui.buttonCopyTaskCmd->setAccessibleName("Copy selected task command");
  UiPolish::SetPrimaryButton(ui.buttonRunTask);
  UiPolish::SetDestructiveButton(ui.buttonDeleteTask);

  if (ScheduleManager::isSupported()) {
    auto *scheduleBtn = new QPushButton("Schedule", this);
    scheduleBtn->setObjectName("scheduleTask");
    scheduleBtn->setIcon(style->standardIcon(QStyle::SP_FileDialogDetailedView));
    scheduleBtn->setToolTip("Install a native OS scheduled task for the selected saved task.");
    scheduleBtn->setAccessibleName("Schedule selected task");
    scheduleBtn->setEnabled(false);
    auto *unscheduleBtn = new QPushButton("Unschedule", this);
    unscheduleBtn->setObjectName("unscheduleTask");
    unscheduleBtn->setIcon(style->standardIcon(QStyle::SP_DialogDiscardButton));
    unscheduleBtn->setToolTip("Remove the OS scheduled task for the selected saved task.");
    unscheduleBtn->setAccessibleName("Unschedule selected task");
    unscheduleBtn->setEnabled(false);

    // Fixed like the buttons before them. Otherwise these two split the
    // row's spare width and stretch to several hundred pixels each.
    scheduleBtn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    unscheduleBtn->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    // Ahead of the stretch that keeps the row packed to the left.
    if (auto *layout = qobject_cast<QBoxLayout *>(
            ui.buttonDeleteTask->parentWidget()->layout())) {
      const int after = layout->indexOf(ui.buttonCopyTaskCmd) + 1;
      layout->insertWidget(after, scheduleBtn);
      layout->insertWidget(after + 1, unscheduleBtn);
    }

    QObject::connect(ui.tasksListWidget, &QListWidget::itemSelectionChanged,
                     this, [=]() {
                       QList<QListWidgetItem *> sel =
                           ui.tasksListWidget->selectedItems();
                       bool hasOne = false;
                       for (auto *item : sel) {
                         auto *t =
                             static_cast<JobOptionsListWidgetItem *>(item);
                         if (t && t->GetData()) {
                           hasOne = true;
                           break;
                         }
                       }
                       scheduleBtn->setEnabled(hasOne);
                       unscheduleBtn->setEnabled(hasOne);
                     });

    QObject::connect(scheduleBtn, &QPushButton::clicked, this,
                     [this, scheduleBtn, unscheduleBtn]() {
      auto *item = static_cast<JobOptionsListWidgetItem *>(
          ui.tasksListWidget->currentItem());
      if (!item || !item->GetData()) {
        return;
      }
      const QString taskName = item->GetData()->description;
      ScheduleDialog dialog(taskName, this);
      if (dialog.exec() != QDialog::Accepted) {
        return;
      }

      const QString interval = dialog.interval();
      const QString time = dialog.time();
      const QStringList conditionArgs =
          RunConditions::ToArguments(dialog.conditions());

      scheduleBtn->setEnabled(false);
      unscheduleBtn->setEnabled(false);
      setStatusMessage(QString("Scheduling \"%1\"...").arg(taskName));
      ScheduleManager::installScheduleAsync(
          taskName, interval, time, this,
          [this, scheduleBtn, unscheduleBtn, taskName,
           interval](bool ok, const QString &error) {
            scheduleBtn->setEnabled(true);
            unscheduleBtn->setEnabled(true);
            if (ok) {
              setStatusMessage(
                  QString("Scheduled \"%1\" (%2)").arg(taskName, interval));
            } else {
              QMessageBox::warning(this, "Schedule failed",
                                   QString("Could not schedule \"%1\":\n%2")
                                       .arg(taskName, error));
            }
          },
          conditionArgs);
    });

    QObject::connect(unscheduleBtn, &QPushButton::clicked, this,
                     [this, scheduleBtn, unscheduleBtn]() {
      auto *item = static_cast<JobOptionsListWidgetItem *>(
          ui.tasksListWidget->currentItem());
      if (!item || !item->GetData())
        return;
      QString taskName = item->GetData()->description;
      scheduleBtn->setEnabled(false);
      unscheduleBtn->setEnabled(false);
      setStatusMessage(QString("Removing schedule for \"%1\"...").arg(taskName));
      ScheduleManager::removeScheduleAsync(
          taskName, this,
          [this, scheduleBtn, unscheduleBtn,
           taskName](bool ok, const QString &error) {
            scheduleBtn->setEnabled(true);
            unscheduleBtn->setEnabled(true);
            if (ok) {
              setStatusMessage(
                  QString("Removed schedule for \"%1\"").arg(taskName));
            } else {
              QMessageBox::warning(this, "Unschedule failed",
                                   QString("Could not remove schedule:\n%1")
                                       .arg(error));
            }
          });
    });
  }

  mUploadIcon = style->standardIcon(QStyle::SP_ArrowUp);
  mDownloadIcon = style->standardIcon(QStyle::SP_ArrowDown);

  ui.tabs->tabBar()->setTabButton(0, QTabBar::RightSide, nullptr);
  ui.tabs->tabBar()->setTabButton(0, QTabBar::LeftSide, nullptr);
  ui.tabs->tabBar()->setTabButton(1, QTabBar::RightSide, nullptr);
  ui.tabs->tabBar()->setTabButton(1, QTabBar::LeftSide, nullptr);
  ui.tabs->tabBar()->setTabButton(2, QTabBar::RightSide, nullptr);
  ui.tabs->tabBar()->setTabButton(2, QTabBar::LeftSide, nullptr);
  ui.tabs->tabBar()->installEventFilter(this);
  ui.tabs->setCurrentIndex(0);

  listTasks();

  auto *stalenessTimer = new QTimer(this);
  stalenessTimer->setInterval(5 * 60 * 1000);
  QObject::connect(stalenessTimer, &QTimer::timeout, this,
                   &MainWindow::checkStaleness);
  stalenessTimer->start();
  QTimer::singleShot(30000, this, &MainWindow::checkStaleness);

  QObject::connect(&mSystemTray, &QSystemTrayIcon::activated, this,
                   [=](QSystemTrayIcon::ActivationReason reason) {
                     if (reason == QSystemTrayIcon::DoubleClick ||
                         reason == QSystemTrayIcon::Trigger) {
                       showNormal();
                       mSystemTray.setVisible(mAlwaysShowInTray);
#ifdef Q_OS_MACOS
                       osxShowDockIcon();
#endif
                     }
                   });

  QObject::connect(&mSystemTray, &QSystemTrayIcon::messageClicked, this, [=]() {
    showNormal();
    mSystemTray.setVisible(mAlwaysShowInTray);
#ifdef Q_OS_MACOS
    osxShowDockIcon();
#endif

    ui.tabs->setCurrentIndex(1);
    if (mLastFinished) {
      mLastFinished->showDetails();
      ui.jobsArea->ensureWidgetVisible(mLastFinished);
    }
  });

  QMenu *trayMenu = new QMenu(this);
  QObject::connect(
      trayMenu->addAction("&Show"), &QAction::triggered, this, [=]() {
        MainWindow::setWindowState((windowState() & ~Qt::WindowMinimized) |
                                   Qt::WindowActive);
        MainWindow::show();  // bring window to top on macOS
        MainWindow::raise(); // bring window from minimized state on macOS
        MainWindow::activateWindow(); // bring window to front/unminimize on
                                      // windows
        mSystemTray.setVisible(mAlwaysShowInTray);
#ifdef Q_OS_MACOS
        osxShowDockIcon();
#endif
      });
  QAction *trayHistory = trayMenu->addAction("Job &History");
  QObject::connect(trayHistory, &QAction::triggered, this,
                   &MainWindow::showJobHistory);
  mWatchMenu = trayMenu->addMenu("Watch &Folders");
  QAction *stopAll = trayMenu->addAction("S&top All Jobs");
  stopAll->setObjectName("trayStopAllJobs");
  QObject::connect(stopAll, &QAction::triggered, this,
                   &MainWindow::stopAllJobs);
  QAction *unmountEvery = trayMenu->addAction("&Unmount All");
  unmountEvery->setObjectName("trayUnmountAll");
  QObject::connect(unmountEvery, &QAction::triggered, this,
                   &MainWindow::unmountAll);
  // Looked up each time the menu opens, since cards come and go in several
  // places.
  const auto refreshStops = [this, stopAll, unmountEvery]() {
    stopAll->setEnabled(!mTransferQueue.isEmpty() ||
                        !RunningCards<JobWidget>().isEmpty() ||
                        !RunningCards<RcJobWidget>().isEmpty() ||
                        !RunningCards<StreamWidget>().isEmpty());
    const QList<MountWidget *> mounts = AllCards<MountWidget>();
    unmountEvery->setEnabled(
        std::any_of(mounts.cbegin(), mounts.cend(), [](MountWidget *mount) {
          return mount->isRunning() || mount->remountScheduled();
        }));
  };
  QObject::connect(trayMenu, &QMenu::aboutToShow, this, refreshStops);
  refreshStops();
  QObject::connect(trayMenu->addAction("&Quit"), &QAction::triggered, this,
                   &QWidget::close);
  mSystemTray.setContextMenu(trayMenu);

  QAction *historyAction = new QAction("Job &History", this);
  QObject::connect(historyAction, &QAction::triggered, this,
                   &MainWindow::showJobHistory);
  ui.menuFile->insertAction(ui.quit, historyAction);
  auto *configMenu = new QMenu("Switch &Config", this);
  ui.menuFile->insertMenu(ui.quit, configMenu);
  auto rebuildConfigMenu = [this, configMenu]() {
    configMenu->clear();
    auto settings = GetSettings();
    QStringList configs =
        settings->value("Settings/configProfiles").toStringList();
    QString current =
        settings->value("Settings/rcloneConf").toString();
    for (const QString &path : configs) {
      QAction *action = configMenu->addAction(QFileInfo(path).fileName());
      action->setToolTip(path);
      action->setCheckable(true);
      action->setChecked(path == current);
      QObject::connect(action, &QAction::triggered, this,
                       [this, path]() {
                         auto s = GetSettings();
                         s->setValue("Settings/rcloneConf", path);
                         SetRcloneConf(path);
                         rcloneListRemotes();
                         setStatusMessage("Switched to " +
                                          QFileInfo(path).fileName());
                       });
    }
    if (!configs.isEmpty()) {
      configMenu->addSeparator();
    }
    auto *addConfig = configMenu->addAction("Add Config File...");
    QObject::connect(addConfig, &QAction::triggered, this, [this, rebuildConfigMenu = std::function<void()>()]() mutable {
      QString path = QFileDialog::getOpenFileName(
          this, "Select rclone config file");
      if (path.isEmpty())
        return;
      auto s = GetSettings();
      QStringList configs =
          s->value("Settings/configProfiles").toStringList();
      if (!configs.contains(path)) {
        configs.append(path);
        s->setValue("Settings/configProfiles", configs);
      }
      s->setValue("Settings/rcloneConf", path);
      SetRcloneConf(path);
      rcloneListRemotes();
      setStatusMessage("Switched to " + QFileInfo(path).fileName());
    });
  };
  rebuildConfigMenu();
  QObject::connect(configMenu, &QMenu::aboutToShow, this, rebuildConfigMenu);

  auto *bookmarkMenu = new QMenu("&Bookmarks", this);
  ui.menuFile->insertMenu(ui.quit, bookmarkMenu);
  QObject::connect(bookmarkMenu, &QMenu::aboutToShow, this, [this, bookmarkMenu, makeRemoteWidget]() {
    bookmarkMenu->clear();
    auto settings = GetSettings();
    QStringList bookmarks =
        settings->value("Settings/bookmarks").toStringList();
    for (const QString &bm : bookmarks) {
      QAction *action = bookmarkMenu->addAction(bm);
      QObject::connect(action, &QAction::triggered, this, [this, bm, makeRemoteWidget]() {
        QString remoteName;
        QString folder;
        if (!SplitRemoteTarget(bm, &remoteName, &folder)) return;
        QString remoteType =
            remoteName == LocalFilesystemRemote() ? "local" : "unknown";
        for (int i = 0; i < ui.remotes->count(); ++i) {
          if (ui.remotes->item(i)->text() == remoteName) {
            remoteType = ui.remotes->item(i)->data(Qt::UserRole).toString();
            break;
          }
        }
        auto *remote = makeRemoteWidget(remoteName, remoteType, ui.tabs);
        int index = ui.tabs->addTab(remote, bm);
        ui.tabs->setCurrentIndex(index);
        // The tab opens at the bookmarked folder, not the top of the remote.
        remote->openPath(folder);
      });
    }
    if (!bookmarks.isEmpty()) {
      bookmarkMenu->addSeparator();
      auto *manage = bookmarkMenu->addAction("Manage Bookmarks…");
      QObject::connect(manage, &QAction::triggered, this, [this]() {
        QDialog dlg(this);
        dlg.setWindowTitle("Manage Bookmarks");
        dlg.resize(450, 350);
        auto *layout = new QVBoxLayout(&dlg);
        auto *list = new QListWidget(&dlg);
        list->setDragDropMode(QAbstractItemView::InternalMove);
        list->setDefaultDropAction(Qt::MoveAction);
        auto s = GetSettings();
        QStringList bm = s->value("Settings/bookmarks").toStringList();
        list->addItems(bm);
        layout->addWidget(list);
        auto *hint = new QLabel("Drag items to reorder. Select one and click "
                                "Remove to take it off the list.",
                                &dlg);
        hint->setWordWrap(true);
        layout->addWidget(hint);
        auto *buttons = new QDialogButtonBox(
            QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
        // The Delete key this dialog used to promise was never wired up.
        auto *remove =
            buttons->addButton("Remove", QDialogButtonBox::ActionRole);
        remove->setEnabled(false);
        QObject::connect(list, &QListWidget::itemSelectionChanged, remove,
                         [list, remove]() {
                           remove->setEnabled(!list->selectedItems().isEmpty());
                         });
        QObject::connect(remove, &QPushButton::clicked, list, [list]() {
          const QList<QListWidgetItem *> selected = list->selectedItems();
          for (QListWidgetItem *item : selected) {
            delete list->takeItem(list->row(item));
          }
        });
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg,
                         &QDialog::accept);
        QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg,
                         &QDialog::reject);
        layout->addWidget(buttons);
        if (dlg.exec() == QDialog::Accepted) {
          QStringList result;
          for (int i = 0; i < list->count(); ++i)
            result << list->item(i)->text();
          s->setValue("Settings/bookmarks", result);
          setStatusMessage(
              QString("Bookmarks updated (%1 items).").arg(result.size()));
        }
      });
      auto *clearAll = bookmarkMenu->addAction("Clear All Bookmarks");
      QObject::connect(clearAll, &QAction::triggered, this, [this]() {
        auto s = GetSettings();
        s->remove("Settings/bookmarks");
        setStatusMessage("Bookmarks cleared.");
      });
    } else {
      auto *empty = bookmarkMenu->addAction("No bookmarks saved");
      empty->setEnabled(false);
    }
  });

  auto *searchAction = new QAction("Search &Remotes...", this);
  searchAction->setToolTip(
      "Search for a filename across all configured remotes.");
  ui.menuFile->insertAction(ui.quit, searchAction);
  QObject::connect(searchAction, &QAction::triggered, this, [this]() {
    QStringList remotes;
    for (int i = 0; i < ui.remotes->count(); ++i) {
      auto *item = ui.remotes->item(i);
      if ((item->flags() & Qt::ItemIsEnabled) && !item->isHidden())
        remotes << item->text();
    }
    if (remotes.isEmpty()) {
      QMessageBox::information(this, "Search",
                               "No remotes configured. Add a remote first.");
      return;
    }
    auto *dlg = new CrossRemoteSearchDialog(remotes, this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->show();
  });

  ui.menuFile->insertSeparator(ui.quit);

  mStatusMessage = new QLabel();
  mStatusMessage->setMinimumWidth(0);
  mStatusMessage->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  // Lines up with the content above instead of touching the window edge.
  mStatusMessage->setContentsMargins(8, 0, 0, 0);
  ui.statusBar->addWidget(mStatusMessage, 1);

  auto *bwLabel = new QLabel("Limit:", this);
  UiPolish::SetMuted(bwLabel);
  mBandwidthLimit = new QLineEdit(this);
  mBandwidthLimit->setMaximumWidth(90);
  mBandwidthLimit->setPlaceholderText("off");
  static const QString kLimitTip =
      QStringLiteral("Bandwidth limit shared by every transfer without a "
                     "limit of its own (e.g. 10M, 1G, or off). A change "
                     "applies to running transfers too.");
  mBandwidthLimit->setToolTip(kLimitTip);
  mBandwidthLimit->setAccessibleName("Global bandwidth limit");
  // rclone 1.76.0 refuses a malformed limit when each job starts, so one is
  // marked here and never saved.
  const auto checkLimit = [this]() {
    const QString text = mBandwidthLimit->text().trimmed();
    const QString problem = BwlimitTimetable::Problem(text);
    UiPolish::SetFieldState(mBandwidthLimit,
                            problem.isEmpty() ? QString() : "error");
    QString tip = kLimitTip;
    if (!problem.isEmpty()) {
      // Runs leave out a saved limit rclone refuses (see JobOptions).
      const bool saved =
          GetSettings()->value("Settings/globalBandwidthLimit").toString()
              .trimmed() == text;
      tip = problem + (saved ? QStringLiteral(" Transfers run without a "
                                              "limit until it's fixed.")
                             : QStringLiteral(" It isn't saved."));
    }
    mBandwidthLimit->setToolTip(tip);
    return problem;
  };
  {
    auto settings = GetSettings();
    mBandwidthLimit->setText(
        settings->value("Settings/globalBandwidthLimit").toString());
  }
  // One saved before rclone 1.76.0 can hold a time it now refuses.
  checkLimit();
  QObject::connect(mBandwidthLimit, &QLineEdit::textChanged, this, [this]() {
    UiPolish::SetFieldState(mBandwidthLimit, QString());
    mBandwidthLimit->setToolTip(kLimitTip);
  });
  QObject::connect(mBandwidthLimit, &QLineEdit::editingFinished, this,
                   [this, checkLimit]() {
                     const QString problem = checkLimit();
                     if (!problem.isEmpty()) {
                       setStatusMessage(
                           QStringLiteral("Bandwidth limit not saved. %1")
                               .arg(problem));
                       return;
                     }
                     auto settings = GetSettings();
                     settings->setValue("Settings/globalBandwidthLimit",
                                        mBandwidthLimit->text().trimmed());
                     sharedBandwidth()->setLimit(
                         mBandwidthLimit->text().trimmed());
                   });
  auto *snailBtn = new QToolButton(this);
  snailBtn->setCheckable(true);
  snailBtn->setText("Slow");
  snailBtn->setToolTip(
      "Snail mode: toggle between full speed and a 128K limit shared by "
      "all transfers. Click again to restore full speed.");
  snailBtn->setAccessibleName("Snail mode bandwidth throttle");
  QObject::connect(snailBtn, &QToolButton::toggled, this,
                   [this, snailBtn](bool checked) {
                     if (checked) {
                       mBandwidthLimit->setText("128K");
                       snailBtn->setText("Slow");
                     } else {
                       mBandwidthLimit->clear();
                       snailBtn->setText("Full");
                     }
                     auto settings = GetSettings();
                     settings->setValue("Settings/globalBandwidthLimit",
                                        mBandwidthLimit->text().trimmed());
                     sharedBandwidth()->setLimit(
                         mBandwidthLimit->text().trimmed());
                   });

  ui.statusBar->addPermanentWidget(bwLabel);
  ui.statusBar->addPermanentWidget(mBandwidthLimit);
  ui.statusBar->addPermanentWidget(snailBtn);

  mStatsLabel = new QLabel();
  mStatsLabel->setObjectName("transferTotals");
  mStatsLabel->setAccessibleName("Transfer totals");
  UiPolish::SetMuted(mStatsLabel);
  mStatsLabel->setContextMenuPolicy(Qt::CustomContextMenu);
  QObject::connect(mStatsLabel, &QWidget::customContextMenuRequested, this,
                   [this](const QPoint &pos) {
                     QMenu menu(mStatsLabel);
                     QAction *reset = menu.addAction("Reset totals");
                     reset->setObjectName("resetTransferTotals");
                     QObject::connect(reset, &QAction::triggered, this,
                                      &MainWindow::resetTransferTotals);
                     menu.exec(mStatsLabel->mapToGlobal(pos));
                   });
  ui.statusBar->addPermanentWidget(mStatsLabel);
  updateGlobalStats();

  mErrorLog = new QPlainTextEdit(this);
  mErrorLog->setReadOnly(true);
  mErrorLog->setMaximumHeight(140);
  mErrorLog->setMaximumBlockCount(500);
  mErrorLog->setVisible(false);
  mErrorLog->setAccessibleName("Real-time error log");
  UiPolish::SetOutputView(mErrorLog, "Error log");
  mErrorLogToggle = new QToolButton(this);
  mErrorLogToggle->setCheckable(true);
  mErrorLogToggle->setChecked(false);
  mErrorLogToggle->setArrowType(Qt::RightArrow);
  mErrorLogToggle->setText("Error Log");
  mErrorLogToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  mErrorLogToggle->setAutoRaise(true);
  mErrorLogToggle->setAccessibleName("Toggle error log panel");
  UiPolish::SetDisclosureButton(mErrorLogToggle, "Toggle error log");
  QObject::connect(mErrorLogToggle, &QToolButton::toggled, this,
                   [this](bool checked) {
                     mErrorLog->setVisible(checked);
                     mErrorLogToggle->setArrowType(
                         checked ? Qt::DownArrow : Qt::RightArrow);
                   });
  if (QLayout *layout = ui.jobsArea->parentWidget()->layout()) {
    layout->addWidget(mErrorLogToggle);
    layout->addWidget(mErrorLog);
  }
  mErrorBadge = new QToolButton(this);
  mErrorBadge->setAutoRaise(true);
  mErrorBadge->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  mErrorBadge->setIcon(
      QApplication::style()->standardIcon(QStyle::SP_MessageBoxWarning));
  mErrorBadge->setAccessibleName("Background errors");
  mErrorBadge->setVisible(false);
  ui.statusBar->addPermanentWidget(mErrorBadge);
  QObject::connect(mErrorBadge, &QToolButton::clicked, this,
                   &MainWindow::showErrorQueue);

  Diagnostics::setLogCallback(
      [this](const QString &source, const QString &line) {
        mErrorLog->appendPlainText(
            QString("[%1] %2").arg(source, line));
        if (source == "job") {
          appendBackgroundError(source, line);
        }
      });

  if (!mInitializeRuntime) {
    return;
  }

  QTimer::singleShot(0, ui.remotes, SLOT(setFocus()));
  refreshTaskWatchers();

  // A saved path whose file is gone (rclone uninstalled or moved) counts as
  // no rclone, so the app looks again instead of failing every call.
  QString rclone = GetRclone();
  if (rclone.isEmpty() || !QFileInfo(rclone).isFile()) {
    rclone = RcloneInstaller::FindDownloaded();
    if (rclone.isEmpty()) {
      rclone = QStandardPaths::findExecutable("rclone");
    }
    if (rclone.isEmpty()) {
      // After the window is up, so the question has something to sit on.
      QTimer::singleShot(0, this, &MainWindow::offerRcloneDownload);
    } else {
      useRclone(rclone);
    }
  } else {
    rcloneGetVersion();
  }
}

void MainWindow::useRclone(const QString &path) {
  QString stored = QDir::toNativeSeparators(path);
#if defined(Q_OS_WIN32)
  // A portable copy keeps working after its folder moves.
  if (IsPortableMode() &&
      QFileInfo(path).absolutePath().compare(
          QCoreApplication::applicationDirPath(), Qt::CaseInsensitive) == 0) {
    stored = QFileInfo(path).fileName();
  }
#endif
  auto settings = GetSettings();
  settings->setValue("Settings/rclone", stored);
  SetRclone(stored);
  // Without this a first start that found rclone showed no remotes until
  // the next start.
  rcloneGetVersion();
}

// With no --config rclone picks its config file itself, and the app never
// knew which: Preferences showed an empty field, Backup looked where Linux
// keeps it, and edits to the file went unnoticed. So the app asks rclone and
// keeps that path until someone picks a file in Preferences or Switch Config.
// A path the app filled in is asked again on every start, since another
// rclone or RCLONE_CONFIG can move it.
void MainWindow::mapRcloneConfig() {
  auto settings = GetSettings();
  const QString current = settings->value("Settings/rcloneConf").toString();
  if (!current.isEmpty() &&
      current != settings->value("Settings/rcloneConfMapped").toString()) {
    return;
  }
  RcloneInstaller::AskConfigPath(
      GetRclone(), this, [this, current](const QString &reported) {
        const QString stored = RcloneInstaller::ConfigPathToStore(
            reported, IsPortableMode(), QCoreApplication::applicationDirPath());
        if (stored.isEmpty()) {
          return;
        }
        auto s = GetSettings();
        // Preferences may have saved a file of its own while rclone answered.
        if (s->value("Settings/rcloneConf").toString() != current) {
          return;
        }
        if (!RcloneInstaller::EnsureConfigFile(reported)) {
          qWarning().noquote() << "Couldn't create the rclone config file"
                               << QDir::toNativeSeparators(reported);
        }
        s->setValue("Settings/rcloneConf", stored);
        s->setValue("Settings/rcloneConfMapped", stored);
        SetRcloneConf(stored);
        if (stored != current) {
          qInfo().noquote() << "rclone config:"
                            << QDir::toNativeSeparators(reported);
          if (!current.isEmpty()) {
            // A different rclone keeps its remotes somewhere else.
            rcloneListRemotes();
          }
        }
      });
}

void MainWindow::offerRcloneDownload() {
  RcloneInstaller::OfferDownload(
      this, RcloneInstaller::Download::Source(), RcloneInstaller::InstallDir(),
      [this](RcloneInstaller::SetupChoice choice, const QString &path) {
        switch (choice) {
        case RcloneInstaller::SetupChoice::Installed:
          setStatusMessage(QString("rclone saved to %1")
                               .arg(QDir::toNativeSeparators(path)));
          useRclone(path);
          break;
        case RcloneInstaller::SetupChoice::ChooseManually:
          emit ui.preferences->trigger();
          break;
        case RcloneInstaller::SetupChoice::Later:
          setStatusMessage("No rclone yet. Preferences can download it or "
                           "use one you already have.");
          break;
        }
      });
}

void MainWindow::ensureTrayIconVisible() {
  // Covers the --minimized/--tray command-line flags, which hide the window
  // regardless of the alwaysShowInTray setting.
  mSystemTray.setVisible(true);
}

void MainWindow::bringToFront() {
  setWindowState((windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
  show();
  raise();
  activateWindow();
#ifdef Q_OS_MACOS
  osxShowDockIcon();
#endif
  if (mAlwaysShowInTray || mCloseToTray) {
    mSystemTray.setVisible(mAlwaysShowInTray);
  }
}

MainWindow::~MainWindow() {
  auto settings = GetSettings();
  settings->setValue("MainWindow/geometry", saveGeometry());

  QStringList openTabs;
  for (int i = 0; i < ui.tabs->count(); ++i) {
    if (auto *remote = qobject_cast<RemoteWidget *>(ui.tabs->widget(i))) {
      // The remote's name, which the restore looks up. A bookmark tab's
      // title is "remote:folder".
      openTabs << remote->remoteName();
    }
  }
  settings->setValue("MainWindow/openTabs", openTabs);
}

void MainWindow::rcloneGetVersion() {
  bool firstTime = mFirstTime;
  mFirstTime = false;

  if (RemoteDaemon::IsEnabled()) {
    const RemoteDaemon::Settings remote = RemoteDaemon::Load();
    setStatusMessage(QString("Connecting to the remote rclone at %1...")
                         .arg(remote.url));
    RemoteDaemon::Call(
        remote, "core/version", QJsonObject(), this,
        [this, remote](const QJsonObject &version, const QString &error) {
          if (!error.isEmpty()) {
            setStatusMessage(error);
            ui.remotes->clear();
            showRemotesEmptyState("Can't reach the remote rclone", error);
            appendBackgroundError("Remote rclone", error);
            return;
          }
          setStatusMessage(RemoteDaemon::DescribeVersion(version, remote.url));
          // What the remote rclone can do over the API, preview included.
          GetSettings()->setValue("Settings/remoteDaemonVersion",
                                  version.value("version").toString());
          rcloneListRemotes();
        });
    return;
  }

  auto *p = new QProcess();

  QObject::connect(
      p,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      this, [=](int code, QProcess::ExitStatus) {
        // "-DEV" kept: the selfupdate offer treats a dev build by the
        // release it leads up to, which the stored number no longer shows
        QString rcloneVersionAsPrinted;
        if (code == 0) {
          QString version = p->readAllStandardOutput().trimmed();

          // extract rclone version - numbers only
          QString rclone_info1 = version;
          QString rclone_version_no;
          const qsizetype lineBreak = rclone_info1.indexOf('\n');
          if (lineBreak != -1) {
            rclone_info1.remove(lineBreak, rclone_info1.length() - lineBreak);
            rclone_version_no = rclone_info1;
            rclone_version_no.replace("rclone v", "");
            rcloneVersionAsPrinted = rclone_version_no.trimmed();
            rclone_version_no.replace("-DEV", "");
          } else {
            // for very old rclone versions format was one line only
            rclone_version_no = rclone_info1.trimmed();
            rclone_version_no.replace("rclone v", "");
            rcloneVersionAsPrinted = rclone_version_no;
            rclone_version_no.replace("-DEV", "");
          }
          // save current version no in settings
          auto settings = GetSettings();
          settings->setValue("Settings/rcloneVersion", rclone_version_no);

#if defined(Q_OS_WIN32)
          // check if required version
          unsigned int result =
              compareVersion(rclone_version_no.toStdString(), "1.50");

          if (result == 2) {
            QMessageBox::warning(
                this, "Mount unavailable",
                "Mounting requires rclone v1.50 or newer. "
                "You have v" +
                    rclone_version_no +
                    ".\n\nMount is disabled until rclone is updated.");
          };
#endif

          QStringList lines = version.split("\n", Qt::SkipEmptyParts);
          QString rclone_info2;
          QString rclone_info3;

          int counter = 0;
          foreach (QString line, lines) {
            line = line.trimmed();
            if (counter == 1)
              rclone_info2 = line.replace("- ", "");
            if (counter == 2)
              rclone_info3 = line.replace("- ", "");
            counter++;
          };

          QFileInfo appBundlePath;
#ifdef Q_OS_MACOS
          if (IsPortableMode()) {

            QFileInfo applicationPath(qApp->applicationFilePath());
            QFileInfo MacOSPath(applicationPath.dir().path());
            QFileInfo ContentsPath(MacOSPath.dir().path());
            appBundlePath = QFileInfo(ContentsPath.dir().path());

          // The bar shows the version; the path and platform go in the
          // tooltip, since a long path used to be cut off mid-word.
          setStatusMessage(
              rclone_info1,
              rclone_info1 + " in " +
                  QDir::toNativeSeparators(GetRclone().replace(
                      appBundlePath.fileName() + "/Contents/MacOS/../../../",
                      "")) +
                  ", " + rclone_info2 + ", " + rclone_info3);

          } else {

            setStatusMessage(rclone_info1,
                             rclone_info1 + " in " +
                                 QDir::toNativeSeparators(GetRclone()) + ", " +
                                 rclone_info2 + ", " + rclone_info3);
          }
#else
#ifdef Q_OS_WIN
          setStatusMessage(rclone_info1,
                           rclone_info1 + " in " +
                               QDir::toNativeSeparators(GetRclone()) + ", " +
                               rclone_info2 + ", " + rclone_info3);
#else
          if (IsPortableMode()) {
            QString xdg_config_home = qgetenv("XDG_CONFIG_HOME");
            QString appImageConfigFolder = xdg_config_home.right(xdg_config_home.length()-xdg_config_home.lastIndexOf("/"));

            setStatusMessage(rclone_info1,
                             rclone_info1 + " in " +
                                 QDir::toNativeSeparators(GetRclone().replace(
                                     appImageConfigFolder + "/..", "")) +
                                 ", " + rclone_info2 + ", " + rclone_info3);
          } else {
            setStatusMessage(rclone_info1,
                             rclone_info1 + " in " +
                                 QDir::toNativeSeparators(GetRclone()) + ", " +
                                 rclone_info2 + ", " + rclone_info3);
         }
#endif
#endif

          // warn (non-blocking) when the detected rclone is older than the
          // reviewed security floor in rclone_security_floor.cpp
          // the printed version keeps "-DEV", which the floor needs: a dev
          // build of the floor release may predate its fixes
          if (RcloneSecurityFloor::IsBelowFloor(rcloneVersionAsPrinted)) {
            setStatusMessage(
                mStatusMessage->text() + " (security update available)",
                mStatusMessage->toolTip() + "\nrclone " +
                    rcloneVersionAsPrinted +
                    " has security fixes available. Update to " +
                    RcloneSecurityFloor::kMinimumVersion + " or newer.");
            const QString warnedKey =
                RcloneSecurityFloor::WarnedKey(rcloneVersionAsPrinted);
            if (settings->value("Settings/rcloneCveWarnedVersion").toString() !=
                warnedKey) {
              settings->setValue("Settings/rcloneCveWarnedVersion", warnedKey);
              QMessageBox::warning(
                  this, "rclone update recommended",
                  QString("You are running rclone %1.\n\n%2\n\nPlease update "
                          "rclone to %3 or newer.")
                      .arg(rcloneVersionAsPrinted,
                           RcloneSecurityFloor::AdvisorySummary(),
                           RcloneSecurityFloor::kMinimumVersion));
            }
          }

          mapRcloneConfig();
          rcloneListRemotes();
        } else {
          QString error =
              QString::fromUtf8(p->readAllStandardError()).trimmed();

          if (error.contains("RCLONE_CONFIG_PASS")) {
            // encrypted rclone.conf - ask for the password and retry
            bool ok = false;
            QString password = QInputDialog::getText(
                this, qApp->applicationDisplayName(),
                "Enter password for your encrypted rclone "
                "configuration file:",
                QLineEdit::Password, QString(), &ok);
            if (ok) {
              SetRclonePassword(password);
              rcloneGetVersion();
              p->deleteLater();
              return;
            }
            // user cancelled - keep the app open so they can fix it
            // in preferences instead of silently exiting
          }

          if (firstTime) {
            QMessageBox dlg(this);
            dlg.setIcon(QMessageBox::Warning);
            if (p->error() == QProcess::FailedToStart) {
              dlg.setWindowTitle("rclone not found");
              dlg.setText(
                  "Could not find a working rclone executable.\n\n"
                  "Rclone is the command-line tool that powers all transfers. "
                  "Install it, then set its location in Preferences.");
            } else {
              dlg.setWindowTitle("rclone error");
              dlg.setText(
                  "Cannot verify the rclone installation.\n\n"
                  "Check that rclone is installed and the path in Preferences "
                  "points to a working rclone binary." +
                  (error.isEmpty()
                       ? QString()
                       : "\n\nrclone reported:\n" + error.left(500)));
            }
            auto *downloadBtn =
                dlg.addButton("Open Download Page", QMessageBox::HelpRole);
            auto *browseBtn =
                dlg.addButton("Browse for rclone...", QMessageBox::ActionRole);
            dlg.addButton("Open Preferences", QMessageBox::AcceptRole);
            dlg.exec();
            if (dlg.clickedButton() == downloadBtn) {
              QDesktopServices::openUrl(
                  QUrl("https://rclone.org/downloads/"));
              emit ui.preferences->trigger();
            } else if (dlg.clickedButton() == browseBtn) {
              QString rclone = QFileDialog::getOpenFileName(
                  this, "Select rclone executable");
              if (!rclone.isEmpty()) {
                SetRclone(rclone);
                auto settings = GetSettings();
                settings->setValue(
                    "Settings/rclone",
                    QDir::toNativeSeparators(rclone));
                rcloneGetVersion();
              }
            } else {
              emit ui.preferences->trigger();
            }
          }
        }

        auto settings = GetSettings();

        /// check rclone version

        // during first run the key might not exist yet
        if (!(settings->contains("Settings/checkRcloneUpdates"))) {
          // if checkRcloneUpdates does not exist create new key
          settings->setValue("Settings/checkRcloneUpdates", true);
        };

        bool checkRcloneUpdates =
            settings->value("Settings/checkRcloneUpdates").toBool();

        // if check updates enabled in settings. A failed version probe means
        // rclone can't run, so selfupdate couldn't either, and the stored
        // version has "-DEV" stripped, which would hide a dev build from
        // SelfUpdateIsSafe. Skip the prompt until the probe works.
        if (checkRcloneUpdates && !rcloneVersionAsPrinted.isEmpty()) {
          QString last_check;
          checkRcloneUpdate(rcloneVersionAsPrinted);
        };

        checkBrowserUpdate();

        p->deleteLater();
      });

  UseRclonePassword(p);
  p->start(GetRclone(),
           QStringList() << "version"
                         << "--ask-password=false",
           QIODevice::ReadOnly);
}

RemoteWidget *MainWindow::createRemoteWidgetInstance(const QString &name,
                                                     const QString &type,
                                                     QWidget *parent) {
  const bool isLocal = type == "local";
  const bool isGoogle = type == "drive";
  const bool isGooglePhotos =
      type.compare("google photos", Qt::CaseInsensitive) == 0;
  auto *remote =
      new RemoteWidget(&mIcons, name, isLocal, isGoogle, isGooglePhotos,
                       parent);
  // rclone reads "sftp:/etc" from the server's root and "sftp:etc" from the
  // login folder. FTP works the same way.
  remote->setLeadingSlashIsAbsolute(
      type.compare("sftp", Qt::CaseInsensitive) == 0 ||
      type.compare("ftp", Qt::CaseInsensitive) == 0);

  if (!isLocal) {
    auto defaultFeatures = BackendFeatures::defaultForType(type);
    remote->applyBackendFeatures(defaultFeatures);
    // The probe asks the rclone on this computer, which a remote rclone's
    // remotes aren't in. The type's defaults stand for those.
    if (!RemoteDaemon::IsEnabled()) {
      QPointer<RemoteWidget> safeRemote(remote);
      BackendFeatureCache::queryAsync(
          name,
          [safeRemote, defaultFeatures](const BackendFeatures &features) {
            if (safeRemote)
              safeRemote->applyBackendFeatures(
                  BackendFeatures::withTypeDefaults(features,
                                                    defaultFeatures));
          });
    }
  }

  QObject::connect(remote, &RemoteWidget::addMount, this,
                   &MainWindow::addMount);
  QObject::connect(remote, &RemoteWidget::addStream, this,
                   &MainWindow::addStream);
  QObject::connect(remote, &RemoteWidget::addServe, this,
                   &MainWindow::addServe);
  QObject::connect(remote, &RemoteWidget::addTransfer, this,
                   &MainWindow::addTransfer);
  QObject::connect(remote, &RemoteWidget::deleteItems, this,
                   &MainWindow::deleteItems);
  QObject::connect(
      remote, &RemoteWidget::enqueueTransfer, this,
      [this](const QString &msg, const QString &src, const QString &dst,
             const QStringList &args, const QString &backupDirTemplate,
             int backupRetainCount, const QString &heartbeatUrl,
             const QString &preCommand, const QString &postCommand,
             const QString &webhookUrl, const QString &taskName,
             bool verifyAfterTransfer, bool hooksTrusted, bool vssSnapshot) {
        StagedTransfer transfer;
        transfer.message = msg;
        transfer.source = src;
        transfer.dest = dst;
        transfer.args = args;
        transfer.heartbeatUrl = heartbeatUrl;
        transfer.preCommand = preCommand;
        transfer.postCommand = postCommand;
        transfer.webhookUrl = webhookUrl;
        transfer.taskName = taskName;
        transfer.backupDirTemplate = backupDirTemplate;
        transfer.backupRetainCount = backupRetainCount;
        transfer.verifyAfterTransfer = verifyAfterTransfer;
        transfer.hooksTrusted = hooksTrusted;
        transfer.vssSnapshot = vssSnapshot;
        auto *item = new QListWidgetItem(mStagingList);
        setStagedTransferItem(item, transfer);
        setStatusMessage(QString("Enqueued: %1 (%2 staged)")
                             .arg(msg)
                             .arg(mStagingList->count()));
        updateStagingEmptyState();
        saveStagedTransfers();
      });
  QObject::connect(remote, &RemoteWidget::requestReconnect, this,
                   [this](const QString &remoteName) {
                     if (RemoteDaemon::IsEnabled()) {
                       setStatusMessage(
                           QString("Reconnect %1 with rclone config "
                                   "reconnect on the remote rclone's "
                                   "computer.")
                               .arg(remoteName));
                       return;
                     }
                     const QDateTime configBefore = rcloneConfigLastModified();
                     startDetachedTerminalCommand(QStringList()
                                                      << "config"
                                                      << "reconnect"
                                                      << remoteName + ":",
                                                  configBefore,
                                                  "Reconnect remote");
                   });
  return remote;
}

void MainWindow::rcloneConfig() {
  if (RemoteDaemon::IsEnabled()) {
    setStatusMessage(RemoteDaemon::LocalOnlyReason());
    return;
  }
  if (!confirmConfigMutation("Opening rclone config")) {
    return;
  }

  const QDateTime configBefore = rcloneConfigLastModified();
  startDetachedTerminalCommand(QStringList() << "config", configBefore,
                               "rclone config");
}

void MainWindow::createRemote() {
  if (RemoteDaemon::IsEnabled()) {
    // The remote rclone's own list, since that rclone makes the remote and
    // may not be the version installed here.
    setStatusMessage("Loading the remote rclone's provider list...");
    RemoteDaemon::Call(
        "config/providers", QJsonObject(), this,
        [this](const QJsonObject &result, const QString &error) {
          if (!error.isEmpty()) {
            setStatusMessage("Could not load the remote rclone's provider "
                             "list.");
            QMessageBox::critical(this, qApp->applicationDisplayName(), error);
            return;
          }
          QString parseError;
          const QVector<RemoteProvider> providers = ParseRemoteProviders(
              QJsonDocument(result).toJson(QJsonDocument::Compact),
              &parseError);
          if (!parseError.isEmpty()) {
            setStatusMessage("Could not parse the remote rclone's provider "
                             "list.");
            QMessageBox::critical(this, qApp->applicationDisplayName(),
                                  parseError);
            return;
          }
          setStatusMessage("Remote rclone provider list loaded.");
          showCreateRemoteDialog(providers);
        },
        15000);
    return;
  }
  if (!confirmConfigMutation("Creating a new remote")) {
    return;
  }

  setStatusMessage("Loading rclone provider list...");

  auto *progress = new QProgressDialog("Loading rclone provider list...",
                                       "Cancel", 0, 0, this);
  progress->setWindowTitle("Create Remote");
  progress->setWindowModality(Qt::WindowModal);
  progress->setMinimumDuration(0);
  progress->setAutoClose(false);
  progress->setAutoReset(false);
  progress->setAttribute(Qt::WA_DeleteOnClose);
  UiPolish::SetWindowDefaults(progress, QSize(420, 120));

  auto *process = new QProcess(this);
  auto *timeout = new QTimer(process);
  timeout->setSingleShot(true);
  auto completed = std::make_shared<bool>(false);
  QPointer<QProgressDialog> safeProgress(progress);

  auto finish = [=](const QString &error, const QByteArray &stdoutData) {
    if (*completed) {
      return;
    }
    *completed = true;
    timeout->stop();
    if (safeProgress) {
      safeProgress->close();
    }

    if (!error.isEmpty()) {
      setStatusMessage("Could not load rclone provider list.");
      QMessageBox::critical(this, qApp->applicationDisplayName(), error);
      process->deleteLater();
      return;
    }

    QString parseError;
    const QVector<RemoteProvider> providers =
        ParseRemoteProviders(stdoutData, &parseError);
    if (!parseError.isEmpty()) {
      setStatusMessage("Could not parse rclone provider list.");
      QMessageBox::critical(this, qApp->applicationDisplayName(), parseError);
      process->deleteLater();
      return;
    }

    process->deleteLater();
    setStatusMessage("Rclone provider list loaded.");
    showCreateRemoteDialog(providers);
  };

  QObject::connect(timeout, &QTimer::timeout, this, [=]() {
    process->kill();
    finish("Timed out while reading rclone providers.", QByteArray());
  });
  QObject::connect(progress, &QProgressDialog::canceled, this, [=]() {
    if (*completed) {
      return;
    }
    *completed = true;
    timeout->stop();
    process->kill();
    process->deleteLater();
    setStatusMessage("Remote creation cancelled.");
  });
  QObject::connect(process, &QProcess::errorOccurred, this,
                   [=](QProcess::ProcessError error) {
                     if (error == QProcess::FailedToStart) {
                       finish("Failed to start rclone.", QByteArray());
                     }
                   });
  QObject::connect(
      process,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      this, [=](int code, QProcess::ExitStatus) {
        if (*completed) {
          return;
        }
        const QByteArray stderrData = process->readAllStandardError();
        const QByteArray stdoutData = process->readAllStandardOutput();
        if (code != 0) {
          const QString stderrText =
              QString::fromUtf8(stderrData).trimmed();
          finish(stderrText.isEmpty() ? "rclone config/providers failed."
                                      : stderrText,
                 QByteArray());
          return;
        }
        finish(QString(), stdoutData);
      });

  UseRclonePassword(process);
  QStringList args = GetRcloneConf();
  args << "rc"
       << "--loopback"
       << "config/providers";
  process->start(GetRclone(), args, QIODevice::ReadOnly);
  timeout->start(15000);
  progress->show();
}

void MainWindow::showCreateRemoteDialog(
    const QVector<RemoteProvider> &providers) {
  QDialog dialog(this);
  dialog.setWindowTitle("Create Remote");
  UiPolish::SetWindowDefaults(&dialog, QSize(600, 340));
  auto layout = new QVBoxLayout(&dialog);
  layout->setSpacing(12);
  layout->setContentsMargins(12, 12, 12, 12);

  // A remote rclone makes the remote in its own config, where rclone's
  // setup in a terminal here can't reach.
  const bool remote = rcEngine()->isRemote();
  auto intro = new QLabel(&dialog);
  UiPolish::SetNotice(
      intro,
      remote ? QString("Choose a name and provider type. The remote is made "
                       "on the remote rclone at %1, in a form here. Only the "
                       "types the form covers are listed, since rclone's own "
                       "setup would run on this computer instead.")
                   .arg(RemoteDaemon::Load().url)
             : QString("Choose a name and provider type. Local, alias, "
                       "crypt, S3, B2, Azure Blob, SFTP, FTP, SMB, WebDAV and "
                       "HTTP remotes are set up in a form here, and so are "
                       "Google Drive, OneDrive, Dropbox, Box, pCloud and the "
                       "other types that sign in through rclone, signing in "
                       "included. Other types open rclone's own setup in a "
                       "terminal."));
  layout->addWidget(intro);

  auto form = new QFormLayout();
  form->setLabelAlignment(Qt::AlignRight);
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form->setHorizontalSpacing(10);
  form->setVerticalSpacing(8);
  layout->addLayout(form);

  auto name = new QLineEdit(&dialog);
  name->setPlaceholderText("e.g. work-drive");
  name->setClearButtonEnabled(true);
  UiPolish::SetPathField(name, "Remote name");
  form->addRow("Remote name:", name);

  auto provider = new QComboBox(&dialog);
  provider->setEditable(true);
  provider->setInsertPolicy(QComboBox::NoInsert);
  provider->setMaxVisibleItems(30);
  provider->setAccessibleName("Provider type");
  provider->setMinimumContentsLength(34);
  provider->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  provider->lineEdit()->setPlaceholderText("Search provider types");
  provider->lineEdit()->setClearButtonEnabled(true);
  if (provider->completer()) {
    provider->completer()->setCaseSensitivity(Qt::CaseInsensitive);
    provider->completer()->setFilterMode(Qt::MatchContains);
  }
  for (const RemoteProvider &p : providers) {
    if (remote && (!ProviderFormSupported(p.prefix) || p.options.isEmpty())) {
      continue;
    }
    provider->addItem(RemoteProviderDisplayName(p), p.prefix);
    provider->setItemData(provider->count() - 1, p.description,
                          Qt::ToolTipRole);
  }
  form->addRow("Provider:", provider);

  auto description = new QLabel(&dialog);
  description->setWordWrap(true);
  description->setTextInteractionFlags(Qt::TextSelectableByMouse);
  UiPolish::SetMuted(description);
  form->addRow("Description:", description);
  auto updateDescription = [=](int index) {
    const QString text = provider->itemData(index, Qt::ToolTipRole).toString();
    description->setText(text.isEmpty()
                             ? "This provider did not include a description."
                             : text);
  };
  QObject::connect(provider, QOverload<int>::of(&QComboBox::currentIndexChanged),
                   &dialog, updateDescription);
  updateDescription(provider->currentIndex());

  auto validation = new QLabel(&dialog);
  UiPolish::SetValidationMessage(validation, QString(), QString());
  layout->addWidget(validation);
  auto clearValidation = [&]() {
    UiPolish::SetValidationMessage(validation, QString(), QString());
    UiPolish::SetFieldState(name, QString());
    UiPolish::SetFieldState(provider, QString());
  };
  QObject::connect(name, &QLineEdit::textChanged, &dialog,
                   [&]() { clearValidation(); });
  QObject::connect(provider->lineEdit(), &QLineEdit::textChanged, &dialog,
                   [&]() { clearValidation(); });

  auto resolveProviderIndex = [&]() -> int {
    const QString text = provider->currentText().trimmed();
    int index = provider->findText(text, Qt::MatchFixedString);
    if (index >= 0) {
      return index;
    }
    for (int i = 0; i < provider->count(); ++i) {
      const QString prefix = provider->itemData(i).toString();
      if (prefix.compare(text, Qt::CaseInsensitive) == 0) {
        return i;
      }
    }
    return -1;
  };

  auto buttons =
      new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
                           &dialog);
  UiPolish::SetDialogButtonBox(buttons);
  if (auto ok = buttons->button(QDialogButtonBox::Ok)) {
    ok->setText("Create");
    UiPolish::SetPrimaryButton(ok);
  }
  layout->addWidget(buttons);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog,
                   &QDialog::reject);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]() {
    const QString remoteName = name->text().trimmed();
    if (remoteName.isEmpty() || remoteName.contains(':') ||
        remoteName.contains('\n') || remoteName.contains('\r')) {
      UiPolish::SetFieldState(name, "error");
      UiPolish::SetValidationMessage(
          validation, "error",
          "Enter a remote name without ':' or line breaks.");
      name->setFocus(Qt::OtherFocusReason);
      return;
    }

    const int providerIndex = resolveProviderIndex();
    if (providerIndex < 0) {
      UiPolish::SetFieldState(provider, "error");
      UiPolish::SetValidationMessage(
          validation, "error",
          "Select a provider from the list, or enter an exact rclone provider "
          "prefix such as s3, drive, sftp, or local.");
      provider->setFocus(Qt::OtherFocusReason);
      return;
    }

    provider->setCurrentIndex(providerIndex);
    clearValidation();
    dialog.accept();
  });

  if (dialog.exec() != QDialog::Accepted) {
    return;
  }

  const int providerIndex = resolveProviderIndex();
  const QString providerPrefix = provider->itemData(providerIndex).toString();
  const QString remoteName = name->text().trimmed();
  if (providerPrefix == "combine") {
    // rclone's own prompt wants the upstreams typed as one quoted line, which
    // is where people get stuck, so pick them from the existing remotes.
    createCombineRemote(remoteName, QString());
    return;
  }
  if (ProviderFormSupported(providerPrefix)) {
    for (const RemoteProvider &p : providers) {
      if (p.prefix == providerPrefix && !p.options.isEmpty()) {
        createRemoteWithForm(remoteName, p);
        return;
      }
    }
  }
  if (remote) {
    // A guard: a remote rclone's list holds only the form's types.
    setStatusMessage(QString("%1 remotes need rclone's own setup on the "
                             "remote rclone's computer.")
                         .arg(providerPrefix));
    return;
  }
  const QDateTime configBefore = rcloneConfigLastModified();
  if (startDetachedTerminalCommand(QStringList()
                                       << "config"
                                       << "create" << remoteName
                                       << providerPrefix << "--all",
                                   configBefore, "Create remote")) {
    setStatusMessage(QString("Creating remote %1 (%2)...")
                         .arg(remoteName, providerPrefix));
  }
}

void MainWindow::createRemoteWithForm(const QString &remoteName,
                                      const RemoteProvider &provider) {
  QDialog dialog(this);
  dialog.setWindowTitle(QString("Set Up %1").arg(remoteName));
  UiPolish::SetWindowDefaults(&dialog, QSize(640, 520));
  auto layout = new QVBoxLayout(&dialog);
  layout->setSpacing(12);
  layout->setContentsMargins(12, 12, 12, 12);

  // A remote rclone keeps the new remote in its own config, and a browser
  // sign-in there would open on that computer.
  const bool remote = rcEngine()->isRemote();
  const QString formIntro =
      QString("Settings for the new %1 remote \"%2\"%3. Leave a field empty "
              "to keep rclone's default. Hover over a field for rclone's help "
              "on it.")
          .arg(provider.name, remoteName,
               remote ? QString(" on the remote rclone") : QString());
  auto intro = new QLabel(&dialog);
  UiPolish::SetNotice(intro, formIntro);
  layout->addWidget(intro);

  // The form first, then any questions rclone asks, one at a time.
  auto pages = new QStackedWidget(&dialog);
  auto form = new ProviderForm(provider, pages);
  form->setRemoteName(remoteName);
  form->setRcloneCommand(QStringList() << GetRclone() << GetRcloneConf());
  form->setCommandShown(!remote);
  pages->addWidget(form);
  auto question = new RemoteQuestion(pages);
  pages->addWidget(question);
  layout->addWidget(pages, 1);

  auto validation = new QLabel(&dialog);
  UiPolish::SetValidationMessage(validation, QString(), QString());
  layout->addWidget(validation);

  auto buttons = new QDialogButtonBox(
      QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  UiPolish::SetDialogButtonBox(buttons);
  QPushButton *create = buttons->button(QDialogButtonBox::Ok);
  create->setText("Create");
  UiPolish::SetPrimaryButton(create);
  // rclone's setup in a terminal here would write this computer's config.
  QPushButton *terminal = nullptr;
  if (!remote) {
    terminal =
        buttons->addButton("Use rclone's Setup", QDialogButtonBox::ActionRole);
    terminal->setToolTip(
        "Opens rclone's own step-by-step setup for this remote in a terminal.");
  }
  layout->addWidget(buttons);

  bool useTerminal = false;
  bool posted = false;
  // From the create until rclone finishes, the daemon holds a half made
  // remote, which closing the window has to remove.
  bool settingUp = false;
  QString state;
  QString stepResult;
  QString finishedNote;
  QWidget *marked = nullptr;

  // Cancel stays live while rclone works: a browser sign-in can take
  // minutes, and Cancel is how it's stopped.
  auto setBusy = [&](bool busy) {
    create->setEnabled(!busy);
    if (terminal != nullptr) {
      terminal->setEnabled(!busy);
    }
    pages->setEnabled(!busy);
  };
  // Declared first so a step can answer the next one itself.
  RcloneRcEngine::RemoteSetupCallback onStep;
  onStep =
      [&](const RcloneRcEngine::RemoteSetupStep &step) {
        setBusy(false);
        if (!step.error.isEmpty()) {
          // The engine has removed the half made remote, so it's the form
          // again, ready for another try.
          settingUp = false;
          pages->setCurrentWidget(form);
          create->setText("Create");
          UiPolish::SetNotice(intro, formIntro);
          UiPolish::SetValidationMessage(validation, "error", step.error);
          return;
        }
        if (step.finished()) {
          settingUp = false;
          finishedNote = step.note.trimmed();
          dialog.accept();
          return;
        }
        state = step.state;
        stepResult = step.result;
        const ProviderOption option = ParseProviderOption(step.option);
        if (remote && option.name == QLatin1String("config_is_local")) {
          // Yes would open the sign-in page on the remote rclone's computer.
          // No has rclone ask for a token from rclone authorize instead.
          setBusy(true);
          rcEngine()->answerRemoteQuestion(remoteName, step.state, "false",
                                           false, &dialog, onStep);
          return;
        }
        // A bad paste comes back as a note alone, and the question stays.
        question->setStep(option, step.note, step.state);
        pages->setCurrentWidget(question);
        create->setText("Next");
        QString notice =
            QString("rclone has a question before it can finish setting up "
                    "\"%1\".")
                .arg(remoteName);
        if (question->asksForBrowserSignIn()) {
          notice = QString("rclone needs you to sign in to %1. Yes opens the "
                           "sign-in page in your browser, and this window "
                           "carries on once you're done there.")
                       .arg(provider.name);
        } else if (question->asksForPastedSignIn() &&
                   question->field()->objectName() ==
                       QLatin1String("config_verification_code")) {
          notice = QString("Open the link below in your browser, sign in to %1 "
                           "and paste the code it shows here.")
                       .arg(provider.name);
        } else if (question->asksForPastedSignIn()) {
          notice = QString("Sign in to %1 with rclone authorize. Run the "
                           "command below in a terminal on a computer with a "
                           "web browser and the same rclone version. It opens "
                           "the sign-in page, then prints a block of text "
                           "between two arrows. Paste that block here.")
                       .arg(provider.name);
        }
        UiPolish::SetNotice(intro, notice);
        UiPolish::SetValidationMessage(validation, QString(), QString());
        if (question->field() != nullptr) {
          question->field()->setFocus(Qt::OtherFocusReason);
        }
      };

  if (terminal != nullptr) {
    QObject::connect(terminal, &QPushButton::clicked, &dialog, [&]() {
      useTerminal = true;
      dialog.reject();
    });
  }
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog,
                   &QDialog::reject);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]() {
    UiPolish::SetFieldState(marked, QString());
    marked = nullptr;
    if (pages->currentWidget() == form) {
      const QString missing = form->missingRequired();
      if (!missing.isEmpty()) {
        marked = form->field(missing);
        UiPolish::SetFieldState(marked, "error");
        UiPolish::SetValidationMessage(
            validation, "error", QString("%1 needs a value.").arg(missing));
        marked->setFocus(Qt::OtherFocusReason);
        return;
      }
      UiPolish::SetValidationMessage(validation, QString(), QString());
      setBusy(true);
      posted = true;
      settingUp = true;
      setStatusMessage(QString("Creating %1...").arg(remoteName));
      // Only rclone's error comes back, never the parameters it was sent.
      rcEngine()->createRemote(remoteName, provider.prefix, form->parameters(),
                               &dialog, onStep);
      return;
    }
    if (question->missing()) {
      marked = question->field();
      UiPolish::SetFieldState(marked, "error");
      UiPolish::SetValidationMessage(validation, "error",
                                     "rclone needs an answer to go on.");
      marked->setFocus(Qt::OtherFocusReason);
      return;
    }
    const QString answer =
        question->hasQuestion() ? question->answer() : stepResult;
    UiPolish::SetValidationMessage(validation, QString(), QString());
    if (question->asksForBrowserSignIn() && answer == QLatin1String("true")) {
      UiPolish::SetNotice(
          intro, QString("Finish signing in to %1 in your browser. Cancel "
                         "stops the sign-in and removes \"%2\".")
                     .arg(provider.name, remoteName));
    }
    setBusy(true);
    // Only rclone's error comes back, never the answer it was sent.
    rcEngine()->answerRemoteQuestion(remoteName, state, answer,
                                     question->isPassword(), &dialog, onStep);
  });

  const QDateTime configBefore = rcloneConfigLastModified();
  const int result = dialog.exec();
  auto openTerminal = [this, remoteName, prefix = provider.prefix]() {
    if (startDetachedTerminalCommand(QStringList()
                                         << "config"
                                         << "create" << remoteName << prefix
                                         << "--all",
                                     rcloneConfigLastModified(),
                                     "Create remote")) {
      setStatusMessage(
          QString("Creating remote %1 (%2)...").arg(remoteName, prefix));
    }
  };
  if (settingUp) {
    // Closed partway, by Cancel, the window's close button or the switch
    // to rclone's setup. The half made remote goes first, so rclone's setup
    // starts from nothing.
    rcEngine()->cancelRemoteSetup(remoteName, this,
                                  [this, useTerminal, openTerminal]() {
                                    rcloneListRemotes();
                                    if (useTerminal) {
                                      openTerminal();
                                    }
                                  });
    if (!useTerminal) {
      setStatusMessage(QString("Stopped setting up %1.").arg(remoteName));
    }
    return;
  }
  if (posted) {
    noteConfigReloadIfChanged(configBefore);
    rcloneListRemotes();
  }
  if (useTerminal) {
    openTerminal();
    return;
  }
  if (result == QDialog::Accepted) {
    setStatusMessage(finishedNote.isEmpty()
                         ? QString("Created %1.").arg(remoteName)
                         : QString("Created %1. %2").arg(remoteName,
                                                         finishedNote));
  } else if (posted) {
    setStatusMessage(QString());
  }
}

void MainWindow::createCombineRemote(const QString &initialName,
                                     const QString &preselected) {
  QList<CombineCandidate> candidates;
  QStringList existingNames;
  for (int i = 0; i < ui.remotes->count(); ++i) {
    const QListWidgetItem *item = ui.remotes->item(i);
    // Filtered or hidden rows are still configured remotes, so they count.
    candidates << CombineCandidate{item->text(),
                                   item->data(Qt::UserRole).toString()};
    existingNames << item->text();
  }
  if (candidates.isEmpty()) {
    QMessageBox::information(
        this, "Combine Remotes",
        "Set up the remotes you want to combine first. Each one then shows "
        "up here and becomes a folder of the combined remote.");
    return;
  }

  CombineRemoteDialog dialog(candidates, existingNames, initialName,
                             preselected, this);
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  const QString remoteName = dialog.remoteName();
  const QStringList args =
      GetRcloneConf() + CombineCreateArguments(remoteName, dialog.upstreams());
  const QDateTime configBefore = rcloneConfigLastModified();

  auto *proc = new QProcess(this);
  proc->setProcessChannelMode(QProcess::MergedChannels);
  UseRclonePassword(proc);
  QObject::connect(proc, &QProcess::errorOccurred, this,
                   [=](QProcess::ProcessError error) {
                     if (error != QProcess::FailedToStart) {
                       return;
                     }
                     proc->deleteLater();
                     setStatusMessage(QString());
                     QMessageBox::warning(
                         this, "Combine Remotes",
                         QString("Could not start rclone to create \"%1\".")
                             .arg(remoteName));
                   });
  QObject::connect(
      proc,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      this, [=](int code, QProcess::ExitStatus status) {
        proc->deleteLater();
        if (code == 0 && status == QProcess::NormalExit) {
          noteConfigReloadIfChanged(configBefore);
          rcloneListRemotes();
          setStatusMessage(
              QString("Created %1. Open it to browse everything together, or "
                      "use Mount to open it as one drive.")
                  .arg(remoteName));
          return;
        }
        setStatusMessage(QString());
        const QString err = QString::fromUtf8(proc->readAll()).trimmed();
        QMessageBox::warning(
            this, "Combine Remotes",
            QString("Could not create \"%1\".\n\n%2")
                .arg(remoteName, err.left(500)));
      });
  setStatusMessage(QString("Creating %1...").arg(remoteName));
  proc->start(GetRclone(), args, QIODevice::ReadOnly);
}

QString MainWindow::terminalRcloneConfigCommand(const QStringList &args) const {
  QStringList fullArgs;
  fullArgs << GetRclone() << GetRcloneConf() << args;

  QStringList quoted;
  quoted.reserve(fullArgs.size());
  for (const QString &arg : fullArgs) {
    quoted << shellQuote(arg);
  }
  return quoted.join(' ');
}

bool MainWindow::startDetachedTerminalCommand(const QStringList &args,
                                              const QDateTime &configBefore,
                                              const QString &errorTitle) {
  const QStringList fullArgs = GetRcloneConf() + args;
  // A missing rclone used to open nothing and say nothing (kapitainsky#239).
  const QString rclone = GetRclone();
  const QString resolved = QFileInfo(rclone).isAbsolute()
                               ? rclone
                               : QStandardPaths::findExecutable(rclone);
  const QFileInfo rcloneInfo(resolved);
  if (resolved.isEmpty() || !rcloneInfo.isFile() ||
      !rcloneInfo.isExecutable()) {
    QMessageBox::critical(
        this, errorTitle,
        QString("Couldn't start %1, because %2. Set the rclone path in "
                "Preferences.")
            .arg(QDir::toNativeSeparators(rclone),
                 rcloneInfo.isDir() ? QString("it's a folder")
                 : rcloneInfo.exists() ? QString("it can't be run")
                                       : QString("there's no file there")));
    return false;
  }

  auto *p = new QProcess(this);
  QObject::connect(p, &QProcess::errorOccurred, this,
                   [=](QProcess::ProcessError error) {
                     if (error != QProcess::FailedToStart) {
                       return;
                     }
                     QMessageBox::critical(
                         this, errorTitle,
                         QString("Couldn't start %1: %2")
                             .arg(QDir::toNativeSeparators(p->program()),
                                  p->errorString()));
                     p->deleteLater();
                   });

  QObject::connect(p,
                   static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                       &QProcess::finished),
                   this, [=](int code, QProcess::ExitStatus) {
                     if (code == 0) {
                       noteConfigReloadIfChanged(configBefore);
                       emit rcloneListRemotes();
                     }
                     p->deleteLater();
                   });

#if defined(Q_OS_WIN32)
  p->setCreateProcessArgumentsModifier(
      [](QProcess::CreateProcessArguments *args) {
        args->flags |= CREATE_NEW_CONSOLE;
        args->startupInfo->dwFlags &= ~STARTF_USESTDHANDLES;
      });
  // Through cmd, so a failed run leaves its error on screen until a key is
  // pressed instead of closing with the console.
  const QString comSpec = qEnvironmentVariable("ComSpec");
  p->setProgram(comSpec.isEmpty() ? QStringLiteral("cmd.exe") : comSpec);
  p->setNativeArguments(
      TerminalLaunch::CmdHoldOnError(QStringList{rclone} + fullArgs));

#elif defined(Q_OS_MACOS)
  // use a unique file in the per-user temp dir rather than a fixed
  // world-writable /tmp path (predictable-name/symlink hazard)
  auto tmp = new QTemporaryFile(
      QDir::tempPath() + "/rclone_config_XXXXXX.command", p);
  tmp->setAutoRemove(false); // Terminal reads it after we return
  if (!tmp->open()) {
    QMessageBox::critical(
        this, errorTitle,
        "Cannot create temporary file to launch rclone config.");
    p->deleteLater();
    return false;
  }
  QTextStream(tmp) << "#!/bin/sh\n" << terminalRcloneConfigCommand(args)
                   << "\n";
  tmp->close();
  tmp->setPermissions(QFileDevice::ReadUser | QFileDevice::WriteUser |
                      QFileDevice::ExeUser);
  p->setProgram("open");
  p->setArguments(QStringList() << tmp->fileName());
#else
  QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
  QString terminal = env.value("TERMINAL");

  if (terminal.isEmpty()) {
    for (const auto &t : TerminalLaunch::kTerminals) {
      terminal = QStandardPaths::findExecutable(QString::fromLatin1(t.name));
      if (!terminal.isEmpty()) {
        break;
      }
    }
    if (terminal.isEmpty()) {
      QMessageBox::critical(this, "Error",
                            "Not sure how to launch terminal!\n"
                            "Please set path to terminal executable in "
                            "$TERMINAL environment variable.",
                            QMessageBox::Ok);
      p->deleteLater();
      return false;
    }
  }

  QStringList termArgs;
  termArgs << TerminalLaunch::ExecFlag(terminal);
  termArgs << TerminalLaunch::PosixHoldOnError(QStringList{rclone} + fullArgs);
  p->setArguments(termArgs);
  p->setProgram(terminal);
#endif

  UseRclonePassword(p);
  p->start(QIODevice::NotOpen);
  return true;
}

bool MainWindow::confirmConfigMutation(const QString &action) {
  if (mJobCount == 0) {
    return true;
  }

  QMessageBox box(this);
  box.setIcon(QMessageBox::Warning);
  box.setWindowTitle(qApp->applicationDisplayName());
  box.setText(action + " while jobs, mounts, or streams are active can leave "
              "running rclone processes using stale configuration.");
  box.setInformativeText(
      QString("Active processes: %1\n\nStop the active process first, defer "
              "the config change, or continue anyway if you understand that "
              "running processes will not pick up the change.")
          .arg(mJobCount));

  QPushButton *continueButton = box.addButton("Continue Anyway",
                                              QMessageBox::AcceptRole);
  QPushButton *showJobsButton =
      box.addButton("Show Jobs", QMessageBox::ActionRole);
  box.addButton(QMessageBox::Cancel);
  box.exec();

  if (box.clickedButton() == continueButton) {
    setStatusMessage(
        "Config edit continued while active rclone processes are running.");
    return true;
  }

  if (box.clickedButton() == showJobsButton) {
    ui.tabs->setCurrentIndex(1);
    showNormal();
  }

  setStatusMessage(
      "Config edit deferred while active rclone processes are running.");
  return false;
}

QDateTime MainWindow::rcloneConfigLastModified() const {
  const QStringList configArgs = GetRcloneConf();
  const qsizetype configIndex = configArgs.indexOf("--config");
  if (configIndex < 0 || configIndex + 1 >= configArgs.count()) {
    return QDateTime();
  }

  const QFileInfo info(configArgs.at(configIndex + 1));
  return info.exists() ? info.lastModified() : QDateTime();
}

void MainWindow::noteConfigReloadIfChanged(const QDateTime &before) {
  if (!before.isValid()) {
    return;
  }

  const QDateTime after = rcloneConfigLastModified();
  if (after.isValid() && after != before) {
    setStatusMessage("rclone config changed; remotes reloaded.");
  }
}

RcloneRcEngine *MainWindow::rcEngine() {
  if (!mRcEngine) {
    mRcEngine = new RcloneRcEngine(this);
    // Each sync, copy and move card keeps its list of changed files.
    mRcEngine->setReportChanges(true);
    mRcEngine->setCommandReportPaths(&JobHistoryStore::NewReportPath);
    applyRemoteDaemonSettings();
    sharedBandwidth()->setEngine(mRcEngine);
  }
  return mRcEngine;
}

SharedBandwidth *MainWindow::sharedBandwidth() {
  if (!mSharedBandwidth) {
    mSharedBandwidth = new SharedBandwidth(this);
    mSharedBandwidth->setActive(JobOptions::IsGlobalLimitShared());
    mSharedBandwidth->setLimit(
        GetSettings()->value("Settings/globalBandwidthLimit").toString());
  }
  return mSharedBandwidth;
}

void MainWindow::applyRemoteDaemonSettings() {
  if (!mRcEngine) {
    return; // rcEngine() applies them when it makes one
  }
  const RemoteDaemon::Settings remote = RemoteDaemon::Load();
  mRcEngine->useRemoteDaemon(remote.enabled ? remote.url : QString(),
                             remote.user, remote.password,
                             remote.certificateSha256);
  mRcEngine->setSeparateProcesses(remote.separateProcesses);
}

void MainWindow::updateRemoteDaemonMode(bool closeBrowserTabs) {
  const bool remote = RemoteDaemon::IsEnabled();
  // A remote rclone's jobs take the Limit as their own flag, as before.
  JobOptions::SetGlobalLimitShared(!remote);
  sharedBandwidth()->setActive(!remote);
  ui.config->setEnabled(!remote);
  ui.config->setToolTip(remote ? RemoteDaemon::LocalOnlyReason()
                               : "Open rclone config in a terminal.");
  ui.newRemote->setToolTip(
      remote ? "Create a remote on the remote rclone, with a form built from "
               "its provider list."
             : "Create a remote using the provider list from the installed "
               "rclone.");
  ui.refresh->setToolTip(remote ? "Reload remotes from the remote rclone."
                                : "Reload remotes from rclone.conf.");
  if (!closeBrowserTabs) {
    return;
  }
  // The first three tabs are the app's own. The rest browse remotes of the
  // rclone that was in use until now.
  for (int i = ui.tabs->count() - 1; i >= 3; --i) {
    QWidget *tab = ui.tabs->widget(i);
    ui.tabs->removeTab(i);
    tab->deleteLater();
  }
}

void MainWindow::setStatusMessage(const QString &message,
                                  const QString &detail) {
  mStatusMessage->setText(message);
  mStatusMessage->setToolTip(detail.isEmpty() ? message : detail);
}

void MainWindow::showRemotesEmptyState(const QString &title,
                                       const QString &detail) {
  if (!mRemotesEmptyState) {
    return;
  }
  UiPolish::SetEmptyState(mRemotesEmptyState, title, detail);
  mRemotesEmptyState->show();
  ui.remotes->hide();
}

void MainWindow::hideRemotesEmptyState() {
  if (mRemotesEmptyState) {
    mRemotesEmptyState->hide();
  }
  ui.remotes->show();
}

void MainWindow::updateRemotesHiddenNotice() {
  if (!mRemotesHiddenNotice) {
    return;
  }
  if (mHiddenCryptBackends <= 0 && mHiddenByUser <= 0) {
    mRemotesHiddenNotice->clear();
    mRemotesHiddenNotice->hide();
    return;
  }
  QStringList parts;
  if (mHiddenCryptBackends > 0) {
    parts << QString("%1 %2 hidden as crypt %3. Turn off \"Hide remotes used "
                     "as crypt backends\" in Preferences to show %4.")
                 .arg(mHiddenCryptBackends)
                 .arg(mHiddenCryptBackends == 1 ? "remote is" : "remotes are")
                 .arg(mHiddenCryptBackends == 1 ? "backend" : "backends")
                 .arg(mHiddenCryptBackends == 1 ? "it" : "them")
                 .toHtmlEscaped();
  }
  if (mHiddenByUser > 0) {
    parts << QString("%1 %2 hidden from the list. <a href=\"show-hidden\">"
                     "Show hidden</a>")
                 .arg(mHiddenByUser)
                 .arg(mHiddenByUser == 1 ? "remote is" : "remotes are");
  }
  mRemotesHiddenNotice->setText(parts.join(QChar(' ')));
  mRemotesHiddenNotice->show();
}

QString MainWindow::hiddenRemotesKey() const {
  // Names belong to one config, so each config file keeps its own list.
  if (RemoteDaemon::IsEnabled()) {
    return QStringLiteral("remote rclone");
  }
  const QString conf =
      GetSettings()->value("Settings/rcloneConf").toString().trimmed();
  return conf.isEmpty() ? QStringLiteral("default config")
                        : QDir::cleanPath(QFileInfo(conf).absoluteFilePath());
}

QStringList MainWindow::hiddenRemotes() const {
  const QJsonObject all =
      QJsonDocument::fromJson(
          GetSettings()->value("Settings/hiddenRemotes").toByteArray())
          .object();
  return all.value(hiddenRemotesKey()).toVariant().toStringList();
}

void MainWindow::setHiddenRemotes(const QStringList &names) {
  auto settings = GetSettings();
  QJsonObject all =
      QJsonDocument::fromJson(
          settings->value("Settings/hiddenRemotes").toByteArray())
          .object();
  if (names.isEmpty()) {
    all.remove(hiddenRemotesKey());
  } else {
    all.insert(hiddenRemotesKey(), QJsonArray::fromStringList(names));
  }
  settings->setValue(
      "Settings/hiddenRemotes",
      QString::fromUtf8(QJsonDocument(all).toJson(QJsonDocument::Compact)));
}

void MainWindow::applyHiddenRemotes() {
  const QStringList hidden = hiddenRemotes();
  mHiddenByUser = 0;
  for (int i = 0; i < ui.remotes->count(); ++i) {
    auto *item = ui.remotes->item(i);
    if (hidden.contains(item->text())) {
      item->setHidden(true);
      item->setData(Qt::UserRole + 1, true);
      item->setData(kHiddenByUserRole, true);
      ++mHiddenByUser;
    }
  }
  updateRemotesHiddenNotice();
  refreshRemoteGroupsVisibility();
}

QHash<QString, QString> MainWindow::remoteGroups() const {
  const QJsonObject all =
      QJsonDocument::fromJson(
          GetSettings()->value("Settings/remoteGroups").toByteArray())
          .object();
  const QJsonObject mine = all.value(hiddenRemotesKey()).toObject();
  QHash<QString, QString> groups;
  for (auto it = mine.begin(); it != mine.end(); ++it) {
    const QString group = it.value().toString().trimmed();
    if (!group.isEmpty()) {
      groups.insert(it.key(), group);
    }
  }
  return groups;
}

void MainWindow::setRemoteGroup(const QString &remote, const QString &group) {
  auto settings = GetSettings();
  QJsonObject all =
      QJsonDocument::fromJson(
          settings->value("Settings/remoteGroups").toByteArray())
          .object();
  QJsonObject mine = all.value(hiddenRemotesKey()).toObject();
  const QString name = group.trimmed();
  if (name.isEmpty()) {
    mine.remove(remote);
  } else {
    mine.insert(remote, name);
  }
  if (mine.isEmpty()) {
    all.remove(hiddenRemotesKey());
  } else {
    all.insert(hiddenRemotesKey(), mine);
  }
  settings->setValue(
      "Settings/remoteGroups",
      QString::fromUtf8(QJsonDocument(all).toJson(QJsonDocument::Compact)));
  applyRemoteGroups();
  layoutRemotes();
  setStatusMessage(name.isEmpty()
                       ? QString("%1 is no longer in a group.").arg(remote)
                       : QString("%1 is in %2.").arg(remote, name));
}

QStringList MainWindow::collapsedRemoteGroups() const {
  const QJsonObject all =
      QJsonDocument::fromJson(
          GetSettings()->value("Settings/collapsedRemoteGroups").toByteArray())
          .object();
  return all.value(hiddenRemotesKey()).toVariant().toStringList();
}

void MainWindow::setRemoteGroupCollapsed(const QString &group, bool collapsed) {
  auto settings = GetSettings();
  QJsonObject all =
      QJsonDocument::fromJson(
          settings->value("Settings/collapsedRemoteGroups").toByteArray())
          .object();
  QStringList names = all.value(hiddenRemotesKey()).toVariant().toStringList();
  names.removeAll(group);
  if (collapsed) {
    names << group;
  }
  if (names.isEmpty()) {
    all.remove(hiddenRemotesKey());
  } else {
    all.insert(hiddenRemotesKey(), QJsonArray::fromStringList(names));
  }
  settings->setValue(
      "Settings/collapsedRemoteGroups",
      QString::fromUtf8(QJsonDocument(all).toJson(QJsonDocument::Compact)));
  refreshRemoteGroupsVisibility();
}

void MainWindow::toggleRemoteGroup(const QString &group) {
  setRemoteGroupCollapsed(group, !collapsedRemoteGroups().contains(group));
}

void MainWindow::applyRemoteGroups() {
  // Everything comes out and goes back in order: remotes with no group
  // first, as rclone listed them, then each group under its heading, groups
  // sorted by name.
  QList<QListWidgetItem *> items;
  while (ui.remotes->count() > 0) {
    QListWidgetItem *item = ui.remotes->takeItem(0);
    if (item->data(kGroupHeadingRole).isValid()) {
      delete item;
      continue;
    }
    items << item;
  }
  const QHash<QString, QString> groups = remoteGroups();
  QMap<QString, QString> groupNames; // case-folded name -> name as typed
  QMap<QString, QList<QListWidgetItem *>> members;
  for (QListWidgetItem *item : items) {
    const QString group = (item->flags() & Qt::ItemIsEnabled)
                              ? groups.value(item->text())
                              : QString();
    item->setData(kRemoteGroupRole, group);
    if (group.isEmpty()) {
      ui.remotes->addItem(item);
      continue;
    }
    const QString key = group.toCaseFolded();
    groupNames.insert(key, groupNames.value(key, group));
    members[key] << item;
  }
  QFont headingFont = ui.remotes->font();
  headingFont.setBold(true);
  for (auto it = groupNames.cbegin(); it != groupNames.cend(); ++it) {
    auto *heading = new QListWidgetItem();
    heading->setData(kGroupHeadingRole, it.value());
    heading->setFlags(Qt::NoItemFlags);
    heading->setFont(headingFont);
    heading->setForeground(ui.remotes->palette().brush(QPalette::WindowText));
    heading->setToolTip("Click to fold or unfold this group.");
    ui.remotes->addItem(heading);
    for (QListWidgetItem *item : members.value(it.key())) {
      item->setData(kRemoteGroupRole, it.value());
      ui.remotes->addItem(item);
    }
  }
  // The view keeps a row's hidden state, not the item, so taking the rows
  // out showed every remote again: the ones hidden from the list, crypt
  // backends and filtered-out ones too.
  const QString filter = mRemotesFilter ? mRemotesFilter->text() : QString();
  for (int i = 0; i < ui.remotes->count(); ++i) {
    QListWidgetItem *item = ui.remotes->item(i);
    if (item->data(kGroupHeadingRole).isValid()) {
      continue;
    }
    item->setHidden(item->data(Qt::UserRole + 1).toBool() ||
                    (!filter.isEmpty() &&
                     !item->text().contains(filter, Qt::CaseInsensitive)));
  }
  refreshRemoteGroupsVisibility();
}

void MainWindow::refreshRemoteGroupsVisibility() {
  const QString filter = mRemotesFilter ? mRemotesFilter->text() : QString();
  const QStringList collapsed = collapsedRemoteGroups();
  QHash<QString, int> total;
  QHash<QString, int> matching;
  for (int i = 0; i < ui.remotes->count(); ++i) {
    QListWidgetItem *item = ui.remotes->item(i);
    const QString group = item->data(kRemoteGroupRole).toString();
    if (group.isEmpty() || item->data(kGroupHeadingRole).isValid() ||
        item->data(Qt::UserRole + 1).toBool()) {
      continue;
    }
    ++total[group];
    const bool matches =
        filter.isEmpty() || item->text().contains(filter, Qt::CaseInsensitive);
    matching[group] += matches ? 1 : 0;
    item->setHidden(!matches || (filter.isEmpty() && collapsed.contains(group)));
  }
  for (int i = 0; i < ui.remotes->count(); ++i) {
    QListWidgetItem *heading = ui.remotes->item(i);
    const QVariant name = heading->data(kGroupHeadingRole);
    if (!name.isValid()) {
      continue;
    }
    const QString group = name.toString();
    const bool folded = filter.isEmpty() && collapsed.contains(group);
    // A right-pointing triangle while folded, a down-pointing one while open.
    heading->setText(QString("%1 %2 (%3)")
                         .arg(QChar(folded ? 0x25B8 : 0x25BE))
                         .arg(group)
                         .arg(total.value(group)));
    heading->setHidden(total.value(group) == 0 ||
                       (!filter.isEmpty() && matching.value(group) == 0));
  }
}

void MainWindow::hideRemoteFromList(const QString &name) {
  QStringList hidden = hiddenRemotes();
  if (!hidden.contains(name)) {
    hidden << name;
    setHiddenRemotes(hidden);
  }
  applyHiddenRemotes();
  setStatusMessage(
      QString("%1 is hidden from the list. Show hidden brings it back.")
          .arg(name));
}

void MainWindow::showHiddenRemotes() {
  setHiddenRemotes({});
  const QString filter = mRemotesFilter ? mRemotesFilter->text() : QString();
  for (int i = 0; i < ui.remotes->count(); ++i) {
    auto *item = ui.remotes->item(i);
    if (!item->data(kHiddenByUserRole).toBool()) {
      continue;
    }
    item->setData(kHiddenByUserRole, false);
    if (item->data(kCryptBackendRole).toBool()) {
      // Still hidden by the Preferences setting.
      continue;
    }
    item->setData(Qt::UserRole + 1, false);
    item->setHidden(!filter.isEmpty() &&
                    !item->text().contains(filter, Qt::CaseInsensitive));
  }
  mHiddenByUser = 0;
  updateRemotesHiddenNotice();
  refreshRemoteGroupsVisibility();
}

void MainWindow::updateDriveClientIdNotice(const QJsonObject &dump) {
  const QString text =
      DriveClientId::Notice(DriveClientId::RemotesOnSharedId(dump));
  mDriveClientIdNotice->setText(text);
  mDriveClientIdNotice->setVisible(!text.isEmpty());
}

void MainWindow::showTasksEmptyState(const QString &title,
                                     const QString &detail) {
  if (!mTasksEmptyState) {
    return;
  }
  UiPolish::SetEmptyState(mTasksEmptyState, title, detail);
  mTasksEmptyState->show();
  ui.tasksListWidget->hide();
}

void MainWindow::hideTasksEmptyState() {
  if (mTasksEmptyState) {
    mTasksEmptyState->hide();
  }
  ui.tasksListWidget->show();
}

void MainWindow::updateStagingEmptyState() {
  const bool expanded =
      mStagingDisclosure && mStagingDisclosure->isChecked();
  const bool hasItems = mStagingList && mStagingList->count() > 0;

  if (mStagingDisclosure) {
    mStagingDisclosure->setText(
        hasItems ? tr("Staging Queue (%1)").arg(mStagingList->count())
                 : tr("Staging Queue"));
  }
  if (mStagingList) {
    mStagingList->setVisible(expanded && hasItems);
  }
  if (mStagingEmptyState) {
    mStagingEmptyState->setVisible(expanded && !hasItems);
  }
  if (mStagingBar) {
    mStagingBar->setVisible(expanded);
  }
  if (mRunStagedButton) {
    mRunStagedButton->setEnabled(hasItems);
  }
  if (mClearStagedButton) {
    mClearStagedButton->setEnabled(hasItems);
  }
}

void MainWindow::saveStagedTransfers() {
  if (!mStagingList || mStagingList->count() == 0) {
    QString path =
        QFileInfo(ListOfJobOptions::GetPersistenceFilePath()).absolutePath() +
        "/staged.json";
    QFile::remove(path);
    return;
  }
  QList<StagedTransfer> transfers;
  transfers.reserve(mStagingList->count());
  for (int i = 0; i < mStagingList->count(); ++i) {
    transfers.append(stagedTransferFromItem(mStagingList->item(i)));
  }
  QString path =
      QFileInfo(ListOfJobOptions::GetPersistenceFilePath()).absolutePath() +
      "/staged.json";
  QSaveFile file(path);
  if (file.open(QIODevice::WriteOnly)) {
    file.write(StagedTransferStore::Serialize(transfers)
                   .toJson(QJsonDocument::Indented));
    file.commit();
  }
}

void MainWindow::restoreStagedTransfers() {
  QString path =
      QFileInfo(ListOfJobOptions::GetPersistenceFilePath()).absolutePath() +
      "/staged.json";
  QFile file(path);
  if (!file.exists() || !file.open(QIODevice::ReadOnly)) {
    return;
  }
  QJsonParseError parseError;
  QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
  file.close();
  if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
    return;
  }
  QList<StagedTransfer> transfers;
  bool migratedFromV1 = false;
  QString error;
  if (!StagedTransferStore::Deserialize(doc, &transfers, &migratedFromV1,
                                        &error)) {
    qWarning() << "Could not restore staged transfers:" << error;
    return;
  }
  for (const StagedTransfer &transfer : transfers) {
    auto *item = new QListWidgetItem(mStagingList);
    setStagedTransferItem(item, transfer);
  }
  if (mStagingList->count() > 0) {
    updateStagingEmptyState();
    if (migratedFromV1) {
      saveStagedTransfers();
    }
  }
}

void MainWindow::rcloneListRemotes() {
  if (mRemotesFilter) {
    const bool wasBlocked = mRemotesFilter->blockSignals(true);
    mRemotesFilter->clear();
    mRemotesFilter->blockSignals(wasBlocked);
  }
  ui.remotes->clear();
  mHiddenCryptBackends = 0;
  mHiddenByUser = 0;
  updateRemotesHiddenNotice();
  updateDriveClientIdNotice(QJsonObject());
  if (RemoteDaemon::IsEnabled()) {
    showRemotesEmptyState("Loading remotes",
                          "Reading remotes from the remote rclone...");
    // config/dump names every remote and its type, and it carries what the
    // crypt and Google Drive checks need too, so one call does it all.
    RemoteDaemon::Call(
        "config/dump", QJsonObject(), this,
        [this](const QJsonObject &dump, const QString &error) {
          if (!error.isEmpty()) {
            showRemotesEmptyState("Could not load remotes", error);
            return;
          }
          // A refresh can overtake this call, so its list starts empty too.
          ui.remotes->clear();
          showRemotes(RemoteDaemon::RemotesFromDump(dump));
          if (shouldHideCryptBackends()) {
            hideCryptBackends(dump);
          }
          updateDriveClientIdNotice(dump);
        });
    return;
  }

  showRemotesEmptyState("Loading remotes",
                        "Reading remotes from rclone.conf...");

  auto *p = new QProcess();

  QObject::connect(
      p,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      this, [=](int code, QProcess::ExitStatus) {
        if (code == 0) {
          const QByteArray bytes = p->readAllStandardOutput();
          QVector<RemoteListParser::Remote> parsed;
          if (mListRemotesJson) {
            QString parseError;
            parsed = RemoteListParser::ParseJson(bytes, &parseError);
            if (!parseError.isEmpty()) {
              AppLog::Write(AppLog::Level::Warning, "remotes",
                            "listremotes --json could not be read (" +
                                parseError + "); falling back to --long");
              parsed = RemoteListParser::ParseLong(bytes);
            }
          } else {
            parsed = RemoteListParser::ParseLong(bytes);
          }

          showRemotes(parsed);

          // Off by default. Hiding a remote the user configured, with no way
          // to bring it back, is what produced the "only 8 of my 15 remotes
          // are listed" report; the crypt backends stay visible unless asked
          // for.
          const bool hideCrypt = shouldHideCryptBackends();
          const bool hasDrive =
              std::any_of(parsed.cbegin(), parsed.cend(),
                          [](const RemoteListParser::Remote &remote) {
                            return remote.type == QLatin1String("drive");
                          });
          if (hideCrypt || hasDrive) {
            auto *dump = new QProcess(this);
            QObject::connect(
                dump,
                static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                    &QProcess::finished),
                this, [this, dump, hideCrypt](int code, QProcess::ExitStatus) {
                  dump->deleteLater();
                  if (code != 0)
                    return;
                  QJsonDocument doc =
                      QJsonDocument::fromJson(dump->readAllStandardOutput());
                  if (!doc.isObject())
                    return;
                  if (hideCrypt) {
                    hideCryptBackends(doc.object());
                  }
                  updateDriveClientIdNotice(doc.object());
                });
            UseRclonePassword(dump);
            dump->start(GetRclone(),
                        QStringList() << "config" << "dump" << GetRcloneConf()
                                      << "--ask-password=false",
                        QIODevice::ReadOnly);
          }
        } else {
          if (p->error() != QProcess::FailedToStart) {
            if (getConfigPassword(p)) {
              rcloneListRemotes();
              p->deleteLater();
              return;
            }
          }
          showRemotesEmptyState(
              p->error() == QProcess::FailedToStart
                  ? "rclone could not start"
                  : "Could not load remotes",
              "Check the rclone path, encrypted config password, or config "
              "file location, then refresh.");
        }
        p->deleteLater();
      });

  UseRclonePassword(p);
  // --json has been available since rclone v1.68.0 and reports the type and
  // description as separate fields, which --long only pads into columns.
  mListRemotesJson = RcloneCapabilities::detect().hasListRemotesJson();
  QStringList listArgs;
  listArgs << "listremotes" << GetRcloneConf()
           << (mListRemotesJson ? "--json" : "--long")
           << "--ask-password=false";
  p->start(GetRclone(), listArgs, QIODevice::ReadOnly);
}

void MainWindow::showRemotes(
    const QVector<RemoteListParser::Remote> &parsed) {
  QStyle *style = qApp->style();
  auto settings = GetSettings();
  bool darkModeIni = settings->value("Settings/darkModeIni").toBool();
  QString iconSize = settings->value("Settings/iconSize").toString();

  for (const RemoteListParser::Remote &remote : parsed) {
    const QString name = remote.name;
    const QString type = remote.type;
    const QString tooltip = RemoteListParser::TooltipFor(remote);

    int size = 0;

    // medium scale by default
    double darkModeIconScale = 1.333;
    double lightModeiconScale = 2;

    // set icons scale based on iconSize value
    if (iconSize == "small") {
      lightModeiconScale = 1.5;
      darkModeIconScale = 1;
    }

    if (iconSize == "medium") {
      lightModeiconScale = 2;
      darkModeIconScale = 1.333;
    }

    if (iconSize == "large") {
      lightModeiconScale = 3;
      darkModeIconScale = 2;
    }

    // only the Windows and older-macOS size paths consume these
    Q_UNUSED(darkModeIni);
    Q_UNUSED(darkModeIconScale);

    // use the inverted (light) icon set whenever the effective UI
    // is dark - covers the app's own dark mode AND OS-level dark
    // themes (Windows 10/11, macOS Mojave+), which the old
    // setting-based check missed
    bool darkUi = false;
#if defined(Q_OS_MACOS) && QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    darkUi = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
#else
    darkUi = qApp->palette().color(QPalette::Base).lightness() < 128;
#endif
    QString img_add = darkUi ? "_inv" : "";

#if !defined(Q_OS_MACOS)
#if defined(Q_OS_WIN)
    // the Fusion-based dark style changes PM_ListViewIconSize,
    // so the scale has to follow the style actually in use
    if (darkModeIni) {
      size = static_cast<int>(darkModeIconScale *
             style->pixelMetric(QStyle::PM_ListViewIconSize));
    } else {
      size = static_cast<int>(lightModeiconScale *
             style->pixelMetric(QStyle::PM_ListViewIconSize));
    }
#else
     // for Linux/BSD PM_ListViewIconSize stays the same
     size = static_cast<int>(lightModeiconScale * style->pixelMetric(QStyle::PM_ListViewIconSize));
#endif
#else
     // macOS 11+ (deployment target): native dark mode does not change IconSize base
     size = static_cast<int>(1.5 * lightModeiconScale * style->pixelMetric(QStyle::PM_ListViewIconSize));
#endif
    const int displaySize = qBound(22, size, 34);
    ui.remotes->setIconSize(QSize(displaySize, displaySize));

    const QString iconType = QString(type).replace(' ', '_');
    QString path =
        ":/remotes/images/" + iconType + img_add + ".png";
    QIcon icon(QFile(path).exists()
                   ? path
                   : ":/remotes/images/unknown" + img_add + ".png");

    auto *item = new QListWidgetItem(icon, name);
    item->setData(Qt::UserRole, type);
    item->setToolTip(tooltip);
    ui.remotes->addItem(item);
  }
  applyHiddenRemotes();
  applyRemoteGroups();
  layoutRemotes();

  const bool remoteDaemon = RemoteDaemon::IsEnabled();
  if (ui.remotes->count() == 0) {
    if (remoteDaemon) {
      // There's no config here to add one to. The remotes live in the
      // remote rclone's config file.
      showRemotesEmptyState(
          "No remotes yet",
          "The remote rclone has no remotes. Add them with rclone config on "
          "that computer, then refresh.");
    } else {
      showRemotesEmptyState(
          "No remotes yet",
          "Create a remote or open rclone config to connect storage.");
      if (!mTabsRestored) {
        QTimer::singleShot(0, this, &MainWindow::createRemote);
      }
    }
  } else {
    hideRemotesEmptyState();
  }

  if (!mTabsRestored) {
    mTabsRestored = true;
    auto tabSettings = GetSettings();
    QStringList saved =
        tabSettings->value("MainWindow/openTabs").toStringList();
    for (const QString &tabName : saved) {
      for (int i = 0; i < ui.remotes->count(); ++i) {
        auto *item = ui.remotes->item(i);
        if (item->text() == tabName &&
            (item->flags() & Qt::ItemIsEnabled)) {
          QString type = item->data(Qt::UserRole).toString();
          auto *remote =
              createRemoteWidgetInstance(tabName, type, ui.tabs);
          ui.tabs->addTab(remote, tabName);
          break;
        }
      }
    }

    if (remoteDaemon) {
      // A mount runs rclone on this computer, which doesn't have these
      // remotes.
      return;
    }

    auto autoSettings = GetSettings();
    QStringList available;
    for (int ri = 0; ri < ui.remotes->count(); ++ri) {
      if (ui.remotes->item(ri)->flags() & Qt::ItemIsEnabled) {
        available << ui.remotes->item(ri)->text();
      }
    }
    // Each remote comes back at its own mount point with its own flags.
    const AutoMountPlan plan = PlanAutoMounts(
        *autoSettings,
        autoSettings->value("Settings/autoMountRemotes").toStringList(),
        available);
    for (const auto &mount : plan.mounts) {
      addMount(mount.first, mount.second);
    }
    if (!plan.problems.isEmpty()) {
      // Started at login into the tray, a dialog would wait unseen.
      if (!isVisible() && mSystemTray.isVisible()) {
        mSystemTray.showMessage("Auto-mount", plan.problems.join("\n"),
                                QSystemTrayIcon::Warning);
      } else {
        QMessageBox::warning(this, "Auto-mount", plan.problems.join("\n"));
      }
    }
  }
}

void MainWindow::layoutRemotes() {
  // Every remote gets the same cell, as wide as the longest name, and the
  // cells wrap: down a column and on to the next in the list, across a row
  // and on to the next as tiles. A cell 0 pixels wide drew nothing at all as
  // a tile (#16), and a list that didn't wrap put the remotes past the
  // window's height out of sight.
  const bool tiles = ui.remotes->viewMode() == QListView::IconMode;
  const QFontMetrics metrics = ui.remotes->fontMetrics();
  const int iconSide = ui.remotes->iconSize().height();
  int textWidth = 0;
  for (int i = 0; i < ui.remotes->count(); ++i) {
    textWidth = qMax(textWidth,
                     metrics.horizontalAdvance(ui.remotes->item(i)->text()));
  }
  // A very long name is shortened in the middle rather than widening every
  // cell.
  const int charWidth = qMax(1, metrics.averageCharWidth());
  textWidth = qBound(charWidth * 6, textWidth,
                     charWidth * (tiles ? 18 : 32));
  // The stylesheet pads an item 8 pixels each side and 4 above and below,
  // and the style leaves a gap between icon and text.
  const QSize cell =
      tiles ? QSize(qMax(textWidth, iconSide) + 24,
                    iconSide + metrics.height() + 22)
            : QSize(iconSide + textWidth + 36,
                    qMax(iconSide, metrics.height()) + 14);

  ui.remotes->setMovement(QListView::Static);
  ui.remotes->setFlow(tiles ? QListView::LeftToRight : QListView::TopToBottom);
  ui.remotes->setWrapping(true);
  ui.remotes->setResizeMode(QListView::Adjust);
  ui.remotes->setWordWrap(false);
  for (int i = 0; i < ui.remotes->count(); ++i) {
    ui.remotes->item(i)->setSizeHint(cell);
  }
  sizeRemoteGroupHeadings();
  ui.remotes->doItemsLayout();
}

bool MainWindow::sizeRemoteGroupHeadings() {
  // As tiles, a heading takes a whole row so its group starts on the next.
  if (ui.remotes->viewMode() != QListView::IconMode) {
    return false;
  }
  const int width = qMax(
      80, ui.remotes->viewport()->width() - 2 * ui.remotes->spacing() - 4);
  const int height = ui.remotes->fontMetrics().height() + 12;
  bool changed = false;
  for (int i = 0; i < ui.remotes->count(); ++i) {
    QListWidgetItem *item = ui.remotes->item(i);
    if (item->data(kGroupHeadingRole).isValid() &&
        item->sizeHint() != QSize(width, height)) {
      item->setSizeHint(QSize(width, height));
      changed = true;
    }
  }
  return changed;
}

bool MainWindow::shouldHideCryptBackends() {
  auto settings = GetSettings();
  if (!settings->value("Settings/hideCryptBackends", false).toBool()) {
    return false;
  }
  for (int i = 0; i < ui.remotes->count(); ++i) {
    if (ui.remotes->item(i)->data(Qt::UserRole).toString() == "crypt") {
      return true;
    }
  }
  return false;
}

void MainWindow::hideCryptBackends(const QJsonObject &root) {
  QSet<QString> cryptBackends;
  for (auto it = root.begin(); it != root.end(); ++it) {
    QJsonObject cfg = it.value().toObject();
    if (cfg.value("type").toString() != "crypt")
      continue;
    QString backing = cfg.value("remote").toString();
    const qsizetype colon = backing.indexOf(':');
    if (colon > 0)
      cryptBackends.insert(backing.left(colon));
  }
  if (cryptBackends.isEmpty())
    return;
  int hiddenCount = 0;
  for (int i = 0; i < ui.remotes->count(); ++i) {
    auto *item = ui.remotes->item(i);
    if (cryptBackends.contains(item->text())) {
      item->setHidden(true);
      item->setData(Qt::UserRole + 1, true);
      item->setData(kCryptBackendRole, true);
      ++hiddenCount;
    }
  }
  // Say so. Remotes vanishing a second after the list paints,
  // with nothing to explain it, is what the field report was.
  if (hiddenCount > 0) {
    mHiddenCryptBackends = hiddenCount;
    updateRemotesHiddenNotice();
  }
}


bool MainWindow::getConfigPassword(QProcess *p) {
  QString output = p->readAllStandardError().trimmed();
  if (output.contains("RCLONE_CONFIG_PASS")) {
    bool ok = false;
    QString password = QInputDialog::getText(
        this, qApp->applicationDisplayName(),
        "Enter password for your encrypted rclone configuration file:",
        QLineEdit::Password, QString(), &ok);
    if (ok) {
      SetRclonePassword(password);
      return true;
    }
  } else if (output.contains("unknown command \"listremotes\"")) {
    QMessageBox::critical(this, qApp->applicationDisplayName(),
                          "The rclone version you are using is too old.\n"
                          "Please upgrade to the latest version.");
    return false;
  }
  return false;
}

void MainWindow::reportFromTray(const QString &title, const QString &message) {
  setStatusMessage(message);
  mSystemTray.showMessage(title, message);
}

void MainWindow::stopAllJobs() {
  const QList<JobWidget *> jobs = RunningCards<JobWidget>();
  const QList<RcJobWidget *> rcJobs = RunningCards<RcJobWidget>();
  const QList<StreamWidget *> streams = RunningCards<StreamWidget>();
  const qsizetype total = jobs.size() + rcJobs.size() + streams.size();
  // The next one waiting would start as soon as a running one ends.
  const qsizetype waiting = mTransferQueue.size();
  mTransferQueue.clear();

  auto stopped = std::make_shared<qsizetype>(0);
  auto reported = std::make_shared<bool>(false);
  const auto report = [this, total, waiting, stopped, reported]() {
    if (*reported) {
      return;
    }
    *reported = true;
    QString text =
        QString("Stopped %1.").arg(CountOf(*stopped, total, "job"));
    if (waiting > 0) {
      text += QString(" Dropped %1 from the queue.")
                  .arg(CountOf(waiting, waiting, "waiting transfer"));
    }
    reportFromTray("Stop all jobs", text);
  };
  const auto stop = [this, total, stopped, report](auto *card) {
    // Connected first, since a card can finish inside cancel().
    QObject::connect(card, &std::remove_pointer_t<decltype(card)>::finished,
                     this, [total, stopped, report]() {
                       if (++*stopped == total) {
                         report();
                       }
                     });
    card->cancel();
  };
  for (JobWidget *card : jobs) {
    stop(card);
  }
  for (RcJobWidget *card : rcJobs) {
    stop(card);
  }
  for (StreamWidget *card : streams) {
    stop(card);
  }
  if (total == 0) {
    report();
  }
  // Longer than a job gets to end by itself before it's killed.
  QTimer::singleShot(10000, this, report);
}

void MainWindow::unmountAll() {
  struct Outcome {
    qsizetype unmounted = 0;
    QStringList kept;
    bool reported = false;
  };
  auto outcome = std::make_shared<Outcome>();
  // One that dropped and is about to come back by itself counts too.
  for (MountWidget *mount : AllCards<MountWidget>()) {
    if (mount->takeScheduledRemount()) {
      ++outcome->unmounted;
    }
  }
  const QList<MountWidget *> mounts = RunningCards<MountWidget>();
  const qsizetype total = mounts.size() + outcome->unmounted;

  const auto report = [this, total, outcome]() {
    if (outcome->reported) {
      return;
    }
    outcome->reported = true;
    QString text = QString("Unmounted %1.")
                       .arg(CountOf(outcome->unmounted, total, "mount"));
    if (!outcome->kept.isEmpty()) {
      text += QString(" Still mounted: %1.").arg(outcome->kept.join(", "));
    }
    reportFromTray("Unmount all", text);
  };
  const auto settle = [total, outcome, report]() {
    if (outcome->unmounted + outcome->kept.size() >= total) {
      report();
    }
  };
  for (MountWidget *mount : mounts) {
    const auto keep = [outcome, settle,
                       label = mount->label()](const QString &why) {
      outcome->kept << QString("%1 (%2)").arg(label, why);
      settle();
    };
    QObject::connect(mount, &MountWidget::finished, this, [outcome, settle]() {
      ++outcome->unmounted;
      settle();
    });
    QObject::connect(mount, &MountWidget::unmountFailed, this, keep);
    mount->unmountUnlessUploading(keep);
  }
  settle();
  // Two upload checks and the wait before a stuck mount is killed.
  QTimer::singleShot(25000, this, report);
}

bool MainWindow::canClose() {
  if (mJobCount == 0) {
    return true;
  }

  // A preference skips the question (kapitainsky#218). A mount with uploads
  // still waiting keeps its own warning in MountWidget::cancel.
  bool stopJobs =
      GetSettings()->value("Settings/quitWithoutAsking", false).toBool();
  if (!stopJobs) {
    bool wasVisible = isVisible();

    ui.tabs->setCurrentIndex(1);
    showNormal();

    QMessageBox prompt(
        QMessageBox::Question, qApp->applicationDisplayName(),
        mJobCount == 1 ? QString("1 job is still running.")
                       : QString("%1 jobs are still running.").arg(mJobCount),
        QMessageBox::NoButton, this);
    prompt.setInformativeText(mJobCount == 1 ? "Quitting stops it."
                                             : "Quitting stops them.");
    QPushButton *stopButton =
        prompt.addButton("Stop and Quit", QMessageBox::AcceptRole);
    QPushButton *keepButton =
        prompt.addButton("Keep Running", QMessageBox::RejectRole);
    prompt.setDefaultButton(keepButton);
    prompt.setEscapeButton(keepButton);
    prompt.exec();
    stopJobs = prompt.clickedButton() == stopButton;

    if (!wasVisible) {
      hide();
    }
  }

  if (stopJobs) {
    // The app quits before a stopped card can finish, so its history entry
    // is written here, as stopped. The finished handlers skip theirs.
    mQuitting = true;
    for (QWidget *card : transferCards(ui.jobs)) {
      JobHistoryEntry entry;
      if (auto *job = qobject_cast<JobWidget *>(card)) {
        if (!job->isRunning()) {
          continue;
        }
        entry = job->historyEntry();
      } else if (auto *rc = qobject_cast<RcJobWidget *>(card)) {
        if (!rc->isRunning()) {
          continue;
        }
        entry = rc->historyEntry();
      }
      entry.success = false;
      entry.finishedAt = QDateTime::currentDateTimeUtc();
      entry.statusLabel = QStringLiteral("Stopped when the app quit");
      persistJobHistory(entry);
    }
    // collect first - cancel() emits closed() which removes widgets from
    // the layout and would shift indices mid-iteration, skipping jobs
    QList<QWidget *> widgets;
    for (int i = 0; i < ui.jobs->count(); i++) {
      if (QWidget *widget = ui.jobs->itemAt(i)->widget()) {
        widgets.append(widget);
      }
    }
    for (QWidget *widget : widgets) {
      if (auto mount = qobject_cast<MountWidget *>(widget)) {
        mount->cancel();
      } else if (auto transfer = qobject_cast<JobWidget *>(widget)) {
        transfer->cancel();
      } else if (auto rcTransfer = qobject_cast<RcJobWidget *>(widget)) {
        rcTransfer->cancel();
      } else if (auto stream = qobject_cast<StreamWidget *>(widget)) {
        stream->cancel();
      }
    }
    return true;
  }

  return false;
}

void MainWindow::watchCardOutput(QWidget *card) {
  // The output box sits in the card's details, so folding the details away
  // hides it as well and has to give the height back.
  if (auto *output = card->findChild<QPlainTextEdit *>("output")) {
    output->installEventFilter(this);
  }
  if (auto *details = card->findChild<QWidget *>("details")) {
    details->installEventFilter(this);
  }
}

void MainWindow::updateJobsStretch() {
  // A card whose output is open takes the tab's free height, shared with any
  // other open one. Each open output keeps room for about ten lines, so with
  // several open the tab scrolls instead of squeezing them.
  for (int i = 0; i < ui.jobs->count(); ++i) {
    QWidget *card = ui.jobs->itemAt(i)->widget();
    auto *output = card ? card->findChild<QPlainTextEdit *>("output") : nullptr;
    const bool open = output && output->isVisibleTo(card);
    if (output) {
      output->setMinimumHeight(open ? 150 : 0);
    }
    ui.jobs->setStretch(i, open ? 1 : 0);
  }
}

bool MainWindow::eventFilter(QObject *obj, QEvent *event) {
  if (obj == ui.remotes->viewport()) {
    if (event->type() == QEvent::MouseButtonRelease &&
        static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
      const QListWidgetItem *item = ui.remotes->itemAt(
          static_cast<QMouseEvent *>(event)->position().toPoint());
      if (item && item->data(kGroupHeadingRole).isValid()) {
        toggleRemoteGroup(item->data(kGroupHeadingRole).toString());
        return true;
      }
    } else if (event->type() == QEvent::Resize && sizeRemoteGroupHeadings()) {
      QTimer::singleShot(0, ui.remotes, &QListView::doItemsLayout);
    }
  }
  if ((event->type() == QEvent::ShowToParent ||
       event->type() == QEvent::HideToParent) &&
      ((obj->objectName() == QLatin1String("output") &&
        qobject_cast<QPlainTextEdit *>(obj)) ||
       (obj->objectName() == QLatin1String("details") &&
        obj->isWidgetType()))) {
    QTimer::singleShot(0, this, &MainWindow::updateJobsStretch);
  }
  if (obj == ui.tabs->tabBar()) {
    if (event->type() == QEvent::MouseButtonRelease) {
      auto *mouseEvent = static_cast<QMouseEvent *>(event);
      if (mouseEvent->button() == Qt::MiddleButton) {
        int index = ui.tabs->tabBar()->tabAt(mouseEvent->pos());
        if (index >= 3) {
          ui.tabs->removeTab(index);
          return true;
        }
      }
    }

    if (event->type() == QEvent::DragEnter) {
      auto *de = static_cast<QDragEnterEvent *>(event);
      if (de->mimeData()->hasFormat("application/x-rclone-remote-path")) {
        de->acceptProposedAction();
        return true;
      }
    }

    if (event->type() == QEvent::DragMove) {
      auto *dm = static_cast<QDragMoveEvent *>(event);
      int tabIdx = ui.tabs->tabBar()->tabAt(dm->position().toPoint());
      if (tabIdx >= 3) {
        ui.tabs->setCurrentIndex(tabIdx);
        dm->acceptProposedAction();
      } else {
        dm->ignore();
      }
      return true;
    }

    if (event->type() == QEvent::Drop) {
      auto *dropEvent = static_cast<QDropEvent *>(event);
      int tabIdx = ui.tabs->tabBar()->tabAt(dropEvent->position().toPoint());
      if (tabIdx >= 3) {
        auto *remoteTab = qobject_cast<RemoteWidget *>(ui.tabs->widget(tabIdx));
        if (!remoteTab) {
          return false;
        }
        QString rawData = QString::fromUtf8(
            dropEvent->mimeData()->data("application/x-rclone-remote-path"));
        QStringList sources = rawData.split('\n', Qt::SkipEmptyParts);
        // The folder open in that tab. The tab's title is only a label: a
        // bookmark's title is the whole "remote:folder".
        const QString destination = remoteTab->currentFolderTarget();
        dropEvent->acceptProposedAction();

        for (const QString &source : sources) {
          QStringList args;
          args << "copy" << "--verbose" << "--use-json-log"
               << "--stats" << "1s" << "--stats-file-name-length" << "0"
               << GetDefaultRcloneOptionsList()
               << source << destination;
          addTransfer(
              QString("Copy %1 to %2").arg(source, destination),
              source, destination, args);
        }
        return true;
      }
    }
  }
  return QMainWindow::eventFilter(obj, event);
}

void MainWindow::closeEvent(QCloseEvent *ev) {
  if (mCloseToTray && isVisible()) {
#ifdef Q_OS_MACOS
    osxHideDockIcon();
#endif
    mSystemTray.show();
    hide();
    ev->ignore();
    return;
  }

  if (canClose()) {
    saveStagedTransfers();
    QApplication::quit();
  } else {
    ev->ignore();
  }
}

void MainWindow::listTasks() {
  if (mTasksFilter) {
    const bool wasBlocked = mTasksFilter->blockSignals(true);
    mTasksFilter->clear();
    mTasksFilter->blockSignals(wasBlocked);
  }
  // The filter is empty again, so dragging is back on.
  ui.tasksListWidget->setDragDropMode(QAbstractItemView::InternalMove);
  ui.tasksListWidget->clear();

  ListOfJobOptions *ljo = ListOfJobOptions::getInstance();

  for (JobOptions *jo : ljo->getTasks()) {
    auto *item = new JobOptionsListWidgetItem(
        jo,
        jo->jobType == JobOptions::JobType::Download ? mDownloadIcon
                                                     : mUploadIcon,
        jo->description);
    const QString direction =
        jo->jobType == JobOptions::JobType::Download ? "Download" : "Upload";
    const QString operation = jo->sync ? "Sync"
                              : jo->operation == JobOptions::Move ? "Move"
                                                                  : "Copy";
    item->setToolTip(QString("%1 %2%3\n%4 -> %5")
                         .arg(direction, operation,
                              jo->watchFolder ? " (watching)" : QString(),
                              jo->source, jo->destinations().join(", ")));
    item->setSizeHint(QSize(0, 44));
    ui.tasksListWidget->addItem(item);
  }

  if (ui.tasksListWidget->count() == 0) {
    showTasksEmptyState(
        "No saved tasks yet",
        "Save a transfer from Upload or Download to run it again later.");
  } else {
    hideTasksEmptyState();
  }

  ui.buttonDeleteTask->setEnabled(false);
  ui.buttonEditTask->setEnabled(false);
  ui.buttonRunTask->setEnabled(false);
  ui.buttonDryrunTask->setEnabled(false);
  ui.buttonCopyTaskCmd->setEnabled(false);
}

void MainWindow::runItem(JobOptionsListWidgetItem *item, bool dryrun) {
  if (item == nullptr || item->GetData() == nullptr)
    return;
  runJobOptions(item->GetData(), dryrun, true);
}

void MainWindow::runJobOptions(JobOptions *jo, bool dryrun, bool confirmSync) {
  if (jo == nullptr) {
    return;
  }

  // A task saved before rclone 1.76.0 can hold a bandwidth time rclone now
  // refuses (0800), and rclone would stop the run before it starts.
  const QString bandwidthProblem = BwlimitTimetable::Problem(jo->bandwidth);
  if (!bandwidthProblem.isEmpty()) {
    const QString message =
        QString("\"%1\" didn't start because rclone won't accept its "
                "bandwidth limit. %2 Edit the task to fix it.")
            .arg(jo->description, bandwidthProblem);
    setStatusMessage(message);
    // A run you started gets a box. A watched folder starts its task on
    // every change, with the window often in the tray, and would stack
    // one box per change, so it goes to the background error list.
    if (confirmSync) {
      AppLog::Write(AppLog::Level::Error, "job", message);
      QMessageBox::warning(this, "Task didn't start", message);
    } else {
      appendBackgroundError(jo->description, message);
    }
    return;
  }

  if (confirmSync && jo->sync && !dryrun) {
    int button = QMessageBox::question(
        this, "Run Task",
        QString("This Sync task may delete files at the destination.\n"
                "Are you sure you want to run \"%1\"?")
            .arg(jo->description),
        QMessageBox::Yes | QMessageBox::No);
    if (button != QMessageBox::Yes)
      return;
  }

  // A dry run leaves the delete cap off so it lists every delete, and so a
  // capped preview can't report "Stopped by delete cap" for nothing deleted.
  // A task that fans out runs one job per destination, each with its own
  // card and history row. The pre-job command runs once, before them all.
  QList<QPair<QString, QStringList>> legs;
  for (const QString &legDest : jo->destinations()) {
    const JobOptions leg = jo->forDestination(legDest);
    legs.append({legDest,
                 dryrun ? leg.getPreviewOptions() : leg.getOptions()});
  }
  QString heartbeatUrl = jo->heartbeatUrl;
  QString postCommand = jo->postCommand;
  QString webhookUrl = jo->webhookUrl;
  QString taskName = jo->description;
  QString backupDirTemplate = jo->backupDir;
  int backupRetainCount = dryrun ? 0 : jo->backupRetainCount;
  QString source = jo->source;
  QString message = QString("%1 %2").arg(jo->operation).arg(source);
  bool verifyAfter = jo->verifyAfterTransfer && !dryrun &&
                     (jo->operation == JobOptions::Copy ||
                      jo->operation == JobOptions::Sync);
  const bool snapshot = jo->snapshotApplies() && !dryrun;

  auto launchOne = [=](const QString &dest, const QStringList &args) {
  if (verifyAfter || snapshot || RemoteDaemon::IsEnabled()) {
    // Only the process route runs the check afterwards and reads through
    // a snapshot. With a remote rclone it hands the job to that daemon
    // without a second try as a process, which could run it twice.
    addTransferViaProcess(message, source, dest, args, heartbeatUrl,
                          postCommand, webhookUrl, taskName,
                          backupDirTemplate, backupRetainCount, verifyAfter,
                          snapshot);
    return;
  }
  bool hasHooks =
      !heartbeatUrl.isEmpty() || !postCommand.isEmpty() || !webhookUrl.isEmpty();
  if (!args.isEmpty() && hasHooks) {
    const auto viaRc = [=]() {
    rcEngine()->runCommand(
        args, this, [=](const RcloneRcEngine::StartedJob &job) {
          if (job.jobId >= 0) {
            auto *widget =
                new RcJobWidget(mRcEngine, job.jobId, job.group, message,
                                job.displayCommand, source, dest);
            widget->setHistoryArgs(args);
            widget->setStartedJob(job);
            addRcJobWidget(widget, heartbeatUrl, webhookUrl, taskName,
                           backupDirTemplate, backupRetainCount);
            if (!postCommand.isEmpty()) {
              QObject::connect(widget, &RcJobWidget::finished, this, [=]() {
                runPostCommand(postCommand, taskName);
              });
            }
            return;
          }
          if (job.refused) {
            // A local rclone would run it the same way, so it doesn't run.
            appendBackgroundError(message, job.error);
            setStatusMessage(QString("%1 didn't start.").arg(message));
            if (!heartbeatUrl.isEmpty()) {
              sendHeartbeat(heartbeatUrl, false);
            }
            if (!webhookUrl.isEmpty()) {
              sendWebhook(webhookUrl, taskName, false);
            }
            return;
          }
          if (job.ownProcess) {
            // Its own rclone, so the card shows the run as it goes (#23).
            AppLog::Write(AppLog::Level::Info, "job",
                          QString("%1: runs as its own rclone because %2.")
                              .arg(message, job.routeNote));
          }
          addTransferViaProcess(message, source, dest, args, heartbeatUrl,
                                postCommand, webhookUrl, taskName,
                                backupDirTemplate, backupRetainCount,
                                verifyAfter);
        },
        RcloneRcEngine::Fallback::OwnProcess);
    };
    if (dryrun) {
      // Its own rclone, so the card lists every file (see addTransfer).
      addTransferViaProcess(message, source, dest, args, heartbeatUrl,
                            postCommand, webhookUrl, taskName,
                            backupDirTemplate, backupRetainCount, false, false,
                            viaRc);
      return;
    }
    viaRc();
  } else {
    addTransfer(message, source, dest, args, backupDirTemplate,
                backupRetainCount);
  }
  };
  auto launchTransfer = [=]() {
    for (const auto &leg : legs) {
      launchOne(leg.first, leg.second);
    }
  };

  bool hasShellHooks =
      !jo->preCommand.isEmpty() || !jo->postCommand.isEmpty();
  if (hasShellHooks && !jo->hooksTrusted) {
    QString hookSummary;
    if (!jo->preCommand.isEmpty()) {
      hookSummary += "Pre-job: " + jo->preCommand.left(200) + "\n";
    }
    if (!jo->postCommand.isEmpty()) {
      hookSummary += "Post-job: " + jo->postCommand.left(200) + "\n";
    }
    int button = QMessageBox::warning(
        this, "Shell hooks need review",
        "This task has shell commands that will run on your system:\n\n" +
            hookSummary +
            "\nThese commands execute with your user privileges. "
            "Trust and run them?",
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (button != QMessageBox::Yes) {
      return;
    }
    jo->hooksTrusted = true;
    auto *store = ListOfJobOptions::getInstance();
    store->Persist();
  }

  if (!jo->preCommand.isEmpty()) {
    setStatusMessage("Running pre-job command…");
    auto *pre = new QProcess(this);
    pre->setProcessChannelMode(QProcess::MergedChannels);
    auto preCompleted = QSharedPointer<bool>::create(false);
    connect(
        pre,
        static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
            &QProcess::finished),
        this, [this, pre, launchTransfer, preCompleted](
                  int code, QProcess::ExitStatus) {
          if (*preCompleted) {
            return;
          }
          *preCompleted = true;
          pre->deleteLater();
          setStatusMessage(QString());
          if (code != 0) {
            QString output = QString::fromUtf8(pre->readAll()).trimmed();
            int button = QMessageBox::warning(
                this, "Pre-job command failed",
                QString("The pre-job command exited with status %1.\n\n%2\n\n"
                        "Run the transfer anyway?")
                    .arg(code)
                    .arg(output.left(500)),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (button != QMessageBox::Yes)
              return;
          }
          launchTransfer();
        });
    connect(pre, &QProcess::errorOccurred, this,
            [this, pre, launchTransfer, preCompleted](
                QProcess::ProcessError error) {
              if (error != QProcess::FailedToStart || *preCompleted) {
                return;
              }
              *preCompleted = true;
              pre->deleteLater();
              setStatusMessage(QString());
              int button = QMessageBox::warning(
                  this, "Pre-job command failed",
                  QString("The pre-job command could not start.\n\n%1\n\n"
                          "Run the transfer anyway?")
                      .arg(pre->errorString()),
                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
              if (button == QMessageBox::Yes) {
                launchTransfer();
              }
            });
#ifdef Q_OS_WIN
    pre->start("cmd.exe", QStringList() << "/c" << jo->preCommand);
#else
    pre->start("/bin/sh", QStringList() << "-c" << jo->preCommand);
#endif
  } else {
    launchTransfer();
  }
}

void MainWindow::runStagedTransfer(const StagedTransfer &transfer) {
  const bool hasShellHooks = !transfer.preCommand.isEmpty() ||
                             !transfer.postCommand.isEmpty();
  if (hasShellHooks && !transfer.hooksTrusted) {
    QString hookSummary;
    if (!transfer.preCommand.isEmpty()) {
      hookSummary += "Pre-job: " + transfer.preCommand.left(200) + "\n";
    }
    if (!transfer.postCommand.isEmpty()) {
      hookSummary += "Post-job: " + transfer.postCommand.left(200) + "\n";
    }
    const int button = QMessageBox::warning(
        this, "Shell hooks need review",
        "This staged transfer has shell commands that will run on your system:\n\n" +
            hookSummary +
            "\nThese commands execute with your user privileges. "
            "Trust and run them?",
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (button != QMessageBox::Yes) {
      return;
    }
  }

  const auto launchTransfer = [this, transfer]() {
    addTransferViaProcess(
        transfer.message, transfer.source, transfer.dest, transfer.args,
        transfer.heartbeatUrl, transfer.postCommand, transfer.webhookUrl,
        transfer.taskName, transfer.backupDirTemplate,
        transfer.backupRetainCount, transfer.verifyAfterTransfer,
        transfer.vssSnapshot);
  };

  if (transfer.preCommand.isEmpty()) {
    launchTransfer();
    return;
  }

  setStatusMessage("Running pre-job command…");
  auto *pre = new QProcess(this);
  pre->setProcessChannelMode(QProcess::MergedChannels);
  auto preCompleted = QSharedPointer<bool>::create(false);
  connect(
      pre,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      this, [this, pre, launchTransfer, preCompleted](
                int code, QProcess::ExitStatus) {
        if (*preCompleted) {
          return;
        }
        *preCompleted = true;
        pre->deleteLater();
        setStatusMessage(QString());
        if (code != 0) {
          const QString output = QString::fromUtf8(pre->readAll()).trimmed();
          const int button = QMessageBox::warning(
              this, "Pre-job command failed",
              QString("The pre-job command exited with status %1.\n\n%2\n\n"
                      "Run the staged transfer anyway?")
                  .arg(code)
                  .arg(output.left(500)),
              QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
          if (button != QMessageBox::Yes) {
            return;
          }
        }
        launchTransfer();
      });
  connect(pre, &QProcess::errorOccurred, this,
          [this, pre, launchTransfer, preCompleted](
              QProcess::ProcessError error) {
            if (error != QProcess::FailedToStart || *preCompleted) {
              return;
            }
            *preCompleted = true;
            pre->deleteLater();
            setStatusMessage(QString());
            const int button = QMessageBox::warning(
                this, "Pre-job command failed",
                QString("The pre-job command could not start.\n\n%1\n\n"
                        "Run the staged transfer anyway?")
                    .arg(pre->errorString()),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (button == QMessageBox::Yes) {
              launchTransfer();
            }
          });
#ifdef Q_OS_WIN
  pre->start("cmd.exe", QStringList() << "/c" << transfer.preCommand);
#else
  pre->start("/bin/sh", QStringList() << "-c" << transfer.preCommand);
#endif
}

void MainWindow::refreshTaskWatchers() {
  qDeleteAll(mWatchers);
  qDeleteAll(mWatchTimers);
  mWatchers.clear();
  mWatchTimers.clear();

  auto addWatchedDirectories = [](QFileSystemWatcher *watcher,
                                  const QString &rootPath) {
    QStringList directories;
    directories << rootPath;
    QDirIterator it(rootPath, QDir::Dirs | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
      directories << it.next();
    }
    for (const QString &dir : directories) {
      if (!watcher->directories().contains(dir)) {
        watcher->addPath(dir);
      }
    }
  };

  for (JobOptions *jo : ListOfJobOptions::getInstance()->getTasks()) {
    if (!jo->watchFolder || jo->jobType != JobOptions::Upload ||
        jo->source.isEmpty()) {
      continue;
    }

    const QFileInfo sourceInfo(jo->source);
    if (!sourceInfo.isDir()) {
      continue;
    }

    const QUuid taskId = jo->uniqueId;
    const QString sourcePath = sourceInfo.absoluteFilePath();
    auto *watcher = new QFileSystemWatcher(this);
    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    timer->setInterval(2000);
    addWatchedDirectories(watcher, sourcePath);

    auto schedule = [=]() {
      if (mPausedWatchTasks.contains(taskId)) {
        return;
      }
      addWatchedDirectories(watcher, sourcePath);
      timer->start();
    };
    QObject::connect(watcher, &QFileSystemWatcher::directoryChanged, this,
                     [schedule](const QString &) { schedule(); });
    QObject::connect(timer, &QTimer::timeout, this, [=]() {
      if (mPausedWatchTasks.contains(taskId)) {
        return;
      }
      for (JobOptions *task : ListOfJobOptions::getInstance()->getTasks()) {
        if (task->uniqueId == taskId) {
          runJobOptions(task, false, false);
          return;
        }
      }
    });

    mWatchers.insert(taskId, watcher);
    mWatchTimers.insert(taskId, timer);
  }

  rebuildWatchTrayMenu();
}

void MainWindow::rebuildWatchTrayMenu() {
  if (!mWatchMenu) {
    return;
  }

  mWatchMenu->clear();
  bool hasItems = false;
  for (JobOptions *jo : ListOfJobOptions::getInstance()->getTasks()) {
    if (!jo->watchFolder || !mWatchers.contains(jo->uniqueId)) {
      continue;
    }
    hasItems = true;
    const bool paused = mPausedWatchTasks.contains(jo->uniqueId);
    QAction *action = mWatchMenu->addAction(
        QString("%1 %2").arg(paused ? "Resume" : "Pause", jo->description));
    const QUuid taskId = jo->uniqueId;
    QObject::connect(action, &QAction::triggered, this, [this, taskId]() {
      if (mPausedWatchTasks.contains(taskId)) {
        mPausedWatchTasks.remove(taskId);
      } else {
        mPausedWatchTasks.insert(taskId);
      }
      rebuildWatchTrayMenu();
    });
  }

  if (!hasItems) {
    QAction *empty = mWatchMenu->addAction("No active folder watches");
    empty->setEnabled(false);
  }
}

void MainWindow::editSelectedTask() {
  auto selection = ui.tasksListWidget->selectionModel()->currentIndex();
  auto *item = static_cast<JobOptionsListWidgetItem *>(
      ui.tasksListWidget->currentItem());
  if (!item || !item->GetData()) {
    return;
  }
  JobOptions *jo = item->GetData();
  bool isDownload = (jo->jobType == JobOptions::Download);
  QString remote = isDownload ? jo->source : jo->dest;
  QString path = isDownload ? jo->dest : jo->source;
  // qDebug() << "remote:" + remote;
  // qDebug() << "path:" + path;
  TransferDialog td(isDownload, false, remote, path, jo->isFolder, this, jo,
                    true);
  td.exec();
  // restore the selection to help user keep track of what s/he was doing
  ui.tasksListWidget->selectionModel()->select(selection,
                                               QItemSelectionModel::Select);
  // edit mode on the TransferDialog suppresses the usual Accept buttons
  // and the Save Task button closes it... so there is nothing more to do here
}

void MainWindow::addTransfer(const QString &message, const QString &source,
                             const QString &dest, const QStringList &args,
                             const QString &backupDirTemplate,
                             int backupRetainCount, bool verifyAfterTransfer,
                             bool vssSnapshot) {
  if (verifyAfterTransfer || vssSnapshot || RemoteDaemon::IsEnabled()) {
    // An rc job card can't start the check afterwards or hold a snapshot,
    // so these always take the process route. That route also owns the
    // remote rclone case, where nothing may fall back to a local process.
    addTransferViaProcess(message, source, dest, args, QString(), QString(),
                          QString(), QString(), backupDirTemplate,
                          backupRetainCount, verifyAfterTransfer,
                          vssSnapshot);
    return;
  }
  if (!args.isEmpty()) {
    const auto viaRc = [=]() {
    rcEngine()->runCommand(
        args, this, [=](const RcloneRcEngine::StartedJob &job) {
          if (job.jobId >= 0) {
            auto *widget =
                new RcJobWidget(mRcEngine, job.jobId, job.group, message,
                                job.displayCommand, source, dest);
            widget->setHistoryArgs(args);
            widget->setStartedJob(job);
            addRcJobWidget(widget, QString(), QString(), QString(),
                           backupDirTemplate, backupRetainCount);
            return;
          }
          if (job.refused) {
            // A local rclone would run it the same way, so it doesn't run.
            appendBackgroundError(message, job.error);
            setStatusMessage(QString("%1 didn't start.").arg(message));
            return;
          }
          if (job.ownProcess) {
            // Its own rclone, so the card shows the run as it goes (#23).
            AppLog::Write(AppLog::Level::Info, "job",
                          QString("%1: runs as its own rclone because %2.")
                              .arg(message, job.routeNote));
          }
          addTransferViaProcess(message, source, dest, args, QString(),
                                QString(), QString(), QString(),
                                backupDirTemplate, backupRetainCount);
        },
        RcloneRcEngine::Fallback::OwnProcess);
    };
    if (RcSyncRequest::IsDryRun(args)) {
      // A dry run on the daemon showed counts and no names (#21): rclone
      // logs each file it would change, and the daemon's log is where those
      // lines went. Its own rclone puts every line on the card. That rclone
      // reads a section's global.dry_run over --dry-run, so when DryRunCheck
      // finds one the dry run goes to the daemon after all, whose sync/*
      // calls skip the key.
      addTransferViaProcess(message, source, dest, args, QString(), QString(),
                            QString(), QString(), backupDirTemplate,
                            backupRetainCount, false, false, viaRc);
      return;
    }
    viaRc();
    return;
  }

  addTransferViaProcess(message, source, dest, args, QString(), QString(),
                        QString(), QString(), backupDirTemplate,
                        backupRetainCount);
}

void MainWindow::deleteItems(const RcDeleteBatch::Plan &plan) {
  if (plan.items.isEmpty()) {
    return;
  }
  rcEngine()->runDeleteBatch(
      plan, this, [=](const RcloneRcEngine::StartedJob &job) {
        if (job.jobId >= 0) {
          const QString source =
              plan.items.first().target.section(QChar(':'), 0, 0) + ":";
          auto *widget = new RcJobWidget(
              mRcEngine, job.jobId, job.group,
              plan.items.size() == 1
                  ? plan.items.first().message
                  : QString("Delete %1 items").arg(plan.items.size()),
              job.displayCommand, source, QString());
          widget->setBatchLabels(job.batchLabels);
          addRcJobWidget(widget);
          return;
        }
        // The engine has logged why. One job per item is what the app always
        // did, and it still works on every rclone. A file picked by its ID
        // has no such job: deleting its path would take the other file of
        // that name too.
        QStringList skipped;
        for (const RcDeleteBatch::Item &item : plan.items) {
          if (!item.objectId.isEmpty()) {
            skipped.append(item.label);
            continue;
          }
          addTransfer(item.message, item.target, QString(), item.args);
        }
        if (!skipped.isEmpty()) {
          QMessageBox::warning(
              this, "Delete",
              QString("Nothing was deleted for these, since another file in "
                      "the same folder has the same name and rclone couldn't "
                      "take the job that deletes only the selected one "
                      "(%1). Refresh the folder to see them again.\n\n%2")
                  .arg(job.error, skipped.join('\n')));
        }
      });
}

void MainWindow::addRcJobWidget(RcJobWidget *widget,
                                const QString &heartbeatUrl,
                                const QString &webhookUrl,
                                const QString &taskName,
                                const QString &backupDirTemplate,
                                int backupRetainCount) {
  auto *line = new QFrame();
  line->setFrameShape(QFrame::HLine);
  line->setFrameShadow(QFrame::Sunken);

  // Its job shares the daemon's part of the status bar Limit.
  sharedBandwidth()->daemonJobStarted(widget);
  QObject::connect(widget, &RcJobWidget::finished, this,
                   [=](const QString &info) {
                     sharedBandwidth()->daemonJobFinished(widget);
                     if (mNotifyFinishedTransfers) {
                       qApp->alert(this);
                       QApplication::beep();
                       mSystemTray.showMessage("Transfer finished", info);
                     }
                     if (!heartbeatUrl.isEmpty()) {
                       sendHeartbeat(heartbeatUrl,
                                     widget->wasSuccessful());
                     }
                     if (!webhookUrl.isEmpty()) {
                       // The card's label says why it failed, a delete
                       // cap stop included.
                       sendWebhook(webhookUrl, taskName,
                                   widget->wasSuccessful(),
                                   widget->wasSuccessful()
                                       ? QString()
                                       : widget->historyEntry().statusLabel);
                     }

                     if (!mQuitting) {
                       persistJobHistory(widget->historyEntry());
                     }
                     // Stricter than wasSuccessful(), as on the process
                     // route: pruning runs `rclone purge` and assumes the
                     // copy finished, which a --max-transfer stop didn't.
                     if (widget->completedFully()) {
                       pruneBackupRetention(backupDirTemplate,
                                            backupRetainCount);
                     }
                     noteJobFinished(widget->wasSuccessful());
                   });

  QObject::connect(widget, &RcJobWidget::resyncRequested, this, [=]() {
    const JobHistoryEntry ran = widget->historyEntry();
    QStringList args = ran.args;
    if (!args.contains("--resync")) {
      args.append("--resync");
    }
    addTransfer("Resync " + ran.name, ran.source, ran.dest, args);
  });

  QObject::connect(widget, &RcJobWidget::reviewConflictsRequested, this,
                   [=]() {
                     reviewBisyncConflicts(widget->source(), widget->dest(),
                                           widget->bisyncConflicts());
                   });

  QObject::connect(widget, &RcJobWidget::closed, this, [=]() {
    ui.jobs->removeWidget(widget);
    ui.jobs->removeWidget(line);
    widget->deleteLater();
    delete line;
    if (ui.jobs->count() == 2) {
      ui.noJobsAvailable->show();
    }
    updateJobsBar();
  });

  if (ui.jobs->count() == 2) {
    ui.noJobsAvailable->hide();
  }

  watchCardOutput(widget);
  ui.jobs->insertWidget(0, widget);
  ui.jobs->insertWidget(1, line);
  noteJobStarted();
}

void MainWindow::startRemoteDaemonTransfer(
    const QString &message, const QString &source, const QString &dest,
    const QStringList &args, const QString &heartbeatUrl,
    const QString &postCommand, const QString &webhookUrl,
    const QString &taskName, const QString &backupDirTemplate,
    int backupRetainCount, bool verifyAfterTransfer, bool vssSnapshot) {
  if (verifyAfterTransfer || vssSnapshot) {
    // Both run on this computer: the check is a second rclone process and
    // the snapshot is of this computer's disk.
    const QString skipped =
        verifyAfterTransfer && vssSnapshot
            ? QStringLiteral("the check afterwards and the snapshot")
            : (verifyAfterTransfer ? QStringLiteral("the check afterwards")
                                   : QStringLiteral("the snapshot"));
    AppLog::Write(AppLog::Level::Warning, "job",
                  QString("%1: skipped %2, which need rclone on this "
                          "computer")
                      .arg(message, skipped));
    setStatusMessage(QString("%1 runs on the remote rclone without %2.")
                         .arg(message, skipped));
  }
  if (args.isEmpty()) {
    appendBackgroundError(message, "There was no rclone command to run.");
    return;
  }
  rcEngine()->runCommand(
      args, this, [=](const RcloneRcEngine::StartedJob &job) {
        if (job.jobId < 0) {
          appendBackgroundError(
              message, job.error.isEmpty()
                           ? QStringLiteral(
                                 "The remote rclone didn't start this job.")
                           : job.error);
          setStatusMessage(
              QString("%1 didn't start on the remote rclone.").arg(message));
          if (!heartbeatUrl.isEmpty()) {
            sendHeartbeat(heartbeatUrl, false);
          }
          if (!webhookUrl.isEmpty()) {
            sendWebhook(webhookUrl, taskName, false);
          }
          return;
        }
        auto *widget = new RcJobWidget(mRcEngine, job.jobId, job.group,
                                       message, job.displayCommand, source,
                                       dest);
        widget->setHistoryArgs(args);
        widget->setStartedJob(job);
        addRcJobWidget(widget, heartbeatUrl, webhookUrl, taskName,
                       backupDirTemplate, backupRetainCount);
        if (!postCommand.isEmpty()) {
          QObject::connect(widget, &RcJobWidget::finished, this, [=]() {
            runPostCommand(postCommand, taskName);
          });
        }
      });
}

void MainWindow::addTransferViaProcess(
    const QString &message, const QString &source, const QString &dest,
    const QStringList &args, const QString &heartbeatUrl,
                                       const QString &postCommand,
                                       const QString &webhookUrl,
                                       const QString &taskName,
                                       const QString &backupDirTemplate,
                                       int backupRetainCount,
                                       bool verifyAfterTransfer,
                                       bool vssSnapshot,
                                       const std::function<void()> &insteadOfRefusing) {
  if (RemoteDaemon::IsEnabled()) {
    // The engine checks a dry run itself when it needs a separate rclone.
    startRemoteDaemonTransfer(message, source, dest, args, heartbeatUrl,
                              postCommand, webhookUrl, taskName,
                              backupDirTemplate, backupRetainCount,
                              verifyAfterTransfer, vssSnapshot);
    return;
  }
  // A separate rclone applies a section's global.dry_run over --dry-run,
  // so a dry run it would turn into a real run doesn't start. Anything
  // else goes straight through.
  DryRunCheck::Run(
      args, QProcessEnvironment(), this, [=](const QString &refusal) {
        if (refusal.isEmpty()) {
          launchTransferViaProcess(message, source, dest, args, heartbeatUrl,
                                   postCommand, webhookUrl, taskName,
                                   backupDirTemplate, backupRetainCount,
                                   verifyAfterTransfer, vssSnapshot);
          return;
        }
        if (insteadOfRefusing) {
          AppLog::Write(AppLog::Level::Info, "job",
                        QString("%1: runs on the daemon, since as its own "
                                "rclone it wouldn't stay dry. %2")
                            .arg(message, refusal));
          insteadOfRefusing();
          return;
        }
        AppLog::Write(AppLog::Level::Warning, "job",
                      QString("%1: %2").arg(message, refusal));
        appendBackgroundError(message, refusal);
        setStatusMessage(QString("%1 didn't start.").arg(message));
        if (!heartbeatUrl.isEmpty()) {
          sendHeartbeat(heartbeatUrl, false);
        }
        if (!webhookUrl.isEmpty()) {
          sendWebhook(webhookUrl, taskName, false);
        }
      });
}

void MainWindow::launchTransferViaProcess(
    const QString &message, const QString &source, const QString &dest,
    const QStringList &args, const QString &heartbeatUrl,
    const QString &postCommand, const QString &webhookUrl,
    const QString &taskName, const QString &backupDirTemplate,
    int backupRetainCount, bool verifyAfterTransfer, bool vssSnapshot) {
  auto settings = GetSettings();
  int maxConcurrent =
      settings->value("Settings/maxConcurrentTransfers", 0).toInt();
  if (maxConcurrent > 0 && mRunningTransfers >= maxConcurrent) {
    StagedTransfer queued;
    queued.message = message;
    queued.source = source;
    queued.dest = dest;
    queued.args = args;
    queued.heartbeatUrl = heartbeatUrl;
    queued.postCommand = postCommand;
    queued.webhookUrl = webhookUrl;
    queued.taskName = taskName;
    queued.backupDirTemplate = backupDirTemplate;
    queued.backupRetainCount = backupRetainCount;
    queued.verifyAfterTransfer = verifyAfterTransfer;
    queued.vssSnapshot = vssSnapshot;
    mTransferQueue.enqueue(queued);
    setStatusMessage(
        QString("Queued: %1 (%2 in queue)")
            .arg(message)
            .arg(mTransferQueue.size()));
    return;
  }
  ++mRunningTransfers;

  if (!vssSnapshot) {
    startTransferProcess(message, source, dest, args, heartbeatUrl,
                         postCommand, webhookUrl, taskName,
                         backupDirTemplate, backupRetainCount,
                         verifyAfterTransfer, nullptr);
    return;
  }

  setStatusMessage(QString("Making a snapshot of %1 for %2…")
                       .arg(VssSnapshot::VolumeRoot(source), message));
  AppLog::Write(AppLog::Level::Info, "job",
                QString("snapshot requested: %1 (%2)").arg(message, source));
  VssSession::Begin(
      source, this,
      [=](VssSession *session, const QString &error) {
        if (!session) {
          snapshotFailed(message, source, dest, error, heartbeatUrl,
                         webhookUrl, taskName);
          return;
        }
        AppLog::Write(AppLog::Level::Info, "job",
                      QString("snapshot ready: %1").arg(message));
        startTransferProcess(
            message, source, dest,
            VssSnapshot::WithSource(args, session->pathFor(source)),
            heartbeatUrl, postCommand, webhookUrl, taskName,
            backupDirTemplate, backupRetainCount, verifyAfterTransfer,
            session);
      });
}

void MainWindow::snapshotFailed(const QString &message, const QString &source,
                                const QString &dest, const QString &error,
                                const QString &heartbeatUrl,
                                const QString &webhookUrl,
                                const QString &taskName) {
  const QString text =
      QString("%1 didn't start because the snapshot failed. %2")
          .arg(message, error);
  AppLog::Write(AppLog::Level::Error, "job", text);
  setStatusMessage(text);
  mSystemTray.showMessage("Snapshot failed", text, QSystemTrayIcon::Warning,
                          10000);
  JobHistoryEntry entry;
  entry.startedAt = QDateTime::currentDateTimeUtc();
  entry.finishedAt = entry.startedAt;
  entry.name = message;
  entry.source = source;
  entry.dest = dest;
  entry.success = false;
  entry.exitCode = 1;
  entry.statusLabel = "Snapshot failed";
  entry.transferDetail << error;
  persistJobHistory(entry);
  if (!heartbeatUrl.isEmpty()) {
    sendHeartbeat(heartbeatUrl, false);
  }
  if (!webhookUrl.isEmpty()) {
    sendWebhook(webhookUrl, taskName, false);
  }
  if (mRunningTransfers > 0) {
    --mRunningTransfers;
  }
  mLastJobFailed = true;
  updateJobIndicators();
  auto *box = new QMessageBox(QMessageBox::Warning, "Snapshot failed", text,
                              QMessageBox::Ok, this);
  box->setAttribute(Qt::WA_DeleteOnClose);
  box->open();
  drainTransferQueue();
}

void MainWindow::startTransferProcess(
    const QString &message, const QString &source, const QString &dest,
    const QStringList &args, const QString &heartbeatUrl,
    const QString &postCommand, const QString &webhookUrl,
    const QString &taskName, const QString &backupDirTemplate,
    int backupRetainCount, bool verifyAfterTransfer, VssSession *snapshot) {
  auto *transfer = new QProcess(this);
  transfer->setProcessChannelMode(QProcess::MergedChannels);
  // The card writes the log file, so rclone keeps printing to the card.
  QStringList runArgs = args;
  const QString logFile = JobStats::TakeLogFile(runArgs);
  // Its share of the status bar Limit, moved while it runs. A dry run moves
  // no file data, so it takes no share.
  const QStringList shareArgs =
      RcSyncRequest::IsDryRun(runArgs)
          ? QStringList()
          : sharedBandwidth()->joinProcess(transfer, runArgs);
  // rclone writes the run's list of changed files for the card, which the
  // history then keeps. History's own args stay without it, so a Restart
  // writes a list of its own.
  const QString reportPath = RunReport::Wanted(runArgs)
                                 ? JobHistoryStore::NewReportPath()
                                 : QString();
  if (!reportPath.isEmpty()) {
    runArgs = RunReport::WithReport(runArgs, reportPath);
  }
  QStringList processArgs = GetRcloneConf() + shareArgs + runArgs;

  AppLog::Write(AppLog::Level::Info, "job",
                QString("started: %1 (%2 -> %3)").arg(message, source, dest));
  auto *widget = new JobWidget(transfer, message, args, source, dest);
  if (!logFile.isEmpty()) {
    widget->setLogFile(logFile);
  }
  widget->setReportPath(reportPath);
  // The card owns the snapshot, so closing it can't leave one behind.
  const QPointer<VssSession> session = snapshot;
  const bool readsSnapshot = snapshot != nullptr;
  if (snapshot) {
    snapshot->releaseWith(widget);
  }

  auto *line = new QFrame();
  line->setFrameShape(QFrame::HLine);
  line->setFrameShadow(QFrame::Sunken);

  QObject::connect(
      widget, &JobWidget::finished, this, [=](const QString &info) {
        if (mNotifyFinishedTransfers) {
          qApp->alert(this);
          QApplication::beep();
          mLastFinished = widget;
          mSystemTray.showMessage("Transfer finished", info);
        }
        if (!heartbeatUrl.isEmpty()) {
          sendHeartbeat(heartbeatUrl, widget->wasSuccessful());
        }
        if (!webhookUrl.isEmpty()) {
          // The card's label says why it failed, a delete cap stop
          // included.
          sendWebhook(webhookUrl, taskName, widget->wasSuccessful(),
                      widget->wasSuccessful()
                          ? QString()
                          : widget->historyEntry().statusLabel);
        }
        if (!postCommand.isEmpty()) {
          runPostCommand(postCommand, taskName);
        }

        JobHistoryEntry entry = widget->historyEntry();
        if (readsSnapshot) {
          // The shadow copy is gone once the run ends, so Restart and Dry
          // Run get the real source, as Retry does.
          entry.args = VssSnapshot::WithSource(entry.args, source);
        }
        if (!mQuitting) {
          persistJobHistory(entry);
        }
        // Deliberately stricter than wasSuccessful(). Pruning old backup
        // directories runs `rclone purge`, and verification compares the two
        // ends: both assume the copy finished. A run cut short by
        // --max-transfer or --max-duration is a success that did not finish.
        if (widget->completedFully()) {
          pruneBackupRetention(backupDirTemplate, backupRetainCount);
          if (verifyAfterTransfer) {
            bool isCrypt =
                dest.contains("crypt", Qt::CaseInsensitive) ||
                source.contains("crypt", Qt::CaseInsensitive);
            QString checkCmd = isCrypt ? "cryptcheck" : "check";
            QStringList checkArgs;
            checkArgs << checkCmd << "--use-json-log" << "--stats" << "1s"
                      << "--stats-file-name-length" << "0";
            if (session) {
              // Checks the copy against the snapshot it came from, since
              // the live files may have changed since. The check's card
              // takes the snapshot over.
              checkArgs << session->pathFor(source) << dest;
              ++mRunningTransfers;
              startTransferProcess(QString("Verify %1").arg(source), source,
                                   dest, checkArgs, QString(), QString(),
                                   QString(), QString(), QString(), 0,
                                   false, session);
            } else {
              checkArgs << source << dest;
              addTransfer(QString("Verify %1").arg(source), source, dest,
                          checkArgs);
            }
            setStatusMessage("Verification started.");
          }
        }
        if (session && session->parent() == widget) {
          session->release();
        }
        noteJobFinished(widget->wasSuccessful());
      });

  QObject::connect(widget, &JobWidget::retryRequested, this, [=]() {
    QStringList args = widget->retryArgs();
    if (readsSnapshot) {
      // The old snapshot is gone, so the retry takes a new one.
      addTransferViaProcess(
          widget->retryInfo(), widget->retrySource(), widget->retryDest(),
          VssSnapshot::WithSource(args, widget->retrySource()), QString(),
          QString(), QString(), QString(), QString(), 0, false, true);
      return;
    }
    addTransfer(widget->retryInfo(), widget->retrySource(),
                widget->retryDest(), args);
  });

  QObject::connect(widget, &JobWidget::resyncRequested, this, [=]() {
    QStringList args = widget->retryArgs();
    if (!args.contains("--resync"))
      args.append("--resync");
    addTransfer("Resync " + widget->retryInfo(), widget->retrySource(),
                widget->retryDest(), args);
  });

  QObject::connect(widget, &JobWidget::reviewConflictsRequested, this, [=]() {
    reviewBisyncConflicts(widget->retrySource(), widget->retryDest(),
                          widget->bisyncConflicts());
  });

  QObject::connect(widget, &JobWidget::closed, this, [=]() {
    if (widget == mLastFinished) {
      mLastFinished = nullptr;
    }
    ui.jobs->removeWidget(widget);
    ui.jobs->removeWidget(line);
    widget->deleteLater();
    delete line;
    if (ui.jobs->count() == 2) {
      ui.noJobsAvailable->show();
    }
    updateJobsBar();
  });

  if (ui.jobs->count() == 2) {
    ui.noJobsAvailable->hide();
  }

  watchCardOutput(widget);
  ui.jobs->insertWidget(0, widget);
  ui.jobs->insertWidget(1, line);
  noteJobStarted();

  UseRclonePassword(transfer);
  transfer->start(GetRclone(), processArgs, QIODevice::ReadOnly);
}

void MainWindow::reviewBisyncConflicts(
    const QString &path1, const QString &path2,
    const QList<BisyncConflicts::Conflict> &conflicts) {
  BisyncConflictDialog dialog(
      path1, path2, conflicts,
      [this](const QString &message, const QString &source,
             const QString &dest, const QStringList &args) {
        addTransfer(message, source, dest, args);
      },
      this);
  dialog.exec();
}

void MainWindow::showJobHistory() {
  QString error;
  QVector<JobHistoryEntry> entries = JobHistoryStore::Load(&error);
  if (!error.isEmpty()) {
    QMessageBox::warning(this, "Job History", error);
    return;
  }

  QDialog dialog(this);
  dialog.setWindowTitle("Job History");
  dialog.resize(980, 420);
  UiPolish::SetWindowDefaults(&dialog, QSize(760, 360));
  auto *layout = new QVBoxLayout(&dialog);
  layout->setContentsMargins(12, 12, 12, 12);
  layout->setSpacing(8);
  auto *table = new QTableWidget(&dialog);
  table->setColumnCount(9);
  table->setHorizontalHeaderLabels(QStringList()
                                   << "Finished"
                                   << "Status"
                                   << "Task"
                                   << "Source"
                                   << "Destination"
                                   << "Bytes"
                                   << "Files"
                                   << "Errors"
                                   << "Exit");
  UiPolish::SetTableView(table, "Job history");
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table->setSelectionMode(QAbstractItemView::SingleSelection);
  table->horizontalHeader()->setStretchLastSection(false);
  table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
  table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
  table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);

  table->setRowCount(static_cast<int>(entries.size()));
  for (int row = 0; row < entries.size(); ++row) {
    const JobHistoryEntry &entry = entries.at(entries.size() - row - 1);
    // "Failed" for every non-zero code hid the difference between a broken
    // transfer and one that stopped at a limit the user set. The label comes
    // from the job card so the two always agree; entries written before the
    // label existed still fall back to the exit-code table.
    const RcloneExitCode::Meaning meaning =
        RcloneExitCode::DescribeHistory(entry.exitCode, entry.statusLabel);
    const QString status = meaning.name;
    QString finished = entry.finishedAt.toLocalTime().toString("yyyy-MM-dd hh:mm:ss");
    const QStringList values = QStringList()
                               << finished
                               << status
                               << entry.name
                               << entry.source
                               << entry.dest
                               << GetNiceSize(static_cast<quint64>(qMax<qint64>(0, entry.bytes)))
                               << QString::number(entry.files)
                               << QString::number(entry.errors)
                               << QString::number(entry.exitCode);
    for (int col = 0; col < values.size(); ++col) {
      auto *item = new QTableWidgetItem(values.at(col));
      // The status column explains itself; the rest just repeat their value.
      item->setToolTip(col == 1 ? meaning.explanation : values.at(col));
      table->setItem(row, col, item);
    }
  }

  auto *empty = new QLabel(&dialog);
  UiPolish::SetEmptyState(
      empty, "No completed jobs yet",
      "Finished transfers will appear here with duration, size, and status.");
  empty->setVisible(entries.isEmpty());
  table->setVisible(!entries.isEmpty());
  layout->addWidget(empty);
  layout->addWidget(table);
  auto *actionRow = new QHBoxLayout();
  auto *viewDetail = new QPushButton("View Detail", &dialog);
  viewDetail->setToolTip("View per-file transfer detail for the selected job.");
  viewDetail->setEnabled(false);
  auto *exportDetail = new QPushButton("Export Detail", &dialog);
  exportDetail->setToolTip(
      "Export per-file transfer detail to a text file with secrets redacted.");
  exportDetail->setEnabled(false);
  auto *restartBtn = new QPushButton("Restart", &dialog);
  restartBtn->setToolTip(
      "Rerun this transfer with its original arguments.");
  restartBtn->setEnabled(false);
  auto *dryRunBtn = new QPushButton("Dry Run", &dialog);
  dryRunBtn->setToolTip(
      "Preview this transfer without making changes.");
  dryRunBtn->setEnabled(false);
  auto *removeBtn = new QPushButton("Remove", &dialog);
  removeBtn->setToolTip("Take the selected job out of the history.");
  removeBtn->setEnabled(false);
  auto *clearBtn = new QPushButton("Clear History", &dialog);
  clearBtn->setToolTip("Take every job out of the history.");
  clearBtn->setEnabled(!entries.isEmpty());
  actionRow->addWidget(viewDetail);
  actionRow->addWidget(exportDetail);
  actionRow->addWidget(restartBtn);
  actionRow->addWidget(dryRunBtn);
  actionRow->addStretch();
  actionRow->addWidget(removeBtn);
  actionRow->addWidget(clearBtn);
  layout->addLayout(actionRow);

  auto getSelectedEntry = [&]() -> const JobHistoryEntry * {
    auto sel = table->selectedItems();
    if (sel.isEmpty())
      return nullptr;
    int row = sel.first()->row();
    const qsizetype idx = entries.size() - row - 1;
    if (idx < 0 || idx >= entries.size())
      return nullptr;
    return &entries.at(idx);
  };

  QObject::connect(table, &QTableWidget::itemSelectionChanged, &dialog,
                   [&]() {
                     bool hasSel = !table->selectedItems().isEmpty();
                     viewDetail->setEnabled(hasSel);
                     exportDetail->setEnabled(hasSel);
                     const JobHistoryEntry *e = hasSel ? getSelectedEntry() : nullptr;
                     bool hasArgs = e && CanRerun(*e);
                     restartBtn->setEnabled(hasArgs);
                     dryRunBtn->setEnabled(hasArgs);
                     removeBtn->setEnabled(hasSel);
                   });

  auto dropRows = [&](int row, int count) {
    // Newest first in the table, oldest first in the list.
    entries.remove(entries.size() - row - count, count);
    table->model()->removeRows(row, count);
    table->clearSelection();
    table->setVisible(!entries.isEmpty());
    empty->setVisible(entries.isEmpty());
    clearBtn->setEnabled(!entries.isEmpty());
  };

  QObject::connect(removeBtn, &QPushButton::clicked, &dialog, [&]() {
    const JobHistoryEntry *entry = getSelectedEntry();
    if (!entry)
      return;
    const QString name = entry->name;
    QString problem;
    if (!JobHistoryStore::Remove(*entry, &problem)) {
      QMessageBox::warning(&dialog, "Job History", problem);
      return;
    }
    dropRows(table->selectedItems().first()->row(), 1);
    setStatusMessage(QString("Removed \"%1\" from the job history").arg(name));
  });

  QObject::connect(clearBtn, &QPushButton::clicked, &dialog, [&]() {
    QString problem;
    if (!JobHistoryStore::Clear(&problem)) {
      QMessageBox::warning(&dialog, "Job History", problem);
      return;
    }
    dropRows(0, table->rowCount());
    setStatusMessage("Cleared the job history");
  });

  QObject::connect(viewDetail, &QPushButton::clicked, &dialog, [&]() {
    const JobHistoryEntry *entry = getSelectedEntry();
    if (!entry)
      return;
    QDialog detailDlg(&dialog);
    detailDlg.setWindowTitle(
        QString("Transfer Detail: %1").arg(entry->name));
    detailDlg.resize(700, 450);
    UiPolish::SetWindowDefaults(&detailDlg, QSize(560, 380));
    auto *dlayout = new QVBoxLayout(&detailDlg);
    auto *text = new QPlainTextEdit(&detailDlg);
    text->setReadOnly(true);
    text->setPlainText(RedactedJobDetail(*entry));
    dlayout->addWidget(text);
    auto *close = new QPushButton("Close", &detailDlg);
    QObject::connect(close, &QPushButton::clicked, &detailDlg,
                     &QDialog::accept);
    dlayout->addWidget(close);
    detailDlg.exec();
  });

  QObject::connect(exportDetail, &QPushButton::clicked, &dialog, [&]() {
    const JobHistoryEntry *entry = getSelectedEntry();
    if (!entry)
      return;
    QString path = QFileDialog::getSaveFileName(
        &dialog, "Export Job Detail", QString(), "Text Files (*.txt)");
    if (path.isEmpty())
      return;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
      QMessageBox::warning(&dialog, "Export",
                           "Could not write to " + path);
      return;
    }
    file.write(RedactedJobDetail(*entry).toUtf8());
    file.close();
    setStatusMessage("Job detail exported to " + path);
  });

  auto restartFromHistory = [&](bool dryRun) {
    const JobHistoryEntry *entry = getSelectedEntry();
    if (!entry || !CanRerun(*entry))
      return;
    QStringList args = entry->args;
    bool isSyncOrMove = false;
    for (const QString &a : args) {
      if (a == "sync" || a == "move") {
        isSyncOrMove = true;
        break;
      }
    }
    if (isSyncOrMove && !dryRun) {
      int btn = QMessageBox::warning(
          &dialog, "Restart Transfer",
          QString("This is a sync or move operation that may delete files.\n"
                  "Are you sure you want to restart \"%1\"?")
              .arg(entry->name),
          QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
      if (btn != QMessageBox::Yes)
        return;
    }
    if (dryRun) {
      args = JobOptions::DryRunArguments(args);
    }
    dialog.accept();
    addTransfer(QString("%1%2")
                    .arg(dryRun ? "Dry-run " : "", entry->name),
                entry->source, entry->dest, args);
  };

  QObject::connect(restartBtn, &QPushButton::clicked, &dialog,
                   [&]() { restartFromHistory(false); });
  QObject::connect(dryRunBtn, &QPushButton::clicked, &dialog,
                   [&]() { restartFromHistory(true); });

  auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
  UiPolish::SetDialogButtonBox(buttons);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  layout->addWidget(buttons);
  dialog.exec();
}

void MainWindow::noteJobStarted() {
  if (mJobCount == 0) {
    mLastJobFailed = false;
  }
  ++mJobCount;
  ++mActiveTransfers;
  updateSleepInhibitor();
  updateJobIndicators();
}

void MainWindow::updateSleepInhibitor() {
  if (!mSleepInhibitor) {
    mSleepInhibitor = new SleepInhibitor(this);
  }
  mSleepInhibitor->setHeld(
      mActiveTransfers > 0 &&
      GetSettings()->value("Settings/keepAwake", true).toBool());
}

bool MainWindow::isKeepingAwake() const {
  return mSleepInhibitor && mSleepInhibitor->isHeld();
}

void MainWindow::noteJobFinished(bool success) {
  if (mJobCount > 0) {
    --mJobCount;
  }
  if (mActiveTransfers > 0) {
    --mActiveTransfers;
  }
  updateSleepInhibitor();
  if (mRunningTransfers > 0) {
    --mRunningTransfers;
  }
  if (!success) {
    mLastJobFailed = true;
  }
  updateJobIndicators();
  drainTransferQueue();
  // Deferred so the card that just finished reads as finished.
  QTimer::singleShot(0, this, &MainWindow::checkQueueFinished);
}

void MainWindow::setQueueFinishedAction(QueueFinishedAction action,
                                        const QString &command) {
  mQueueFinishedAction = action;
  if (action == QueueFinishedAction::RunCommand) {
    mQueueFinishedCommand = command;
  }
  const QString text =
      "When everything finishes: " + QueueFinishedActionLabel(action);
  mQueueFinishedButton->setToolTip(
      action == QueueFinishedAction::RunCommand
          ? QString("Runs once every transfer has finished: %1").arg(command)
          : QString("What to do once every transfer has finished and none "
                    "are waiting. It happens once, then goes back to "
                    "Nothing. Mounts don't count."));
  mQueueFinishedButton->setText(text);
  mQueueFinishedButton->setAccessibleName(text);
}

void MainWindow::checkQueueFinished() {
  if (mQueueFinishedAction == QueueFinishedAction::Nothing || mQuitting ||
      !mTransferQueue.isEmpty()) {
    return;
  }
  for (QWidget *card : transferCards(ui.jobs)) {
    auto *job = qobject_cast<JobWidget *>(card);
    auto *rc = qobject_cast<RcJobWidget *>(card);
    if ((job && job->isRunning()) || (rc && rc->isRunning())) {
      return;
    }
  }
  const QueueFinishedAction action = mQueueFinishedAction;
  const QString command = mQueueFinishedCommand;
  setQueueFinishedAction(QueueFinishedAction::Nothing);
  if (!QueueFinishedActionNeedsCountdown(action)) {
    runQueueFinishedAction(action, command);
    return;
  }

  // Sleep and Shut down give a minute to change one's mind.
  auto *countdown = new QDialog(this);
  countdown->setObjectName("queueFinishedCountdown");
  countdown->setAttribute(Qt::WA_DeleteOnClose);
  countdown->setWindowTitle("All Transfers Finished");
  auto *layout = new QVBoxLayout(countdown);
  auto *label = new QLabel(countdown);
  layout->addWidget(label);
  auto *buttons = new QDialogButtonBox(countdown);
  QPushButton *now = buttons->addButton(
      action == QueueFinishedAction::Sleep ? "Sleep Now" : "Shut Down Now",
      QDialogButtonBox::AcceptRole);
  QPushButton *cancel = buttons->addButton(QDialogButtonBox::Cancel);
  cancel->setDefault(true);
  layout->addWidget(buttons);
  auto remaining = std::make_shared<int>(60);
  const auto showRemaining = [label, action, remaining]() {
    label->setText(QString("Every transfer has finished. %1 in %2 seconds.")
                       .arg(action == QueueFinishedAction::Sleep
                                ? "Going to sleep"
                                : "Shutting down")
                       .arg(*remaining));
  };
  showRemaining();
  auto *timer = new QTimer(countdown);
  QObject::connect(timer, &QTimer::timeout, countdown,
                   [this, countdown, timer, action, remaining, showRemaining]() {
                     if (--*remaining > 0) {
                       showRemaining();
                       return;
                     }
                     timer->stop();
                     countdown->close();
                     runQueueFinishedAction(action, QString());
                   });
  QObject::connect(now, &QPushButton::clicked, countdown,
                   [this, countdown, timer, action]() {
                     timer->stop();
                     countdown->close();
                     runQueueFinishedAction(action, QString());
                   });
  QObject::connect(cancel, &QPushButton::clicked, countdown,
                   [this, countdown]() {
                     countdown->close();
                     setStatusMessage("Cancelled. The computer stays on.");
                   });
  timer->start(1000);
  countdown->show();
}

void MainWindow::runQueueFinishedAction(QueueFinishedAction action,
                                        const QString &command) {
  switch (action) {
  case QueueFinishedAction::Nothing:
    return;
  case QueueFinishedAction::Quit:
    setStatusMessage("Every transfer has finished. Quitting.");
    ui.quit->trigger();
    return;
  case QueueFinishedAction::Sleep:
    if (!SleepThisComputer()) {
      setStatusMessage("Every transfer has finished, but the computer "
                       "couldn't be put to sleep.");
    }
    return;
  case QueueFinishedAction::ShutDown:
    if (!StartDetachedHidden(
            QueueFinishedSystemCommand(QueueFinishedAction::ShutDown))) {
      setStatusMessage("Every transfer has finished, but the computer "
                       "couldn't be shut down.");
    }
    return;
  case QueueFinishedAction::RunCommand:
    setStatusMessage(StartShellCommandDetached(command)
                         ? QString("Every transfer has finished. Ran: %1")
                               .arg(command)
                         : QString("Every transfer has finished, but this "
                                   "command couldn't start: %1")
                               .arg(command));
    return;
  }
}

void MainWindow::checkStaleness() {
  if (!ScheduleManager::isSupported())
    return;
  if (mScheduleCheckInFlight)
    return;
  mScheduleCheckInFlight = true;
  ScheduleManager::listSchedulesAsync(
      this, [this](const QList<ScheduleEntry> &schedules,
                   const QString &) {
        mScheduleCheckInFlight = false;
        if (schedules.isEmpty())
          return;

        auto history = JobHistoryStore::Load();

        QStringList overdue;
        QDateTime now = QDateTime::currentDateTimeUtc();
        for (const auto &sched : schedules) {
          QDateTime lastRun;
          for (qsizetype i = history.size() - 1; i >= 0; --i) {
            if (history[i].name.contains(sched.taskName) &&
                history[i].success) {
              lastRun = history[i].finishedAt;
              break;
            }
          }
          if (!lastRun.isValid())
            continue;

          int expectedIntervalSec = 86400;
          if (sched.interval.contains("HOUR") || sched.interval == "hourly")
            expectedIntervalSec = 3600;
          else if (sched.interval.contains("WEEK") ||
                   sched.interval == "weekly")
            expectedIntervalSec = 604800;
          else if (sched.interval.contains("MINUTE"))
            expectedIntervalSec = 900;

          int margin = expectedIntervalSec / 2;
          if (lastRun.secsTo(now) > expectedIntervalSec + margin) {
            overdue << sched.taskName;
          }
        }

        if (!overdue.isEmpty()) {
          mSystemTray.showMessage(
              "Overdue scheduled tasks",
              QString("%1 scheduled task(s) haven't run on time:\n%2")
                  .arg(overdue.size())
                  .arg(overdue.join(", ")),
              QSystemTrayIcon::Warning, 10000);
        }
      });
}

void MainWindow::drainTransferQueue() {
  auto settings = GetSettings();
  int maxConcurrent =
      settings->value("Settings/maxConcurrentTransfers", 0).toInt();
  while (!mTransferQueue.isEmpty() &&
         (maxConcurrent <= 0 || mRunningTransfers < maxConcurrent)) {
    auto queued = mTransferQueue.dequeue();
    addTransferViaProcess(queued.message, queued.source, queued.dest,
                          queued.args, queued.heartbeatUrl,
                          queued.postCommand, queued.webhookUrl,
                          queued.taskName, queued.backupDirTemplate,
                          queued.backupRetainCount,
                          queued.verifyAfterTransfer, queued.vssSnapshot);
  }
}

void MainWindow::updateJobIndicators() {
  if (mJobCount == 0) {
    ui.tabs->setTabText(1, "Jobs");
  } else {
    ui.tabs->setTabText(1, QString("Jobs (%1)").arg(mJobCount));
  }

  if (mJobCount > 0) {
    mSystemTray.setIcon(QApplication::style()->standardIcon(QStyle::SP_BrowserReload));
    mSystemTray.setToolTip(QString("Rclone Browser NG - %1 transfer(s) running").arg(mJobCount));
  } else if (mLastJobFailed) {
    mSystemTray.setIcon(QApplication::style()->standardIcon(QStyle::SP_MessageBoxWarning));
    mSystemTray.setToolTip("Rclone Browser NG - last transfer needs attention");
  } else {
    mSystemTray.setIcon(appIcon());
    mSystemTray.setToolTip("Rclone Browser NG");
  }
  updateJobsBar();
}

bool MainWindow::exportTasksTo(const QString &path) {
  QList<JobOptions *> chosen;
  for (QListWidgetItem *selected : ui.tasksListWidget->selectedItems()) {
    auto *item = static_cast<JobOptionsListWidgetItem *>(selected);
    if (item && item->GetData()) {
      chosen << item->GetData();
    }
  }
  if (chosen.isEmpty()) {
    chosen = ListOfJobOptions::getInstance()->getTasks();
  }
  if (chosen.isEmpty()) {
    setStatusMessage("There are no saved tasks to export.");
    return false;
  }
  QSaveFile file(path);
  QString error;
  if (!file.open(QIODevice::WriteOnly) ||
      !WriteTaskExport(&file, chosen, &error) || !file.commit()) {
    const QString reason = error.isEmpty() ? file.errorString() : error;
    setStatusMessage(QString("Couldn't export the tasks: %1").arg(reason));
    QMessageBox::warning(this, "Export Tasks",
                         QString("Couldn't write %1.\n\n%2")
                             .arg(QDir::toNativeSeparators(path), reason));
    return false;
  }
  setStatusMessage(QString("Exported %1 task(s) to %2")
                       .arg(chosen.size())
                       .arg(QDir::toNativeSeparators(path)));
  return true;
}

int MainWindow::importTasksFrom(const QString &path,
                                const QHash<QString, QString> *renames) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    setStatusMessage(QString("Couldn't open %1: %2")
                         .arg(QDir::toNativeSeparators(path),
                              file.errorString()));
    QMessageBox::warning(this, "Import Tasks",
                         QString("Couldn't open %1.\n\n%2")
                             .arg(QDir::toNativeSeparators(path),
                                  file.errorString()));
    return 0;
  }
  JobOptionsStoreLoadResult imported = ReadTaskExport(&file);
  if (!imported.error.isEmpty() || imported.tasks.isEmpty()) {
    const QString reason = imported.error.isEmpty()
                               ? QString("The file holds no tasks.")
                               : imported.error;
    ClearJobOptionsList(&imported.tasks);
    setStatusMessage("Nothing imported: " + reason);
    QMessageBox::warning(this, "Import Tasks",
                         QString("Nothing was imported from %1.\n\n%2")
                             .arg(QDir::toNativeSeparators(path), reason));
    return 0;
  }

  QStringList known;
  for (int i = 0; i < ui.remotes->count(); ++i) {
    known << ui.remotes->item(i)->text();
  }
  const QStringList unknown = UnknownTaskRemotes(imported.tasks, known);
  QHash<QString, QString> chosen;
  if (renames) {
    chosen = *renames;
  } else if (!unknown.isEmpty() && !known.isEmpty()) {
    QDialog dialog(this);
    dialog.setWindowTitle("Import Tasks");
    auto *layout = new QVBoxLayout(&dialog);
    auto *note = new QLabel(
        "These tasks use remotes that aren't configured here. Pick the "
        "remote each one should use, or keep the name and add that remote "
        "later.",
        &dialog);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto *form = new QFormLayout();
    QHash<QString, QComboBox *> pickers;
    for (const QString &name : unknown) {
      auto *picker = new QComboBox(&dialog);
      picker->addItem(QString("Keep \"%1\"").arg(name), name);
      for (const QString &remote : known) {
        picker->addItem(remote, remote);
      }
      form->addRow(name + ":", picker);
      pickers.insert(name, picker);
    }
    layout->addLayout(form);
    auto *buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText("Import");
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog,
                     &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog,
                     &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) {
      ClearJobOptionsList(&imported.tasks);
      setStatusMessage("Import cancelled.");
      return 0;
    }
    for (auto it = pickers.cbegin(); it != pickers.cend(); ++it) {
      const QString target = it.value()->currentData().toString();
      if (target != it.key()) {
        chosen.insert(it.key(), target);
      }
    }
  }
  RenameTaskRemotes(imported.tasks, chosen);

  auto *store = ListOfJobOptions::getInstance();
  int added = 0;
  for (JobOptions *task : imported.tasks) {
    // Fresh tasks with new ids, so the store takes each one.
    store->Persist(task);
    ++added;
  }
  imported.tasks.clear();
  setStatusMessage(QString("Imported %1 task(s) from %2")
                       .arg(added)
                       .arg(QDir::toNativeSeparators(path)));
  return added;
}

void MainWindow::saveTaskOrderFromList() {
  QList<JobOptions *> order;
  for (int i = 0; i < ui.tasksListWidget->count(); ++i) {
    auto *item =
        static_cast<JobOptionsListWidgetItem *>(ui.tasksListWidget->item(i));
    if (item && item->GetData()) {
      order << item->GetData();
    }
  }
  ListOfJobOptions::getInstance()->Reorder(order);
}

void MainWindow::updateJobsBar() {
  if (!mRetryFailedButton) {
    return;
  }
  const QList<QWidget *> cards = transferCards(ui.jobs);
  mRetryFailedButton->setEnabled(
      std::any_of(cards.cbegin(), cards.cend(), cardFailed));
  mClearFinishedButton->setEnabled(
      std::any_of(cards.cbegin(), cards.cend(), cardSucceeded));
}

void MainWindow::retryFailedJobs() {
  int retried = 0;
  for (QWidget *card : transferCards(ui.jobs)) {
    if (!cardFailed(card)) {
      continue;
    }
    if (auto *job = qobject_cast<JobWidget *>(card)) {
      job->requestRetry();
      job->dismiss();
    } else if (auto *rc = qobject_cast<RcJobWidget *>(card)) {
      const JobHistoryEntry entry = rc->historyEntry();
      addTransfer(entry.name, entry.source, entry.dest, entry.args);
      rc->dismiss();
    }
    ++retried;
  }
  setStatusMessage(QString("Started %1 failed transfer(s) again.").arg(retried));
  updateJobsBar();
}

void MainWindow::clearFinishedJobs() {
  int cleared = 0;
  for (QWidget *card : transferCards(ui.jobs)) {
    if (!cardSucceeded(card)) {
      continue;
    }
    if (auto *job = qobject_cast<JobWidget *>(card)) {
      job->dismiss();
    } else if (auto *rc = qobject_cast<RcJobWidget *>(card)) {
      rc->dismiss();
    }
    ++cleared;
  }
  setStatusMessage(QString("Cleared %1 finished transfer(s).").arg(cleared));
  updateJobsBar();
}

void MainWindow::runPostCommand(const QString &command,
                                const QString &taskLabel) {
  if (command.trimmed().isEmpty()) {
    return;
  }

  // This used to be QProcess::startDetached, which captures no output and no
  // exit code: a post-transfer hook that failed to launch, or exited
  // non-zero, was indistinguishable from one that worked.
  auto *process = new QProcess(this);
  process->setProcessChannelMode(QProcess::MergedChannels);
  const QString label =
      taskLabel.isEmpty() ? QStringLiteral("post-transfer command") : taskLabel;
  const QDateTime startedAt = QDateTime::currentDateTimeUtc();

  QObject::connect(
      process, &QProcess::errorOccurred, this,
      [this, process, label, command](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) {
          return;
        }
        process->deleteLater();
        const QString message =
            QString("Post-transfer command could not be started: %1")
                .arg(process->errorString());
        appendBackgroundError(label, message);
        recordHookFailure(label, command, message, -1,
                          QDateTime::currentDateTimeUtc());
      });

  QObject::connect(
      process,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      this,
      [this, process, label, command, startedAt](int exitCode,
                                                 QProcess::ExitStatus status) {
        const QString output =
            QString::fromUtf8(process->readAll()).trimmed();
        process->deleteLater();
        if (status == QProcess::NormalExit && exitCode == 0) {
          return;
        }
        // The last line is the one that usually says why.
        const QStringList lines =
            output.split('\n', Qt::SkipEmptyParts);
        const QString reason =
            lines.isEmpty() ? QString("no output") : lines.last().trimmed();
        const QString message =
            status == QProcess::CrashExit
                ? QString("Post-transfer command crashed: %1").arg(reason)
                : QString("Post-transfer command exited %1: %2")
                      .arg(exitCode)
                      .arg(reason);
        appendBackgroundError(label, message);
        recordHookFailure(label, command, message, exitCode, startedAt);
      });

#ifdef Q_OS_WIN
  process->start("cmd.exe", QStringList() << "/c" << command);
#else
  process->start("/bin/sh", QStringList() << "-c" << command);
#endif
}

void MainWindow::recordHookFailure(const QString &taskLabel,
                                   const QString &command,
                                   const QString &message, int exitCode,
                                   const QDateTime &startedAt) {
  // A separate history record rather than mutating the transfer's own: the
  // transfer entry is written when the transfer ends, and the hook outlives
  // it.
  JobHistoryEntry entry;
  entry.startedAt = startedAt;
  entry.finishedAt = QDateTime::currentDateTimeUtc();
  entry.name = QString("%1 (post-transfer command)").arg(taskLabel);
  entry.source = command;
  entry.success = false;
  entry.errors = 1;
  entry.exitCode = exitCode;
  entry.transferDetail = QStringList{message};
  persistJobHistory(entry);
}

void MainWindow::persistJobHistory(const JobHistoryEntry &entry) {
  AppLog::Write(entry.success ? AppLog::Level::Info : AppLog::Level::Error,
                "job",
                QString("finished: %1 (%2 -> %3) exit %4, %5 file(s), "
                        "%6 error(s)")
                    .arg(entry.name, entry.source, entry.dest)
                    .arg(entry.exitCode)
                    .arg(entry.files)
                    .arg(entry.errors));
  QString error;
  if (!JobHistoryStore::Append(entry, &error)) {
    setStatusMessage("Job history could not be saved: " + error);
  }
  if (entry.success && entry.bytes > 0) {
    auto settings = GetSettings();
    qint64 totalBytes =
        settings->value("Stats/totalBytes", 0).toLongLong() + entry.bytes;
    int totalFiles =
        settings->value("Stats/totalFiles", 0).toInt() + entry.files;
    int totalJobs = settings->value("Stats/totalJobs", 0).toInt() + 1;
    settings->setValue("Stats/totalBytes", totalBytes);
    settings->setValue("Stats/totalFiles", totalFiles);
    settings->setValue("Stats/totalJobs", totalJobs);
    if (!settings->contains("Stats/countingSince")) {
      settings->setValue("Stats/countingSince",
                         QDateTime::currentDateTimeUtc());
    }
    const TransferDirection direction = DirectionOf(entry.source, entry.dest);
    const bool up = direction == TransferDirection::Upload ||
                    direction == TransferDirection::RemoteToRemote;
    const bool down = direction == TransferDirection::Download ||
                      direction == TransferDirection::RemoteToRemote;
    if (up) {
      mSessionUploaded += entry.bytes;
      settings->setValue("Stats/uploadedBytes",
                         settings->value("Stats/uploadedBytes", 0).toLongLong() +
                             entry.bytes);
    }
    if (down) {
      mSessionDownloaded += entry.bytes;
      settings->setValue(
          "Stats/downloadedBytes",
          settings->value("Stats/downloadedBytes", 0).toLongLong() +
              entry.bytes);
    }
    updateGlobalStats();
  }
}

void MainWindow::resetTransferTotals() {
  auto settings = GetSettings();
  for (const char *key :
       {"Stats/totalBytes", "Stats/totalFiles", "Stats/totalJobs",
        "Stats/uploadedBytes", "Stats/downloadedBytes"}) {
    settings->remove(QString::fromLatin1(key));
  }
  settings->setValue("Stats/countingSince", QDateTime::currentDateTimeUtc());
  mSessionUploaded = 0;
  mSessionDownloaded = 0;
  updateGlobalStats();
  setStatusMessage("Transfer totals reset.");
}

void MainWindow::updateGlobalStats() {
  auto settings = GetSettings();
  const qint64 totalBytes = settings->value("Stats/totalBytes", 0).toLongLong();
  const int totalFiles = settings->value("Stats/totalFiles", 0).toInt();
  const int totalJobs = settings->value("Stats/totalJobs", 0).toInt();
  if (totalJobs == 0 && mSessionUploaded == 0 && mSessionDownloaded == 0) {
    mStatsLabel->clear();
    mStatsLabel->setToolTip(QString());
    return;
  }
  auto size = [](qint64 bytes) {
    return GetNiceSize(static_cast<quint64>(bytes));
  };
  mStatsLabel->setText(QString("This session: %1 up, %2 down")
                           .arg(size(mSessionUploaded),
                                size(mSessionDownloaded)));
  const QDateTime since =
      settings->value("Stats/countingSince").toDateTime().toLocalTime();
  QString tip =
      QString("All time: %1 up, %2 down")
          .arg(size(settings->value("Stats/uploadedBytes", 0).toLongLong()),
               size(settings->value("Stats/downloadedBytes", 0).toLongLong()));
  if (since.isValid()) {
    tip += QString(", counted since %1")
               .arg(QLocale::system().toString(since.date(),
                                               QLocale::ShortFormat));
  }
  tip += QString("\n%1 moved in %2 files over %3 jobs, copies between local "
                 "folders included")
             .arg(size(totalBytes))
             .arg(totalFiles)
             .arg(totalJobs);
  tip += "\nRight-click to reset the totals.";
  mStatsLabel->setToolTip(tip);
}

void MainWindow::pruneBackupRetention(const QString &backupDirTemplate,
                                      int backupRetainCount) {
  QString parentPath;
  QStringList deleteTargets;
  if (!BuildBackupRetentionPlan(backupDirTemplate, backupRetainCount, {},
                                &parentPath, &deleteTargets)) {
    return;
  }
  if (RemoteDaemon::IsEnabled()) {
    setStatusMessage("Backup retention skipped. It needs rclone on this "
                     "computer.");
    return;
  }

  auto *listProc = new QProcess(this);
  listProc->setProcessChannelMode(QProcess::SeparateChannels);
  UseRclonePassword(listProc);
  auto listCompleted = QSharedPointer<bool>::create(false);

  QObject::connect(
      listProc,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      this, [this, listProc, backupDirTemplate, backupRetainCount,
             listCompleted](int code, QProcess::ExitStatus) {
        if (*listCompleted) {
          return;
        }
        *listCompleted = true;
        const QString stderrText =
            QString::fromUtf8(listProc->readAllStandardError()).trimmed();
        const QString stdoutText =
            QString::fromUtf8(listProc->readAllStandardOutput());
        listProc->deleteLater();

        if (code != 0) {
          setStatusMessage(
              QString("Backup retention skipped: %1")
                  .arg(stderrText.isEmpty()
                           ? QString("rclone lsf exited with status %1")
                                 .arg(code)
                           : stderrText.left(300)));
          return;
        }

        QString parentPath;
        QStringList targets;
        BuildBackupRetentionPlan(
            backupDirTemplate, backupRetainCount,
            stdoutText.split('\n', Qt::SkipEmptyParts), &parentPath, &targets);
        if (targets.isEmpty()) {
          return;
        }

        setStatusMessage(QString("Pruning %1 old backup snapshot(s)...")
                             .arg(targets.size()));
        for (const QString &target : targets) {
          auto *purgeProc = new QProcess(this);
          purgeProc->setProcessChannelMode(QProcess::SeparateChannels);
          UseRclonePassword(purgeProc);
          auto purgeCompleted = QSharedPointer<bool>::create(false);
          QObject::connect(
              purgeProc,
              static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                  &QProcess::finished),
              this, [this, purgeProc, target, purgeCompleted](
                        int purgeCode, QProcess::ExitStatus) {
                if (*purgeCompleted) {
                  return;
                }
                *purgeCompleted = true;
                const QString purgeError =
                    QString::fromUtf8(purgeProc->readAllStandardError())
                        .trimmed();
                purgeProc->deleteLater();
                if (purgeCode != 0) {
                  appendBackgroundError(
                      "Backup retention",
                      QString("Could not prune %1: %2")
                          .arg(target,
                               purgeError.isEmpty()
                                   ? QString("rclone purge exited with status %1")
                                         .arg(purgeCode)
                                   : purgeError.left(300)));
                }
              });
          QObject::connect(
              purgeProc, &QProcess::errorOccurred, this,
              [this, purgeProc, target, purgeCompleted](
                  QProcess::ProcessError error) {
                if (error != QProcess::FailedToStart || *purgeCompleted) {
                  return;
                }
                *purgeCompleted = true;
                appendBackgroundError(
                    "Backup retention",
                    QString("Could not start rclone purge for %1: %2")
                        .arg(target, purgeProc->errorString()));
                purgeProc->deleteLater();
              });
          purgeProc->start(GetRclone(),
                           QStringList() << "purge" << GetRcloneConf()
                                         << target,
                           QIODevice::ReadOnly);
        }
      });
  QObject::connect(listProc, &QProcess::errorOccurred, this,
                   [this, listProc, listCompleted](
                       QProcess::ProcessError error) {
                     if (error != QProcess::FailedToStart || *listCompleted) {
                       return;
                     }
                     *listCompleted = true;
                     setStatusMessage(
                         "Backup retention skipped: could not start rclone.");
                     listProc->deleteLater();
                   });

  listProc->start(GetRclone(),
                  QStringList() << "lsf" << GetRcloneConf() << "--dirs-only"
                                << parentPath,
                  QIODevice::ReadOnly);
}

void MainWindow::sendHeartbeat(const QString &url, bool success) {
  if (url.isEmpty()) {
    return;
  }

  QString error;
  QUrl endpoint;
  if (!ParseHttpUrl(url, &endpoint, &error)) {
    setStatusMessage(QString("Heartbeat skipped: %1").arg(error));
    return;
  }

  if (!mNetworkManager) {
    mNetworkManager = new QNetworkAccessManager(this);
  }

  QNetworkReply *reply = mNetworkManager->get(
      Http1Request(TaskNotify::HeartbeatEndpoint(endpoint, success)));
  QTimer::singleShot(15000, reply, [reply]() {
    if (reply->isRunning()) {
      reply->abort();
    }
  });
  QObject::connect(reply, &QNetworkReply::finished, reply,
                   &QNetworkReply::deleteLater);
}

void MainWindow::sendWebhook(const QString &url, const QString &taskName,
                             bool success, const QString &error) {
  if (url.isEmpty()) {
    return;
  }

  QString urlError;
  QUrl endpoint;
  if (!ParseHttpUrl(url, &endpoint, &urlError)) {
    setStatusMessage(QString("Webhook skipped: %1").arg(urlError));
    return;
  }

  if (!mNetworkManager) {
    mNetworkManager = new QNetworkAccessManager(this);
  }

  QNetworkRequest req = Http1Request(endpoint);
  req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
  QNetworkReply *reply = mNetworkManager->post(
      req, TaskNotify::WebhookBody(taskName, success, error));
  QTimer::singleShot(15000, reply, [reply]() {
    if (reply->isRunning()) {
      reply->abort();
    }
  });
  QObject::connect(reply, &QNetworkReply::finished, reply,
                   &QNetworkReply::deleteLater);
}

void MainWindow::checkRcloneUpdate(const QString &currentVersion) {
  auto settings = GetSettings();
  bool enabled =
      settings->value("Settings/checkRcloneUpdates", true).toBool();
  if (!enabled)
    return;

  QString last =
      settings->value("Settings/lastRcloneUpdateCheck").toString();
  QString today = QDate::currentDate().toString();
  if (last == today)
    return;

  if (!mNetworkManager)
    mNetworkManager = new QNetworkAccessManager(this);

  QNetworkReply *reply = mNetworkManager->get(Http1Request(
      QUrl("https://api.github.com/repos/rclone/rclone/releases/latest")));

  QTimer::singleShot(10000, reply, [reply]() {
    if (reply->isRunning())
      reply->abort();
  });

  connect(reply, &QNetworkReply::finished, this,
          [this, reply, currentVersion]() {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError)
              return;

            auto settings = GetSettings();
            settings->setValue("Settings/lastRcloneUpdateCheck",
                               QDate::currentDate().toString());

            QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
            if (!doc.isObject() || !doc.object().contains("tag_name"))
              return;

            QString latest = doc.object().value("tag_name").toString();
            latest.replace("v", "");
            latest.replace("-DEV", "");
            latest = latest.trimmed();

            if (compareVersion(latest.toStdString(),
                               currentVersion.toStdString()) == 1) {
              // below 1.75.2 the updater itself is the vulnerable path
              // (GHSA-w33h-3qgq-8mv8), so only the download page is offered
              const bool selfUpdateSafe =
                  RcloneSecurityFloor::SelfUpdateIsSafe(currentVersion);
              // selfupdate replaces rclone where it is, so it fails in a
              // folder this account can't write, like an rclone the app
              // saved under Program Files. The app's own download checks the
              // file and asks Windows for permission instead.
              const QString rcloneDir = QFileInfo(GetRclone()).absolutePath();
              const bool replaceByDownload =
                  !RcloneInstaller::CanWriteTo(rcloneDir);
              QString text = QString("A newer version of rclone is available.\n\n"
                                     "Installed: v%1\nAvailable: v%2")
                                 .arg(currentVersion, latest);
              if (!selfUpdateSafe && !replaceByDownload) {
                text += "\n\n" + RcloneSecurityFloor::SelfUpdateUnsafeReason();
              }
              QMessageBox box(QMessageBox::Information,
                              "rclone update available", text,
                              QMessageBox::NoButton, this);
              QPushButton *selfUpdate = nullptr;
              QPushButton *downloadPage = nullptr;
              QPushButton *replace = nullptr;
              if (replaceByDownload) {
                replace = box.addButton("Update rclone", QMessageBox::AcceptRole);
                replace->setToolTip("Download the current rclone from "
                                    "rclone.org, check it and replace this "
                                    "one.");
              } else if (selfUpdateSafe) {
                selfUpdate =
                    box.addButton("Run selfupdate", QMessageBox::AcceptRole);
                selfUpdate->setToolTip(
                    "Run rclone selfupdate to upgrade in place.");
              } else {
                downloadPage = box.addButton("Open download page",
                                             QMessageBox::AcceptRole);
                downloadPage->setToolTip(
                    "Open rclone.org/downloads in your browser.");
              }
              box.addButton("Later", QMessageBox::RejectRole);
              box.exec();
              if (downloadPage != nullptr &&
                  box.clickedButton() == downloadPage) {
                QDesktopServices::openUrl(
                    QUrl("https://rclone.org/downloads/"));
              }
              if (replace != nullptr && box.clickedButton() == replace) {
                RcloneInstaller::RunDownload(
                    this, RcloneInstaller::Download::Source(), rcloneDir,
                    [this](RcloneInstaller::SetupChoice choice,
                           const QString &path) {
                      if (choice != RcloneInstaller::SetupChoice::Installed) {
                        return;
                      }
                      setStatusMessage(QString("rclone updated, saved to %1")
                                           .arg(QDir::toNativeSeparators(path)));
                      useRclone(path);
                    });
              }
              if (selfUpdate != nullptr && box.clickedButton() == selfUpdate) {
                setStatusMessage("Updating rclone…");
                auto *proc = new QProcess(this);
                proc->setProcessChannelMode(QProcess::MergedChannels);
                connect(
                    proc,
                    static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                        &QProcess::finished),
                    this, [this, proc, latest](int code, QProcess::ExitStatus) {
                      proc->deleteLater();
                      if (code == 0) {
                        setStatusMessage("rclone updated to v" + latest);
                        QMessageBox::information(
                            this, "rclone updated",
                            "rclone has been updated to v" + latest +
                                ".\nRestart the app to use the new version.");
                      } else {
                        setStatusMessage("rclone selfupdate failed");
                        QMessageBox::warning(
                            this, "selfupdate failed",
                            "rclone selfupdate failed:\n" +
                                QString::fromUtf8(proc->readAll()).left(500));
                      }
                    });
                proc->start(GetRclone(), QStringList() << "selfupdate");
              }
            }
          });
}

void MainWindow::checkBrowserUpdate(bool asked) {
  auto settings = GetSettings();
  if (!asked) {
    bool enabled =
        settings->value("Settings/checkRcloneBrowserUpdates", true).toBool();
    if (!enabled)
      return;

    QString last =
        settings->value("Settings/lastRcloneBrowserUpdateCheck").toString();
    QString today = QDate::currentDate().toString();
    if (last == today)
      return;
  } else {
    setStatusMessage("Checking for updates...");
  }

  if (!mNetworkManager)
    mNetworkManager = new QNetworkAccessManager(this);

  QNetworkReply *reply = mNetworkManager->get(
      Http1Request(QUrl(QString::fromLatin1(AppUpdate::kLatestReleaseUrl))));

  QTimer::singleShot(10000, reply, [reply]() {
    if (reply->isRunning())
      reply->abort();
  });

  connect(reply, &QNetworkReply::finished, this, [this, reply, asked]() {
    reply->deleteLater();
    if (reply->error() != QNetworkReply::NoError) {
      if (asked) {
        setStatusMessage(QString());
        QMessageBox::warning(
            this, "Check for Updates",
            QString("Couldn't reach GitHub to check for updates: %1")
                .arg(reply->error() == QNetworkReply::OperationCanceledError
                         ? QString("no answer in 10 seconds")
                         : reply->errorString()));
      }
      return;
    }

    auto settings = GetSettings();
    settings->setValue("Settings/lastRcloneBrowserUpdateCheck",
                       QDate::currentDate().toString());

    const AppUpdate::Release release =
        AppUpdate::ParseRelease(reply->readAll());
    if (release.version.isEmpty()) {
      if (asked) {
        setStatusMessage(QString());
        QMessageBox::warning(this, "Check for Updates",
                             "GitHub's answer didn't name a release.");
      }
      return;
    }

    const QString latest = release.version;
    if (compareVersion(latest.toStdString(), RCLONE_BROWSER_VERSION) != 1) {
      if (asked) {
        setStatusMessage(
            QString("Rclone Browser NG v" RCLONE_BROWSER_VERSION
                    " is up to date."));
        QMessageBox::information(
            this, "Check for Updates",
            "You have the latest version, v" RCLONE_BROWSER_VERSION ".");
      }
      return;
    }
    if (asked) {
      setStatusMessage(QString());
    }
    {
      // The app fetches the update itself where this copy has a file in the
      // release; a distribution's package keeps to its own updates.
      const AppUpdate::Source source;
      const bool canApply =
          !AppUpdate::PickAsset(release, source.kind, source.cpu).name.isEmpty();
      QString text = QString("A newer version of Rclone Browser NG is "
                             "available.\n\nInstalled: v" RCLONE_BROWSER_VERSION
                             "\nAvailable: v%1")
                         .arg(latest);
      QString applyLabel;
      QString how;
      switch (source.kind) {
      case AppUpdate::Kind::Installer:
        applyLabel = "Download and Install";
        how = "The installer is checked against the release's SHA256SUMS "
              "before it opens.";
        break;
      case AppUpdate::Kind::PortableZip:
        applyLabel = "Download Zip";
        how = "The zip is checked against the release's SHA256SUMS and shown "
              "in its folder, to unzip over this copy.";
        break;
      case AppUpdate::Kind::Dmg:
        applyLabel = "Download and Open";
        how = "The disk image is checked against the release's SHA256SUMS "
              "before it opens.";
        break;
      case AppUpdate::Kind::AppImage:
        applyLabel = "Download and Apply Update";
        how = "The new AppImage is checked against the release's SHA256SUMS, "
              "then replaces this one for the next start.";
        break;
      case AppUpdate::Kind::None:
        break;
      }
      if (canApply) {
        text += "\n\n" + how;
      }
      QMessageBox box(QMessageBox::Information, "App update available", text,
                      QMessageBox::NoButton, this);
      QPushButton *applyBtn =
          canApply ? box.addButton(applyLabel, QMessageBox::AcceptRole)
                   : nullptr;
      auto *downloadBtn = box.addButton(
          "Open Downloads",
          canApply ? QMessageBox::ActionRole : QMessageBox::AcceptRole);
      box.addButton("Later", QMessageBox::RejectRole);
      box.setDefaultButton(applyBtn != nullptr ? applyBtn : downloadBtn);
      box.exec();
      if (applyBtn != nullptr && box.clickedButton() == applyBtn) {
        AppUpdate::Apply(this, release, source,
                         [this](const QString &status) {
                           setStatusMessage(status);
                         });
      } else if (box.clickedButton() == downloadBtn) {
        QDesktopServices::openUrl(QUrl(AppUpdate::kReleasesPage));
      }
    }
  });
}

void MainWindow::addMount(const QString &remote, const QString &folder) {
  startMount(remote, folder, true, 0);
}

void MainWindow::startMount(const QString &remote, const QString &folder,
                            bool keepMounted, int restartAttempt) {
  auto settings = GetSettings();
  // The flags this path was mounted with, or the global ones for a path
  // that has never been mounted from the dialog.
  const MountProfile profile = LoadMountProfile(*settings, remote);
  QString mountOptionError;
  QStringList mountOptions = BuildMountOptions(
      profile.presetId, profile.expertOptions, profile.readOnly,
      profile.driveShared, &mountOptionError);
  if (!mountOptionError.isEmpty()) {
    QMessageBox::warning(this, "Invalid mount options", mountOptionError);
    return;
  }

#if defined(Q_OS_WIN32)
  // An auto-mount never passes through the dialog's check.
  const MountOptionValidation networkDrive = ValidateNetworkDrive(
      folder, profile.networkMode, profile.expertOptions);
  if (!networkDrive.valid) {
    QMessageBox::warning(this, "Invalid mount options", networkDrive.error);
    return;
  }
  mountOptions << NetworkDriveArguments(profile.networkMode,
                                        profile.volumeLabel, mountOptions);

  const QString winFspDll = findWinFspDll();
  if (winFspDll.isEmpty()) {
    WinFspInstaller::Offer(
        this, WinFspInstaller::Source(),
        [this, remote, folder, keepMounted, restartAttempt]() {
          if (findWinFspDll().isEmpty()) {
            setStatusMessage("WinFsp isn't ready yet. Restart Windows, then "
                             "mount again.");
            return;
          }
          startMount(remote, folder, keepMounted, restartAttempt);
        });
    return;
  }

  const QString winFspVersion = windowsFileVersion(winFspDll);
  if (WinFspFloor::IsBelowFloor(winFspVersion)) {
    const QString warnedKey = WinFspFloor::WarnedKey(winFspVersion);
    if (settings->value("Settings/winFspWarnedVersion").toString() !=
        warnedKey) {
      settings->setValue("Settings/winFspWarnedVersion", warnedKey);
      // A plain-text URL can't be clicked, so the page gets a button. Close
      // stays the default: the mount goes ahead either way.
      QMessageBox box(QMessageBox::Warning, "WinFsp update recommended",
                      WinFspFloor::Warning(winFspVersion), QMessageBox::Close,
                      this);
      QPushButton *open =
          box.addButton("Open download page", QMessageBox::AcceptRole);
      box.setDefaultButton(QMessageBox::Close);
      box.exec();
      if (box.clickedButton() == open) {
        QDesktopServices::openUrl(QUrl(WinFspFloor::kDownloadUrl));
      }
    }
  }
#elif defined(Q_OS_MACOS)
  MacMountBackendFacts macMountFacts;
  macMountFacts.macFuseVersion = DetectMacFuseVersion();
  macMountFacts.fuseTInstalled = DetectFuseTInstalled();
  macMountFacts.macOsMajorVersion =
      IsMacOs26OrNewer() ? 26 : QOperatingSystemVersion::current().majorVersion();
  macMountFacts.userMountOptions = mountOptions;
  RcloneCommandSupportedAsync(
      GetRclone(), "nfsmount", this,
      [this, remote, folder, keepMounted, restartAttempt, mountOptions,
       macMountFacts](bool supported) mutable {
        macMountFacts.nfsMountSupported = supported;
        DetectFuseTFsKitEnabledAsync(
            this, [this, remote, folder, keepMounted, restartAttempt,
                   mountOptions, macMountFacts](bool fsKitEnabled) mutable {
              macMountFacts.fuseTFsKitEnabled = fsKitEnabled;
              const MountBackendPlan macMountPlan =
                  PlanMacMountBackend(macMountFacts);
              auto settings = GetSettings();
              if (!macMountPlan.warningText.isEmpty() &&
                  settings->value(macMountPlan.warningKey).toString() !=
                      macMountPlan.warningVersion) {
                settings->setValue(macMountPlan.warningKey,
                                   macMountPlan.warningVersion);
                QMessageBox::warning(this, macMountPlan.warningTitle,
                                     macMountPlan.warningText);
              }
              launchMount(remote, folder, keepMounted, restartAttempt,
                          mountOptions, macMountPlan.command,
                          macMountPlan.argsBeforeRemote, macMountPlan.note);
            });
      });
  return;
#endif

  launchMount(remote, folder, keepMounted, restartAttempt, mountOptions,
              QStringLiteral("mount"), QStringList());
}

void MainWindow::launchMount(const QString &remote, const QString &folder,
                             bool keepMounted, int restartAttempt,
                             const QStringList &mountOptions,
                             const QString &mountCommand,
                             const QStringList &mountBackendArgs,
                             const QString &backendNote) {
  auto *mount = new QProcess(this);
  mount->setProcessChannelMode(QProcess::MergedChannels);

  // Every mount gets an rclone remote-control endpoint: the card reads the
  // uploads still waiting and the cache size from it, re-reads the listing
  // through it, and Windows unmounts through it. Authenticate it with a random
  // per-mount credential so the (otherwise unauthenticated) loopback rc can't
  // be driven by another local process or a browser page (CVE-2026-41176 /
  // CVE-2026-49980). The same credential is handed to the MountWidget.
  const QString rcAddr =
      "localhost:" + QString::number(GetRcMountPort(folder));
  const QString rcUser = "rclonebrowser";
  const QString rcPass = MakeRcPassword();

  auto widget =
      new MountWidget(mount, remote, folder, rcAddr, rcUser, rcPass,
                      keepMounted);
  if (!backendNote.isEmpty()) {
    widget->addNote(backendNote);
  }

  auto line = new QFrame();
  line->setFrameShape(QFrame::HLine);
  line->setFrameShadow(QFrame::Sunken);
  const QDateTime mountStarted = QDateTime::currentDateTimeUtc();

  QObject::connect(widget, &MountWidget::finished, this, [=]() {
    if (--mJobCount == 0) {
      ui.tabs->setTabText(1, "Jobs");
    } else {
      ui.tabs->setTabText(1, QString("Jobs (%1)").arg(mJobCount));
    }
  });

  QObject::connect(widget, &MountWidget::stopped, this,
                   [=](bool requestedUnmount, bool cleanExit) {
                     // An auto-mount failing at login, with the app in the
                     // tray, would otherwise fail where nobody sees it.
                     if (!requestedUnmount && !cleanExit && !isVisible() &&
                         mSystemTray.isVisible() && restartAttempt == 0) {
                       const QString why = widget->lastOutputLine();
                       mSystemTray.showMessage(
                           "Mount failed",
                           why.isEmpty()
                               ? QString("%1 didn't mount.").arg(remote)
                               : QString("%1 didn't mount: %2").arg(remote, why),
                           QSystemTrayIcon::Warning);
                     }
                     if (widget->remountRequested()) {
                       QPointer<MountWidget> widgetGuard(widget);
                       QTimer::singleShot(0, this, [=]() {
                         if (widgetGuard) {
                           ui.jobs->removeWidget(widgetGuard.data());
                           widgetGuard->deleteLater();
                         }
                         ui.jobs->removeWidget(line);
                         delete line;
                         if (ui.jobs->count() == 2) {
                           ui.noJobsAvailable->show();
                         }
                         startMount(remote, folder, true, 0);
                       });
                       return;
                     }

                     if (requestedUnmount || !widget->keepMounted()) {
                       return;
                     }

                     const int nextAttempt =
                         mountStarted.secsTo(QDateTime::currentDateTimeUtc()) >=
                                 300
                             ? 1
                             : restartAttempt + 1;
                     if (nextAttempt > 5) {
                       QMessageBox::warning(
                           this, "Mount stopped",
                           QString("The mount %1 on %2 stopped unexpectedly "
                                   "and automatic remount gave up after 5 "
                                   "attempts.")
                               .arg(remote)
                               .arg(folder));
                       return;
                     }

                     const int delayMs =
                         qMin(60000, 5000 * (1 << qMin(nextAttempt - 1, 4)));
                     widget->setRemountScheduled(delayMs, nextAttempt);
                     QPointer<MountWidget> widgetGuard(widget);
                     QTimer::singleShot(delayMs, this, [=]() {
                       if (!widgetGuard ||
                           !widgetGuard->takeScheduledRemount()) {
                         return;
                       }
                       startMount(remote, folder, true, nextAttempt);
                     });
                   });

  QObject::connect(widget, &MountWidget::unmountFailed, this,
                   [=](const QString &reason) {
                     appendBackgroundError(
                         QString("mount %1").arg(remote),
                         QString("Unmount of %1 failed: %2")
                             .arg(folder, reason));
                   });

  QObject::connect(widget, &MountWidget::staleDetected, this,
                   [=](const QString &detail) {
                     if (!widget || widget->remountRequested()) {
                       return;
                     }
                     QMessageBox box(
                         QMessageBox::Warning, "Mount needs attention",
                         QString("The mount %1 on %2 is still running, but its "
                                 "mount point did not respond to two health "
                                 "probes.\n\n%3")
                             .arg(remote, folder, detail),
                         QMessageBox::NoButton, this);
                     QPushButton *remount =
                         box.addButton("Remount", QMessageBox::AcceptRole);
                     box.addButton("Keep mounted", QMessageBox::RejectRole);
                     box.exec();
                     if (box.clickedButton() == remount) {
                       widget->requestRemount();
                     }
                   });

  QObject::connect(widget, &MountWidget::closed, this, [=]() {
    ui.jobs->removeWidget(widget);
    ui.jobs->removeWidget(line);
    widget->deleteLater();
    delete line;
    if (ui.jobs->count() == 2) {
      ui.noJobsAvailable->show();
    }
  });

  if (ui.jobs->count() == 2) {
    ui.noJobsAvailable->hide();
  }

  watchCardOutput(widget);
  ui.jobs->insertWidget(0, widget);
  ui.jobs->insertWidget(1, line);
  ui.tabs->setTabText(1, QString("Jobs (%1)").arg(++mJobCount));

  QStringList args;
  args << mountCommand;
  args << "--rc";
  args << "--rc-addr" << rcAddr;
  args.append(GetRcloneConf());
  args.append(mountOptions);
  args.append(mountBackendArgs);
  args << remote << folder;

  UseRclonePassword(mount);
  UseRcCredentials(mount, rcUser, rcPass);
  mount->start(GetRclone(), args, QIODevice::ReadOnly);
}

void MainWindow::addStreamCard(StreamWidget *widget) {
  auto line = new QFrame();
  line->setFrameShape(QFrame::HLine);
  line->setFrameShadow(QFrame::Sunken);

  QObject::connect(widget, &StreamWidget::finished, this, [=]() {
    if (--mJobCount == 0) {
      ui.tabs->setTabText(1, "Jobs");
    } else {
      ui.tabs->setTabText(1, QString("Jobs (%1)").arg(mJobCount));
    }
  });

  QObject::connect(widget, &StreamWidget::closed, this, [=]() {
    ui.jobs->removeWidget(widget);
    ui.jobs->removeWidget(line);
    widget->deleteLater();
    delete line;
    if (ui.jobs->count() == 2) {
      ui.noJobsAvailable->show();
    }
  });

  if (ui.jobs->count() == 2) {
    ui.noJobsAvailable->hide();
  }

  watchCardOutput(widget);
  ui.jobs->insertWidget(0, widget);
  ui.jobs->insertWidget(1, line);
  ui.tabs->setTabText(1, QString("Jobs (%1)").arg(++mJobCount));
}

void MainWindow::addServe(const QString &remote, const ServeArgs::Plan &plan) {
  auto *rclone = new QProcess(this);
  rclone->setProcessChannelMode(QProcess::MergedChannels);
  auto *widget = new StreamWidget(rclone, nullptr, remote, plan.url);
  widget->showServe(plan);
  addStreamCard(widget);

  UseRclonePassword(rclone);
  AddToEnvironment(rclone, plan.environment);
  rclone->start(GetRclone(), plan.args, QIODevice::ReadOnly);
  setStatusMessage(
      QString("Serving %1 at %2. The Jobs tab has the details.")
          .arg(remote, plan.url));
}

void MainWindow::addStream(const QString &remote, const QString &stream) {
  auto player = new QProcess(this);
  auto rclone = new QProcess(this);
  rclone->setStandardOutputProcess(player);

  QObject::connect(
      player,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      this, [=](int, QProcess::ExitStatus) { player->deleteLater(); });

  // finished() is never emitted when the process fails to start, so a
  // broken player command has to be caught here
  QObject::connect(
      player, &QProcess::errorOccurred, this, [=](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
          rclone->kill();
          rclone->deleteLater();
          player->deleteLater();
          QMessageBox::critical(
              this, "Error",
              QString("Failed to start the player command:\n%1\n\nYou will "
                      "be asked for a new command on the next stream.")
                  .arg(stream));
          auto settings = GetSettings();
          settings->remove("Settings/streamConfirmed");
        }
      });

  addStreamCard(new StreamWidget(rclone, player, remote, stream));

  auto streamParts = QProcess::splitCommand(stream);
  if (streamParts.isEmpty()) {
    streamParts << stream;
  }

  QString fileName =
      QFileInfo(remote.mid(remote.indexOf(':') + 1)).fileName();
  if (!fileName.isEmpty()) {
    QString playerBase =
        QFileInfo(streamParts.first()).baseName().toLower();
    if (playerBase.contains("mpv")) {
      streamParts.insert(1, "--force-media-title=" + fileName);
    } else if (playerBase.contains("vlc")) {
      streamParts.insert(1, "--meta-title=" + fileName);
    }
  }

  player->start(streamParts.first(), streamParts.mid(1), QProcess::ReadOnly);
  UseRclonePassword(rclone);
  rclone->start(GetRclone(),
                QStringList() << "cat" << GetRcloneConf() << remote,
                QProcess::WriteOnly);
}

void MainWindow::handleSendToFiles(const QStringList &files) {
  if (files.isEmpty())
    return;

  bringToFront();

  if (RemoteDaemon::IsEnabled()) {
    QMessageBox::warning(
        this, "Send To",
        "These files are on this computer, and the remote rclone can only "
        "read files on its own computer. Turn off the remote rclone in "
        "Preferences to upload them.");
    return;
  }

  QStringList remoteNames;
  for (int i = 0; i < ui.remotes->count(); ++i) {
    auto *item = ui.remotes->item(i);
    if ((item->flags() & Qt::ItemIsEnabled) && !item->isHidden())
      remoteNames << item->text();
  }
  if (remoteNames.isEmpty()) {
    QMessageBox::warning(this, "Send To",
                         "No remotes configured. Add a remote first.");
    return;
  }

  bool ok = false;
  QString remote = QInputDialog::getItem(
      this, "Upload to Remote", "Choose destination remote:", remoteNames, 0,
      false, &ok);
  if (!ok)
    return;

  QString subfolder = QInputDialog::getText(
      this, "Upload to Remote",
      "Destination path within " + remote + ": (leave empty for root):",
      QLineEdit::Normal, QString(), &ok);
  if (!ok)
    return;
  subfolder = subfolder.trimmed();
  while (subfolder.startsWith('/'))
    subfolder = subfolder.mid(1);
  while (subfolder.endsWith('/'))
    subfolder.chop(1);

  QString dest = remote + ":";
  if (!subfolder.isEmpty())
    dest += subfolder + "/";

  for (const QString &file : files) {
    QFileInfo fi(file);

    QStringList args;
    args << "copy" << "--verbose" << "--use-json-log" << "--stats" << "1s"
         << "--stats-file-name-length" << "0"
         << GetDefaultExcludeList()
         << GetDefaultRcloneOptionsList()
         << QDir::toNativeSeparators(fi.absoluteFilePath())
         << dest;

    addTransfer(
        QString("Upload %1 to %2").arg(fi.fileName(), dest),
        fi.absoluteFilePath(), dest + fi.fileName(), args);
  }
}

void MainWindow::appendBackgroundError(const QString &jobName,
                                        const QString &message) {
  constexpr int kMaxQueueSize = 100;
  BackgroundError err;
  err.timestamp = QDateTime::currentDateTime();
  err.jobName = jobName;
  err.message = message;
  mErrorQueue.append(err);
  AppLog::Write(AppLog::Level::Error, jobName, message);
  while (mErrorQueue.size() > kMaxQueueSize)
    mErrorQueue.removeFirst();

  int unreviewed = 0;
  for (const auto &e : mErrorQueue) {
    if (!e.reviewed)
      ++unreviewed;
  }
  if (unreviewed > 0) {
    mErrorBadge->setText(QString("%1").arg(unreviewed));
    mErrorBadge->setToolTip(
        QString("%1 unreviewed background error(s)").arg(unreviewed));
    mErrorBadge->setVisible(true);
  }
}

void MainWindow::showErrorQueue() {
  for (auto &e : mErrorQueue)
    e.reviewed = true;
  mErrorBadge->setVisible(false);

  QDialog dialog(this);
  dialog.setWindowTitle("Background Errors");
  dialog.resize(680, 400);
  UiPolish::SetWindowDefaults(&dialog, QSize(520, 320));
  auto *layout = new QVBoxLayout(&dialog);

  if (mErrorQueue.isEmpty()) {
    auto *empty = new QLabel(&dialog);
    UiPolish::SetEmptyState(
        empty, "No background errors",
        "Errors from running transfers will appear here instead of "
        "blocking the interface with modal dialogs.");
    layout->addWidget(empty);
  } else {
    auto *table = new QTableWidget(&dialog);
    table->setColumnCount(3);
    table->setHorizontalHeaderLabels(
        QStringList() << "Time" << "Source" << "Message");
    UiPolish::SetTableView(table, "Background errors");
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    table->setRowCount(static_cast<int>(mErrorQueue.size()));
    for (int i = 0; i < mErrorQueue.size(); ++i) {
      const qsizetype row = mErrorQueue.size() - 1 - i;
      const auto &e = mErrorQueue[row];
      table->setItem(i, 0, new QTableWidgetItem(
          e.timestamp.toString("HH:mm:ss")));
      table->setItem(i, 1, new QTableWidgetItem(e.jobName));
      table->setItem(i, 2, new QTableWidgetItem(e.message));
    }
    layout->addWidget(table);

    auto *clearBtn = new QPushButton("Clear All", &dialog);
    QObject::connect(clearBtn, &QPushButton::clicked, &dialog, [this, &dialog]() {
      mErrorQueue.clear();
      mErrorBadge->setVisible(false);
      dialog.accept();
    });
    layout->addWidget(clearBtn);
  }

  auto *close = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
  UiPolish::SetDialogButtonBox(close);
  QObject::connect(close, &QDialogButtonBox::rejected, &dialog,
                   &QDialog::reject);
  layout->addWidget(close);
  dialog.exec();
}
