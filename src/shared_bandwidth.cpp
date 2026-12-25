#include "shared_bandwidth.h"

#include "bwlimit_timetable.h"
#include "http1_request.h"
#include "rclone_capabilities.h"
#include "rclone_number.h"
#include "rclone_rc_engine.h"
#include "utils.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QTcpServer>

namespace {

// Go's time.Weekday: Sunday is 0. rclone reads a three-letter or full day
// name in any case, and the first three letters decide it.
int WeekdayIndex(const QString &name) {
  static const QStringList kDays{"sun", "mon", "tue", "wed",
                                 "thu", "fri", "sat"};
  return static_cast<int>(kDays.indexOf(name.toLower().left(3)));
}

// After this many refused posts an own-process job keeps the share it has.
constexpr int kMaxFailures = 30;

} // namespace

SharedBandwidth::SharedBandwidth(QObject *parent) : QObject(parent) {
  mClock.setInterval(30 * 1000);
  QObject::connect(&mClock, &QTimer::timeout, this,
                   &SharedBandwidth::rebalance);
  mRetry.setSingleShot(true);
  mRetry.setInterval(1000);
  QObject::connect(&mRetry, &QTimer::timeout, this,
                   &SharedBandwidth::rebalance);
}

QString SharedBandwidth::RateAt(const QString &limit, const QDateTime &now) {
  const QString value = limit.trimmed();
  if (value.isEmpty() || !BwlimitTimetable::Problem(value).isEmpty()) {
    return QStringLiteral("off");
  }
  if (BwlimitTimetable::IsSingleRate(value)) {
    return value;
  }
  const int nowAt = (now.date().dayOfWeek() % 7) * 1440 +
                    now.time().hour() * 60 + now.time().minute();
  int bestAt = -1;
  int lastAt = -1;
  QString best;
  QString last;
  for (const QString &entry : BwlimitTimetable::Entries(value)) {
    const qsizetype comma = entry.indexOf(QLatin1Char(','));
    QString time = entry.left(comma);
    const QString rate = entry.mid(comma + 1);
    QList<int> days{0, 1, 2, 3, 4, 5, 6};
    const qsizetype dash = time.indexOf(QLatin1Char('-'));
    if (dash >= 0) {
      days = {WeekdayIndex(time.left(dash))};
      time = time.mid(dash + 1);
    }
    const int minute = time.section(QLatin1Char(':'), 0, 0).toInt() * 60 +
                       time.section(QLatin1Char(':'), 1, 1).toInt();
    for (const int day : days) {
      const int at = day * 1440 + minute;
      if (at <= nowAt && at >= bestAt) {
        bestAt = at;
        best = rate;
      }
      if (at >= lastAt) {
        lastAt = at;
        last = rate;
      }
    }
  }
  return bestAt >= 0 ? best : last;
}

QString SharedBandwidth::Share(const QString &rate, int ways) {
  const QStringList sides = rate.trimmed().split(QLatin1Char(':'));
  QStringList parts;
  bool limited = false;
  for (const QString &side : sides) {
    qint64 bytes = 0;
    if (RcloneNumber::ParseSize(side.trimmed(), &bytes) !=
            RcloneNumber::SizeError::None ||
        bytes <= 0) {
      parts << QStringLiteral("off");
      continue;
    }
    limited = true;
    parts << QString::number(qMax<qint64>(1, bytes / qMax(1, ways))) +
                 QLatin1Char('B');
  }
  return limited && sides.size() <= 2 ? parts.join(QLatin1Char(':'))
                                      : QStringLiteral("off");
}

bool SharedBandwidth::HasOwnLimit(const QStringList &args) {
  for (const QString &arg : args) {
    if (arg == QLatin1String("--bwlimit") ||
        arg.startsWith(QLatin1String("--bwlimit="))) {
      return true;
    }
  }
  return false;
}

void SharedBandwidth::setLimit(const QString &limit) {
  mLimit = limit.trimmed();
  if (BwlimitTimetable::IsSingleRate(mLimit) || mLimit.isEmpty()) {
    mClock.stop();
  } else {
    mClock.start();
  }
  rebalance();
}

void SharedBandwidth::setActive(bool active) {
  mActive = active;
  rebalance();
}

void SharedBandwidth::setEngine(RcloneRcEngine *engine) {
  mEngine = engine;
  rebalance();
}

void SharedBandwidth::daemonJobStarted(QObject *card) {
  if (!card || mDaemonJobs.contains(card)) {
    return;
  }
  mDaemonJobs.insert(card);
  QObject::connect(card, &QObject::destroyed, this,
                   [this, card]() { daemonJobFinished(card); });
  rebalance();
}

void SharedBandwidth::daemonJobFinished(QObject *card) {
  if (mDaemonJobs.remove(card)) {
    rebalance();
  }
}

QStringList SharedBandwidth::joinProcess(QProcess *process,
                                         const QStringList &args) {
  if (!mActive || !process || mLimit.isEmpty() ||
      !BwlimitTimetable::Problem(mLimit).isEmpty() || HasOwnLimit(args)) {
    return QStringList();
  }
  // A free port now. Another program taking it in the moment before rclone
  // does only leaves this job at the share it starts with.
  QTcpServer probe;
  if (!probe.listen(QHostAddress::LocalHost, 0)) {
    return QStringList();
  }
  const quint16 port = probe.serverPort();
  probe.close();

  Member member;
  member.process = process;
  member.url = QUrl(QString("http://127.0.0.1:%1/core/bwlimit").arg(port));
  member.user = QStringLiteral("rclonebrowser");
  member.password = MakeRcPassword();
  mMembers.append(member);
  // The new job is counted before the share is worked out, and starts
  // with it on its command line, so nothing is posted to it yet.
  const QString share = processShare();
  mMembers.last().sent = share;

  const QPointer<QProcess> guard(process);
  const auto leave = [this, guard]() {
    for (Member &each : mMembers) {
      if (each.process == guard) {
        each.done = true;
      }
    }
    rebalance();
  };
  QObject::connect(process, &QProcess::finished, this, leave);
  QObject::connect(process, &QProcess::errorOccurred, this,
                   [leave](QProcess::ProcessError error) {
                     if (error == QProcess::FailedToStart) {
                       leave();
                     }
                   });
  QObject::connect(process, &QObject::destroyed, this,
                   [this]() { QTimer::singleShot(0, this, &SharedBandwidth::rebalance); });
  rebalance();

  QStringList flags;
  if (share != QLatin1String("off")) {
    flags << "--bwlimit" << share;
  }
  flags << "--rc" << "--rc-addr" << QString("127.0.0.1:%1").arg(port);
  // The endpoint's login goes in the environment, never on the command line.
  UseRcCredentials(process, member.user, member.password);
  return flags;
}

QString SharedBandwidth::rateNow() const {
  return mActive ? RateAt(mLimit, QDateTime::currentDateTime())
                 : QStringLiteral("off");
}

int SharedBandwidth::processCount() const {
  int count = 0;
  for (const Member &member : mMembers) {
    if (!member.done && member.process) {
      ++count;
    }
  }
  return count;
}

QString SharedBandwidth::processShare() const {
  return Share(rateNow(),
               processCount() + (mDaemonJobs.isEmpty() ? 0 : 1));
}

QString SharedBandwidth::daemonShare() const {
  // The daemon's part is kept even while it's idle, so a job that starts
  // on it can't run over the Limit before it's counted.
  return Share(rateNow(), processCount() + 1);
}

void SharedBandwidth::rebalance() {
  mMembers.removeIf(
      [](const Member &member) { return member.done || !member.process; });
  if (mEngine) {
    mEngine->setSharedLimit(mActive ? daemonShare() : QString());
  }
  const QString share = processShare();
  bool pending = false;
  for (Member &member : mMembers) {
    if (member.sent == share || member.failures >= kMaxFailures) {
      continue;
    }
    pending = true;
    // Started yet? Its endpoint can't answer before then.
    if (member.process->state() == QProcess::Running && !member.posting) {
      sendTo(member, share);
    }
  }
  if (pending && !mRetry.isActive()) {
    mRetry.start();
  }
}

void SharedBandwidth::sendTo(Member &member, const QString &share) {
  QNetworkRequest request = Http1Request(member.url);
  request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
  request.setRawHeader(
      "Authorization",
      "Basic " + (member.user + QLatin1Char(':') + member.password)
                     .toUtf8()
                     .toBase64());
  request.setTransferTimeout(3000);
  member.posting = true;
  const QByteArray body =
      QJsonDocument(QJsonObject{{"rate", share}}).toJson(QJsonDocument::Compact);
  QNetworkReply *reply = mNetwork.post(request, body);
  const QPointer<QProcess> guard(member.process);
  QObject::connect(reply, &QNetworkReply::finished, this,
                   [this, reply, guard, share]() {
                     reply->deleteLater();
                     const bool ok = reply->error() == QNetworkReply::NoError;
                     for (Member &each : mMembers) {
                       if (each.process != guard) {
                         continue;
                       }
                       each.posting = false;
                       if (ok) {
                         each.sent = share;
                         each.failures = 0;
                       } else if (++each.failures == kMaxFailures) {
                         Diagnostics::appendLog(
                             "bandwidth",
                             QString("gave up moving a job's share of the "
                                     "Limit: %1")
                                 .arg(reply->errorString()));
                       }
                     }
                     if (!ok && !mRetry.isActive()) {
                       mRetry.start();
                     }
                   });
}
