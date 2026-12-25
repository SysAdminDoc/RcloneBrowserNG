#include "rc_job_widget.h"
#include "adaptive_bandwidth_driver.h"
#include "rclone_rc_engine.h"
#include "interface_polish.h"
#include "job_stats.h"
#include "rclone_capabilities.h"
#include "rc_job_result.h"
#include "rc_sync_request.h"
#include "rclone_exit_code.h"
#include "run_report.h"
#include "run_report_dialog.h"
#include "shell_quote.h"
#include "utils.h"

#include <limits>

RcJobWidget::RcJobWidget(RcloneRcEngine *engine, int jobId,
                         const QString &group, const QString &info,
                         const QStringList &displayArgs, const QString &source,
                         const QString &dest, QWidget *parent)
    : QWidget(parent), mEngine(engine), mJobId(jobId),
      mGroup(group.isEmpty() ? QString("job/%1").arg(jobId) : group),
      mDisplayArgs(displayArgs), mInfo(info), mSource(source), mDest(dest) {
  mStartedAt = QDateTime::currentDateTimeUtc();
  mAttemptClock.start();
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
  UiPolish::SetDisclosureButton(ui.showDetails, "Show transfer details");
  UiPolish::SetDisclosureButton(ui.showOutput, "Show transfer output");
  UiPolish::SetPathField(ui.source, "Transfer source");
  UiPolish::SetPathField(ui.dest, "Transfer destination");
  UiPolish::SetReadOnlyValue(ui.size, "Transferred size");
  UiPolish::SetReadOnlyValue(ui.elapsed, "Elapsed time");
  UiPolish::SetReadOnlyValue(ui.bandwidth, "Current bandwidth");
  UiPolish::SetReadOnlyValue(ui.transferred, "Transferred files");
  UiPolish::SetReadOnlyValue(ui.totalsize, "Total size");
  UiPolish::SetReadOnlyValue(ui.eta, "Remaining time");
  UiPolish::SetReadOnlyValue(ui.errors, "Transfer errors");
  UiPolish::SetReadOnlyValue(ui.checks, "Completed checks");

  ui.source->setText(source);
  ui.source->setToolTip(source);
  ui.dest->setText(dest);
  ui.dest->setToolTip(dest);
  ui.info->setTextFormat(Qt::PlainText);
  ui.info->setText(info);
  ui.info->setToolTip(info);
  ui.info->setMinimumWidth(0);
  ui.info->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  ui.info->setAccessibleName("Transfer summary");

  ui.details->setVisible(false);
  UiPolish::SetOutputView(ui.output);
  ui.output->setVisible(false);
  ui.output->setMaximumBlockCount(10000);
  ui.output->appendPlainText(QString("Started through rclone rc job %1.")
                                 .arg(jobId));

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

  ui.cancel->setIcon(
      QApplication::style()->standardIcon(QStyle::SP_DialogCloseButton));
  UiPolish::SetCompactToolButton(ui.cancel, "Cancel transfer",
                                 "Cancel this running transfer.");
  QObject::connect(ui.cancel, &QToolButton::clicked, this, [=]() {
    if (mRunning) {
      cancel();
    } else {
      emit closed();
    }
  });

  ui.copy->setIcon(
      QApplication::style()->standardIcon(QStyle::SP_FileLinkIcon));
  UiPolish::SetCompactToolButton(
      ui.copy, "Copy transfer command",
      QString("Copy the rclone rc command to the clipboard, quoted for %1.")
          .arg(ShellQuote::Name(ShellQuote::Native())));
  QObject::connect(ui.copy, &QToolButton::clicked, this, [=]() {
    QGuiApplication::clipboard()->setText(
        ShellQuote::CommandLine(mDisplayArgs, ShellQuote::Native()));
  });

  buildBandwidthControl();

  QObject::connect(&mPollTimer, &QTimer::timeout, this, &RcJobWidget::poll);
  mPollTimer.start(1000);

  ui.showDetails->setProperty("announceAs", mInfo);
  UiPolish::SetStatus(ui.showDetails, "running", "Running");
  poll();
}

RcJobWidget::~RcJobWidget() {}

void RcJobWidget::showDetails() { ui.showDetails->setChecked(true); }

void RcJobWidget::buildBandwidthControl() {
  // Only jobs running through the daemon can be retuned while they run. A
  // process-backed transfer is a plain rclone with its limit fixed on the
  // command line, and JobWidget has no equivalent of this for that reason.
  auto *panel = new QWidget(this);
  panel->setObjectName("bandwidthPanel");
  auto *lines = new QVBoxLayout(panel);
  lines->setContentsMargins(0, 0, 0, 0);
  lines->setSpacing(4);

  auto *row = new QWidget(panel);
  row->setObjectName("bandwidthRow");
  auto *layout = new QHBoxLayout(row);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(6);

  auto *label = new QLabel("Bandwidth:", row);
  mBandwidth = new QLineEdit(row);
  mBandwidth->setObjectName("bandwidthLimit");
  mBandwidth->setAccessibleName("Bandwidth limit");
  mBandwidth->setPlaceholderText("off");
  mBandwidth->setMaximumWidth(120);
  mBandwidth->setToolTip(
      "Rate for all transfers running through the remote control daemon, "
      "in the same form as --bwlimit: 1M, 512k, 10M:1M for upload:download, "
      "or off. This is shared, not per transfer.");

  mBandwidthApply = new QPushButton("Apply", row);
  mBandwidthApply->setObjectName("bandwidthApply");
  mBandwidthApply->setAccessibleName("Apply bandwidth limit");

  mBandwidthNote = new QLabel(row);
  mBandwidthNote->setObjectName("bandwidthNote");
  mBandwidthNote->setTextFormat(Qt::PlainText);
  UiPolish::SetMuted(mBandwidthNote);

  layout->addWidget(label);
  layout->addWidget(mBandwidth);
  layout->addWidget(mBandwidthApply);
  layout->addWidget(mBandwidthNote);
  layout->addStretch();

  auto *adaptiveRow = new QWidget(panel);
  adaptiveRow->setObjectName("adaptiveBandwidthRow");
  auto *adaptiveLayout = new QHBoxLayout(adaptiveRow);
  adaptiveLayout->setContentsMargins(0, 0, 0, 0);
  adaptiveLayout->setSpacing(6);
  mAdaptive = new QCheckBox("Slow down while other apps use the network, to",
                            adaptiveRow);
  mAdaptive->setObjectName("adaptiveBandwidth");
  mAdaptive->setAccessibleName("Slow down while other apps use the network");
  mAdaptive->setToolTip(
      "Watches the computer's network traffic. While other apps use the "
      "network, transfers on this daemon drop to the rate on the right. "
      "When they stop, the limit above comes back.");
  mAdaptiveFloor = new QLineEdit(adaptiveRow);
  mAdaptiveFloor->setObjectName("adaptiveBandwidthFloor");
  mAdaptiveFloor->setAccessibleName("Rate while other apps use the network");
  mAdaptiveFloor->setPlaceholderText("1M");
  mAdaptiveFloor->setMaximumWidth(120);
  mAdaptiveFloor->setToolTip("Same form as the bandwidth limit, such as 1M "
                             "or 512k.");
  mAdaptiveFloor->setText(
      GetSettings()->value("Settings/adaptiveBandwidthFloor").toString());
  adaptiveLayout->addWidget(mAdaptive);
  adaptiveLayout->addWidget(mAdaptiveFloor);
  adaptiveLayout->addStretch();

  lines->addWidget(row);
  lines->addWidget(adaptiveRow);

  // Row 5 columns 0 and 1 hold Show Output; the rest of that row is free.
  // gridLayout_2 is a QGridLayout in the .ui and is used as one here, rather
  // than cast to something it is not.
  ui.gridLayout_2->addWidget(panel, 5, 2, 1, 6);

  QObject::connect(mBandwidthApply, &QPushButton::clicked, this,
                   &RcJobWidget::applyBandwidthLimit);
  QObject::connect(mBandwidth, &QLineEdit::returnPressed, this,
                   &RcJobWidget::applyBandwidthLimit);
  QObject::connect(mAdaptiveFloor, &QLineEdit::returnPressed, this,
                   &RcJobWidget::applyBandwidthLimit);
  QObject::connect(mAdaptive, &QCheckBox::toggled, this,
                   &RcJobWidget::setAdaptive);

  // The daemon's limit and its adaptive mode are shared by every card on it,
  // so a card opened while adaptive mode runs picks up that state.
  mAdaptiveDriver = AdaptiveBandwidthDriver::forEngine(mEngine);
  QObject::connect(mAdaptiveDriver, &AdaptiveBandwidthDriver::stateChanged,
                   this, &RcJobWidget::showAdaptiveState);
  if (mAdaptiveDriver->isActive()) {
    mBandwidth->setText(mAdaptiveDriver->ceiling() == QLatin1String("off")
                            ? QString()
                            : mAdaptiveDriver->ceiling());
    mAdaptiveFloor->setText(mAdaptiveDriver->floor());
    showAdaptiveState();
    return;
  }

  // Show what the daemon currently has rather than an empty box.
  mEngine->bandwidthLimit(
      QString(), this,
      [this](const QJsonObject &response, const QString &error) {
        showBandwidthLimit(response, error);
      });
}

QString RcJobWidget::floorRate() const {
  const QString rate = mAdaptiveFloor->text().trimmed();
  return rate.isEmpty() ? mAdaptiveFloor->placeholderText() : rate;
}

void RcJobWidget::setAdaptive(bool on) {
  if (!on) {
    mAdaptiveDriver->stop();
    return;
  }
  QString ceiling = mBandwidth->text().trimmed();
  if (ceiling.isEmpty()) {
    ceiling = QStringLiteral("off");
  }
  GetSettings()->setValue("Settings/adaptiveBandwidthFloor",
                          mAdaptiveFloor->text().trimmed());
  mAdaptiveDriver->start(ceiling, floorRate());
}

void RcJobWidget::showAdaptiveState() {
  {
    const QSignalBlocker blocker(mAdaptive);
    mAdaptive->setChecked(mAdaptiveDriver->isActive());
  }
  if (!mAdaptiveDriver->isActive()) {
    if (!mAdaptiveDriver->problem().isEmpty()) {
      mBandwidthNote->setText(mAdaptiveDriver->problem());
      UiPolish::SetNotice(mBandwidthNote, mAdaptiveDriver->problem());
      return;
    }
    // Adaptive mode put the ceiling back, so show the daemon's own answer.
    mEngine->bandwidthLimit(
        QString(), this,
        [this](const QJsonObject &response, const QString &error) {
          showBandwidthLimit(response, error);
        });
    return;
  }
  const QString ceiling = mAdaptiveDriver->ceiling() == QLatin1String("off")
                              ? QString("no limit")
                              : mAdaptiveDriver->ceiling();
  mBandwidthNote->setText(
      mAdaptiveDriver->isThrottled()
          ? QString("Other apps are using the network, so every transfer on "
                    "this daemon is held to %1.")
                .arg(mAdaptiveDriver->floor())
          : QString("%1 while the network is free, %2 while other apps use "
                    "it.")
                .arg(ceiling, mAdaptiveDriver->floor()));
  UiPolish::SetMuted(mBandwidthNote);
}

void RcJobWidget::applyBandwidthLimit() {
  if (!mBandwidth) {
    return;
  }
  QString rate = mBandwidth->text().trimmed();
  if (rate.isEmpty()) {
    rate = QStringLiteral("off");
  }
  if (mAdaptiveDriver && mAdaptiveDriver->isActive()) {
    // The daemon holds the floor while other apps are busy, so the new
    // ceiling goes to the driver, which applies it once the network is free.
    GetSettings()->setValue("Settings/adaptiveBandwidthFloor",
                            mAdaptiveFloor->text().trimmed());
    mAdaptiveDriver->setFloor(floorRate());
    mAdaptiveDriver->setCeiling(rate);
    return;
  }
  mBandwidthApply->setEnabled(false);
  mBandwidthNote->setText("Applying...");
  UiPolish::SetMuted(mBandwidthNote);

  mEngine->bandwidthLimit(
      rate, this, [this](const QJsonObject &response, const QString &error) {
        showBandwidthLimit(response, error);
      });
}

void RcJobWidget::showBandwidthLimit(const QJsonObject &response,
                                     const QString &error) {
  if (!mBandwidth) {
    return;
  }
  mBandwidthApply->setEnabled(true);
  if (!error.isEmpty()) {
    mBandwidthNote->setText(error);
    UiPolish::SetNotice(mBandwidthNote, error);
    Diagnostics::appendLog("rc-job", error);
    return;
  }

  // rclone rewrites what it was given, so "1M" comes back as "1Mi". Showing
  // the daemon's own answer is the only way the field can be trusted.
  const QString rate = response.value("rate").toString();
  mBandwidth->setText(rate == QLatin1String("off") ? QString() : rate);
  mBandwidthNote->setText(rate == QLatin1String("off")
                              ? QString("No limit, shared by every transfer "
                                        "on this daemon.")
                              : QString("%1 shared by every transfer on this "
                                        "daemon.")
                                    .arg(rate));
  UiPolish::SetMuted(mBandwidthNote);
}

void RcJobWidget::poll() {
  if (mPollInFlight || !mRunning) {
    return;
  }
  mPollInFlight = true;

  readGroup(
      [this](const QJsonObject &stats, const QString &statsError) {
        if (statsError.isEmpty()) {
          applyStats(stats);
        }

        mEngine->jobStatus(
            mJobId, this,
            [this](const QJsonObject &status, const QString &error) {
              mPollInFlight = false;
              if (!error.isEmpty()) {
                ui.output->appendPlainText(error);
                Diagnostics::appendLog("rc-job", error);
                return;
              }
              if (status.value("finished").toBool()) {
                // Cancel has nothing left to stop from here on, so a click
                // during the final stats read can't relabel the result. It
                // still keeps a failed attempt from being tried again.
                mJobEnded = true;
                // The job's own time, which ends where the job did, however
                // late this poll came.
                const double duration = status.value("duration").toDouble(-1);
                mElapsedDone += duration >= 0
                                    ? duration
                                    : mAttemptClock.elapsed() / 1000.0;
                mJobEndTime = status.value("endTime").toString();
                showElapsed();
                // A task with its own --log-file sends the child's whole
                // log there, and core/command hands back nothing to read
                // the exit code from (measured on v1.76.1).
                bool logUnreadable = false;
                const QJsonObject answer = RcJobResult::WithChildLog(
                    status, mLogFile, mLogFileOffset, &logUnreadable);
                const RcJobResult::Result result =
                    RcJobResult::Read(answer, mBatchLabels);
                if (logUnreadable) {
                  ui.output->appendPlainText(
                      QString("This run wrote its log to its own --log-file "
                              "(%1), which this app can't read from here, "
                              "so the exit code below comes from a run with "
                              "no log.")
                          .arg(mLogFile));
                }
                // One append: a long run's log line by line stalls the window.
                if (!result.output.isEmpty()) {
                  ui.output->appendPlainText(result.output.join(QChar('\n')));
                }
                for (const QString &line : result.problems) {
                  Diagnostics::appendLog("rc-job", line);
                }
                noteDeleteCap(result.deleteCapLine);
                mFromCommand = result.fromCommand;
                mBisyncRan = status.value("output").toObject().contains(
                    QLatin1String("session"));
                mNeedsResync = RcJobResult::BisyncNeedsResync(answer);
                // A bisync's log: sync/bisync's "output" text, or a
                // core/command child's "result".
                if (!RcSyncRequest::IsDryRun(mHistoryArgs)) {
                  const QJsonObject output =
                      status.value("output").toObject();
                  mConflicts = BisyncConflicts::Parse(
                      output.value(output.contains(QLatin1String("result"))
                                       ? QLatin1String("result")
                                       : QLatin1String("output"))
                          .toString());
                }
                keepReport(status);
                const bool success = result.success;
                const QString jobError = result.error;
                const int exitCode = result.exitCode;
                // A limit stop reads as a success with no error, yet it's the
                // error the job returned.
                const QString returned = status.value("error").toString();
                // rclone can record lastError, and count the last transfers,
                // after the stats read at the top of this poll and before
                // the job reports finished. Read them once more so a
                // --max-delete stop is never missed and the transfer count
                // is final. Polling stays held off until finish().
                mPollInFlight = true;
                readGroup(
                    [this, success, jobError, exitCode,
                     returned](const QJsonObject &finalStats,
                               const QString &finalError) {
                      mPollInFlight = false;
                      const bool haveStats = finalError.isEmpty();
                      if (haveStats) {
                        applyStats(finalStats);
                        mFinalStats = true;
                      }
                      // A soft or cautious --max-transfer stop is the job's
                      // error only when the try had no plain one to return,
                      // yet rclone can have counted one it never returned
                      // (a destination file it couldn't hash, a modtime it
                      // couldn't set). cmd.Run retries any try whose group
                      // has a retry error, so the card does too. A flag an
                      // earlier try left in the group says nothing about
                      // this one (see raisedRetryFlag).
                      const bool retryableStop =
                          success && exitCode == 8 && haveStats &&
                          !finalStats.value("fatalError").toBool() &&
                          raisedRetryFlag(finalStats, returned);
                      // A try that returned nothing can still have counted
                      // errors of that kind with no limit in play. cmd.Run
                      // then takes the group's last error as the try's and
                      // retries or fails on it as on a returned one
                      // (cmd/cmd.go:256-259), so the run doesn't end at 0.
                      // cmd.Run always has its stats. When this read
                      // failed, the try's last live read stands in, since
                      // its errors can only have grown since.
                      const QJsonObject judged =
                          haveStats ? finalStats : mLiveStats;
                      const bool countedError =
                          success && exitCode == 0 && !judged.isEmpty() &&
                          !mRetryEndpoint.isEmpty() &&
                          judged.value("errors").toInt() > mErrorBase;
                      const QString tryError =
                          countedError
                              ? judged.value("lastError").toString()
                              : (retryableStop ? returned : jobError);
                      if ((!success || retryableStop || countedError) &&
                          retryAfterFailure(
                              countedError ? judged : finalStats,
                              haveStats || countedError, tryError,
                              retryableStop, countedError)) {
                        return;
                      }
                      const auto conclude = [this, success, jobError,
                                             exitCode, countedError, tryError,
                                             finalStats, haveStats,
                                             returned]() {
                        if (countedError) {
                          finish(false, tryError);
                          return;
                        }
                        // A success with an exit code is a limit stop (8 or
                        // 10). The 9 of --error-on-no-transfer comes later.
                        if (success && exitCode > 0) {
                          noteLimitStop(finalStats, haveStats, exitCode,
                                        returned);
                        } else if (success && mAttempt > 1 && !mFromCommand) {
                          // A core/command child logs its own tries.
                          ui.output->appendPlainText(
                              QString("Attempt %1/%2 succeeded")
                                  .arg(mAttempt)
                                  .arg(mAttempts));
                        }
                        finish(success, jobError, exitCode);
                      };
                      if (mHoldOffMs > 0) {
                        // Polling stays held off through the wait.
                        mPollInFlight = true;
                        mConcludeAfterHoldOff = conclude;
                        QTimer::singleShot(
                            static_cast<int>(qMin<qint64>(
                                mHoldOffMs, std::numeric_limits<int>::max())),
                            this, [this]() {
                              if (!mConcludeAfterHoldOff) {
                                return;
                              }
                              // cmd.Run's elapsed time takes the wait in.
                              mElapsedDone += mHoldOffMs / 1000.0;
                              showElapsed();
                              concludeAfterHoldOff();
                            });
                        return;
                      }
                      conclude();
                    });
              }
            });
      });
}

void RcJobWidget::readGroup(
    const std::function<void(const QJsonObject &, const QString &)> &done) {
  mEngine->coreStats(
      mGroup, this,
      [this, done](const QJsonObject &stats, const QString &statsError) {
        // rclone names a core/command or job/batch job's group "job/<id>"
        // itself. A core/command child is its own rclone, so the daemon's
        // group never lists its files, and a batch names its items when it
        // ends.
        if (mGroup.startsWith(QLatin1String("job/")) ||
            !statsError.isEmpty()) {
          done(stats, statsError);
          return;
        }
        // Read after the stats, so this lists at least the files they
        // count, unless rclone has dropped some from its list already.
        mEngine->transferred(
            mGroup, this,
            [this, done, stats, statsError](const QJsonObject &listed,
                                            const QString &listError) {
              if (listError.isEmpty()) {
                if (mTrackDeletes) {
                  RcJobResult::AddDeletes(listed, &mGroupDeletes);
                }
                showFinishedFiles(listed, stats);
              }
              done(stats, statsError);
            });
      });
}

void RcJobWidget::showFinishedFiles(const QJsonObject &listed,
                                    const QJsonObject &stats) {
  const QList<RcJobResult::FinishedLine> lines =
      RcJobResult::NewFinishedFiles(
          listed, mRetryEndpoint == QLatin1String("sync/move"),
          &mFinishedFiles);
  QStringList shown;
  for (const RcJobResult::FinishedLine &line : lines) {
    shown << line.text;
    // The process card's history lines read the same way, and stop at the
    // same count.
    if (mTransferDetail.size() < 10000) {
      mTransferDetail << QString("%1 [%2] %3")
                             .arg(line.time,
                                  QLatin1String(line.failed ? "error" : "info"),
                                  line.text);
    }
  }
  const qint64 unlisted = RcJobResult::NewlyUnlisted(stats, &mFinishedFiles);
  if (unlisted > 0) {
    shown << QString(unlisted == 1 ? "%1 more file finished that rclone no "
                                     "longer lists."
                                   : "%1 more files finished that rclone no "
                                     "longer lists.")
                 .arg(unlisted);
  }
  // One append: a long run's files line by line stall the window.
  if (!shown.isEmpty()) {
    ui.output->appendPlainText(shown.join(QChar('\n')));
  }
}

qint64 RcJobWidget::deletedBytesSoFar() const {
  if (!mTrackDeletes || mCarriedDeletedBytes < 0 ||
      RcJobResult::DeleteCount(mGroupDeletes) != mThisAttempt.deletes) {
    return -1;
  }
  return mCarriedDeletedBytes + RcJobResult::DeletedBytes(mGroupDeletes);
}

void RcJobWidget::applyStats(const QJsonObject &stats) {
  mThisAttempt.bytes = stats.value("bytes").toDouble();
  mThisAttempt.totalBytes = stats.value("totalBytes").toDouble();
  mThisAttempt.transfers = stats.value("transfers").toInt();
  mThisAttempt.checks = stats.value("checks").toInt();
  mThisAttempt.deletes = stats.value("deletes").toInteger();
  const double bytes = mCarried.bytes + mThisAttempt.bytes;
  const double totalBytes = mCarried.totalBytes + mThisAttempt.totalBytes;
  const double speed = stats.value("speed").toDouble();
  const int pct =
      totalBytes > 0 ? static_cast<int>(bytes / totalBytes * 100) : 0;
  mBytes = static_cast<qint64>(bytes);
  ui.size->setText(QString("%1, %2%")
                       .arg(GetNiceSize(static_cast<quint64>(bytes)))
                       .arg(pct));
  UiPolish::AnnounceProgress(ui.showDetails, pct);
  ui.totalsize->setText(GetNiceSize(static_cast<quint64>(totalBytes)));
  ui.bandwidth->setText(GetNiceSize(static_cast<quint64>(speed)) + "/s");
  // core/stats gives null while there's no estimate. The field stayed blank
  // on these cards before.
  const QString etaText = JobStats::FormatEta(
      stats.value("eta").toDouble(), QDateTime::currentDateTime());
  ui.eta->setText(etaText.isEmpty() ? QString("-") : etaText);
  // The current attempt's errors, as cmd.Run counts them.
  mGroupErrors = stats.value("errors").toInt();
  mGroupRetryFlag = stats.value("retryError").toBool();
  mErrors = qMax(0, mGroupErrors - mErrorBase);
  ui.errors->setText(QString::number(mErrors));
  ui.checks->setText(
      QString::number(mCarried.checks + mThisAttempt.checks));
  mFiles = mCarried.transfers + mThisAttempt.transfers;
  ui.transferred->setText(QString::number(mFiles));
  const QString lastError = stats.value("lastError").toString();
  noteDeleteCap(lastError);
  mLiveStats = stats;
  if (lastError.contains(QLatin1String("try again after ")) &&
      !mRetryAfterSeen.contains(lastError)) {
    mRetryAfterSeen << lastError;
    // A try that keeps getting new ones only needs the latest few.
    if (mRetryAfterSeen.size() > 32) {
      mRetryAfterSeen.removeFirst();
    }
  }
  showElapsed();
}

void RcJobWidget::showElapsed() {
  const double elapsed =
      mElapsedDone + (mJobEnded ? 0 : mAttemptClock.elapsed() / 1000.0);
  if (elapsed > 0) {
    const int seconds = static_cast<int>(elapsed);
    ui.elapsed->setText(QString("%1s").arg(seconds));
  }
}

void RcJobWidget::noteDeleteCap(const QString &text) {
  if (mDeleteCapHit) {
    return;
  }
  const QString line = RcJobResult::DeleteCapLine(text);
  if (!line.isEmpty()) {
    mDeleteCapHit = true;
    mDeleteCapLine = line;
  }
}

void RcJobWidget::setStartedJob(const RcloneRcEngine::StartedJob &job) {
  mRetryEndpoint = job.endpoint;
  mRetryPayload = job.payload;
  mAttemptPayload = job.payload;
  mAttempts = qMax(1, job.attempts);
  mRetrySleepMs = qMax<qint64>(0, job.retrySleepMs);
  mDaemonMain = job.daemonMain;
  mLogFile = job.logFile;
  mLogFileOffset = job.logFileOffset;
  mCommandReport = job.reportPath;
  mTrackDeletes = mAttempts > 1 && !mRetryEndpoint.isEmpty() &&
                  mRetryEndpoint != QLatin1String("sync/bisync");
  if (!job.routeNote.isEmpty()) {
    ui.output->appendPlainText(
        QString("Live progress isn't shown for this run because %1. It runs "
                "as a separate rclone, and its results show here when it's "
                "done.")
            .arg(job.routeNote));
  }
}

bool RcJobWidget::retryAfterFailure(const QJsonObject &stats, bool haveStats,
                                    const QString &jobError,
                                    bool uncountedStop, bool returnedNothing) {
  // core/command's child rclone runs this loop itself, and a batch delete
  // has nothing to post again. bisync runs cmd.Run with Retry off
  // (cmd/bisync/cmd.go), which tries once and logs none of these lines.
  if (mRetryEndpoint.isEmpty() || mUserCancelled || mStopping) {
    return false;
  }
  if (mRetryEndpoint == QLatin1String("sync/bisync")) {
    // The CLI exits on what bisync returned, and its command wraps "bisync
    // aborted" in a fatal error, which rc hands back bare. A path that
    // couldn't be opened stays 1. That includes a second path that's a
    // file, which the CLI fails opening with fs.Fatalf, and rc with
    // fs.ErrorIsFile. A first path that's a file never gets here, since the
    // engine runs it on core/command, where the CLI's "paths must be
    // existing directories" exits 2 (measured on v1.76.0).
    if (mBisyncRan) {
      // A bisync that returned nothing exits on the group's last error. With
      // no retry flag up and nothing fatal, every error it counted was a
      // no-retry one, that one included, which resolveExitCode gives 6.
      const bool noRetry = returnedNothing && haveStats &&
                           !stats.value("retryError").toBool() &&
                           !stats.value("fatalError").toBool();
      mStopExit = RcJobResult::ExitCodeForError(
          jobError, jobError == QLatin1String("bisync aborted"), noRetry);
    }
    return false;
  }
  // The current attempt's stats, as cmd.Run sees them. In a group an
  // earlier attempt used too, the fatal flag can't be that attempt's, since
  // a fatal error ends the run, but the retry flag can.
  int attemptErrors =
      haveStats ? qMax(0, stats.value("errors").toInt() - mErrorBase) : 0;
  bool fatal = haveStats && stats.value("fatalError").toBool();
  bool retryable = haveStats && stats.value("retryError").toBool();
  if (retryable && mRetryFlagCarried) {
    // The flag was already up when this attempt started, and rc can't say
    // what this one added. A sync returns a plain error ahead of a no-retry
    // one, so a no-retry error back means it had no plain one to return.
    // rclone also counts errors it never returns (a failed hash or modtime
    // update), which the CLI would retry and this can't see, which is why
    // an attempt only shares a group when the caps leave no other way.
    retryable = !RcJobResult::IsNoRetryError(jobError);
  }
  QString lastError =
      haveStats ? stats.value("lastError").toString() : QString();
  if (uncountedStop && haveStats) {
    // cmd.Run's CountError counts the stop the try returned, so it's one
    // error more and the last one (cmd/cmd.go:256).
    attemptErrors++;
    lastError = jobError;
  } else if (haveStats) {
    // cmd.Run counts the error the run returned when nothing counted it
    // yet, as a sync's own checks before it starts return theirs, and its
    // delete step returns one after the errors it counted (measured on
    // v1.76.1: "Attempt 1/3 failed with 2 errors and: not deleting files as
    // there were IO errors" after one file it couldn't hash).
    switch (RcJobResult::ClassifyUncounted(jobError)) {
    case RcJobResult::Uncounted::Retry:
      attemptErrors++;
      retryable = true;
      lastError = jobError;
      break;
    case RcJobResult::Uncounted::Fatal:
      attemptErrors++;
      fatal = true;
      lastError = jobError;
      break;
    case RcJobResult::Uncounted::Unknown:
      break;
    }
  }
  // The lines below are cmd.Run's own, so the output reads like a CLI run.
  // --max-delete is a fatal error there too.
  if (mDeleteCapHit || RcloneExitCode::IsDeleteCapError(jobError) || fatal) {
    ui.output->appendPlainText(
        QStringLiteral("Fatal error received - not attempting retries"));
    // A sync returns its fatal error ahead of any other, and the CLI exits
    // on it (resolveExitCode in cmd/cmd.go): 7, unless its cause is a
    // missing folder or file or one worth retrying, as a --backup-dir on a
    // server that refused the connection is.
    mStopExit = RcJobResult::ExitCodeForError(jobError, true, false);
    return false;
  }
  if (!haveStats) {
    // Without the stats there's no telling what kind of errors these were.
    return false;
  }
  if (attemptErrors == 0) {
    // The job failed without counting an error, which is how a remote that
    // can't be opened fails (a missing section, a bad backend option). The
    // CLI fails those before its retry loop starts, so it never retries
    // them and prints no attempt line.
    return false;
  }
  if (!retryable) {
    ui.output->appendPlainText(QStringLiteral(
        "Can't retry any of the errors - not attempting retries"));
    // The error the CLI exits on is then a no-retry one, its own count
    // having taken any other as one to retry, and that's exit 6 unless its
    // cause comes first.
    mStopExit = RcJobResult::ExitCodeForError(jobError, false, true);
    return false;
  }
  if (lastError.isEmpty()) {
    lastError = jobError;
  }
  // cmd.Run sleeps out a backend's retry-after time before its attempt
  // line, then sleeps --retries-sleep. It sleeps out the retry-after time
  // after the last try too, so the card holds the run open for it there
  // (the --retries-sleep after the last try only delays the exit).
  mRetryAfterMs = 0;
  mHoldOffMs = 0;
  if (!mCancelBeforeRetry) {
    const RcJobResult::RetryAfter wait = RcJobResult::RetryAfterWait(
        mRetryAfterSeen + QStringList{stats.value("lastError").toString(),
                                      lastError, jobError},
        mJobEndTime);
    if (wait.waitMs > 0) {
      (mAttempt < mAttempts ? mRetryAfterMs : mHoldOffMs) = wait.waitMs;
      const QString waitLine =
          QString("Received retry after error - sleeping until %1 (%2)")
              .arg(wait.until, wait.left);
      ui.output->appendPlainText(waitLine);
      Diagnostics::appendLog("rc-job", waitLine);
    }
  }
  const QString line =
      lastError.isEmpty()
          ? QString("Attempt %1/%2 failed with %3 errors")
                .arg(mAttempt)
                .arg(mAttempts)
                .arg(attemptErrors)
          : QString("Attempt %1/%2 failed with %3 errors and: %4")
                .arg(mAttempt)
                .arg(mAttempts)
                .arg(attemptErrors)
                .arg(lastError);
  ui.output->appendPlainText(line);
  Diagnostics::appendLog("rc-job", line);
  if (mAttempt >= mAttempts) {
    // The tries ran out, and the CLI exits on the error the last one
    // returned: 3 for a missing folder, 5 for a dropped connection, 6 for
    // a no-retry one.
    mStopExit = RcJobResult::ExitCodeForError(jobError, false, false);
    return false;
  }
  if (mCancelBeforeRetry) {
    // Cancel was clicked after the job ended and before its last stats
    // came back. There was no job left to stop, but there's a retry not
    // to start. A limit stop the job ended on stays the run's result, as
    // the history records it a success.
    if (!uncountedStop) {
      mUserCancelled = true;
    }
    ui.output->appendPlainText(
        QStringLiteral("Cancelled before the next attempt started."));
    return false;
  }
  mRetryAfterLimitStop = uncountedStop;
  startNextAttempt();
  return true;
}

bool RcJobWidget::raisedRetryFlag(const QJsonObject &stats,
                                  const QString &stop) const {
  if (!stats.value("retryError").toBool()) {
    return false;
  }
  if (!mRetryFlagCarried) {
    return true;
  }
  // The flag was already up when this try started, in a group an earlier
  // try used too. cmd.Run's ResetErrors would have cleared it, so it's this
  // try's only if this try counted an error of its own other than the stop
  // it returned and that error isn't one rclone never retries. A backend's
  // own no-retry error can't be told apart here.
  const QString lastError = stats.value("lastError").toString();
  return stats.value("errors").toInt() > mErrorBase && lastError != stop &&
         !RcJobResult::IsNoRetryError(lastError);
}

void RcJobWidget::concludeAfterHoldOff() {
  const std::function<void()> conclude = std::move(mConcludeAfterHoldOff);
  mConcludeAfterHoldOff = nullptr;
  mHoldOffMs = 0;
  mPollInFlight = false;
  if (conclude) {
    conclude();
  }
}

void RcJobWidget::noteLimitStop(const QJsonObject &stats, bool haveStats,
                                int exitCode, const QString &stop) {
  // A --max-transfer or --max-duration stop maps to a successful exit, but
  // cmd.Run still counted it as an error and says why it didn't retry, on
  // any attempt. core/command's child prints these lines itself, and
  // bisync's cmd.Run, with Retry off, prints none.
  if (mRetryEndpoint.isEmpty() ||
      mRetryEndpoint == QLatin1String("sync/bisync")) {
    return;
  }
  // A sync returns its --max-duration stop as a fatal error it never
  // counted, and cmd.Run counts it, so the CLI gives the fatal line in
  // every cutoff mode (measured on v1.76.0) whatever the group holds.
  if (exitCode == 10 || (haveStats && stats.value("fatalError").toBool())) {
    ui.output->appendPlainText(
        QStringLiteral("Fatal error received - not attempting retries"));
  } else if (haveStats && !raisedRetryFlag(stats, stop)) {
    // A --max-transfer stop with --cutoff-mode soft or cautious counts no
    // fatal error. A group's retry flag from an earlier attempt says nothing
    // here, and the job returned the stop, a no-retry error, so it had no
    // plain one to return (see retryAfterFailure for the ones it counts
    // without returning). A flag this attempt raised went through
    // retryAfterFailure first, and gets here only once the tries ran out or
    // a cancel stopped the next one.
    ui.output->appendPlainText(QStringLiteral(
        "Can't retry any of the errors - not attempting retries"));
  }
}

void RcJobWidget::startNextAttempt() {
  mRetryPending = true;
  // Holds off the poll timer until the next job is up.
  mPollInFlight = true;
  UiPolish::SetStatus(ui.showDetails, "warning", "Retrying");
  const int delay = static_cast<int>(
      qBound(qint64(0), mRetryAfterMs + mRetrySleepMs,
             qint64(std::numeric_limits<int>::max())));
  QTimer::singleShot(delay, this, [this]() {
    if (mFinished || !mRetryPending) {
      return;
    }
    // The caps the next attempt gets from the daemon are the ones it has
    // now, which another client can have changed since it connected. One
    // it won't say leaves them unknown.
    mEngine->daemonSettings(
        this, [this](const QJsonObject &values, const QString &error) {
          mDaemonMain = error.isEmpty() ? values.value("main").toObject()
                                        : QJsonObject();
          if (mFinished || !mRetryPending) {
            return;
          }
          submitNextAttempt();
        });
  });
}

void RcJobWidget::submitNextAttempt() {
  // A group of its own for the next attempt where the caps allow it (see
  // mCarried).
  const qint64 deletedBytes = deletedBytesSoFar();
  const RcJobResult::NextAttempt next = RcJobResult::PlanNextAttempt(
      mRetryPayload, mAttemptPayload, mAttempt + 1,
      static_cast<qint64>(mCarried.bytes + mThisAttempt.bytes),
      mCarried.deletes + mThisAttempt.deletes, mDaemonMain, deletedBytes,
      mCarriedDeletedBytes < 0, RcJobResult::DeletedBytes(mGroupDeletes));
  const QJsonObject payload = next.payload;
  const bool sameGroup = next.sameGroup;
  const QString group = payload.value(QStringLiteral("_group")).toString();
  // The engine is the context, so a job started after this card went
  // away is stopped rather than left running with nothing watching it.
  const QPointer<RcJobWidget> self(this);
  RcloneRcEngine *engine = mEngine;
  engine->retry(
      mRetryEndpoint, payload, mHistoryArgs, mAttempts - mAttempt, engine,
      [self, engine, group, payload, sameGroup,
       deletedBytes](const RcloneRcEngine::StartedJob &job) {
        const int jobId = job.jobId;
        if (!self || self->mFinished) {
          if (jobId >= 0) {
            engine->stopJob(jobId, engine, nullptr);
          }
          return;
        }
        self->mRetryPending = false;
        if (jobId < 0) {
          self->mPollInFlight = false;
          self->finish(false, job.error);
          return;
        }
        // A section gained a global. option since the last try, so the
        // tries left run as a separate rclone that makes them itself.
        const bool onCommand = !job.routeNote.isEmpty();
        if (onCommand) {
          self->mRetryEndpoint.clear();
          self->mTrackDeletes = false;
          self->mCommandReport = job.reportPath;
        }
        self->mAttempt++;
        self->mJobId = jobId;
        self->mGroup = onCommand ? job.group
                       : group.isEmpty() ? QString("job/%1").arg(jobId)
                                         : group;
        self->mAttemptPayload = payload;
        // cmd.Run's elapsed time takes in its retry-after and
        // --retries-sleep waits before a retry. It also sleeps
        // --retries-sleep after the last attempt, when the card has nothing
        // to wait for, so there the CLI's time comes out that much longer.
        self->mElapsedDone +=
            (self->mRetryAfterMs + self->mRetrySleepMs) / 1000.0;
        self->mAttemptClock.start();
        if (sameGroup && !onCommand) {
          // The group goes on counting, so only its errors need a base.
          self->mErrorBase = self->mGroupErrors;
          self->mRetryFlagCarried =
              self->mRetryFlagCarried || self->mGroupRetryFlag;
        } else {
          Totals &carried = self->mCarried;
          const Totals &done = self->mThisAttempt;
          carried.bytes += done.bytes;
          carried.totalBytes += done.totalBytes;
          carried.transfers += done.transfers;
          carried.checks += done.checks;
          carried.deletes += done.deletes;
          self->mCarriedDeletedBytes = deletedBytes;
          self->mGroupDeletes.clear();
          self->mFinishedFiles = RcJobResult::FinishedFiles();
          self->mThisAttempt = Totals();
          self->mErrorBase = 0;
          self->mGroupErrors = 0;
          self->mGroupRetryFlag = false;
          self->mRetryFlagCarried = false;
        }
        self->mJobEnded = false;
        self->mFinalStats = false;
        self->mRetryAfterLimitStop = false;
        // cmd.Run's ResetErrors clears the retry-after time between tries.
        self->mLiveStats = QJsonObject();
        self->mRetryAfterSeen.clear();
        self->mPollInFlight = false;
        self->ui.output->appendPlainText(
            onCommand
                ? QString("Attempt %1/%2 started as rclone rc job %3, a "
                          "separate rclone, because %4. It makes any tries "
                          "left itself, and its results show here when it's "
                          "done.")
                      .arg(self->mAttempt)
                      .arg(self->mAttempts)
                      .arg(jobId)
                      .arg(job.routeNote)
                : QString("Attempt %1/%2 started as rclone rc job %3.")
                      .arg(self->mAttempt)
                      .arg(self->mAttempts)
                      .arg(jobId));
        UiPolish::SetStatus(self->ui.showDetails, "running", "Running");
        self->poll();
      });
}

void RcJobWidget::finish(bool success, const QString &error, int exitCode) {
  // The cancel timer and a poll still in flight can both get here.
  if (mFinished) {
    return;
  }
  mFinished = true;
  mPollTimer.stop();
  mRunning = false;
  mSuccess = success;
  mFinishedAt = QDateTime::currentDateTimeUtc();
  mExitCode = exitCode >= 0 ? exitCode : (success ? 0 : 1);
  ui.cancel->setEnabled(true);
  UiPolish::SetCompactToolButton(ui.cancel, "Close transfer card",
                                 "Remove this transfer from the jobs list.");
  // The card keeps its own wording. History and notifications get the
  // labels the CLI route records for the same outcome.
  if (mUserCancelled || (!success && error == "Cancelled.")) {
    mStatusLabel =
        RcloneExitCode::DescribeProcess(mExitCode, false, true, false).name;
    UiPolish::SetStatus(ui.showDetails, "warning", "Cancelled");
  } else if (success) {
    if (!mFromCommand && mFinalStats) {
      // core/command's child is its own process, so the daemon's stats
      // never count its transfers. Its log gave exit 9 already. Without
      // the final stats, the count may miss the last files copied.
      mExitCode =
          RcJobResult::WithNoTransferExit(mExitCode, mFiles, mHistoryArgs);
    }
    const RcloneExitCode::Meaning meaning = RcloneExitCode::Describe(mExitCode);
    mStatusLabel = meaning.name;
    if (meaning.outcome == RcloneExitCode::Outcome::CompletedWithLimit) {
      // A --max-transfer, --max-duration or --error-on-no-transfer stop:
      // calm, as the CLI route's card shows it, and says which limit.
      ui.output->appendPlainText(meaning.explanation);
      UiPolish::SetStatus(ui.showDetails, "warning", meaning.name);
      ui.showDetails->setToolTip(meaning.explanation);
    } else {
      UiPolish::SetStatus(ui.showDetails, "success", "Finished");
    }
  } else if (mDeleteCapHit || RcloneExitCode::IsDeleteCapError(error)) {
    // The same exit the CLI route reports for this stop.
    mExitCode = 7;
    const RcloneExitCode::Meaning cap = RcloneExitCode::DeleteCap();
    mStatusLabel = cap.name;
    if (!error.isEmpty()) {
      ui.output->appendPlainText(error);
    }
    if (!mDeleteCapLine.isEmpty() && mDeleteCapLine != error) {
      ui.output->appendPlainText(mDeleteCapLine);
    }
    ui.output->appendPlainText(cap.explanation);
    UiPolish::SetStatus(ui.showDetails, "error", mStatusLabel);
    ui.showDetails->setToolTip(cap.explanation);
    ui.showDetails->setChecked(true);
    ui.showOutput->setChecked(true);
  } else {
    if (!error.isEmpty()) {
      ui.output->appendPlainText(error);
    }
    if (mStopExit >= 0) {
      mExitCode = mStopExit;
    }
    mStatusLabel = RcloneExitCode::Describe(mExitCode).name;
    UiPolish::SetStatus(ui.showDetails, "error", "Needs attention");
    ui.showDetails->setChecked(true);
    ui.showOutput->setChecked(true);
  }
  // Stopping a native bisync cancels it partway, and rclone then sets
  // its listings aside, so the next run of these paths fails until one
  // with --resync rebuilds them (measured on v1.76.1). It does the same
  // after any error it calls critical, and says so in its log.
  const bool stoppedBisync =
      mUserCancelled && mRetryEndpoint == QLatin1String("sync/bisync");
  if (!success && (stoppedBisync || mNeedsResync)) {
    offerResync(stoppedBisync);
  }
  offerConflictReview();
  // A separate rclone's report that wasn't read (the job ended before its
  // result came back) isn't kept.
  if (!mCommandReport.isEmpty()) {
    QFile::remove(mCommandReport);
    mCommandReport.clear();
  }
  offerChanges();
  emit finished(ui.info->text());
}

void RcJobWidget::offerResync(bool stopped) {
  if (mHistoryArgs.isEmpty()) {
    return;
  }
  ui.output->appendPlainText(
      stopped ? QStringLiteral(
                    "Stopping a bisync partway makes rclone set its "
                    "listings aside, so the next bisync of these paths "
                    "needs --resync. The Resync button starts one.")
              : QStringLiteral(
                    "rclone set this bisync's listings aside after the "
                    "error above, so the next bisync of these paths "
                    "needs --resync. The Resync button starts one."));
  auto *resync = new QToolButton(this);
  resync->setObjectName(QStringLiteral("resync"));
  resync->setIcon(
      QApplication::style()->standardIcon(QStyle::SP_DialogResetButton));
  UiPolish::SetCompactToolButton(
      resync, "Resync bisync",
      "Run this bisync again with --resync, which rebuilds the listings "
      "it compares against. This may overwrite changes on one side.");
  ui.horizontalLayout->insertWidget(
      ui.horizontalLayout->indexOf(ui.cancel), resync);
  QObject::connect(resync, &QToolButton::clicked, this,
                   [this]() { emit resyncRequested(); });
  ui.showDetails->setChecked(true);
  ui.showOutput->setChecked(true);
}

void RcJobWidget::keepReport(const QJsonObject &status) {
  if (!RunReport::Wanted(mHistoryArgs)) {
    return;
  }
  // Each try lists its own files, after the tries before it, and only the
  // changes are kept between tries.
  QStringList lines;
  if (!mReportKept.isEmpty()) {
    lines << mReportKept;
  }
  const QJsonValue combined =
      status.value("output").toObject().value(QLatin1String("combined"));
  if (combined.isArray()) {
    for (const QJsonValue &line : combined.toArray()) {
      lines << line.toString();
    }
  } else if (!mCommandReport.isEmpty()) {
    // A separate rclone on this PC wrote its report to a file
    // (RcloneRcEngine::setCommandReportPaths).
    QFile written(mCommandReport);
    if (!written.open(QIODevice::ReadOnly)) {
      mReportNote =
          QString("The separate rclone's list of changed files at %1 couldn't "
                  "be read: %2")
              .arg(mCommandReport, written.errorString());
      return;
    }
    lines << QString::fromUtf8(written.readAll());
  } else {
    // The engine asks every sync/* job for it (setReportChanges), which
    // rclone answers from 1.76.0 on. A remote rclone's separate process
    // would write it on that machine, so it isn't asked.
    if (!mReportPath.isEmpty()) {
      mReportNote =
          QString("Attempt %1 went to a separate rclone, which doesn't send "
                  "its list of changed files back, so this list covers the "
                  "tries before it.")
              .arg(mAttempt);
    } else {
      mReportNote =
          mFromCommand
              ? QStringLiteral("This run went to a separate rclone, which "
                               "doesn't send its list of changed files back.")
              : QStringLiteral("This rclone didn't send a list of changed "
                               "files. That needs rclone 1.76.0 or later.");
    }
    return;
  }
  mReportKept =
      RunReport::Kept(lines.join(QLatin1Char('\n')), mHistoryArgs.value(0));
  // The child's own file becomes the kept report when there's none yet.
  QString path = mReportPath;
  if (path.isEmpty()) {
    path = mCommandReport.isEmpty() ? JobHistoryStore::NewReportPath()
                                    : mCommandReport;
  }
  QSaveFile file(path);
  if (file.open(QIODevice::WriteOnly)) {
    file.write(mReportKept.toUtf8());
    if (file.commit()) {
      if (!mCommandReport.isEmpty() && mCommandReport != path) {
        QFile::remove(mCommandReport);
      }
      mCommandReport.clear();
      mReportPath = path;
      mReportNote.clear();
      return;
    }
  }
  mReportNote = QString("The list of changed files couldn't be saved to %1: %2")
                    .arg(path, file.errorString());
}

void RcJobWidget::offerChanges() {
  if (mReportPath.isEmpty() && mReportNote.isEmpty()) {
    return;
  }
  auto *changes = new QToolButton(this);
  changes->setIcon(
      QApplication::style()->standardIcon(QStyle::SP_FileDialogDetailedView));
  changes->setAccessibleName("Show the files this run changed");
  UiPolish::SetCompactToolButton(
      changes, "Changes",
      mReportPath.isEmpty()
          ? mReportNote
          : QStringLiteral("List the files this run added, replaced or "
                           "deleted, and any it couldn't transfer."));
  ui.horizontalLayout->insertWidget(ui.horizontalLayout->indexOf(ui.cancel),
                                    changes);
  QObject::connect(changes, &QToolButton::clicked, this, [this]() {
    RunReportDialog dialog(mInfo, mReportPath, mHistoryArgs.value(0),
                           mReportNote, this);
    dialog.exec();
  });
}

void RcJobWidget::offerConflictReview() {
  if (mConflicts.isEmpty()) {
    return;
  }
  const QString text =
      QString("bisync found %1 file(s) changed on both sides and kept both "
              "versions. Review conflicts picks which one keeps the name.")
          .arg(mConflicts.size());
  ui.output->appendPlainText(text);
  auto *review = new QToolButton(this);
  review->setIcon(
      QApplication::style()->standardIcon(QStyle::SP_MessageBoxWarning));
  review->setAccessibleName("Review bisync conflicts");
  UiPolish::SetCompactToolButton(review, "Review conflicts", text);
  ui.horizontalLayout->insertWidget(ui.horizontalLayout->indexOf(ui.cancel),
                                    review);
  QObject::connect(review, &QToolButton::clicked, this,
                   [this]() { emit reviewConflictsRequested(); });
}

JobHistoryEntry RcJobWidget::historyEntry() const {
  JobHistoryEntry entry;
  entry.startedAt = mStartedAt;
  entry.finishedAt =
      mFinishedAt.isValid() ? mFinishedAt : QDateTime::currentDateTimeUtc();
  entry.name = mInfo;
  entry.source = mSource;
  entry.dest = mDest;
  entry.success = mSuccess;
  entry.bytes = mBytes;
  entry.files = mFiles;
  entry.errors = mErrors;
  entry.exitCode = mExitCode;
  entry.statusLabel = mStatusLabel;
  entry.transferDetail = mTransferDetail;
  entry.args = mHistoryArgs;
  entry.reportPath = mReportPath;
  return entry;
}

void RcJobWidget::cancel() {
  if (mRunning && mRetryPending) {
    // Between attempts there's no job to stop. A resubmit already posted
    // sees mFinished and stops the job it started.
    mRetryPending = false;
    ui.output->appendPlainText(
        QStringLiteral("Cancelled before the next attempt started."));
    if (mRetryAfterLimitStop) {
      // The try before stopped at --max-transfer, and the run stands on
      // that stop, as it does when the click comes while that try's last
      // stats are read.
      finish(true, QString(), 8);
      return;
    }
    mUserCancelled = true;
    finish(false, "Cancelled.");
    return;
  }
  if (mRunning && mConcludeAfterHoldOff) {
    // The last try ended and the card is sleeping out a backend's hold-off
    // before it reports. There's nothing to stop, so the result stands now.
    concludeAfterHoldOff();
    return;
  }
  if (mRunning && mJobEnded) {
    // The job ended and its last stats are being read. Nothing is left to
    // stop, so the result stands, but a failed attempt isn't retried.
    mCancelBeforeRetry = true;
    return;
  }
  if (!mRunning) {
    return;
  }
  if (mStopping) {
    return;
  }
  mStopping = true;
  mUserCancelled = true;
  UiPolish::SetStatus(ui.showDetails, "warning", "Stopping");
  ui.cancel->setEnabled(false);
  ui.cancel->setToolTip("Stopping rclone rc job...");
  ui.output->appendPlainText(
      QString("Cancel requested for rclone rc job %1.").arg(mJobId));
  mEngine->stopJob(mJobId, this,
                   [this](bool, const QString &error) {
                     if (!error.isEmpty()) {
                       ui.output->appendPlainText(error);
                       Diagnostics::appendLog("rc-job", error);
                       mStopping = false;
                       mUserCancelled = false;
                       ui.cancel->setEnabled(true);
                       UiPolish::SetStatus(ui.showDetails, "error",
                                           "Stop failed");
                       ui.showDetails->setChecked(true);
                       ui.showOutput->setChecked(true);
                     }
                   });
  QTimer::singleShot(5000, this, [this]() {
    if (mRunning && mStopping) {
      ui.output->appendPlainText(
          "Stop request accepted; marking this rc job cancelled locally.");
      finish(false, "Cancelled.");
    }
  });
}
