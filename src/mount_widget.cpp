#include "mount_widget.h"
#include "interface_polish.h"
#include "rclone_capabilities.h"
#include "shell_quote.h"
#include "utils.h"
#include "vfs_upload_state.h"

MountWidget::MountWidget(QProcess *process, const QString &remote,
                         const QString &folder, const QString &rcAddr,
                         const QString &rcUser, const QString &rcPass,
                         bool keepMounted, QWidget *parent)
    : QWidget(parent), mProcess(process), mRcAddr(rcAddr), mRcUser(rcUser),
      mRcPass(rcPass) {
  ui.setupUi(this);
  ui.verticalLayout->setContentsMargins(0, 0, 0, 0);
  ui.verticalLayout->setSpacing(0);
  ui.horizontalLayout->setContentsMargins(12, 10, 12, 10);
  ui.horizontalLayout->setSpacing(8);
  ui.gridLayout_2->setContentsMargins(12, 10, 12, 12);
  ui.gridLayout_2->setHorizontalSpacing(10);
  ui.gridLayout_2->setVerticalSpacing(6);
  ui.showDetails->setStyleSheet(QString());
  ui.showOutput->setStyleSheet(QString());
  ui.copy->setStyleSheet(QString());
  ui.cancel->setStyleSheet(QString());
  UiPolish::SetCard(this);
  UiPolish::SetToolbarSurface(ui.widget);
  UiPolish::SetDisclosureButton(ui.showDetails, "Show mount details");
  UiPolish::SetDisclosureButton(ui.showOutput, "Show mount output");
  UiPolish::SetPathField(ui.remote, "Mounted remote");
  UiPolish::SetPathField(ui.folder, "Local mount point");

  ui.remote->setText(remote);
  ui.remote->setToolTip(remote);
  ui.folder->setText(folder);
  ui.folder->setToolTip(folder);
  ui.info->setTextFormat(Qt::PlainText);
  ui.info->setText(QString("%1 on %2").arg(remote).arg(folder));
  ui.info->setToolTip(ui.info->text());
  ui.info->setMinimumWidth(0);
  ui.info->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  ui.keepMounted->setChecked(keepMounted);
  ui.keepMounted->setAccessibleName("Keep mounted");

  ui.details->setVisible(false);

  UiPolish::SetOutputView(ui.output);
  ui.output->setVisible(false);
  // long-lived mounts can log indefinitely - bound memory growth
  ui.output->setMaximumBlockCount(10000);

  QObject::connect(
      ui.showDetails, &QToolButton::toggled, this, [=](bool checked) {
        ui.details->setVisible(checked);
        ui.showDetails->setArrowType(checked ? Qt::DownArrow : Qt::RightArrow);
      });

  QObject::connect(
      ui.showOutput, &QToolButton::toggled, this, [=](bool checked) {
        ui.output->setVisible(checked);
        ui.showOutput->setArrowType(checked ? Qt::DownArrow : Qt::RightArrow);
      });

  ui.copy->setIcon(
      QApplication::style()->standardIcon(QStyle::SP_FileLinkIcon));
  UiPolish::SetCompactToolButton(
      ui.copy, "Copy mount command",
      QString("Copy the rclone mount command to the clipboard, quoted for %1.")
          .arg(ShellQuote::Name(ShellQuote::Native())));

  QObject::connect(ui.copy, &QToolButton::clicked, this, [=]() {
    QStringList command;
    command << QDir::toNativeSeparators(mProcess->program());
    command << mProcess->arguments();
    QGuiApplication::clipboard()->setText(
        ShellQuote::CommandLine(command, ShellQuote::Native()));
  });

  ui.cancel->setIcon(
      QApplication::style()->standardIcon(QStyle::SP_DialogCloseButton));
  UiPolish::SetCompactToolButton(ui.cancel, "Unmount",
                                 "Unmount this remote.");

  QObject::connect(ui.cancel, &QToolButton::clicked, this, [=]() {
    if (mRunning) {
      cancel();
    } else {
      emit closed();
    }
  });

  QObject::connect(mProcess, &QProcess::readyRead, this, [=]() {
    while (mProcess->canReadLine()) {
      QString line = QString::fromUtf8(mProcess->readLine().trimmed());
      ui.output->appendPlainText(line);
      Diagnostics::appendLog("mount", line);
    }
  });

  QObject::connect(mProcess,
                   static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                       &QProcess::finished),
                   this, [=](int status, QProcess::ExitStatus exitStatus) {
                     mHealthTimer->stop();
                     mProcess->deleteLater();
                     mRunning = false;
                     if (mVfsTimer) {
                       mVfsTimer->stop();
                       mRefreshListing->setEnabled(false);
                     }
                     ui.cancel->setEnabled(true);
                     UiPolish::SetCompactToolButton(
                         ui.cancel, "Close mount card",
                         "Remove this mount from the jobs list.");
                     const bool cleanExit =
                         status == 0 && exitStatus == QProcess::NormalExit;
                     if (cleanExit) {
                       UiPolish::SetStatus(ui.showDetails, "idle",
                                           "Unmounted");
                     } else {
                       UiPolish::SetStatus(ui.showDetails, "error",
                                           "Needs attention");
                       ui.showDetails->setChecked(true);
                       ui.showOutput->setChecked(true);
                     }
                     emit finished();
                     emit stopped(mUserRequestedUnmount, cleanExit);
                   });

  mHealthTimer = new QTimer(this);
  mHealthTimer->setInterval(60000);
  mHealthTimer->setSingleShot(false);
  QObject::connect(mHealthTimer, &QTimer::timeout, this,
                   &MountWidget::startHealthProbe);
  // The mount needs time to establish its filesystem before the first probe.
  QTimer::singleShot(15000, this, &MountWidget::startHealthProbe);
  mHealthTimer->start();

  // The mount's rc (Windows has one) tells what's still waiting to upload
  // and how big the cache is, and can re-read the remote's folders.
  if (!mRcAddr.isEmpty()) {
    auto *cacheLabel = new QLabel("Cache:", ui.details);
    mVfsStatus = new QLabel("Open the details to read the cache.", ui.details);
    mVfsStatus->setTextFormat(Qt::PlainText);
    mVfsStatus->setWordWrap(true);
    mVfsStatus->setAccessibleName("VFS cache status");
    mRefreshListing = new QToolButton(ui.details);
    mRefreshListing->setText("Refresh listing");
    mRefreshListing->setToolButtonStyle(Qt::ToolButtonTextOnly);
    mRefreshListing->setAccessibleName("Refresh listing");
    mRefreshListing->setToolTip(
        "Re-read every folder of the remote now (rclone vfs/refresh), so "
        "the first look at a big folder isn't slow and changes made "
        "elsewhere show up.");
    // The output toggle and view move down a row to make room.
    ui.gridLayout_2->removeWidget(ui.showOutput);
    ui.gridLayout_2->removeWidget(ui.output);
    ui.gridLayout_2->addWidget(cacheLabel, 2, 0);
    ui.gridLayout_2->addWidget(mVfsStatus, 2, 1);
    ui.gridLayout_2->addWidget(mRefreshListing, 2, 2);
    ui.gridLayout_2->addWidget(ui.showOutput, 3, 0, 1, 2);
    ui.gridLayout_2->addWidget(ui.output, 4, 0, 1, 3);
    QObject::connect(mRefreshListing, &QToolButton::clicked, this,
                     &MountWidget::refreshListing);
    mVfsTimer = new QTimer(this);
    mVfsTimer->setInterval(10000);
    QObject::connect(mVfsTimer, &QTimer::timeout, this,
                     &MountWidget::showVfsCache);
    // Read only while the line can be seen: each read is two rclone calls.
    QObject::connect(ui.showDetails, &QToolButton::toggled, this,
                     [this](bool open) {
                       if (open && mRunning) {
                         showVfsCache();
                         mVfsTimer->start();
                       } else {
                         mVfsTimer->stop();
                       }
                     });
  }

  UiPolish::SetStatus(ui.showDetails, "success", "Mounted");
}

MountWidget::~MountWidget() {}

bool MountWidget::keepMounted() const { return ui.keepMounted->isChecked(); }

bool MountWidget::remountRequested() const { return mRemountRequested; }

void MountWidget::addNote(const QString &text) {
  auto *note = findChild<QLabel *>("backendNote");
  if (!note) {
    note = new QLabel(this);
    note->setObjectName("backendNote");
    note->setWordWrap(true);
    note->setTextFormat(Qt::PlainText);
    if (layout()) {
      layout()->addWidget(note);
    }
  }
  note->setText(text);
  note->setAccessibleName(text);
}

QString MountWidget::lastOutputLine() const {
  const QStringList lines =
      ui.output->toPlainText().split('\n', Qt::SkipEmptyParts);
  return lines.isEmpty() ? QString() : lines.last().trimmed();
}

QString MountWidget::label() const { return ui.info->text(); }

bool MountWidget::takeScheduledRemount() {
  if (!mRemountScheduled) {
    return false;
  }
  mRemountScheduled = false;
  UiPolish::SetStatus(ui.showDetails, "idle", "Unmounted");
  return true;
}

void MountWidget::setRemountScheduled(int delayMs, int attempt) {
  mRemountScheduled = true;
  ui.keepMounted->setEnabled(false);
  UiPolish::SetStatus(
      ui.showDetails, "warning",
      QString("Remounting in %1 s").arg((delayMs + 999) / 1000));
  ui.showDetails->setChecked(true);
  ui.showOutput->setChecked(true);
  ui.output->appendPlainText(
      QString("Mount stopped unexpectedly; automatic remount attempt %1 is "
              "scheduled in %2 seconds.")
          .arg(attempt)
          .arg((delayMs + 999) / 1000));
}

void MountWidget::startHealthProbe() {
  if (!mRunning || mHealthProbeInFlight ||
      mProcess->state() != QProcess::Running) {
    return;
  }

  mHealthProbeInFlight = true;
  const QString folder = ui.folder->text();
  QPointer<MountWidget> widgetGuard(this);
  QCoreApplication *application = QCoreApplication::instance();
  QThread *thread = QThread::create(
      [widgetGuard, application, folder]() {
        const MountHealthProbeResult result = ProbeMountPoint(folder);
        if (!application) {
          return;
        }
        QMetaObject::invokeMethod(
            application,
            [widgetGuard, result]() {
              if (widgetGuard) {
                widgetGuard->finishHealthProbe(result);
              }
            },
            Qt::QueuedConnection);
      });
  QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
  thread->start();
}

void MountWidget::finishHealthProbe(const MountHealthProbeResult &result) {
  mHealthProbeInFlight = false;
  if (result.healthy) {
    mHealthFailures = 0;
    return;
  }

  ++mHealthFailures;
  if (mHealthFailures < 2 || mStaleNotified || !mRunning) {
    return;
  }

  mStaleNotified = true;
  ui.output->appendPlainText("Mount health probe failed: " + result.detail);
  UiPolish::SetStatus(ui.showDetails, "warning", "Mount needs attention");
  ui.showDetails->setChecked(true);
  ui.showOutput->setChecked(true);
  emit staleDetected(result.detail);
}

QString MountWidget::rcAddr() const {
  if (!mRcAddr.isEmpty()) {
    return mRcAddr;
  }
  return "localhost:" + QString::number(GetRcMountPort(ui.folder->text()));
}

void MountWidget::runRcCommandAsync(const QString &command,
                                    RcCommandCallback callback,
                                    const QStringList &params, int timeoutMs) {
  auto *process = new QProcess(this);
  process->setProperty("rcCommandFinished", false);

  QStringList args;
  args << "rc" << command << params << "--rc-addr" << rcAddr();

  auto complete = [process, callback = std::move(callback)](
                      bool success, const QByteArray &output,
                      const QString &error) mutable {
    if (process->property("rcCommandFinished").toBool()) {
      return;
    }
    process->setProperty("rcCommandFinished", true);
    if (callback) {
      callback(success, output, error);
    }
    process->deleteLater();
  };

  QObject::connect(
      process,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      process, [process, complete](int exitCode,
                                   QProcess::ExitStatus exitStatus) mutable {
        const QByteArray output = process->readAllStandardOutput();
        const QString detail =
            QString::fromUtf8(process->readAllStandardError()).trimmed();
        const bool success = exitStatus == QProcess::NormalExit &&
                             exitCode == 0;
        complete(success, output,
                 success ? QString()
                         : (detail.isEmpty()
                                ? QString("rclone rc exited with code %1")
                                      .arg(exitCode)
                                : detail));
      });
  QObject::connect(process, &QProcess::errorOccurred, process,
                   [complete](QProcess::ProcessError error) mutable {
                     if (error == QProcess::FailedToStart) {
                       complete(false, QByteArray(),
                                QStringLiteral("failed to start rclone rc"));
                     }
                   });
  QTimer::singleShot(timeoutMs, process, [process, complete]() mutable {
    if (process->state() != QProcess::NotRunning) {
      process->kill();
      complete(false, QByteArray(), QStringLiteral("rclone rc timed out"));
    }
  });

  UseRclonePassword(process);
  if (!mRcUser.isEmpty()) {
    UseRcCredentials(process, mRcUser, mRcPass);
  }
  process->start(GetRclone(), args, QIODevice::ReadOnly);
}

void MountWidget::readVfsCache(VfsReadCallback callback) {
  const QPointer<MountWidget> self(this);
  runRcCommandAsync(
      "vfs/stats", [self, callback](bool statsOk, const QByteArray &stats,
                                    const QString &statsError) {
        if (!self) {
          return;
        }
        VfsCacheReading reading;
        VfsUploadState fromStats;
        QString error = statsError;
        if (statsOk) {
          reading.cacheBytes = ParseVfsCacheBytes(stats);
          fromStats = ParseVfsStatsUploadState(stats);
          if (!fromStats.valid) {
            error = fromStats.error;
          }
        }
        self->runRcCommandAsync(
            "vfs/queue",
            [self, callback, reading, fromStats,
             error](bool queueOk, const QByteArray &queue,
                    const QString &queueError) mutable {
              if (!self) {
                return;
              }
              VfsUploadState fromQueue;
              if (queueOk) {
                fromQueue = ParseVfsQueueState(queue);
              }
              // The queue has each file's size, so it wins when it answers.
              if (fromQueue.valid) {
                reading.pending = fromQueue;
                error.clear();
              } else if (fromStats.valid) {
                reading.pending = fromStats;
                error.clear();
              } else if (error.isEmpty()) {
                error = queueOk ? fromQueue.error : queueError;
              }
              callback(reading, error);
            });
      });
}

void MountWidget::showVfsCache() {
  if (!mVfsStatus || !mRunning || mVfsReadInFlight || mRefreshing) {
    return;
  }
  mVfsReadInFlight = true;
  readVfsCache([this](const VfsCacheReading &reading, const QString &error) {
    mVfsReadInFlight = false;
    if (mRefreshing) {
      return;
    }
    mVfsStatus->setText(error.isEmpty()
                            ? DescribeVfsCache(reading)
                            : QString("Couldn't read the cache: %1").arg(error));
  });
}

void MountWidget::refreshListing() {
  if (!mRunning || mRefreshing) {
    return;
  }
  mRefreshing = true;
  mRefreshListing->setEnabled(false);
  mVfsStatus->setText("Re-reading every folder of the remote…");
  const QPointer<MountWidget> self(this);
  runRcCommandAsync(
      "vfs/refresh",
      [self](bool ok, const QByteArray &output, const QString &error) {
        if (!self) {
          return;
        }
        const qint64 jobId = ok ? ParseRcJobId(output) : -1;
        if (jobId < 0) {
          self->finishRefresh(
              QString("The listing wasn't refreshed: %1")
                  .arg(ok ? QString("rclone didn't start it.") : error));
          return;
        }
        self->pollRefresh(jobId);
      },
      VfsRefreshParams());
}

void MountWidget::pollRefresh(qint64 jobId) {
  const QPointer<MountWidget> self(this);
  QTimer::singleShot(1000, this, [self, jobId]() {
    if (!self) {
      return;
    }
    if (!self->mRunning) {
      self->finishRefresh(QString());
      return;
    }
    self->runRcCommandAsync(
        "job/status",
        [self, jobId](bool ok, const QByteArray &output,
                      const QString &error) {
          if (!self) {
            return;
          }
          const RcJobStatus status =
              ok ? ParseRcJobStatus(output) : RcJobStatus();
          if (!status.valid) {
            self->finishRefresh(
                QString("Couldn't tell whether the refresh finished: %1")
                    .arg(ok ? QString("rclone gave no job status.") : error));
            return;
          }
          if (!status.finished) {
            self->pollRefresh(jobId);
            return;
          }
          self->finishRefresh(
              status.success
                  ? QString("Listing refreshed in %1 s.")
                        .arg(qMax(1, qRound(status.seconds)))
                  : QString("The listing wasn't refreshed: %1")
                        .arg(status.error));
        },
        {QString("jobid=%1").arg(jobId)});
  });
}

void MountWidget::finishRefresh(const QString &result) {
  mRefreshing = false;
  mRefreshListing->setEnabled(mRunning);
  if (!result.isEmpty()) {
    // It stays until the next read puts the cache line back.
    mVfsStatus->setText(result);
    ui.output->appendPlainText(result);
  }
}

void MountWidget::confirmNoPendingVfsUploads(std::function<void(bool)> callback) {
  readVfsCache([this, callback = std::move(callback)](
                   const VfsCacheReading &reading, const QString &error) {
    if (!error.isEmpty() || !reading.pending.valid) {
      const int button = QMessageBox::warning(
          this, "Unmount",
          QString("Rclone Browser NG could not check whether the VFS cache has "
                  "pending uploads.\n\n%1\n\nUnmount anyway?")
              .arg(error.isEmpty() ? "The rc endpoint did not return usable data."
                                   : error),
          QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
      if (callback) {
        callback(button == QMessageBox::Yes);
      }
      return;
    }

    // The card's cache line and this question quote the same reading.
    if (mVfsStatus) {
      mVfsStatus->setText(DescribeVfsCache(reading));
    }
    if (!reading.pending.hasPendingUploads()) {
      if (callback) {
        callback(true);
      }
      return;
    }

    const QString cache =
        reading.cacheBytes < 0
            ? QString()
            : QString(" The cache holds %1 in all.")
                  .arg(FormatUploadByteSize(
                      static_cast<quint64>(reading.cacheBytes)));
    const int button = QMessageBox::warning(
        this, "Pending uploads",
        QString("The VFS cache still has %1 waiting to upload.%2\n\n"
                "Unmount anyway?")
            .arg(DescribePendingUploads(reading.pending), cache),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (callback) {
      callback(button == QMessageBox::Yes);
    }
  });
}

void MountWidget::readVfsUploads(UploadsCallback callback) {
  readVfsCache([callback = std::move(callback)](
                   const VfsCacheReading &reading, const QString &error) {
    callback(reading.pending, error);
  });
}

void MountWidget::runUnmountHelper(const QString &program,
                                   const QStringList &arguments) {
  // startDetached told us nothing: a umount that refused because the volume
  // was busy left the mount up with the card still saying "Unmounting".
  auto *process = new QProcess(this);
  process->setProcessChannelMode(QProcess::MergedChannels);

  QObject::connect(
      process, &QProcess::errorOccurred, this,
      [this, process, program](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) {
          return;
        }
        process->deleteLater();
        reportUnmountFailure(
            QString("%1 could not be started: %2")
                .arg(program, process->errorString()));
      });

  QObject::connect(
      process,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      this,
      [this, process, program](int exitCode, QProcess::ExitStatus status) {
        const QString output = QString::fromUtf8(process->readAll()).trimmed();
        process->deleteLater();
        if (status == QProcess::NormalExit && exitCode == 0) {
          return;
        }
        const QStringList lines = output.split(QChar(0x0a), Qt::SkipEmptyParts);
        const QString reason =
            lines.isEmpty() ? QString("no output") : lines.last().trimmed();
        reportUnmountFailure(QString("%1 exited %2: %3")
                                 .arg(program)
                                 .arg(exitCode)
                                 .arg(reason));
      });

  process->start(program, arguments, QIODevice::ReadOnly);
}

void MountWidget::reportUnmountFailure(const QString &reason) {
  // Stand the force-stop fallback down before anything else: the mount is
  // still up and must stay up.
  ++mUnmountAttempt;
  mStopping = false;
  mUserRequestedUnmount = false;
  mHealthTimer->start();
  ui.output->appendPlainText("Unmount failed: " + reason);
  UiPolish::SetStatus(ui.showDetails, "error", "Unmount failed");
  // Give the controls back rather than leaving the card stuck mid-unmount.
  // mStopping above is what makes a second Unmount click work; without it
  // cancel() returns early and the button does nothing.
  ui.keepMounted->setEnabled(true);
  ui.cancel->setEnabled(true);
  ui.cancel->setToolTip("Unmount this remote.");
  emit unmountFailed(reason);
}

void MountWidget::beginUnmount() {
  if (!mRunning || !mStopping) {
    return;
  }

  mUserRequestedUnmount = true;
  mHealthTimer->stop();
  ui.keepMounted->setEnabled(false);
  ui.cancel->setEnabled(false);
  ui.cancel->setToolTip("Unmounting...");
  UiPolish::SetStatus(ui.showDetails, "warning", "Unmounting");
  ui.output->appendPlainText("Unmount requested; stopping rclone mount...");

#if defined(Q_OS_MACOS) || defined(Q_OS_FREEBSD)
  runUnmountHelper("umount", QStringList() << ui.folder->text());
#elif defined(Q_OS_WIN32)
  auto *p = new QProcess();
  QStringList args;
  args << "rc";
  args << "core/quit";
  args << "--rc-addr" << rcAddr();
  QObject::connect(p,
                   static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                       &QProcess::finished),
                   p, &QObject::deleteLater);
  QObject::connect(p, &QProcess::errorOccurred, p, &QObject::deleteLater);
  UseRclonePassword(p);
  // authenticate with the per-mount credential the endpoint was started with
  UseRcCredentials(p, mRcUser, mRcPass);
  p->start(GetRclone(), args, QIODevice::ReadOnly);
#else
  runUnmountHelper("fusermount",
                   QStringList() << "-u" << ui.folder->text());
#endif

  // The fallback that force-stops rclone if the helper never takes effect.
  // It stands down when the helper reports a failure, because killing the
  // mount there would contradict the message telling the user it is still up
  // and would look like an unexpected drop to the auto-remount logic.
  const int attempt = ++mUnmountAttempt;
  QPointer<QProcess> processGuard(mProcess);
  QTimer::singleShot(10000, this, [this, processGuard, attempt]() {
    if (attempt != mUnmountAttempt || !mStopping) {
      return;
    }
    if (processGuard && processGuard->state() != QProcess::NotRunning) {
#if defined(Q_OS_WIN32)
      // rclone has no window, so terminate() would never reach it.
      processGuard->kill();
#else
      processGuard->terminate();
      QTimer::singleShot(5000, this, [this, processGuard, attempt]() {
        if (attempt != mUnmountAttempt || !mStopping) {
          return;
        }
        if (processGuard && processGuard->state() != QProcess::NotRunning) {
          processGuard->kill();
        }
      });
#endif
    }
  });
}

void MountWidget::cancel() {
  if (!mRunning) {
    return;
  }
  if (mStopping) {
    return;
  }

#if defined(Q_OS_WIN32)
  showCheckingUploads();
  confirmNoPendingVfsUploads([this](bool allowUnmount) {
    if (!mRunning) {
      return;
    }
    if (!allowUnmount) {
      stayMounted();
      return;
    }
    beginUnmount();
  });
  return;
#else
  mStopping = true;
  beginUnmount();
#endif
}

void MountWidget::showCheckingUploads() {
  mStopping = true;
  ui.keepMounted->setEnabled(false);
  ui.cancel->setEnabled(false);
  ui.cancel->setToolTip("Checking pending uploads...");
  UiPolish::SetStatus(ui.showDetails, "warning", "Checking uploads");
}

void MountWidget::stayMounted() {
  mRemountRequested = false;
  mStopping = false;
  ui.keepMounted->setEnabled(true);
  ui.cancel->setEnabled(true);
  UiPolish::SetCompactToolButton(ui.cancel, "Unmount", "Unmount this remote.");
  UiPolish::SetStatus(ui.showDetails, "success", "Mounted");
}

void MountWidget::unmountUnlessUploading(
    std::function<void(const QString &)> kept) {
  if (!mRunning || mStopping) {
    return;
  }
#if defined(Q_OS_WIN32)
  showCheckingUploads();
  readVfsUploads([this, kept](const VfsUploadState &state, const QString &) {
    if (!mRunning) {
      return;
    }
    if (state.valid && !state.hasPendingUploads()) {
      beginUnmount();
      return;
    }
    stayMounted();
    kept(!state.valid ? QString("couldn't check for uploads")
         : state.pendingFiles == 1
             ? QString("1 file still uploading")
             : QString("%1 files still uploading").arg(state.pendingFiles));
  });
#else
  // Mounts run without a remote control here, so there's nothing to ask, as
  // with the card's own Unmount.
  Q_UNUSED(kept);
  mStopping = true;
  beginUnmount();
#endif
}

void MountWidget::requestRemount() {
  if (!mRunning || mRemountRequested) {
    return;
  }
  mRemountRequested = true;
  cancel();
}
