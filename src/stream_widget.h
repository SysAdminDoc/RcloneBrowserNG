#pragma once

#include "pch.h"
#include "serve_args.h"
#include "ui_stream_widget.h"

class StreamWidget : public QWidget {
  Q_OBJECT

public:
  // player is null for a serve, which feeds no process of its own.
  StreamWidget(QProcess *rclone, QProcess *player, const QString &remote,
               const QString &stream, QWidget *parent = nullptr);
  ~StreamWidget() override;

  // Turns the card into a serve's: where to connect, the login and who
  // can reach it.
  void showServe(const ServeArgs::Plan &plan);
  bool isRunning() const { return mRunning; }

public slots:
  void cancel();

signals:
  void finished();
  void closed();

private:
  void showEnded(bool ok);

  Ui::StreamWidget ui;

  bool mRunning = true;
  bool mStopping = false;
  bool mUserStopped = false;
  QProcess *mRclone;
  QProcess *mPlayer;
  // Kept out of the output pane.
  QString mPassword;
};
