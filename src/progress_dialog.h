#pragma once

#include "pch.h"
#include "ui_progress_dialog.h"

class ProgressDialog : public QDialog {
  Q_OBJECT

public:
  ProgressDialog(const QString &title, const QString &operation,
                 const QString &message, QProcess *process,
                 QWidget *parent = nullptr, bool close = true,
                 bool trim = false);
  ~ProgressDialog() override;

  void expand();
  void allowToClose();
  // Cancel and Escape end a running rclone and leave the window open,
  // reading "Cancelled". Once rclone has stopped they close it.
  void reject() override;

signals:
  void outputAvailable(const QString &output) const;

private:
  Ui::ProgressDialog ui;
  QProcess *mProcess = nullptr;
  bool mCancelled = false;
};
