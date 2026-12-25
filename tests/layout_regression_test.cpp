#include "layout_assertions.h"
#include "test_app_data.h"
#include "test_rclone.h"

#include "icon_cache.h"
#include "item_model.h"
#include "job_history.h"
#include "job_options.h"
#include "job_options_store.h"
#include "job_stats.h"
#include "job_widget.h"
#include "list_of_job_options.h"
#include "main_window.h"
#include "remote_widget.h"
#include "rc_job_widget.h"
#include "rclone_rc_engine.h"
#include "transfer_dialog.h"
#include "progress_dialog.h"
#include "utils.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QMimeData>
#include <QSignalSpy>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProcess>
#include <QProgressBar>
#include <QProgressDialog>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSizeGrip>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeView>

#include <memory>

// Issue #13 was fixed only inside the Preferences dialog. The same pattern
// survived in three more places: the transfer dialog cast modeGroup to
// QHBoxLayout and tab3 to QFormLayout, and the remote browser cast the button
// bar to QHBoxLayout, while all three are QGridLayouts in the .ui. Every cast
// returned null, so the Bisync radio, the bandwidth timetable button, the
// performance preset combo and the Google Drive trash button were built and
// then never added to a layout. They are .ui widgets now; this locks that in.
class LayoutRegressionTest : public QObject {
  Q_OBJECT

private:
  QTemporaryDir mSettingsDir;
  QTemporaryDir mConfigDir;
  QString mRclone;

  static void verifyManaged(QWidget *widget, const char *name) {
    QVERIFY2(widget != nullptr, name);
    QVERIFY2(LayoutAssertions::IsManagedByParentLayout(widget), name);
  }

private slots:
  void cleanupTestCase() { TestAppData::Remove(); }

  void initTestCase() {
    // TransferDialog reads and writes QSettings. Keep that inside a temporary
    // directory so the suite cannot touch the real user configuration.
    QVERIFY(mSettingsDir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                       mSettingsDir.path());
    QCoreApplication::setOrganizationName("rclone-browser-layout-test");
    QCoreApplication::setApplicationName("rclone-browser-layout-test");
    TestAppData::Isolate();

    // Two remotes of the same backend type, which is what puts the
    // server-side option on offer, plus one of a different type to prove the
    // option withdraws.
    QVERIFY(mConfigDir.isValid());
    mRclone = FindRcloneForTests();
    const QString configPath = QDir(mConfigDir.path()).filePath("rclone.conf");
    QFile config(configPath);
    QVERIFY(config.open(QIODevice::WriteOnly | QIODevice::Text));
    config.write("[one]\ntype = alias\nremote = " +
                 mConfigDir.path().toUtf8() +
                 "\n\n[two]\ntype = alias\nremote = " +
                 mConfigDir.path().toUtf8() +
                 "\n\n[other]\ntype = memory\n");
    config.close();

    QSettings settings;
    settings.setValue("Settings/rclone", mRclone);
    settings.setValue("Settings/rcloneConf", configPath);
    settings.sync();
    if (!mRclone.isEmpty()) {
      SetRclone(mRclone);
      SetRcloneConf(configPath);
    }
  }

  // The option was gated on ui.checkServerSide->isVisible(). That is false
  // for a child of a hidden window, and QDialog::exec() hides the dialog
  // before returning, so getJobOptions() always read false and
  // --server-side-across-configs could never reach the command line. It is
  // also false whenever the Advanced tab is not the current one, which made
  // a saved task depend on which tab was last clicked.
  void serverSideSurvivesAHiddenDialogAndABackgroundTab() {
    if (mRclone.isEmpty()) {
      QSKIP("rclone is not on PATH");
    }
    TransferDialog dialog(false, false, "one", QDir(), true);
    auto *source = dialog.findChild<QLineEdit *>("textSource");
    auto *dest = dialog.findChild<QLineEdit *>("textDest");
    auto *serverSide = dialog.findChild<QCheckBox *>("checkServerSide");
    QVERIFY(source != nullptr);
    QVERIFY(dest != nullptr);
    QVERIFY(serverSide != nullptr);

    source->setText("one:from");
    dest->setText("two:to");
    // The remote types are read by a background rclone process now, so the
    // option appears a moment after the paths do.
    QTRY_VERIFY_WITH_TIMEOUT(!serverSide->isHidden(), 30000);
    serverSide->setChecked(true);

    // Sit on the first tab, the way a user who ticked the box and went back
    // to check their paths would, and never show the dialog at all, which is
    // the state exec() leaves behind.
    auto *tabs = dialog.findChild<QTabWidget *>();
    QVERIFY(tabs != nullptr);
    tabs->setCurrentIndex(0);
    QVERIFY(!dialog.isVisible());
    QVERIFY2(!serverSide->isVisible(),
             "the widget really is invisible here; that is the whole point");

    JobOptions *options = dialog.getJobOptions();
    QVERIFY(options != nullptr);
    QVERIFY2(options->serverSideAcrossConfigs,
             "the ticked option was dropped");
    QVERIFY2(options->getOptions().contains("--server-side-across-configs"),
             qPrintable(options->getOptions().join(' ')));
  }

  // The other half: a tick left behind after the user retargets the transfer
  // must not survive into the command line.
  void retargetingTheTransferDropsAStaleServerSideTick() {
    if (mRclone.isEmpty()) {
      QSKIP("rclone is not on PATH");
    }
    TransferDialog dialog(false, false, "one", QDir(), true);
    auto *source = dialog.findChild<QLineEdit *>("textSource");
    auto *dest = dialog.findChild<QLineEdit *>("textDest");
    auto *serverSide = dialog.findChild<QCheckBox *>("checkServerSide");
    QVERIFY(source != nullptr);
    QVERIFY(dest != nullptr);
    QVERIFY(serverSide != nullptr);

    source->setText("one:from");
    dest->setText("two:to");
    QTRY_VERIFY_WITH_TIMEOUT(!serverSide->isHidden(), 30000);
    serverSide->setChecked(true);

    // A different backend on the far end: the provider cannot do this copy.
    dest->setText("other:to");
    QTRY_VERIFY_WITH_TIMEOUT(serverSide->isHidden(), 30000);
    QVERIFY(serverSide->isChecked());

    JobOptions *options = dialog.getJobOptions();
    QVERIFY(options != nullptr);
    QVERIFY(!options->serverSideAcrossConfigs);
    QVERIFY(!options->getOptions().contains("--server-side-across-configs"));
  }

  void transferDialogControlsLiveInManagedLayouts() {
    TransferDialog dialog(false, false, "remote", QDir(), true);

    auto *bisync = dialog.findChild<QRadioButton *>("rbBisync");
    verifyManaged(bisync, "rbBisync");
    // The operation is read off this radio when the dialog is accepted, so an
    // unreachable button means Bisync can never be selected.
    QCOMPARE(bisync->text(), QStringLiteral("Bisync"));
    auto *sync = dialog.findChild<QRadioButton *>("rbSync");
    QVERIFY(sync != nullptr);
    QCOMPARE(bisync->parentWidget(), sync->parentWidget());

    auto *bandwidthEdit = dialog.findChild<QToolButton *>("buttonBandwidthEdit");
    verifyManaged(bandwidthEdit, "buttonBandwidthEdit");
    QCOMPARE(bandwidthEdit->accessibleName(),
             QStringLiteral("Edit bandwidth timetable"));

    auto *preset = dialog.findChild<QComboBox *>("cbPreset");
    verifyManaged(preset, "cbPreset");
    QVERIFY2(preset->count() >= 5, "performance presets are populated");
  }

  // Each file's row was added when it started and deleted when it finished,
  // so a run of small files changed the card's height on every stats line
  // and the cards below moved under the mouse (kapitainsky#169).
  void aRunningJobCardNeverShrinks() {
    if (mRclone.isEmpty()) {
      QSKIP("rclone is not on PATH");
    }
    QTemporaryDir from;
    QTemporaryDir to;
    QVERIFY(from.isValid() && to.isValid());
    for (int i = 0; i < 40; ++i) {
      QFile file(QDir(from.path()).filePath(QString("f%1.bin").arg(i)));
      QVERIFY(file.open(QIODevice::WriteOnly));
      file.write(QByteArray(24 * 1024, 'x'));
    }
    // The card deletes its process when rclone exits.
    QPointer<QProcess> process = new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    const QStringList args = {
        "copy", "--verbose", "--use-json-log", "--stats", "100ms",
        "--stats-file-name-length", "0", "--transfers", "4", "--bwlimit",
        "300k", from.path(), to.path()};
    JobWidget card(process, "Copy", args, from.path(), to.path());
    card.showDetails();
    card.resize(700, card.sizeHint().height());
    card.show();
    process->start(mRclone, args);
    QVERIFY(process->waitForStarted(10000));

    int tallest = 0;
    int mostBars = 0;
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 60000) {
      QTest::qWait(40);
      if (!process || process->state() != QProcess::Running) {
        break;
      }
      const int height = card.sizeHint().height();
      QVERIFY2(height >= tallest,
               qPrintable(QString("shrank from %1 to %2 at %3 ms")
                              .arg(tallest)
                              .arg(height)
                              .arg(clock.elapsed())));
      tallest = height;
      mostBars = qMax(mostBars,
                      static_cast<int>(
                          card.findChildren<QProgressBar *>().size()));
    }
    QVERIFY2(mostBars > 1, "the run never showed files in progress");
    QTRY_VERIFY_WITH_TIMEOUT(process.isNull(), 60000);
    QCOMPARE(QDir(to.path()).entryList(QDir::Files).size(), 40);
  }

  // With --log-file rclone printed nothing to the app, so the card showed no
  // size, speed or errors for the whole run (kapitainsky#142). The card takes
  // the flag and writes the file itself.
  void aTaskLogFileStillFeedsTheCard() {
    if (mRclone.isEmpty()) {
      QSKIP("rclone is not on PATH");
    }
    QTemporaryDir from;
    QTemporaryDir to;
    QTemporaryDir logs;
    QVERIFY(from.isValid() && to.isValid() && logs.isValid());
    QFile source(QDir(from.path()).filePath("a.bin"));
    QVERIFY(source.open(QIODevice::WriteOnly));
    source.write(QByteArray(64 * 1024, 'x'));
    source.close();
    const QString logPath = QDir(logs.path()).filePath("run log.txt");
    QFile earlier(logPath);
    QVERIFY(earlier.open(QIODevice::WriteOnly));
    earlier.write("from an earlier run\n");
    earlier.close();

    QStringList spaced = {"copy", "--log-file", "C:\\logs\\a b.txt", "x:"};
    QCOMPARE(JobStats::TakeLogFile(spaced), QString("C:\\logs\\a b.txt"));
    QCOMPARE(spaced, QStringList({"copy", "x:"}));

    const QStringList args = {
        "copy", "--verbose", "--use-json-log", "--stats", "100ms",
        "--log-file=" + logPath, from.path(), to.path()};
    QStringList runArgs = args;
    QCOMPARE(JobStats::TakeLogFile(runArgs), logPath);

    QPointer<QProcess> process = new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    JobWidget card(process, "Copy", args, from.path(), to.path());
    card.setLogFile(logPath);
    process->start(mRclone, runArgs);
    QVERIFY(process->waitForStarted(10000));
    QTRY_VERIFY_WITH_TIMEOUT(process.isNull(), 60000);

    auto *size = card.findChild<QLineEdit *>("size");
    QVERIFY(size);
    QVERIFY2(size->text().startsWith("64"), qPrintable(size->text()));
    QFile written(logPath);
    QVERIFY(written.open(QIODevice::ReadOnly));
    const QByteArray log = written.readAll();
    QVERIFY2(log.startsWith("from an earlier run\n"), log.constData());
    QVERIFY2(log.contains("Copied"), log.constData());

    // A file that can't be opened says so on the card and the copy still runs.
    QPointer<QProcess> second = new QProcess(this);
    second->setProcessChannelMode(QProcess::MergedChannels);
    JobWidget other(second, "Copy", args, from.path(), to.path());
    other.setLogFile(logs.path());
    auto *output = other.findChild<QPlainTextEdit *>("output");
    QVERIFY(output);
    QVERIFY2(output->toPlainText().contains("Couldn't open the log file"),
             qPrintable(output->toPlainText()));
  }

  // A stalled rclone left New Folder, Rename and Move waiting behind a greyed
  // out Close button (kapitainsky#220). The button is Cancel while rclone
  // runs, and pressing it ends the process and leaves the window open.
  void progressDialogCancelsAStalledCommand() {
    QString stub = QDir(QCoreApplication::applicationDirPath())
                       .filePath("sleepy_stub");
#if defined(Q_OS_WIN)
    stub += ".exe";
#endif
    QVERIFY2(QFileInfo::exists(stub), qPrintable(stub));
    auto *process = new QProcess(this);
    process->setProgram(stub);
    ProgressDialog dialog("New Folder", "Creating...", "remote:stuck",
                          process);
    dialog.show();
    QTRY_COMPARE_WITH_TIMEOUT(process->state(), QProcess::Running, 5000);
    auto *buttons = dialog.findChild<QDialogButtonBox *>("buttonBox");
    QVERIFY(buttons != nullptr);
    QPushButton *cancel = buttons->button(QDialogButtonBox::Cancel);
    QVERIFY(cancel != nullptr);
    QVERIFY(cancel->isEnabled());

    cancel->click();
    QTRY_COMPARE_WITH_TIMEOUT(process->state(), QProcess::NotRunning, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(
        buttons->button(QDialogButtonBox::Close) != nullptr, 5000);
    QVERIFY(dialog.isVisible());
    auto *status = dialog.findChild<QToolButton *>("buttonShowOutput");
    QVERIFY(status != nullptr);
    QCOMPARE(status->text(), QString("Cancelled"));

    buttons->button(QDialogButtonBox::Close)->click();
    QVERIFY(!dialog.isVisible());
  }

  // Open/Edit's version check spun a nested event loop until rclone answered.
  // It returns at once now and answers through a callback, and its Cancel
  // still ends a stalled rclone.
  void openEditVersionCheckAnswersLater() {
    if (mRclone.isEmpty()) {
      QSKIP("rclone not found");
    }
    // GetRclone() reads what SetRclone() was given, not the setting.
    const auto restore = qScopeGuard([this]() { SetRclone(mRclone); });
    QWidget owner;
    owner.show();

    QTemporaryDir dir;
    QFile file(dir.filePath("notes.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("version one\n");
    file.close();
    bool answered = false;
    QString fingerprint;
    QString error;
    const auto answer = [&](const QString &value, const QString &why) {
      answered = true;
      fingerprint = value;
      error = why;
    };
    CheckRemoteFingerprint(&owner, &owner, "Checking...",
                           {"lsjson", "--hash", file.fileName()}, 30000,
                           answer);
    QVERIFY(!answered);
    QTRY_VERIFY_WITH_TIMEOUT(answered, 20000);
    QVERIFY2(!fingerprint.isEmpty(), qPrintable(error));
    QTRY_VERIFY_WITH_TIMEOUT(owner.findChild<QProgressDialog *>() == nullptr,
                             5000);

    SetRclone(QCoreApplication::applicationDirPath() + "/sleepy_stub");
    answered = false;
    fingerprint = "unset";
    CheckRemoteFingerprint(&owner, &owner, "Checking...", {"stalled"}, 30000,
                           answer);
    QVERIFY(!answered);
    auto *progress = owner.findChild<QProgressDialog *>();
    QVERIFY(progress != nullptr);
    emit progress->canceled();
    QTRY_VERIFY_WITH_TIMEOUT(answered, 5000);
    QCOMPARE(error, QString("Remote version check cancelled."));
    QVERIFY(fingerprint.isEmpty());
  }

  // A failed command opens the output, and the dialog kept the height it had
  // with the output closed, so about one line of the error showed.
  void progressDialogGrowsWhenOutputOpens() {
    auto *process = new QProcess(this);
    process->setProgram(mSettingsDir.filePath("no-such-program.exe"));
    ProgressDialog dialog("Size", "Calculating size...", "remote:", process);
    dialog.show();
    auto *output = dialog.findChild<QPlainTextEdit *>("output");
    QVERIFY(output != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(output->isVisible(), 5000);
    QTRY_VERIFY2_WITH_TIMEOUT(output->height() >= output->minimumHeight(),
                              qPrintable(QString("output %1 px, needs %2 px")
                                             .arg(output->height())
                                             .arg(output->minimumHeight())),
                              2000);
    dialog.close();
  }

  // The path field only found folders the tree had already listed, and a
  // bookmark opened the top of its remote (kapitainsky#16, #148, #153). A
  // typed path now lists each folder on the way. A trailing space is part of
  // a name, and a leading "/" means the same as none on an alias remote.
  void typingAPathOpensFoldersTheTreeHasNotListed() {
    if (mRclone.isEmpty()) {
      QSKIP("rclone is not on PATH");
    }
    QVERIFY(QDir(mConfigDir.path()).mkpath("walk/deep er/x "));
    IconCache icons(nullptr);
    RemoteWidget widget(&icons, "one", false, false, false);
    widget.resize(900, 600);
    widget.show();
    auto *path = widget.findChild<QLineEdit *>("path");
    QVERIFY(path != nullptr);

    widget.openPath("/walk/deep er/x ");
    QTRY_COMPARE_WITH_TIMEOUT(widget.currentFolderTarget(),
                              QString("one:walk/deep er/x "), 30000);

    widget.openPath("walk/missing");
    QTRY_VERIFY_WITH_TIMEOUT(!path->accessibleDescription().isEmpty(), 30000);
    QCOMPARE(path->text(), QString("walk/missing"));
    QVERIFY2(path->accessibleDescription().contains("missing"),
             qPrintable(path->accessibleDescription()));
    QCOMPARE(widget.currentFolderTarget(), QString("one:walk/deep er/x "));
  }

  // Dragging files onto another folder of the same tab did nothing
  // (kapitainsky#28).
  void draggedRowsMoveToAnotherFolderAndBack() {
    if (mRclone.isEmpty()) {
      QSKIP("rclone is not on PATH");
    }
    QDir root(mConfigDir.path());
    QVERIFY(root.mkpath("drag/from"));
    QVERIFY(root.mkpath("drag/to"));
    for (const QString name : {"a.txt", "b.txt"}) {
      QFile file(root.filePath("drag/from/" + name));
      QVERIFY(file.open(QIODevice::WriteOnly));
      file.write("x");
    }
    IconCache icons(nullptr);
    RemoteWidget widget(&icons, "one", false, false, false);
    widget.resize(900, 600);
    widget.show();
    auto *tree = widget.findChild<QTreeView *>("tree");
    auto *model = qobject_cast<ItemModel *>(tree->model());
    QVERIFY(model);
    const auto listed = [model](const QString &path) {
      const QModelIndex index = model->indexOfLoadedPath(path);
      QStringList names;
      if (index.isValid() && !model->childNamesIfListed(index, &names)) {
        model->rowCount(index);
      }
      return index.isValid() && model->childNamesIfListed(index, &names);
    };
    widget.openPath("drag/from");
    // drag/to is empty, which used to list as "Failed to parse listing" in a
    // message box that stopped the test here.
    QTRY_VERIFY_WITH_TIMEOUT(listed("drag/from") && listed("drag/to"), 30000);

    std::unique_ptr<QMimeData> drag(
        model->mimeData({model->indexOfLoadedPath("drag/from/a.txt"),
                         model->indexOfLoadedPath("drag/from/b.txt")}));
    const QModelIndex to = model->indexOfLoadedPath("drag/to");
    QVERIFY(model->canDropMimeData(drag.get(), Qt::CopyAction, -1, -1, to));
    model->dropMimeData(drag.get(), Qt::CopyAction, -1, -1, to);
    QVERIFY(QFile::exists(root.filePath("drag/to/a.txt")));
    QVERIFY(QFile::exists(root.filePath("drag/to/b.txt")));
    QVERIFY(!QFile::exists(root.filePath("drag/from/a.txt")));

    auto *undo = widget.findChild<QPushButton *>("undoMove");
    QVERIFY(undo && undo->isVisible());
    undo->click();
    QVERIFY(QFile::exists(root.filePath("drag/from/a.txt")));
    QVERIFY(QFile::exists(root.filePath("drag/from/b.txt")));
    QVERIFY(!QFile::exists(root.filePath("drag/to/a.txt")));

    // A folder never goes inside itself.
    std::unique_ptr<QMimeData> parent(
        model->mimeData({model->indexOfLoadedPath("drag")}));
    model->dropMimeData(parent.get(), Qt::CopyAction, -1, -1,
                        model->indexOfLoadedPath("drag/to"));
    QVERIFY(root.exists("drag/to"));
    auto *notice = widget.findChild<QLabel *>("moveNoticeText");
    QVERIFY(notice && notice->text().contains("itself"));
  }

  // A NAS FTP server that refuses MLSD for "ftp:" left the tab empty, though
  // it lists "ftp:/" (kapitainsky#119, #128).
  void anFtpServerThatRefusesMlsdIsReadFromItsRoot() {
    // GetRclone() reads what SetRclone() was given, not the setting.
    const auto restore = qScopeGuard([this]() { SetRclone(mRclone); });
    SetRclone(QCoreApplication::applicationDirPath() + "/sleepy_stub");
    QVERIFY(IsMlsdRefusal("500 MLSD command not understood"));
    QVERIFY(!IsMlsdRefusal("500 Internal Server Error"));

    IconCache icons(nullptr);
    RemoteWidget widget(&icons, "nas", false, false, false);
    widget.resize(900, 600);
    widget.show();
    auto *tree = widget.findChild<QTreeView *>("tree");
    QVERIFY(tree);
    auto *model = qobject_cast<ItemModel *>(tree->model());
    QVERIFY(model);
    const QModelIndex top = model->index(0, 0, QModelIndex());
    QVERIFY(top.isValid());
    QTRY_VERIFY_WITH_TIMEOUT(
        !model->isLoading(model->index(0, 0, top)) &&
            model->rowCount(top) == 1 &&
            model->data(model->index(0, 0, top), Qt::DisplayRole).toString() == "pub",
        15000);
    QCOMPARE(model->path(top).path(), QString("/"));
    QCOMPARE(model->path(model->index(0, 0, top)).path(), QString("/pub"));
  }

  // Trash shared a grid cell with Filter and Path, so on a Google Drive remote
  // the buttons were drawn on top of each other.
  void remoteWidgetTrashButtonLivesInManagedLayout() {
    IconCache icons(nullptr);
    RemoteWidget widget(&icons, "remote", false, true, false);
    auto *trash = widget.findChild<QPushButton *>("buttonTrash");
    verifyManaged(trash, "buttonTrash");
    widget.resize(900, 600);
    widget.show();
    QCoreApplication::processEvents();
    QVERIFY2(trash->isVisible(), "Trash shows on a Google Drive remote");

    const QRect trashRect(trash->mapTo(&widget, QPoint(0, 0)), trash->size());
    int checked = 0;
    for (auto *button : widget.findChildren<QToolButton *>()) {
      const QString name = button->accessibleName();
      if (name != QLatin1String("Show file filter") &&
          name != QLatin1String("Edit current path")) {
        continue;
      }
      const QRect rect(button->mapTo(&widget, QPoint(0, 0)), button->size());
      QVERIFY2(!trashRect.intersects(rect), qPrintable(name));
      ++checked;
    }
    QCOMPARE(checked, 2);
  }

  // rclone can list Shared with Me by the day each item was shared, and the
  // app never asked for it (kapitainsky#122).
  void sharedDateChangesOnlyTheListing() {
    IconCache icons(nullptr);
    RemoteWidget widget(&icons, "remote", false, true, false);
    auto *shared = widget.findChild<QCheckBox *>("checkBoxShared");
    auto *sharedDate = widget.findChild<QCheckBox *>("checkBoxSharedDate");
    auto *tree = widget.findChild<QTreeView *>("tree");
    QVERIFY(shared && sharedDate && tree);
    verifyManaged(sharedDate, "checkBoxSharedDate");
    auto *model = qobject_cast<ItemModel *>(tree->model());
    QVERIFY(model);
    QVERIFY(!sharedDate->isEnabled());

    shared->setChecked(true);
    QVERIFY(sharedDate->isEnabled());
    sharedDate->setChecked(true);
    QCOMPARE(model->headerData(2, Qt::Horizontal, Qt::DisplayRole).toString(),
             QString("Shared"));
    QCOMPARE(model->driveListingFlags(),
             (QStringList{"--drive-shared-with-me", "--drive-use-shared-date"}));
    QCOMPARE(widget.getDriveSharedArgs(),
             QStringList{"--drive-shared-with-me"});

    shared->setChecked(false);
    QCOMPARE(model->headerData(2, Qt::Horizontal, Qt::DisplayRole).toString(),
             QString("Modified"));
    QVERIFY(model->driveListingFlags().isEmpty());

    RemoteWidget other(&icons, "nas", false, false, false);
    QVERIFY(!other.findChild<QCheckBox *>("checkBoxSharedDate"));
  }

  // Back, forward and the breadcrumb were inserted into the column that holds
  // the path field, so each took a full-width row of its own above the file
  // list. They belong on one line, and the typed path takes the breadcrumb's
  // place on that line.
  void remoteWidgetNavigationSharesOneRow() {
    IconCache icons(nullptr);
    RemoteWidget widget(&icons, "remote", false, true, false);
    widget.resize(900, 600);
    widget.show();
    QCoreApplication::processEvents();

    QToolButton *back = nullptr;
    QToolButton *forward = nullptr;
    QToolButton *editPath = nullptr;
    for (auto *button : widget.findChildren<QToolButton *>()) {
      if (button->accessibleName() == QLatin1String("Navigate back")) {
        back = button;
      } else if (button->accessibleName() == QLatin1String("Navigate forward")) {
        forward = button;
      } else if (button->accessibleName() == QLatin1String("Edit current path")) {
        editPath = button;
      }
    }
    auto *breadcrumbs = widget.findChild<QWidget *>("breadcrumbBar");
    auto *path = widget.findChild<QLineEdit *>("path");
    QVERIFY(back && forward && editPath && breadcrumbs && path);

    const auto middle = [&widget](QWidget *child) {
      return child->mapTo(&widget, child->rect().center()).y();
    };
    const int row = middle(back);
    QVERIFY2(qAbs(middle(forward) - row) <= 2,
             qPrintable(QString("forward at %1, back at %2")
                            .arg(middle(forward)).arg(row)));
    QVERIFY2(qAbs(middle(breadcrumbs) - row) <= 2,
             qPrintable(QString("breadcrumbs at %1, back at %2")
                            .arg(middle(breadcrumbs)).arg(row)));

    editPath->click();
    QCoreApplication::processEvents();
    QVERIFY(path->isVisible());
    QVERIFY2(qAbs(middle(path) - row) <= 4,
             qPrintable(QString("path at %1, back at %2")
                            .arg(middle(path)).arg(row)));
    QVERIFY(path->width() > widget.width() / 2);
  }

  // Dual Pane was inserted at indexOf(Open) + 1 in the remotes tab's column,
  // where Open isn't a direct item, so it landed at index 0 as a full-width
  // bar above the filter. It belongs beside Open.
  void dualPaneButtonSitsBesideOpen() {
    MainWindow window(false);
    window.resize(1000, 700);
    window.show();
    QCoreApplication::processEvents();

    auto *open = window.findChild<QPushButton *>("open");
    QPushButton *dualPane = nullptr;
    for (auto *button : window.findChildren<QPushButton *>()) {
      if (button->accessibleName() == QLatin1String("Open dual-pane view")) {
        dualPane = button;
      }
    }
    QVERIFY(open && dualPane);
    verifyManaged(dualPane, "dualPane");
    const auto middle = [&window](QWidget *child) {
      return child->mapTo(&window, child->rect().center()).y();
    };
    QVERIFY2(qAbs(middle(dualPane) - middle(open)) <= 2,
             qPrintable(QString("Dual Pane at %1, Open at %2")
                            .arg(middle(dualPane)).arg(middle(open))));
    QVERIFY(dualPane->width() < window.width() / 3);
  }

  void presetSelectionIsNotRestoredFromSettings() {
    // cbPreset became a named .ui widget, which puts it in reach of the
    // ReadSettings/WriteSettings recursion. Restoring a stored index would
    // fire the handler and overwrite the transfers/checkers/bandwidth values
    // that same pass is restoring, so the dialog must always open on Custom.
    {
      QSettings settings;
      settings.beginGroup("Transfer");
      settings.setValue("cbPreset", 3);
      settings.setValue("spinTransfers", 7);
      settings.endGroup();
      settings.sync();
    }

    TransferDialog dialog(false, false, "remote", QDir(), true);
    QCOMPARE(dialog.findChild<QComboBox *>("cbPreset")->currentIndex(), 0);
    QCOMPARE(dialog.findChild<QSpinBox *>("spinTransfers")->value(), 7);
  }

  // An accepted dialog saves its fields as the next one's defaults, but the
  // fields built in code have no name. An empty one called remove(""),
  // which QSettings reads as "everything in this group", so accepting the
  // dialog wiped the defaults saved just before it, and the rest warned
  // about an empty key.
  void acceptedTransferDialogKeepsItsDefaults() {
    QTest::failOnWarning(QRegularExpression("Empty key"));
    {
      TransferDialog dialog(false, false, "remote", QDir(), true);
      dialog.findChild<QSpinBox *>("spinTransfers")->setValue(9);
      dialog.findChild<QCheckBox *>("checkSkipNewer")->setChecked(true);
      dialog.setResult(QDialog::Accepted);
    }
    QSettings settings;
    settings.beginGroup("Transfer");
    QCOMPARE(settings.value("spinTransfers").toInt(), 9);
    QCOMPARE(settings.value("checkSkipNewer").toBool(), true);
    settings.endGroup();
  }

  // The remembered mode is read before a saved task's own, and unchecking
  // a radio button does nothing, so a task with no operation kept Sync from
  // the last transfer and Save Task stored it as a sync.
  void savedTaskWithNoOperationOpensOnCopy() {
    {
      QSettings settings;
      settings.beginGroup("Transfer");
      settings.setValue("rbCopy", false);
      settings.setValue("rbSync", true);
      settings.endGroup();
      settings.sync();
    }
    JobOptions task(false);
    task.operation = JobOptions::UnknownOp;
    task.source = "remote:a";
    task.dest = QDir::tempPath();
    TransferDialog dialog(false, false, "remote", QDir(), true, nullptr, &task,
                          true);
    QVERIFY(dialog.findChild<QRadioButton *>("rbCopy")->isChecked());
    QVERIFY(!dialog.findChild<QRadioButton *>("rbSync")->isChecked());
  }

  // After a batch every card had to be retried or closed on its own
  // (kapitainsky#118).
  void jobsTabRetriesFailedAndClearsFinishedCards() {
    if (mRclone.isEmpty()) {
      QSKIP("rclone is not on PATH");
    }
    MainWindow window(false);
    auto *jobs = window.findChild<QVBoxLayout *>("jobs");
    auto *retry = window.findChild<QPushButton *>("retryFailedJobs");
    auto *clear = window.findChild<QPushButton *>("clearFinishedJobs");
    QVERIFY(jobs && retry && clear);
    QVERIFY(!retry->isEnabled() && !clear->isEnabled());

    struct Card {
      QPointer<QProcess> process;
      JobWidget *widget;
    };
    const auto start = [&](const QString &program, const QStringList &args) {
      QPointer<QProcess> process = new QProcess(&window);
      auto *widget = new JobWidget(process, "Copy", args, "a", "b");
      jobs->insertWidget(0, widget);
      process->start(program, args);
      return Card{process, widget};
    };
    QTemporaryDir empty;
    const Card failedOne =
        start(mRclone, {"lsd", "--ask-password=false", "--config",
                        empty.filePath("none.conf"), "no-such-remote-here:"});
    const Card failedTwo = start(mRclone, {"--no-such-flag"});
    const Card finished = start(mRclone, {"version"});
    const Card running = start(
        QCoreApplication::applicationDirPath() + "/sleepy_stub", {"30"});
    QTRY_VERIFY_WITH_TIMEOUT(failedOne.process.isNull() &&
                                 failedTwo.process.isNull() &&
                                 finished.process.isNull(),
                             30000);
    QVERIFY(running.widget->isRunning());
    window.updateJobsBar();
    QVERIFY(retry->isEnabled() && clear->isEnabled());

    QSignalSpy retriedOne(failedOne.widget, &JobWidget::retryRequested);
    QSignalSpy retriedTwo(failedTwo.widget, &JobWidget::retryRequested);
    QSignalSpy retriedDone(finished.widget, &JobWidget::retryRequested);
    QSignalSpy retriedRunning(running.widget, &JobWidget::retryRequested);
    QSignalSpy closedDone(finished.widget, &JobWidget::closed);
    QSignalSpy closedRunning(running.widget, &JobWidget::closed);
    QSignalSpy closedFailed(failedOne.widget, &JobWidget::closed);
    retry->click();
    QCOMPARE(retriedOne.count(), 1);
    QCOMPARE(retriedTwo.count(), 1);
    QCOMPARE(retriedDone.count(), 0);
    QCOMPARE(retriedRunning.count(), 0);
    QCOMPARE(closedFailed.count(), 1);
    clear->click();
    QCOMPARE(closedDone.count(), 1);
    QCOMPARE(closedRunning.count(), 0);
    running.widget->cancel();
  }

  // An open output box took about a third of the tab, the rest stayed empty
  // (kapitainsky#108).
  void anOpenOutputFillsTheJobsTab() {
    MainWindow window(false);
    window.resize(900, 1000);
    auto *tabs = window.findChild<QTabWidget *>("tabs");
    auto *jobsTab = window.findChild<QWidget *>("tab");
    auto *jobs = window.findChild<QVBoxLayout *>("jobs");
    auto *area = window.findChild<QScrollArea *>("jobsArea");
    QVERIFY(tabs && jobsTab && jobs && area);
    tabs->setCurrentWidget(jobsTab);
    window.findChild<QLabel *>("noJobsAvailable")->hide();
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    const auto addCard = [&]() {
      auto *widget = new JobWidget(new QProcess(&window), "Copy", {}, "a", "b");
      window.watchCardOutput(widget);
      jobs->insertWidget(0, widget);
      return widget;
    };
    JobWidget *first = addCard();
    auto *firstOutput = first->findChild<QPlainTextEdit *>("output");
    QVERIFY(firstOutput);
    QTRY_VERIFY(first->isVisible());
    QVERIFY2(area->widget()->height() - first->geometry().bottom() > 300,
             "a closed card should stay its own height");

    // The output button and box sit in the card's details.
    const auto openOutput = [](JobWidget *card) {
      card->showDetails();
      card->findChild<QToolButton *>("showOutput")->click();
    };
    openOutput(first);
    QTRY_VERIFY2(area->widget()->height() - first->geometry().bottom() < 40,
                 qPrintable(QString("%1 px left under the open card")
                                .arg(area->widget()->height() -
                                     first->geometry().bottom())));
    // Folding the details away hides the output too, and the card gives the
    // height back.
    auto *details = first->findChild<QToolButton *>("showDetails");
    QVERIFY(details);
    details->click();
    QTRY_VERIFY2(area->widget()->height() - first->geometry().bottom() > 300,
                 "a card with its details folded should give the height back");
    details->click();
    QTRY_VERIFY(area->widget()->height() - first->geometry().bottom() < 40);

    JobWidget *second = addCard();
    JobWidget *third = addCard();
    openOutput(second);
    openOutput(third);
    for (JobWidget *card : {first, second, third}) {
      QTRY_VERIFY(card->findChild<QPlainTextEdit *>("output")->height() >=
                  150);
    }
    QTRY_VERIFY(area->widget()->height() > area->viewport()->height());
    QVERIFY(area->verticalScrollBar()->maximum() > 0);
  }

  // Ten dropped files opened ten dialogs (kapitainsky#42).
  void filesDroppedTogetherOpenOneUploadDialog() {
    QTemporaryDir dir;
    const QDir root(dir.path());
    QVERIFY(root.mkpath("pick/photos"));
    for (const QString &name :
         {QStringLiteral("pick/a.txt"), QStringLiteral("pick/b.txt")}) {
      QFile file(root.filePath(name));
      QVERIFY(file.open(QIODevice::WriteOnly));
    }
    TransferDialog dialog(false, true, "one", QDir("/backup"), true);
    QVERIFY(dialog.setSourceSelection({root.filePath("pick/a.txt"),
                                       root.filePath("pick/b.txt"),
                                       root.filePath("pick/photos")}));
    QCOMPARE(QDir(dialog.getSource()), QDir(root.filePath("pick")));
    const QStringList filter = dialog.selectionArguments();
    QCOMPARE(filter.count("--filter"), 4);
    QVERIFY(filter.contains("+ /photos/**"));
    QCOMPARE(filter.last(), QString("- *"));
    auto *label = dialog.findChild<QLabel *>("sourceSelection");
    QVERIFY(label);
    QVERIFY2(label->text().startsWith("3 items"), qPrintable(label->text()));
    QVERIFY(dialog.findChild<QLineEdit *>("textSource")->isReadOnly());
    // Items from two folders can't share one source.
    QVERIFY(!dialog.setSourceSelection(
        {root.filePath("pick/a.txt"), root.filePath("other.txt")}));
  }

  // People start a long batch at night and want something to happen when it
  // ends (kapitainsky#80).
  void aCommandRunsOnceWhenTheLastTransferFinishes() {
    if (mRclone.isEmpty()) {
      QSKIP("rclone is not on PATH");
    }
    QVERIFY(QueueFinishedSystemCommand(QueueFinishedAction::Nothing).isEmpty());
    QVERIFY(QueueFinishedSystemCommand(QueueFinishedAction::Quit).isEmpty());
    QVERIFY(!QueueFinishedSystemCommand(QueueFinishedAction::ShutDown)
                 .isEmpty());
    QVERIFY(QueueFinishedActionNeedsCountdown(QueueFinishedAction::Sleep));
    QVERIFY(!QueueFinishedActionNeedsCountdown(QueueFinishedAction::RunCommand));

    MainWindow window(false);
    auto *jobs = window.findChild<QVBoxLayout *>("jobs");
    auto *button = window.findChild<QToolButton *>("queueFinishedAction");
    QVERIFY(jobs && button);
    QVERIFY(button->text().endsWith("Nothing"));

    QTemporaryDir dir;
    const QString marker = QDir::toNativeSeparators(dir.filePath("done.txt"));
#ifdef Q_OS_WIN
    const QString command = QString("echo done> \"%1\"").arg(marker);
#else
    const QString command = QString("echo done > '%1'").arg(marker);
#endif
    window.setQueueFinishedAction(QueueFinishedAction::RunCommand, command);
    QVERIFY(button->text().endsWith("Run command"));

    QPointer<QProcess> process = new QProcess(&window);
    auto *widget = new JobWidget(process, "Copy", {"version"}, "a", "b");
    jobs->insertWidget(0, widget);
    window.checkQueueFinished();
    QVERIFY2(button->text().endsWith("Run command"),
             "nothing fires while a transfer runs");
    process->start(mRclone, {"version"});
    QTRY_VERIFY_WITH_TIMEOUT(process.isNull(), 30000);
    window.checkQueueFinished();
    QVERIFY(button->text().endsWith("Nothing"));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(marker), 15000);
  }

  // Tasks couldn't be carried to another computer (kapitainsky#176).
  void tasksExportAndImportBesideTheOthers() {
    MainWindow window(false);
    auto *store = ListOfJobOptions::getInstance();
    auto *task = new JobOptions(false);
    task->description = "Export me";
    task->operation = JobOptions::Copy;
    task->source = QDir::tempPath();
    task->dest = "elsewhere:backup";
    task->webhookUrl = "https://hooks.example/abc";
    store->Persist(task);
    QList<JobOptions *> mine{task};
    const auto forget = qScopeGuard([&mine, store] {
      for (JobOptions *own : mine) {
        store->Forget(own);
        delete own;
      }
    });
    auto *list = window.findChild<QListWidget *>("tasksListWidget");
    QVERIFY(list);
    QTRY_VERIFY(!list->findItems("Export me", Qt::MatchExactly).isEmpty());
    list->clearSelection();
    list->findItems("Export me", Qt::MatchExactly).first()->setSelected(true);

    QTemporaryDir dir;
    const QString path = dir.filePath("tasks.json");
    QVERIFY(window.exportTasksTo(path));
    QFile exported(path);
    QVERIFY(exported.open(QIODevice::ReadOnly));
    const QByteArray bytes = exported.readAll();
    exported.close();
    QVERIFY(bytes.contains("Export me"));
    QVERIFY(!bytes.contains("hooks.example"));

    const qsizetype before = store->getTasks().size();
    const QHash<QString, QString> renames{{"elsewhere", "one"}};
    QCOMPARE(window.importTasksFrom(path, &renames), 1);
    QCOMPARE(store->getTasks().size(), before + 1);
    JobOptions *copy = store->getTasks().last();
    mine << copy;
    QCOMPARE(copy->description, QString("Export me"));
    QVERIFY(copy->uniqueId != task->uniqueId);
    QCOMPARE(copy->dest, QString("one:backup"));
    QVERIFY(copy->webhookUrl.isEmpty());
    QVERIFY(store->getTasks().contains(task));
  }

  // Tasks stayed in the order they were saved (kapitainsky#21).
  void tasksKeepTheOrderTheyAreDraggedInto() {
    MainWindow window(false);
    auto *store = ListOfJobOptions::getInstance();
    QList<JobOptions *> mine;
    for (const QString &name : {QStringLiteral("Zeta order"),
                                QStringLiteral("alpha order"),
                                QStringLiteral("Mid order")}) {
      auto *task = new JobOptions(false);
      task->description = name;
      task->operation = JobOptions::Copy;
      task->source = QDir::tempPath();
      task->dest = "one:" + name;
      store->Persist(task);
      mine << task;
    }
    const auto forget = qScopeGuard([&mine, store] {
      for (JobOptions *task : mine) {
        store->Forget(task);
        delete task;
      }
    });
    const auto savedOrder = [&mine]() {
      QFile file(ListOfJobOptions::GetPersistenceFilePath());
      QStringList names;
      if (!file.open(QIODevice::ReadOnly)) {
        return names;
      }
      JobOptionsStoreLoadResult loaded = ReadJobOptionsStoreJson(&file);
      for (JobOptions *task : loaded.tasks) {
        for (JobOptions *own : mine) {
          if (own->uniqueId == task->uniqueId) {
            names << task->description;
          }
        }
      }
      ClearJobOptionsList(&loaded.tasks);
      return names;
    };
    QCOMPARE(savedOrder(),
             QStringList({"Zeta order", "alpha order", "Mid order"}));

    auto *list = window.findChild<QListWidget *>("tasksListWidget");
    QVERIFY(list);
    int zeta = -1;
    for (int i = 0; i < list->count(); ++i) {
      if (list->item(i)->text() == "Zeta order") {
        zeta = i;
      }
    }
    QVERIFY(zeta >= 0);
    // Where a drop puts it: below the last row.
    QVERIFY(list->model()->moveRow(QModelIndex(), zeta, QModelIndex(),
                                   list->count()));
    QTRY_COMPARE(savedOrder(),
                 QStringList({"alpha order", "Mid order", "Zeta order"}));

    window.findChild<QPushButton *>("sortTasksByName")->click();
    QCOMPARE(savedOrder(),
             QStringList({"alpha order", "Mid order", "Zeta order"}));
    // Sorting ignores case and happens once, so a drag can still move one.
    int alpha = -1;
    for (int i = 0; i < list->count(); ++i) {
      if (list->item(i)->text() == "alpha order") {
        alpha = i;
      }
    }
    QVERIFY(alpha >= 0);
    QVERIFY(list->model()->moveRow(QModelIndex(), alpha, QModelIndex(),
                                   list->count()));
    QTRY_COMPARE(savedOrder(),
                 QStringList({"Mid order", "Zeta order", "alpha order"}));

    // No dragging while the filter hides tasks.
    QLineEdit *filter = nullptr;
    for (QLineEdit *edit : window.findChildren<QLineEdit *>()) {
      if (edit->placeholderText().startsWith("Filter saved tasks")) {
        filter = edit;
      }
    }
    QVERIFY(filter);
    filter->setText("order");
    QCOMPARE(list->dragDropMode(), QAbstractItemView::NoDragDrop);
    filter->clear();
    QCOMPARE(list->dragDropMode(), QAbstractItemView::InternalMove);
  }

  // With the preference on, Quit stops the jobs with no question, and the
  // stopped ones are in the job history (kapitainsky#218).
  void quitWithoutAskingStopsJobsAndRecordsThem() {
    {
      QSettings settings;
      settings.setValue("Settings/quitWithoutAsking", true);
    }
    const auto restore = qScopeGuard([] {
      QSettings().remove("Settings/quitWithoutAsking");
    });
    MainWindow window(false);
    auto *jobs = window.findChild<QVBoxLayout *>("jobs");
    QVERIFY(jobs);
    QPointer<QProcess> process = new QProcess(&window);
    auto *card = new JobWidget(process, "Quit Test Copy", {"copy", "a", "b"},
                               "a", "b");
    jobs->insertWidget(0, card);
    process->start(QCoreApplication::applicationDirPath() + "/sleepy_stub",
                   QStringList());
    QVERIFY(process->waitForStarted(10000));
    // canClose counts jobs the window started itself.
    QVERIFY(QMetaObject::invokeMethod(&window, "noteJobStarted",
                                      Qt::DirectConnection));
    const int before = JobHistoryStore::Load().size();

    bool asked = false;
    QTimer guard;
    guard.setInterval(200);
    QObject::connect(&guard, &QTimer::timeout, [&asked]() {
      if (QWidget *modal = QApplication::activeModalWidget()) {
        asked = true;
        modal->close();
      }
    });
    guard.start();
    bool closes = false;
    QVERIFY(QMetaObject::invokeMethod(&window, "canClose",
                                      Qt::DirectConnection,
                                      Q_RETURN_ARG(bool, closes)));
    guard.stop();
    QVERIFY(closes);
    QVERIFY(!asked);
    QTRY_VERIFY_WITH_TIMEOUT(process.isNull() ||
                                 process->state() == QProcess::NotRunning,
                             10000);
    const QVector<JobHistoryEntry> history = JobHistoryStore::Load();
    QCOMPARE(history.size(), before + 1);
    QCOMPARE(history.last().name, QString("Quit Test Copy"));
    QCOMPARE(history.last().statusLabel, QString("Stopped when the app quit"));
    QVERIFY(!history.last().success);
  }

  // Editing a task left both paths greyed out, so a renamed folder meant
  // building the task again (kapitainsky#87, #143).
  void aSavedTaskTakesNewPathsUnderItsOwnId() {
    auto *task = new JobOptions(false);
    task->description = "Edit Paths";
    task->operation = JobOptions::Copy;
    task->source = QDir::toNativeSeparators(QDir::tempPath());
    task->dest = "one:old";
    ListOfJobOptions::getInstance()->Persist(task);
    const auto forget = qScopeGuard([task] {
      ListOfJobOptions::getInstance()->Forget(task);
      delete task;
    });
    const QUuid id = task->uniqueId;
    const qsizetype count = ListOfJobOptions::getInstance()->getTasks().size();
    const QString newSource =
        QDir::toNativeSeparators(QDir(QDir::tempPath()).filePath("renamed"));
    {
      TransferDialog dialog(false, false, task->dest, QDir(task->source),
                            true, nullptr, task, true);
      auto *source = dialog.findChild<QLineEdit *>("textSource");
      auto *dest = dialog.findChild<QLineEdit *>("textDest");
      QVERIFY(source && dest);
      QVERIFY(source->isEnabled() && dest->isEnabled());
      QVERIFY(dialog.findChild<QToolButton *>("buttonSourceFolder")
                  ->isVisibleTo(&dialog));
      source->setText(newSource);
      dest->setText("two:new folder");
      QPushButton *save = nullptr;
      for (QAbstractButton *button :
           dialog.findChild<QDialogButtonBox *>("buttonBox")->buttons()) {
        if (button->text() == "Save Task") {
          save = qobject_cast<QPushButton *>(button);
        }
      }
      QVERIFY(save);
      save->click();
    }
    QCOMPARE(task->uniqueId, id);
    QCOMPARE(ListOfJobOptions::getInstance()->getTasks().size(), count);
    QCOMPARE(task->source, newSource);
    QCOMPARE(task->dest, QString("two:new folder"));
    const QStringList args = task->getOptions();
    QVERIFY2(args.contains(newSource) && args.contains("two:new folder"),
             qPrintable(args.join(' ')));
    QVERIFY(!args.contains("one:old"));
  }

  // A named-widget checklist goes stale the moment someone adds a control.
  // Sweep instead: every non-window child widget of a laid-out parent has to
  // participate in that parent's layout, so any future insertion through a
  // failing cast is caught wherever it happens.
  void noOrphanedChildWidgets_data() {
    QTest::addColumn<QString>("surface");
    QTest::newRow("TransferDialog") << QStringLiteral("TransferDialog");
    QTest::newRow("RcJobWidget") << QStringLiteral("RcJobWidget");
    QTest::newRow("RemoteWidget") << QStringLiteral("RemoteWidget");
    QTest::newRow("MainWindow") << QStringLiteral("MainWindow");
  }

  void noOrphanedChildWidgets() {
    QFETCH(QString, surface);
    IconCache icons(nullptr);
    std::unique_ptr<QWidget> root;
    if (surface == QLatin1String("RcJobWidget")) {
      // The bandwidth control is built in code into the details grid, which
      // is exactly the shape that produced the orphaned widgets this test
      // exists for.
      static RcloneRcEngine engine;
      root.reset(new RcJobWidget(&engine, 1, "rclonebrowser-1", "info",
                                 QStringList(), "src", "dst"));
    } else if (surface == QLatin1String("TransferDialog")) {
      root.reset(new TransferDialog(false, false, "remote", QDir(), true));
    } else if (surface == QLatin1String("MainWindow")) {
      root.reset(new MainWindow(false));
    } else {
      root.reset(new RemoteWidget(&icons, "remote", false, true, false));
    }

    QStringList orphans;
    for (QWidget *child : root->findChildren<QWidget *>()) {
      QWidget *parent = child->parentWidget();
      if (parent == nullptr || parent->layout() == nullptr) {
        continue; // the parent manages its children by hand
      }
      if (child->isWindow()) {
        continue;
      }
      // Window chrome is positioned by QDialog/QMainWindow themselves rather
      // than by a layout.
      if (qobject_cast<QSizeGrip *>(child) != nullptr ||
          qobject_cast<QMenuBar *>(child) != nullptr ||
          qobject_cast<QStatusBar *>(child) != nullptr ||
          qobject_cast<QToolBar *>(child) != nullptr) {
        continue;
      }
      if (LayoutAssertions::IsManagedByParentLayout(child)) {
        continue;
      }
      // Widgets a layout owns indirectly (a QScrollArea viewport, a spin box
      // line edit, a combo view) are children of a laid-out parent but are
      // placed by their owning widget, not by the layout.
      if (parent->metaObject()->className() != root->metaObject()->className()) {
        continue;
      }
      orphans << QStringLiteral("%1 (%2)")
                     .arg(child->objectName().isEmpty()
                              ? QStringLiteral("<unnamed>")
                              : child->objectName(),
                          QString::fromLatin1(child->metaObject()->className()));
    }
    QVERIFY2(orphans.isEmpty(),
             qPrintable(surface + " has widgets outside every layout: " +
                        orphans.join(", ")));
  }

  void nonDeletingTransfersAcceptWithoutAPreview() {
    // Sync and --delete-excluded get a dry-run pass before they run. Every
    // other operation must still accept straight through: routing all of
    // them through the preview would spawn an rclone process on every
    // single transfer and stall the dialog.
    TransferDialog dialog(false, false, "remote", QDir(), true);
    // done() validates both paths before accepting, so fill them in or the
    // dialog refuses for a reason that has nothing to do with the preview.
    auto *source = dialog.findChild<QLineEdit *>("textSource");
    auto *dest = dialog.findChild<QLineEdit *>("textDest");
    QVERIFY(source != nullptr);
    QVERIFY(dest != nullptr);
    source->setText(QDir::tempPath());
    dest->setText("remote:backup");

    auto *copy = dialog.findChild<QRadioButton *>("rbCopy");
    QVERIFY(copy != nullptr);
    copy->setChecked(true);
    auto *deleteExcluded =
        dialog.findChild<QCheckBox *>("checkDeleteExcluded");
    QVERIFY(deleteExcluded != nullptr);
    deleteExcluded->setChecked(false);

    auto *buttons = dialog.findChild<QDialogButtonBox *>();
    QVERIFY(buttons != nullptr);
    QSignalSpy accepted(&dialog, &QDialog::accepted);
    emit buttons->accepted();
    QCOMPARE(accepted.count(), 1);
    QVERIFY(!dialog.isVisible());
  }

  // The deletion summary reads the caps and flags the check ran with, and
  // its Run button runs whatever the dialog holds by then. Switching Sync
  // to Copy while the check ran gave a Sync summary for a Copy run, so
  // every option stays off until the check is back.
  void theDeletionCheckLocksTheOptionsWhileItRuns() {
    if (mRclone.isEmpty()) {
      QSKIP("rclone is not on PATH");
    }
    QTemporaryDir from;
    QTemporaryDir to;
    QVERIFY(from.isValid());
    QVERIFY(to.isValid());
    QFile keep(from.filePath("keep.txt"));
    QVERIFY(keep.open(QIODevice::WriteOnly));
    keep.write("keep");
    keep.close();
    QFile extra(to.filePath("extra.txt"));
    QVERIFY(extra.open(QIODevice::WriteOnly));
    extra.write("extra");
    extra.close();

    TransferDialog dialog(false, false, "remote", QDir(), true);
    auto *source = dialog.findChild<QLineEdit *>("textSource");
    auto *dest = dialog.findChild<QLineEdit *>("textDest");
    auto *sync = dialog.findChild<QRadioButton *>("rbSync");
    auto *copy = dialog.findChild<QRadioButton *>("rbCopy");
    auto *buttons = dialog.findChild<QDialogButtonBox *>();
    QVERIFY(source != nullptr);
    QVERIFY(dest != nullptr);
    QVERIFY(sync != nullptr);
    QVERIFY(copy != nullptr);
    QVERIFY(buttons != nullptr);
    source->setText(from.path());
    dest->setText(to.path());
    sync->setChecked(true);

    // The summary is a modal child of the dialog. Note its title and
    // close it, the way Cancel would.
    QString title;
    QTimer closer;
    QObject::connect(&closer, &QTimer::timeout, &dialog, [&dialog, &title]() {
      for (QDialog *summary : dialog.findChildren<QDialog *>()) {
        if (summary->isVisible()) {
          title = summary->windowTitle();
          summary->reject();
        }
      }
    });
    closer.start(20);

    emit buttons->accepted();
    QVERIFY2(!sync->isEnabled() && !copy->isEnabled() && !dest->isEnabled(),
             "the options stayed live while the check ran");
    QTRY_VERIFY_WITH_TIMEOUT(!title.isEmpty(), 30000);
    QCOMPARE(title, QStringLiteral("Sync will delete 1 file"));
    QVERIFY(sync->isEnabled());
    QVERIFY(copy->isEnabled());
    QVERIFY(dest->isEnabled());
    QVERIFY(buttons->isEnabled());
  }

  void presetSelectionStillAppliesItsValues() {
    TransferDialog dialog(false, false, "remote", QDir(), true);
    auto *preset = dialog.findChild<QComboBox *>("cbPreset");
    QVERIFY(preset != nullptr);
    // "Many small files (16 transfers, 32 checkers)"
    preset->setCurrentIndex(3);
    QCOMPARE(dialog.findChild<QSpinBox *>("spinTransfers")->value(), 16);
    QCOMPARE(dialog.findChild<QSpinBox *>("spinCheckers")->value(), 32);
  }
};

QTEST_MAIN(LayoutRegressionTest)
#include "layout_regression_test.moc"
