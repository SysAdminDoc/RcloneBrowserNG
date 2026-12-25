#include "stream_widget.h"
#include "interface_polish.h"

StreamWidget::StreamWidget(QProcess *rclone, QProcess *player,
                           const QString &remote, const QString &stream,
                           QWidget *parent)
    : QWidget(parent), mRclone(rclone), mPlayer(player) {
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
  ui.cancel->setStyleSheet(QString());
  UiPolish::SetCard(this);
  UiPolish::SetToolbarSurface(ui.widget);
  UiPolish::SetDisclosureButton(ui.showDetails, "Show stream details");
  UiPolish::SetDisclosureButton(ui.showOutput, "Show stream output");
  UiPolish::SetPathField(ui.remote, "Streaming remote file");
  UiPolish::SetPathField(ui.stream, "Player command");

  ui.remote->setText(remote);
  ui.remote->setToolTip(remote);
  ui.stream->setText(stream);
  ui.stream->setToolTip(stream);
  ui.info->setTextFormat(Qt::PlainText);
  ui.info->setText(remote);
  ui.info->setToolTip(remote);
  ui.info->setMinimumWidth(0);
  ui.info->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

  for (QWidget *serveOnly :
       {static_cast<QWidget *>(ui.userLabel), static_cast<QWidget *>(ui.user),
        static_cast<QWidget *>(ui.passwordLabel),
        static_cast<QWidget *>(ui.password),
        static_cast<QWidget *>(ui.access)}) {
    serveOnly->setVisible(false);
  }

  ui.details->setVisible(false);

  UiPolish::SetOutputView(ui.output);
  ui.output->setVisible(false);
  // streams can run for hours - bound memory growth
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

  ui.cancel->setIcon(
      QApplication::style()->standardIcon(QStyle::SP_DialogCloseButton));
  UiPolish::SetCompactToolButton(ui.cancel, "Stop stream",
                                 "Stop this stream and close the player pipe.");

  QObject::connect(ui.cancel, &QToolButton::clicked, this, [=]() {
    if (mRunning) {
      cancel();
    } else {
      emit closed();
    }
  });

  QObject::connect(mRclone, &QProcess::readyRead, this, [=]() {
    while (mRclone->canReadLine()) {
      QString line = QString::fromUtf8(mRclone->readLine().trimmed());
      if (!mPassword.isEmpty()) {
        // rclone prints the login it was given when it runs with -vv.
        line.replace(mPassword, "<redacted>");
      }
      ui.output->appendPlainText(line);
    }
  });

  QObject::connect(mRclone,
                   static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                       &QProcess::finished),
                   this, [=](int status, QProcess::ExitStatus) {
                     showEnded(status == 0);
                   });
  // finished() never comes from an rclone that didn't start.
  QObject::connect(mRclone, &QProcess::errorOccurred, this,
                   [=](QProcess::ProcessError processError) {
                     if (processError == QProcess::FailedToStart) {
                       ui.output->appendPlainText("rclone didn't start: " +
                                                  mRclone->errorString());
                       showEnded(false);
                     }
                   });

  UiPolish::SetStatus(ui.showDetails, "running", "Streaming");
}

StreamWidget::~StreamWidget() {}

void StreamWidget::showEnded(bool ok) {
  mRclone->deleteLater();
  mRunning = false;
  ui.cancel->setEnabled(true);
  UiPolish::SetCompactToolButton(ui.cancel, "Close card",
                                 "Remove this card from the jobs list.");
  if (mUserStopped) {
    UiPolish::SetStatus(ui.showDetails, "warning", "Stopped");
  } else if (ok) {
    UiPolish::SetStatus(ui.showDetails, "success", "Finished");
  } else {
    UiPolish::SetStatus(ui.showDetails, "error", "Needs attention");
    ui.showDetails->setChecked(true);
    ui.showOutput->setChecked(true);
  }
  emit finished();
}

void StreamWidget::showServe(const ServeArgs::Plan &plan) {
  mPassword = plan.password;
  ui.label_2->setText("Address:");
  UiPolish::SetPathField(ui.remote, "Served folder");
  UiPolish::SetPathField(ui.stream, "Serve address");
  if (!plan.user.isEmpty()) {
    const bool s3 = plan.environment.contains("RCLONE_AUTH_KEY");
    ui.userLabel->setText(s3 ? "Access key:" : "User:");
    ui.passwordLabel->setText(s3 ? "Secret key:" : "Password:");
    ui.user->setText(plan.user);
    ui.password->setText(plan.password);
    UiPolish::SetPathField(ui.user, s3 ? "Access key" : "User");
    UiPolish::SetPathField(ui.password, s3 ? "Secret key" : "Password");
    ui.userLabel->setVisible(true);
    ui.user->setVisible(true);
    ui.passwordLabel->setVisible(true);
    ui.password->setVisible(true);
  }
  ui.access->setTextFormat(Qt::PlainText);
  ui.access->setText(plan.access);
  ui.access->setVisible(!plan.access.isEmpty());
  UiPolish::SetCompactToolButton(ui.cancel, "Stop serve",
                                 "Stop serving this folder.");
  UiPolish::SetStatus(ui.showDetails, "running", "Serving");
  ui.showDetails->setChecked(true);
}

void StreamWidget::cancel() {
  if (!mRunning) {
    return;
  }
  if (mStopping) {
    return;
  }

  mStopping = true;
  mUserStopped = true;
  UiPolish::SetStatus(ui.showDetails, "warning", "Stopping");
  ui.cancel->setEnabled(false);
  ui.cancel->setToolTip("Stopping...");
  ui.output->appendPlainText("Stop requested; closing rclone...");
  if (mPlayer) {
    mPlayer->terminate();
  }
  mRclone->terminate();
  QPointer<QProcess> rcloneGuard(mRclone);
  QPointer<QProcess> playerGuard(mPlayer);
  QTimer::singleShot(5000, this, [rcloneGuard, playerGuard]() {
    if (rcloneGuard && rcloneGuard->state() != QProcess::NotRunning) {
      rcloneGuard->kill();
    }
    if (playerGuard && playerGuard->state() != QProcess::NotRunning) {
      playerGuard->kill();
    }
  });
}
