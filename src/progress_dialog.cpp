#include "progress_dialog.h"
#include "interface_polish.h"
#include <algorithm>

ProgressDialog::ProgressDialog(const QString &title, const QString &operation,
                               const QString &message, QProcess *process,
                               QWidget *parent, bool close, bool trim)
    : QDialog(parent), mProcess(process) {
  ui.setupUi(this);
  if (layout()) {
    layout()->setContentsMargins(12, 12, 12, 12);
    layout()->setSpacing(8);
  }
  UiPolish::SetWindowDefaults(this, QSize(620, 180));
  resize(width(), 0);

  setWindowTitle(title);
  ui.labelOperation->setText(operation);
  ui.labelInfo->setText(message);
  ui.labelInfo->setWordWrap(true);
  ui.labelInfo->setTextInteractionFlags(Qt::TextSelectableByMouse);
  UiPolish::SetMuted(ui.labelOperation);
  ui.buttonShowOutput->setStyleSheet(QString());
  UiPolish::SetDisclosureButton(ui.buttonShowOutput, "Show command output");
  UiPolish::SetStatus(ui.buttonShowOutput, "running", "Running");
  // While rclone runs the button is Cancel, so a stalled command can be
  // stopped (kapitainsky#220). It turns into Close when rclone exits.
  ui.buttonBox->setStandardButtons(QDialogButtonBox::Cancel);
  ui.buttonBox->setEnabled(true);
  UiPolish::SetDialogButtonBox(ui.buttonBox);
  auto finishedButtons = [this]() {
    ui.buttonBox->setStandardButtons(QDialogButtonBox::Close);
    UiPolish::SetDialogButtonBox(ui.buttonBox);
    ui.buttonBox->setEnabled(true);
  };

  UiPolish::SetOutputView(ui.output);
  ui.output->setReadOnly(true);
  ui.output->setVisible(false);

  QObject::connect(ui.buttonBox, &QDialogButtonBox::rejected, this,
                   &QDialog::reject);

  QObject::connect(ui.buttonShowOutput, &QPushButton::toggled, this,
                   [=](bool checked) {
                     ui.output->setVisible(checked);
                     ui.buttonShowOutput->setArrowType(
                         checked ? Qt::DownArrow : Qt::RightArrow);
                     if (checked) {
                       resize(width(), (std::max)(height(), sizeHint().height()));
                     } else {
                       adjustSize();
                     }
                   });

  QObject::connect(process,
                   static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                       &QProcess::finished),
                    this, [=](int code, QProcess::ExitStatus status) {
                      QByteArray remaining = process->readAll();
                      if (!remaining.isEmpty()) {
                        QString output = QString::fromUtf8(remaining);
                        if (trim)
                          output = output.trimmed();
                        if (!output.isEmpty())
                          ui.output->appendPlainText(output);
                      }
                      finishedButtons();
                      if (mCancelled) {
                        UiPolish::SetStatus(ui.buttonShowOutput, "error",
                                            "Cancelled");
                        ui.labelOperation->setText("Cancelled");
                      } else if (status == QProcess::NormalExit && code == 0) {
                        UiPolish::SetStatus(ui.buttonShowOutput, "success",
                                            "Finished");
                        if (close) {
                          emit accept();
                        }
                      } else {
                        UiPolish::SetStatus(ui.buttonShowOutput, "error",
                                            "Failed");
                        if (ui.output->toPlainText().trimmed().isEmpty()) {
                          ui.output->appendPlainText(
                              QString("Command exited with status %1.")
                                  .arg(code));
                        }
                        ui.buttonShowOutput->setChecked(true);
                      }
                    });

  // A process that started and then died also reports finished, which
  // covers it. This is for one that never started.
  QObject::connect(process, &QProcess::errorOccurred, this,
                   [=](QProcess::ProcessError error) {
                     if (error != QProcess::FailedToStart) {
                       return;
                     }
                     UiPolish::SetStatus(ui.buttonShowOutput, "error",
                                         "Failed to start");
                     ui.output->appendPlainText(process->errorString());
                     ui.buttonShowOutput->setChecked(true);
                     finishedButtons();
                   });

  QObject::connect(process, &QProcess::readyRead, this, [=]() {
    QString output = process->readAll();
    if (trim) {
      output = output.trimmed();
    }
    ui.output->appendPlainText(output);
    emit outputAvailable(output);
  });

  process->setProcessChannelMode(QProcess::MergedChannels);
  process->start(QIODevice::ReadOnly);
}

ProgressDialog::~ProgressDialog() {}

void ProgressDialog::expand() { ui.buttonShowOutput->setChecked(true); }

void ProgressDialog::allowToClose() { ui.buttonBox->setEnabled(true); }

void ProgressDialog::reject() {
  if (mProcess && mProcess->state() != QProcess::NotRunning) {
    if (!mCancelled) {
      mCancelled = true;
      UiPolish::SetStatus(ui.buttonShowOutput, "running", "Cancelling");
      // rclone gets no chance to tidy up, which is what a stalled command
      // needs. The finished handler says "Cancelled".
      mProcess->kill();
    }
    return;
  }
  QDialog::reject();
}
//
// QString ProgressDialog::getOutput() const
//{
//    return ui.output->toPlainText();
//}
