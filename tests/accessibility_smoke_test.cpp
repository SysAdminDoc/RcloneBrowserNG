#include "cross_remote_search.h"
#include "test_app_data.h"
#include "fake_rclone_release.h"
#include "folder_compare.h"
#include "icon_cache.h"
#include "interface_polish.h"
#include "item_model.h"
#include "job_history.h"
#include "job_widget.h"
#include "list_of_job_options.h"
#include "main_window.h"
#include "mount_widget.h"
#include "preferences_dialog.h"
#include "rclone_installer.h"
#include "schedule_dialog.h"
#include "stream_widget.h"
#include "transfer_dialog.h"
#include "test_rclone.h"
#include "utils.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAccessible>
#include <QApplication>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QMimeData>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QScopeGuard>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolButton>

#include <functional>

class AccessibilitySmokeTest : public QObject {
  Q_OBJECT

private:
  static QWidget *findAccessible(QWidget *root, const QString &name) {
    for (QWidget *widget : root->findChildren<QWidget *>()) {
      if (widget->accessibleName() == name) {
        return widget;
      }
    }
    return nullptr;
  }

  static void verifyAccessibleControls(QWidget *root,
                                       const QStringList &names) {
    for (const QString &name : names) {
      QWidget *widget = findAccessible(root, name);
      QVERIFY2(widget != nullptr, qPrintable(name));
      QVERIFY2(!widget->size().isEmpty(),
               qPrintable(name + " must have a non-zero layout size"));
    }
  }

  static void verifyFocusChain(QWidget *root) {
    QList<QWidget *> focusable;
    for (QWidget *widget : root->findChildren<QWidget *>()) {
      if (widget->isVisible() && widget->isEnabled() &&
          widget->focusPolicy() != Qt::NoFocus) {
        focusable.append(widget);
      }
    }
    QVERIFY2(focusable.size() >= 2,
             "dialog must expose at least two keyboard-focusable controls");

    QWidget *first = focusable.first();
    first->setFocus(Qt::OtherFocusReason);
    QVERIFY2(first->focusPolicy() != Qt::NoFocus,
             "first focusable control must accept focus");

    QSet<QWidget *> chain;
    QWidget *current = first;
    for (int i = 0; i < focusable.size() + 1 && current; ++i) {
      if (chain.contains(current)) {
        break;
      }
      chain.insert(current);
      current = current->nextInFocusChain();
    }
    QVERIFY2(chain.size() >= 2,
             "dialog focus chain must contain multiple controls");
  }

  static void verifySurface(QWidget *root, const QStringList &controls) {
    root->show();
    root->adjustSize();
    QApplication::processEvents();
    QVERIFY2(!root->size().isEmpty(), "surface must have a non-zero size");
    verifyAccessibleControls(root, controls);
    verifyFocusChain(root);
  }

  struct PreviewOutcome {
    bool accepted = false;
    QString title;
    QStringList labels;
  };

  // Accepts a transfer dialog from src to dest, and cancels the deletion
  // summary if the check opens one.
  static void acceptTransfer(const QString &src, const QString &dest,
                             const QString &mode, const QString &extra,
                             bool deleteExcluded, PreviewOutcome &outcome) {
    TransferDialog dialog(false, false, "remote", QDir(), true);
    dialog.findChild<QLineEdit *>("textSource")->setText(src);
    dialog.findChild<QLineEdit *>("textDest")->setText(dest);
    dialog.findChild<QRadioButton *>(mode)->setChecked(true);
    dialog.findChild<QLineEdit *>("textExtra")->setText(extra);
    dialog.findChild<QPlainTextEdit *>("textExclude")->setPlainText("*.log");
    dialog.findChild<QCheckBox *>("checkDeleteExcluded")
        ->setChecked(deleteExcluded);
    // Only a sync deletes what the patterns leave out, and the text under
    // them says so.
    QCOMPARE(dialog.findChild<QLabel *>("excludeExplanation")
                 ->text()
                 .contains("REMOVED"),
             deleteExcluded && mode == "rbSync");

    QTimer poll;
    poll.setInterval(20);
    connect(&poll, &QTimer::timeout, &poll, [&]() {
      auto *summary =
          qobject_cast<QDialog *>(QApplication::activeModalWidget());
      if (summary == nullptr || summary == &dialog) {
        return;
      }
      poll.stop();
      outcome.title = summary->windowTitle();
      for (QLabel *label : summary->findChildren<QLabel *>()) {
        outcome.labels << label->text();
      }
      for (QAbstractButton *button :
           summary->findChild<QDialogButtonBox *>()->buttons()) {
        if (button->text() == "Cancel") {
          button->click();
        }
      }
    });
    poll.start();
    connect(&dialog, &QDialog::accepted, &dialog,
            [&outcome]() { outcome.accepted = true; });
    QVERIFY(QMetaObject::invokeMethod(&dialog, "acceptWithDeletionPreview"));
    QTRY_VERIFY_WITH_TIMEOUT(outcome.accepted || !outcome.title.isEmpty(),
                             30000);
  }

  static bool writeFile(const QString &path, const QByteArray &data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
  }

  // A stand-in rclone that runs until it's stopped.
  static QProcess *startStub(QObject *parent, const QString &key) {
    auto *process = new QProcess(parent);
    process->start(RCLONE_STUB_PATH, {"mount", key});
    process->waitForStarted(60000);
    return process;
  }

  static QString statusWith(QWidget *window, const QString &text) {
    for (QLabel *label : window->findChildren<QLabel *>()) {
      if (label->text().contains(text)) {
        return label->text();
      }
    }
    return QString();
  }

private slots:
  void cleanupTestCase() { TestAppData::Remove(); }

  void initTestCase() {
    QCoreApplication::setOrganizationName("RcloneBrowserNG-tests");
    QCoreApplication::setApplicationName("accessibility-smoke");
    QStandardPaths::setTestModeEnabled(true);
    UiPolish::ApplyApplicationStyle(false);
    QVERIFY(qApp->styleSheet().contains(":focus"));
  }

  // Job cards changed without telling a screen reader. Starting and finishing
  // a job now announce its name and result, and progress is said at most
  // every 25 percent.
  void jobCardsAnnounceStartProgressAndFinish() {
#if QT_VERSION < QT_VERSION_CHECK(6, 8, 0)
    QSKIP("announcements need Qt 6.8");
#else
    static QStringList heard;
    heard.clear();
    QAccessible::installUpdateHandler([](QAccessibleEvent *event) {
      if (event->type() == QAccessible::Announcement) {
        heard << static_cast<QAccessibleAnnouncementEvent *>(event)->message();
      }
    });
    const auto restore =
        qScopeGuard([]() { QAccessible::installUpdateHandler(nullptr); });

    QToolButton status;
    status.setProperty("announceAs", "Copy photos");
    UiPolish::AnnounceProgress(&status, 10);
    UiPolish::AnnounceProgress(&status, 30);
    UiPolish::AnnounceProgress(&status, 40);
    UiPolish::AnnounceProgress(&status, 80);
    UiPolish::AnnounceProgress(&status, 100);
    QCOMPARE(heard, QStringList({"Copy photos: 25% done",
                                 "Copy photos: 75% done"}));

    const QString rclone = FindRcloneForTests();
    if (rclone.isEmpty()) {
      QSKIP("rclone not found");
    }
    heard.clear();
    QTemporaryDir from;
    QTemporaryDir to;
    QFile file(QDir(from.path()).filePath("a.txt"));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("hello\n");
    file.close();
    QPointer<QProcess> process = new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    const QStringList args = {"copy",    "--verbose", "--use-json-log",
                              "--stats", "100ms",     from.path(),
                              to.path()};
    JobWidget card(process, "Copy to backup", args, from.path(), to.path());
    process->start(rclone, args);
    QVERIFY(process->waitForStarted(10000));
    QTRY_VERIFY_WITH_TIMEOUT(process.isNull(), 30000);
    QVERIFY2(heard.contains("Copy to backup: Running"),
             qPrintable(heard.join(" | ")));
    QVERIFY2(heard.contains("Copy to backup: Completed"),
             qPrintable(heard.join(" | ")));
#endif
  }

  void mainWindowControls() {
    MainWindow window(false);
    verifySurface(
        &window,
        {"Filter remotes", "Open rclone configuration",
         "Create a new rclone remote", "Refresh remotes",
         "Open selected remote", "Staged transfers awaiting review",
         "Run all staged transfers", "Clear staging queue",
         "Filter saved tasks", "Dry run selected tasks", "Run selected tasks",
         "Edit selected task", "Delete selected tasks",
         "Copy selected task command"});
    if (auto *schedule = findAccessible(&window, "Schedule selected task")) {
      QVERIFY(schedule->focusPolicy() != Qt::NoFocus);
      QVERIFY(!schedule->size().isEmpty());
      QVERIFY(findAccessible(&window, "Unschedule selected task") != nullptr);
    }
    window.close();
  }

  // The manager's hint promised a Delete key that was never wired up, so the
  // only way to drop one bookmark was to clear them all.
  void bookmarkManagerRemovesTheSelectedBookmark() {
    const auto cleanup =
        qScopeGuard([] { GetSettings()->remove("Settings/bookmarks"); });
    GetSettings()->setValue(
        "Settings/bookmarks",
        QStringList{"first:docs", "second:photos", "third:music"});

    MainWindow window(false);
    QMenu *bookmarks = nullptr;
    for (QMenu *menu : window.findChildren<QMenu *>()) {
      if (menu->title() == "&Bookmarks") {
        bookmarks = menu;
      }
    }
    QVERIFY(bookmarks != nullptr);
    emit bookmarks->aboutToShow();
    QAction *manage = nullptr;
    for (QAction *action : bookmarks->actions()) {
      if (action->text().startsWith("Manage Bookmarks")) {
        manage = action;
      }
    }
    QVERIFY(manage != nullptr);

    QString problem;
    bool removeStartedDisabled = false;
    bool removeEnabledBySelection = false;
    QTimer::singleShot(0, &window, [&]() {
      QDialog *dialog = nullptr;
      for (QWidget *top : QApplication::topLevelWidgets()) {
        auto *candidate = qobject_cast<QDialog *>(top);
        if (candidate && candidate->isVisible() &&
            candidate->windowTitle() == "Manage Bookmarks") {
          dialog = candidate;
        }
      }
      if (!dialog) {
        problem = "the manager dialog never opened";
        return;
      }
      auto *list = dialog->findChild<QListWidget *>();
      QPushButton *remove = nullptr;
      for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
        if (button->text() == "Remove") {
          remove = button;
        }
      }
      if (!list || !remove) {
        problem = "the manager has no list or no Remove button";
        dialog->reject();
        return;
      }
      removeStartedDisabled = !remove->isEnabled();
      list->setCurrentRow(1);
      removeEnabledBySelection = remove->isEnabled();
      remove->click();
      dialog->accept();
    });
    manage->trigger();

    QVERIFY2(problem.isEmpty(), qPrintable(problem));
    QVERIFY(removeStartedDisabled);
    QVERIFY(removeEnabledBySelection);
    QCOMPARE(GetSettings()->value("Settings/bookmarks").toStringList(),
             (QStringList{"first:docs", "third:music"}));
    window.close();
  }

  void transferDialogControls() {
    TransferDialog dialog(false, false, "remote", QDir(), true);
    verifySurface(&dialog,
                  {"Transfer source", "Transfer destination",
                   "Heartbeat URL for monitoring",
                   "Webhook URL for notifications", "Pre-job command",
                   "Post-job command", "Backup directory pattern",
                   "Backup retention count",
                   "Verify integrity after transfer", "Run transfer",
                   "Enqueue transfer for later", "Save transfer as task"});
    dialog.close();
  }

  // rclone 1.76.0 refuses a timetable time without a colon or with a sign,
  // and only when the job starts. The editor marks one, keeps OK off until
  // it's fixed and leaves it out of the preview and the field.
  void bandwidthEditorMarksTimesRcloneRefuses() {
    TransferDialog dialog(false, false, "remote", QDir(), true);
    auto *field = dialog.findChild<QLineEdit *>("textBandwidth");
    auto *edit = dialog.findChild<QToolButton *>("buttonBandwidthEdit");
    QVERIFY(field != nullptr);
    QVERIFY(edit != nullptr);

    const auto openEditor = [&](const std::function<void(QDialog *)> &drive) {
      QString problem = "the timetable editor never opened";
      QTimer::singleShot(0, &dialog, [&]() {
        for (QWidget *top : QApplication::topLevelWidgets()) {
          auto *candidate = qobject_cast<QDialog *>(top);
          if (candidate && candidate->isVisible() &&
              candidate->windowTitle() == "Bandwidth Timetable") {
            problem.clear();
            drive(candidate);
            // Still open when the drive didn't press OK.
            if (candidate->isVisible()) {
              candidate->reject();
            }
            return;
          }
        }
      });
      edit->click();
      return problem;
    };
    const auto okOf = [](QDialog *editor) {
      auto *buttons = editor->findChild<QDialogButtonBox *>();
      return buttons ? buttons->button(QDialogButtonBox::Ok) : nullptr;
    };

    field->setText("0800,1M 09:00,2M +08:00,3M");
    QStringList seen;
    QString problem = openEditor([&](QDialog *editor) {
      auto *table = editor->findChild<QTableWidget *>();
      auto *preview = editor->findChild<QLabel *>("bandwidthPreview");
      auto *message = editor->findChild<QLabel *>("bandwidthProblem");
      QPushButton *ok = okOf(editor);
      if (!table || !preview || !message || !ok || table->rowCount() != 3) {
        seen << "the editor is missing a part or a row";
        return;
      }
      seen << table->item(0, 0)->toolTip() << table->item(1, 0)->toolTip()
           << table->item(2, 0)->toolTip()
           << (ok->isEnabled() ? "OK on" : "OK off") << preview->text()
           << message->text();
      table->item(0, 0)->setText("08:00");
      table->item(2, 0)->setText("Mon-10:00");
      seen << (ok->isEnabled() ? "OK on" : "OK off") << preview->text()
           << table->item(0, 0)->toolTip() << message->text();
      ok->click();
    });
    QVERIFY2(problem.isEmpty(), qPrintable(problem));
    const QString clock = "Write the time as HH:MM, like 08:00.";
    QCOMPARE(seen,
             (QStringList{clock, "", clock, "OK off",
                          "Preview: --bwlimit \"09:00,2M\"",
                          "Row 1: " + clock + " 2 rows need fixing.", "OK on",
                          "Preview: --bwlimit \"08:00,1M 09:00,2M "
                          "Mon-10:00,3M\"",
                          "", ""}));
    QCOMPARE(field->text(), QString("08:00,1M 09:00,2M Mon-10:00,3M"));

    // A plain rate opens as one row at 00:00 and comes back unchanged.
    field->setText("10M");
    seen.clear();
    problem = openEditor([&](QDialog *editor) {
      auto *table = editor->findChild<QTableWidget *>();
      if (!table || table->rowCount() != 1) {
        seen << "expected one row";
        return;
      }
      seen << table->item(0, 0)->text() << table->item(0, 1)->text();
      okOf(editor)->click();
    });
    QVERIFY2(problem.isEmpty(), qPrintable(problem));
    QCOMPARE(seen, (QStringList{"00:00", "10M"}));
    QCOMPARE(field->text(), QString("10M"));

    // Typed straight into the field, it stops the run and shows the tab.
    auto *source = dialog.findChild<QLineEdit *>("textSource");
    auto *tabs = dialog.findChild<QTabWidget *>("tabWidget");
    QVERIFY(source != nullptr);
    QVERIFY(tabs != nullptr);
    source->setText(QDir::tempPath());
    tabs->setCurrentIndex(0);
    field->setText("+08:00,1M");
    QDialog &base = dialog;
    // A result the dialog never sets, so a refused OK is told apart from
    // one that closed the dialog either way.
    base.setResult(-1);
    base.done(QDialog::Accepted);
    QCOMPARE(dialog.result(), -1);
    QCOMPARE(field->property("fieldState").toString(), QString("error"));
    QVERIFY(tabs->currentWidget()->isAncestorOf(field));
    field->setText("08:00,1M");
    QCOMPARE(field->property("fieldState").toString(), QString());
    base.done(QDialog::Accepted);
    QCOMPARE(dialog.result(), int(QDialog::Accepted));
  }

  // The status bar's Limit is passed to every new job as --bwlimit, so a
  // value rclone would refuse is marked and never saved.
  void statusBarLimitRefusesWhatRcloneRefuses() {
    const auto cleanup = qScopeGuard(
        [] { GetSettings()->remove("Settings/globalBandwidthLimit"); });
    GetSettings()->setValue("Settings/globalBandwidthLimit", "0800,1M");

    MainWindow window(false);
    auto *limit = qobject_cast<QLineEdit *>(
        findAccessible(&window, "Global bandwidth limit"));
    QVERIFY(limit != nullptr);
    // One saved by an older build is marked as soon as the window opens,
    // and runs leave it out instead of rclone refusing every one of them.
    QCOMPARE(limit->property("fieldState").toString(), QString("error"));
    QVERIFY2(limit->toolTip().contains("Transfers run without a limit"),
             qPrintable(limit->toolTip()));
    // In the app the Limit is shared by the running transfers rather than
    // given to each one, so a copied or exported command is where it shows.
    JobOptions job;
    QVERIFY2(!job.getCommandLineOptions().contains("--bwlimit"),
             qPrintable(job.getCommandLineOptions().join(' ')));

    limit->setText("08:00,512k 0900,off");
    emit limit->editingFinished();
    QCOMPARE(limit->property("fieldState").toString(), QString("error"));
    QVERIFY(limit->toolTip().contains("HH:MM"));
    QVERIFY2(limit->toolTip().contains("It isn't saved."),
             qPrintable(limit->toolTip()));
    QCOMPARE(GetSettings()->value("Settings/globalBandwidthLimit").toString(),
             QString("0800,1M"));

    limit->setText("08:00,512k 09:00,off");
    emit limit->editingFinished();
    QCOMPARE(limit->property("fieldState").toString(), QString());
    QCOMPARE(GetSettings()->value("Settings/globalBandwidthLimit").toString(),
             QString("08:00,512k 09:00,off"));
    const QStringList options = job.getCommandLineOptions();
    const qsizetype bwlimit = options.indexOf("--bwlimit");
    QVERIFY2(bwlimit >= 0 &&
                 options.value(bwlimit + 1) == "08:00,512k 09:00,off",
             qPrintable(options.join(' ')));
    window.close();
  }

  // A saved task whose own limit rclone refuses says what to fix instead
  // of starting a job rclone stops at once.
  void taskWithARefusedLimitSaysSoInsteadOfStarting() {
    auto *task = new JobOptions(false);
    task->description = "Old Limit";
    task->operation = JobOptions::Copy;
    task->source = QDir::tempPath();
    task->dest = QDir(QDir::tempPath()).filePath("old-limit-dst");
    task->bandwidth = "0800,1M";
    ListOfJobOptions::getInstance()->Persist(task);
    const auto forget = qScopeGuard([task] {
      ListOfJobOptions::getInstance()->Forget(task);
      delete task;
    });

    auto said = std::make_shared<QString>();
    QPointer<QTimer> poll = new QTimer(this);
    poll->setInterval(20);
    connect(poll, &QTimer::timeout, poll, [poll, said]() {
      auto *box =
          qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
      // macOS doesn't give a message box a title, so the text decides.
      if (box == nullptr || (box->windowTitle() != "Task didn't start" &&
                             !box->text().contains("didn't start"))) {
        return;
      }
      *said = box->text();
      poll->stop();
      poll->deleteLater();
      box->accept();
    });
    poll->start();

    MainWindow window(false);
    auto *list = window.findChild<QListWidget *>("tasksListWidget");
    QVERIFY(list != nullptr);
    for (int i = 0; i < list->count(); ++i) {
      auto *item = static_cast<JobOptionsListWidgetItem *>(list->item(i));
      item->setSelected(item->GetData() == task);
    }
    QCOMPARE(list->selectedItems().size(), 1);
    window.findChild<QPushButton *>("buttonRunTask")->click();
    if (poll) {
      poll->deleteLater();
    }
    QVERIFY2(said->contains("\"Old Limit\" didn't start because rclone won't "
                            "accept its bandwidth limit. 0800,1M: Write the "
                            "time as HH:MM"),
             qPrintable(*said));
    window.close();
  }

  void preferencesDialogControls() {
    PreferencesDialog dialog;
        verifySurface(&dialog,
                  {"Max concurrent transfers", "Mount preset",
                   "Mount preset flags", "Default exclude patterns",
                   "SOCKS proxy", "Backup rclone config",
                   "Restore rclone config", "Start minimized to system tray"});
    dialog.close();
  }

  // After "Not now", or with an rclone that broke, Preferences can fetch one.
  void preferencesDownloadsRclone() {
    const QString platform = RcloneInstaller::PlatformTag();
    if (RcloneInstaller::ExtractorFor("a.zip", "m", "out").program.isEmpty()) {
      QSKIP("This system has no unzip or bsdtar.");
    }
    FakeRelease release;
    release.publish("9.9.9", platform, "from Preferences");
    QTemporaryDir dest;
    PreferencesDialog dialog;
    dialog.setRcloneDownload(Trusting(release, platform), dest.path());
    dialog.show();
    auto *button = dialog.findChild<QPushButton *>("downloadRclone");
    QVERIFY(button != nullptr);
    QVERIFY(button->isVisible());
    QCOMPARE(button->text(), QString("Download rclone"));
    button->click();
    const QString saved =
        dest.filePath(RcloneInstaller::BinaryName(platform));
    QTRY_COMPARE_WITH_TIMEOUT(
        QDir::cleanPath(QDir::fromNativeSeparators(dialog.getRclone())),
        QDir::cleanPath(saved), 30000);
    QFile file(saved);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("from Preferences"));
    dialog.close();
  }

  void jobHistoryRemovesARowAndClearsTheRest() {
    QFile::remove(JobHistoryStore::GetPersistenceFilePath());
    for (const QString &name : {QString("first"), QString("second"),
                                QString("third")}) {
      JobHistoryEntry entry;
      entry.startedAt = entry.finishedAt = QDateTime::currentDateTimeUtc();
      entry.name = name;
      QVERIFY(JobHistoryStore::Append(entry));
    }
    MainWindow window(false);
    QAction *history = nullptr;
    for (QAction *action : window.findChildren<QAction *>()) {
      if (action->text() == "Job &History") {
        history = action;
      }
    }
    QVERIFY(history != nullptr);

    QStringList names;
    QStringList said;
    const auto note = [&]() {
      QStringList left;
      for (const JobHistoryEntry &entry : JobHistoryStore::Load()) {
        left << entry.name;
      }
      names << left.join(',');
      for (QLabel *label : window.findChildren<QLabel *>()) {
        if (label->text().contains("job history")) {
          said << label->text();
          break;
        }
      }
    };
    QTimer::singleShot(0, this, [&]() {
      QWidget *dialog = QApplication::activeModalWidget();
      const auto press = [dialog](const QString &text) {
        for (QPushButton *button : dialog->findChildren<QPushButton *>()) {
          if (button->text() == text && button->isEnabled()) {
            button->click();
            return;
          }
        }
      };
      auto *table = dialog->findChild<QTableWidget *>();
      // Newest first, so row 1 is "second".
      table->selectRow(1);
      press("Remove");
      note();
      press("Clear History");
      note();
      dialog->close();
    });
    history->trigger();
    QCOMPARE(names, (QStringList{"first,third", ""}));
    QCOMPARE(said.size(), 2);
    QVERIFY2(said.at(0).contains("second"), qPrintable(said.at(0)));
    QFile::remove(JobHistoryStore::GetPersistenceFilePath());
    window.close();
  }

  void trayStopsEveryJob() {
    QTemporaryDir dir;
    MainWindow window(false);
    auto *stopAll = window.findChild<QAction *>("trayStopAllJobs");
    QVERIFY(stopAll != nullptr);
    auto *menu = qobject_cast<QMenu *>(stopAll->parent());
    QVERIFY(menu != nullptr);
    emit menu->aboutToShow();
    QVERIFY(!stopAll->isEnabled());

    JobWidget job(startStub(&window, dir.filePath("job")), "Copy photos", {},
                  "a", "b");
    // Built the way a serve's card is, outside the Jobs tab.
    StreamWidget serve(startStub(&window, dir.filePath("serve")),
                       new QProcess(&window), "remote:docs",
                       "rclone serve http");
    emit menu->aboutToShow();
    QVERIFY(stopAll->isEnabled());
    stopAll->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!statusWith(&window, "Stopped 2 jobs").isEmpty(),
                             30000);
    QVERIFY(!job.isRunning());
    QVERIFY(!serve.isRunning());
    emit menu->aboutToShow();
    QVERIFY(!stopAll->isEnabled());
    window.close();
  }

  // rclone never gets the message terminate() sends on Windows, so a cancel
  // used to sit there for five seconds until the kill.
  void cancelStopsRcloneWithoutTheWait() {
    QTemporaryDir dir;
    QObject owner;
    JobWidget job(startStub(&owner, dir.filePath("job")), "Copy photos", {},
                  "a", "b");
    StreamWidget stream(startStub(&owner, dir.filePath("stream")),
                        new QProcess(&owner), "remote:film.mkv", "player");
    QElapsedTimer clock;
    clock.start();
    job.cancel();
    stream.cancel();
    QTRY_VERIFY_WITH_TIMEOUT(!job.isRunning() && !stream.isRunning(), 20000);
    const qint64 took = clock.elapsed();
    qInfo() << "both stopped after" << took << "ms";
    QVERIFY2(took < 3000, qPrintable(QString::number(took)));
  }

  // Every platform's mount has an rc to ask. Only Windows unmounts through
  // it: elsewhere fusermount or umount gets the made-up mount point and
  // refuses, so the idle mount stays up there.
  void trayUnmountsAllButTheOneStillUploading() {
    QTemporaryDir dir;
    const auto answer = [&dir](const QString &name, const QByteArray &queue) {
      QFile file(dir.filePath(name + ".queue"));
      return file.open(QIODevice::WriteOnly) &&
             file.write(queue) == queue.size();
    };
    QVERIFY(answer("busy", R"({"queue":[{"name":"a.txt","size":10}]})"));
    QVERIFY(answer("idle", R"({"queue":[]})"));

    MainWindow window(false);
    const QString before = GetRclone();
    const auto restore = qScopeGuard([before] { SetRclone(before); });
    SetRclone(RCLONE_STUB_PATH);
    auto *unmountAll = window.findChild<QAction *>("trayUnmountAll");
    QVERIFY(unmountAll != nullptr);
    auto *menu = qobject_cast<QMenu *>(unmountAll->parent());
    QVERIFY(menu != nullptr);
    emit menu->aboutToShow();
    QVERIFY(!unmountAll->isEnabled());

    const QString busyKey = dir.filePath("busy");
    const QString idleKey = dir.filePath("idle");
    MountWidget busy(startStub(&window, busyKey), "photos:", "Q:", busyKey,
                     "user", "pass");
    MountWidget idle(startStub(&window, idleKey), "docs:", "R:", idleKey,
                     "user", "pass");
    emit menu->aboutToShow();
    QVERIFY(unmountAll->isEnabled());
    unmountAll->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!statusWith(&window, "of 2 mounts").isEmpty(),
                             60000);
    const QString said = statusWith(&window, "of 2 mounts");
    QVERIFY2(said.contains("photos: on Q: (1 file still uploading)"),
             qPrintable(said));
    QVERIFY(busy.isRunning());
#if defined(Q_OS_WIN32)
    QVERIFY2(said.startsWith("Unmounted 1 of 2 mounts"), qPrintable(said));
    QVERIFY(!idle.isRunning());
#endif
    window.close();
  }

  void theSpinnerTakesAnyText() {
    const auto after = [](QString text) {
      AdvanceSpinner(text);
      return text;
    };
    QCOMPARE(after("... loading [-]"), QString("... loading [\\]"));
    QCOMPARE(after("... loading [/]"), QString("... loading [-]"));
    QCOMPARE(after("... loading [x]"), QString("... loading [-]"));
    QCOMPARE(after("x"), QString("x"));
    QCOMPARE(after(QString()), QString());
  }

  void aDropSaysItWasTaken() {
    IconCache icons;
    ItemModel model(&icons, "remote", false, nullptr);
    const QModelIndex root = model.addRoot("remote", "");
    int drops = 0;
    connect(&model, &ItemModel::drop, &model, [&drops]() { ++drops; });
    QMimeData files;
    files.setUrls({QUrl::fromLocalFile(QDir::tempPath())});
    QVERIFY(model.dropMimeData(&files, Qt::CopyAction, -1, -1, root));
    QCOMPARE(drops, 1);
    // A Shift drag from Explorer offers a move. Taking it would let Explorer
    // delete the originals after the upload only copied them.
    QVERIFY(!model.canDropMimeData(&files, Qt::MoveAction, -1, -1, root));
    QVERIFY(!model.dropMimeData(&files, Qt::MoveAction, -1, -1, root));
    QCOMPARE(drops, 1);
  }

  void scheduleDialogControls() {
    ScheduleDialog dialog("Accessibility smoke task");
    verifySurface(&dialog, {"Schedule interval", "Start time",
                            "Schedule preview", "OK", "Cancel"});
    auto *interval = dialog.findChild<QComboBox *>("scheduleInterval");
    auto *cron = dialog.findChild<QLineEdit *>("scheduleCronExpression");
    QVERIFY(interval != nullptr);
    QVERIFY(cron != nullptr);
    interval->setCurrentIndex(5);
    QVERIFY(cron->isVisible());
    cron->setText("0 2 * * 1-5");
    QVERIFY(dialog.findChild<QLabel *>("schedulePreview") != nullptr);
    dialog.close();
  }

  void remoteActionDialogs() {
    CrossRemoteSearchDialog search({"drive", "backup"}, nullptr);
    verifySurface(&search,
                  {"Search query with history", "Start search", "Cancel search",
                   "File type filter", "Minimum file size",
                   "Maximum file size", "Search results", "Close"});
    search.close();

    FolderCompareDialog compare(
        "source", "destination", {},
        [](const QString &, const QString &, const QString &,
           const QStringList &) {});
    verifySurface(&compare,
                  {"Compare source path", "Compare destination path",
                   "Run folder comparison", "Compare status filter",
                   "Filter compare paths", "Queue copy to destination repair",
                   "Queue copy to source repair",
                   "Queue delete from destination repair",
                   "Queue delete from source repair"});
    compare.close();
  }

  // First start on a computer with no rclone anywhere: the window asks to
  // download it, and "Not now" leaves a hint instead of a silent window.
  void firstStartWithoutRcloneAsks() {
    const QString name =
        RcloneInstaller::BinaryName(RcloneInstaller::PlatformTag());
    if (QFileInfo::exists(QDir(RcloneInstaller::InstallDir()).filePath(name))) {
      QSKIP("An rclone sits beside this test, so there's nothing to ask.");
    }
    QDir(RcloneInstaller::FallbackDir()).removeRecursively();
    const QByteArray path = qgetenv("PATH");
    const QString rclone = GetRclone();
    auto restore = qScopeGuard([path, rclone] {
      qputenv("PATH", path);
      SetRclone(rclone);
    });
    // Only the folders holding an rclone go; Qt's own DLLs stay reachable.
    QStringList kept;
    for (const QString &dir :
         QString::fromLocal8Bit(path).split(QDir::listSeparator(),
                                            Qt::SkipEmptyParts)) {
      if (!QFileInfo::exists(QDir(dir).filePath(name))) {
        kept << dir;
      }
    }
    qputenv("PATH", kept.join(QDir::listSeparator()).toLocal8Bit());
    SetRclone(QString());
    GetSettings()->remove("Settings/rclone");
    QVERIFY(QStandardPaths::findExecutable("rclone").isEmpty());

    auto asked = std::make_shared<bool>(false);
    auto *poll = new QTimer(this);
    poll->setInterval(20);
    connect(poll, &QTimer::timeout, poll, [poll, asked]() {
      auto *box =
          qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
      // macOS doesn't give a message box a title. The buttons are this box's.
      bool offersDownload = false;
      if (box != nullptr) {
        for (QAbstractButton *button : box->buttons()) {
          offersDownload = offersDownload || button->text() == "Download rclone";
        }
      }
      if (box == nullptr ||
          (box->windowTitle() != "rclone not found" && !offersDownload)) {
        return;
      }
      for (QAbstractButton *button : box->buttons()) {
        if (button->text() == "Not now") {
          *asked = true;
          poll->stop();
          poll->deleteLater();
          button->click();
          return;
        }
      }
    });
    poll->start();

    MainWindow window(true);
    const auto statusSays = [&window](const QString &text) {
      for (QLabel *label : window.findChildren<QLabel *>()) {
        if (label->text().contains(text)) {
          return true;
        }
      }
      return false;
    };
    QTRY_VERIFY_WITH_TIMEOUT(statusSays("No rclone yet"), 10000);
    QVERIFY(*asked);
    QVERIFY(statusSays("Preferences can download it"));
    QVERIFY(GetSettings()->value("Settings/rclone").toString().isEmpty());
  }

  // A sync that only replaces a file deletes nothing, but the old copy goes
  // into --backup-dir, and rclone can count that move against --max-delete
  // on a remote that can't move files or when the backup already holds an
  // older copy. This local run finishes at any cap, so the summary says it
  // could stop. Run used to go straight through. Now the real dry run opens
  // the summary at a cap a move could trip, and Run goes straight through
  // at one it clears.
  void replaceOnlySyncWarnsAboutTheDeleteCap() {
    const QString rclone = FindRcloneForTests();
    if (rclone.isEmpty()) {
      QSKIP("Set RCLONE_BROWSER_TEST_RCLONE to run the preview.");
    }
    const QString previous = GetRclone();
    SetRclone(rclone);
    auto restore = qScopeGuard([previous] { SetRclone(previous); });

    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QDir dir(root.path());
    QVERIFY(dir.mkpath("src") && dir.mkpath("dst"));
    const auto write = [](const QDir &in, const QString &name,
                          const QByteArray &data) {
      QFile file(in.filePath(name));
      return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
    };
    QVERIFY(write(dir, "src/a.txt", "new contents"));
    QVERIFY(write(dir, "dst/a.txt", "old"));

    struct Outcome {
      bool accepted = false;
      QString title;
      QStringList labels;
    };
    const auto runIn = [&](const QDir &at, int cap, Outcome &outcome) {
      TransferDialog dialog(false, false, "remote", QDir(), true);
      dialog.findChild<QLineEdit *>("textSource")
          ->setText(QDir::toNativeSeparators(at.filePath("src")));
      dialog.findChild<QLineEdit *>("textDest")
          ->setText(QDir::toNativeSeparators(at.filePath("dst")));
      dialog.findChild<QRadioButton *>("rbSync")->setChecked(true);
      qobject_cast<QLineEdit *>(
          findAccessible(&dialog, "Backup directory pattern"))
          ->setText(QDir::toNativeSeparators(at.filePath("bk")));
      qobject_cast<QCheckBox *>(
          findAccessible(&dialog, "Cap how many files Sync deletes"))
          ->setChecked(true);
      qobject_cast<QSpinBox *>(
          findAccessible(&dialog, "Most files Sync may delete"))
          ->setValue(cap);

      QTimer poll;
      poll.setInterval(20);
      connect(&poll, &QTimer::timeout, &poll, [&]() {
        auto *summary = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (summary == nullptr || summary == &dialog) {
          return;
        }
        poll.stop();
        outcome.title = summary->windowTitle();
        for (QLabel *label : summary->findChildren<QLabel *>()) {
          outcome.labels << label->text();
        }
        for (QAbstractButton *button :
             summary->findChild<QDialogButtonBox *>()->buttons()) {
          if (button->text() == "Cancel") {
            button->click();
          }
        }
      });
      poll.start();
      connect(&dialog, &QDialog::accepted, &dialog,
              [&outcome]() { outcome.accepted = true; });
      QVERIFY(QMetaObject::invokeMethod(&dialog, "acceptWithDeletionPreview"));
      QTRY_VERIFY_WITH_TIMEOUT(outcome.accepted || !outcome.title.isEmpty(),
                               30000);
      // Cancel leaves the transfer dialog open, so nothing runs.
      QTest::qWait(50);
      if (!outcome.title.isEmpty()) {
        QVERIFY(!outcome.accepted);
      }
    };

    // One replaced file can count twice, so a cap of 0 or 1 could stop it.
    Outcome tight;
    runIn(dir, 0, tight);
    if (QTest::currentTestFailed()) {
      return;
    }
    QCOMPARE(tight.title,
             QString("Sync will move old copies of 1 file into the backup"));
    QVERIFY2(tight.labels.join('\n').contains(
                 "could stop at the delete cap of 0"),
             qPrintable(tight.labels.join('\n')));
    QVERIFY(QFileInfo::exists(dir.filePath("dst/a.txt")));
    QVERIFY(!QFileInfo::exists(dir.filePath("bk")));

    Outcome clear;
    runIn(dir, 2, clear);
    if (QTest::currentTestFailed()) {
      return;
    }
    QVERIFY2(clear.accepted && clear.title.isEmpty(), qPrintable(clear.title));

    // A.txt over a.txt, where file names ignore case, with an older a.txt
    // already in the backup. The dry run logs the old copy's move as a.txt
    // and the copy as A.txt, and the real run fails at a cap of 0 (measured
    // on v1.76.0), so the summary has to open there too.
    QTemporaryDir caseRoot;
    QVERIFY(caseRoot.isValid());
    const QDir caseDir(caseRoot.path());
    QVERIFY(caseDir.mkpath("src") && caseDir.mkpath("dst") &&
            caseDir.mkpath("bk"));
    QVERIFY(write(caseDir, "src/A.txt", "new contents"));
    QVERIFY(write(caseDir, "dst/a.txt", "old"));
    QVERIFY(write(caseDir, "bk/a.txt", "older"));
    Outcome caseOnly;
    runIn(caseDir, 0, caseOnly);
    if (QTest::currentTestFailed()) {
      return;
    }
    QCOMPARE(caseOnly.title,
             QString("Sync will move old copies of 1 file into the backup"));
    QVERIFY2(caseOnly.labels.join('\n').contains(
                 "could stop at the delete cap of 0"),
             qPrintable(caseOnly.labels.join('\n')));
    QVERIFY(QFileInfo::exists(caseDir.filePath("dst/a.txt")));
  }

  // rclone takes --delete-excluded with copy and move and deletes nothing
  // at the destination for it (measured on v1.76.1), so there is nothing to
  // preview. A sync does delete what the filters leave out.
  void deleteExcludedPreviewsOnlyASync() {
    const QString rclone = FindRcloneForTests();
    if (rclone.isEmpty()) {
      QSKIP("Set RCLONE_BROWSER_TEST_RCLONE to run the preview.");
    }
    const QString previous = GetRclone();
    SetRclone(rclone);
    auto restore = qScopeGuard([previous] { SetRclone(previous); });
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QDir dir(root.path());
    QVERIFY(dir.mkpath("src") && dir.mkpath("dst"));
    QVERIFY(writeFile(dir.filePath("dst/x.log"), "x"));

    for (const QString &mode : {QString("rbCopy"), QString("rbMove"),
                                QString("rbSync")}) {
      PreviewOutcome outcome;
      acceptTransfer(dir.filePath("src"), dir.filePath("dst"), mode, QString(),
                     true, outcome);
      if (QTest::currentTestFailed()) {
        return;
      }
      QVERIFY2(outcome.accepted == (mode != "rbSync"), qPrintable(mode));
      QCOMPARE(outcome.title, mode == "rbSync"
                                  ? QString("Sync will delete 1 file")
                                  : QString());
    }
  }

  // Move deletes the file it replaces before it moves the new one in, and
  // rclone counts that delete: `move --max-delete 0` over an existing file
  // exits 7 (measured on v1.76.1). Such a run used to start with no word
  // about it, and the cap's tooltip said only Sync deletes.
  void aMoveWithADeleteCapIsPreviewed() {
    const QString rclone = FindRcloneForTests();
    if (rclone.isEmpty()) {
      QSKIP("Set RCLONE_BROWSER_TEST_RCLONE to run the preview.");
    }
    const QString previous = GetRclone();
    SetRclone(rclone);
    auto restore = qScopeGuard([previous] { SetRclone(previous); });
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QDir dir(root.path());
    QVERIFY(dir.mkpath("src") && dir.mkpath("dst"));
    QVERIFY(writeFile(dir.filePath("src/a.txt"), "new contents"));
    QVERIFY(writeFile(dir.filePath("dst/a.txt"), "old"));

    PreviewOutcome outcome;
    acceptTransfer(dir.filePath("src"), dir.filePath("dst"), "rbMove",
                   "--max-delete 0", false, outcome);
    if (QTest::currentTestFailed()) {
      return;
    }
    QCOMPARE(outcome.title, QString("Move will move 1 file"));
    QVERIFY2(outcome.labels.join('\n').contains(
                 "could stop at the delete cap of 0"),
             qPrintable(outcome.labels.join('\n')));
    QVERIFY(QFileInfo::exists(dir.filePath("src/a.txt")));

    // Into a folder that isn't there yet it only renames, which no cap
    // counts, so it runs with no summary.
    PreviewOutcome renaming;
    acceptTransfer(dir.filePath("src"), dir.filePath("new"), "rbMove",
                   "--max-delete 0", false, renaming);
    if (QTest::currentTestFailed()) {
      return;
    }
    QVERIFY2(renaming.accepted && renaming.title.isEmpty(),
             qPrintable(renaming.title));

    TransferDialog dialog(false, false, "remote", QDir(), true);
    dialog.findChild<QRadioButton *>("rbMove")->setChecked(true);
    const QString tip =
        findAccessible(&dialog, "Cap how many files Sync deletes")->toolTip();
    QVERIFY2(!tip.contains("Only Sync deletes") && tip.contains("Move"),
             qPrintable(tip));
  }

  // A delete cap written in the remote's own section of rclone.conf. The
  // check lists both deletes instead of stopping at the first, and the
  // summary warns about the cap.
  void aCapInTheRemotesSectionReachesTheSummary() {
    const QString rclone = FindRcloneForTests();
    if (rclone.isEmpty()) {
      QSKIP("Set RCLONE_BROWSER_TEST_RCLONE to run the preview.");
    }
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QDir dir(root.path());
    QVERIFY(dir.mkpath("src") && dir.mkpath("dst"));
    QVERIFY(writeFile(dir.filePath("dst/a.txt"), "a") &&
            writeFile(dir.filePath("dst/b.txt"), "b"));
    QVERIFY(writeFile(dir.filePath("rclone.conf"),
                      "[capped]\ntype = alias\nremote = " +
                          dir.filePath("dst").toUtf8() +
                          "\nglobal.max_delete = 1\n"));
    const QString previous = GetRclone();
    SetRclone(rclone);
    auto restore = qScopeGuard([previous] { SetRclone(previous); });

    PreviewOutcome outcome;
    acceptTransfer(dir.filePath("src"), "capped:", "rbSync",
                   "--config \"" + dir.filePath("rclone.conf") + "\"", false,
                   outcome);
    if (QTest::currentTestFailed()) {
      return;
    }
    QCOMPARE(outcome.title, QString("Sync will delete 2 files"));
    QVERIFY2(outcome.labels.join('\n').contains("The delete cap is 1"),
             qPrintable(outcome.labels.join('\n')));
  }

  // A Copy whose destination's section holds the only delete cap. Replacing
  // a file whose older copy is in the backup deletes that copy, and
  // `copy --backup-dir` stopped at the section's cap of 0 (measured on
  // v1.76.1). The check used to look for a cap only in the options.
  void aCopyWithACapInTheSectionIsPreviewed() {
    const QString rclone = FindRcloneForTests();
    if (rclone.isEmpty()) {
      QSKIP("Set RCLONE_BROWSER_TEST_RCLONE to run the preview.");
    }
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const QDir dir(root.path());
    QVERIFY(dir.mkpath("src") && dir.mkpath("dst") && dir.mkpath("bak"));
    QVERIFY(writeFile(dir.filePath("src/a.txt"), "new contents") &&
            writeFile(dir.filePath("dst/a.txt"), "old") &&
            writeFile(dir.filePath("bak/a.txt"), "older"));
    QVERIFY(writeFile(dir.filePath("rclone.conf"),
                      "[capped]\ntype = alias\nremote = " +
                          dir.filePath("dst").toUtf8() +
                          "\nglobal.max_delete = 0\n"));
    const QString previous = GetRclone();
    SetRclone(rclone);
    auto restore = qScopeGuard([previous] { SetRclone(previous); });

    PreviewOutcome outcome;
    acceptTransfer(dir.filePath("src"), "capped:", "rbCopy",
                   "--config \"" + dir.filePath("rclone.conf") +
                       "\" --backup-dir \"" + dir.filePath("bak") + "\"",
                   false, outcome);
    if (QTest::currentTestFailed()) {
      return;
    }
    QVERIFY2(!outcome.accepted && !outcome.title.isEmpty(),
             "the copy ran with no check");
    QVERIFY2(outcome.labels.join('\n').contains("cap of 0"),
             qPrintable(outcome.labels.join('\n')));
    QVERIFY(QFileInfo::exists(dir.filePath("bak/a.txt")));
  }
};

QTEST_MAIN(AccessibilitySmokeTest)
#include "accessibility_smoke_test.moc"
