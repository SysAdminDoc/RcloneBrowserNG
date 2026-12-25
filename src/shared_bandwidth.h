#pragma once

#include <QDateTime>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVector>

class QProcess;
class RcloneRcEngine;

// The status bar Limit as one limit for every transfer the app runs on this
// computer. It used to go into each job's arguments, so three uploads at a
// limit of 5M moved 15M (classic tracker 116).
//
// Jobs on the app's rclone rcd share that daemon's one token bucket, which
// core/bwlimit moves while they run. A job that runs as its own rclone (a
// single file, a check afterwards, a shadow copy, a flag sync/* can't take)
// has a bucket of its own. It starts with an even share of the Limit and an
// rc endpoint on a loopback port, and its share is moved over that endpoint
// whenever a job starts or ends or the Limit changes. A share fixed at start
// would have left the first job with the whole Limit after a second one
// joined. A job with a --bwlimit of its own (the task's field, its extra
// options or the default options) keeps it and isn't counted.
class SharedBandwidth : public QObject {
  Q_OBJECT

public:
  explicit SharedBandwidth(QObject *parent = nullptr);

  // The rate a --bwlimit value sets at `now`: the value itself when it's one
  // rate, else the timetable entry whose time came last, wrapping to the
  // week's last entry the way rclone's LimitAt does. "off" for empty text or
  // a value rclone refuses. core/bwlimit takes one rate, never a timetable.
  static QString RateAt(const QString &limit, const QDateTime &now);
  // One of `ways` equal parts of a rate or an upload:download pair, in bytes
  // ("1M" in three is "349525B"). Off, and 0 (which rclone reads as off),
  // stay "off".
  static QString Share(const QString &rate, int ways);
  // True when the arguments carry a --bwlimit of their own.
  static bool HasOwnLimit(const QStringList &args);

  // The status bar Limit in --bwlimit's form. Empty is no limit.
  void setLimit(const QString &limit);
  QString limit() const { return mLimit; }
  // Off while transfers go to a remote rclone, where each job takes the
  // Limit as its own flag, as it always has.
  void setActive(bool active);
  bool isActive() const { return mActive; }
  void setEngine(RcloneRcEngine *engine);

  // A job card on the daemon started or ended. A card that's deleted ends
  // on its own.
  void daemonJobStarted(QObject *card);
  void daemonJobFinished(QObject *card);

  // Global flags to put ahead of the command of a transfer about to run as
  // its own rclone (its share as --bwlimit, and --rc on a free loopback
  // port), with the rc login put in the process's environment. Empty when
  // the job keeps its own limit or there's no Limit to share. The process
  // leaves when it finishes.
  QStringList joinProcess(QProcess *process, const QStringList &args);

  // What each own-process job and the daemon get now.
  QString processShare() const;
  QString daemonShare() const;
  int processCount() const;

private:
  struct Member {
    QPointer<QProcess> process;
    QUrl url;
    QString user;
    QString password;
    QString sent;
    bool done = false;
    bool posting = false;
    int failures = 0;
  };

  QString mLimit;
  bool mActive = false;
  QPointer<RcloneRcEngine> mEngine;
  QSet<QObject *> mDaemonJobs;
  QVector<Member> mMembers;
  QNetworkAccessManager mNetwork;
  // A timetable's next entry has to be sent when its time comes.
  QTimer mClock;
  // An own-process job's endpoint isn't up for the first moments it runs.
  QTimer mRetry;

  QString rateNow() const;
  void rebalance();
  void sendTo(Member &member, const QString &share);
};
