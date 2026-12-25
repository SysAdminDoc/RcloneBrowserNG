#include "job_stats.h"

namespace JobStats {

namespace {
// About 31 million years: past any time rclone reports, and small enough
// that the casts and date arithmetic below stay defined for a broken value.
constexpr double kLongestSeconds = 1e15;
} // namespace

LogLine ParseLogLine(const QByteArray &raw) {
  LogLine line;
  const QJsonDocument document = QJsonDocument::fromJson(raw);
  if (!document.isObject()) {
    return line;
  }
  line.isJson = true;

  const QJsonObject object = document.object();
  line.message = object.value("msg").toString();
  line.level = object.value("level").toString();
  line.object = object.value("object").toString();
  line.time = object.value("time").toString();

  if (!object.contains("stats")) {
    return line;
  }

  const QJsonObject stats = object.value("stats").toObject();
  line.stats.present = true;
  line.stats.bytes = stats.value("bytes").toDouble();
  line.stats.totalBytes = stats.value("totalBytes").toDouble();
  line.stats.speed = stats.value("speed").toDouble();
  line.stats.eta = stats.value("eta").toDouble();
  line.stats.elapsedTime = stats.value("elapsedTime").toDouble();
  line.stats.errors = stats.value("errors").toInt();
  line.stats.checks = stats.value("checks").toInt();
  line.stats.totalChecks = stats.value("totalChecks").toInt();
  line.stats.transfers = stats.value("transfers").toInt();
  line.stats.totalTransfers = stats.value("totalTransfers").toInt();
  line.stats.serverSideCopies = stats.value("serverSideCopies").toInt();
  // Bounded before the cast, which is undefined past what qint64 holds.
  line.stats.serverSideCopyBytes = static_cast<qint64>(
      qBound(0.0, stats.value("serverSideCopyBytes").toDouble(), 9e18));

  const QJsonArray transferring = stats.value("transferring").toArray();
  line.stats.transferring.reserve(transferring.size());
  for (const auto &value : transferring) {
    const QJsonObject entry = value.toObject();
    TransferringFile file;
    file.name = entry.value("name").toString();
    if (file.name.isEmpty()) {
      continue;
    }
    file.percentage = entry.value("percentage").toInt();
    file.speed = entry.value("speed").toDouble();
    file.eta = entry.value("eta").toDouble();
    line.stats.transferring.append(file);
  }

  return line;
}

QString LogText(const LogLine &line) {
  return line.object.isEmpty()
             ? line.message
             : QStringLiteral("%1: %2").arg(line.object, line.message);
}

QString FormatDuration(double seconds) {
  if (seconds <= 0) {
    return QString();
  }
  const qint64 total = static_cast<qint64>(qMin(seconds, kLongestSeconds));
  const qint64 hours = total / 3600;
  const qint64 minutes = (total % 3600) / 60;
  const qint64 secs = total % 60;
  if (hours > 0) {
    return QString("%1h%2m%3s").arg(hours).arg(minutes).arg(secs);
  }
  if (minutes > 0) {
    return QString("%1m%2s").arg(minutes).arg(secs);
  }
  return QString("%1s").arg(secs);
}

QString FormatEta(double seconds, const QDateTime &now) {
  const QString left = FormatDuration(seconds);
  if (left.isEmpty()) {
    return left;
  }
  const QDateTime end =
      now.addSecs(static_cast<qint64>(qMin(seconds, kLongestSeconds)));
  const QLocale locale = QLocale::system();
  QString when = locale.toString(end.time(), QLocale::ShortFormat);
  if (end.date() != now.date()) {
    when = locale.toString(end.date(), QStringLiteral("ddd")) + QChar(' ') +
           when;
  }
  return QString("%1 (%2)").arg(left, when);
}

int PercentComplete(double bytes, double totalBytes) {
  if (totalBytes <= 0) {
    return 0;
  }
  // Bounded before the cast, which is undefined for a value no int holds.
  return static_cast<int>(qBound(0.0, bytes / totalBytes * 100, 100.0));
}

QString FormatCount(int done, int total) {
  if (total > 0) {
    return QString("%1 / %2").arg(done).arg(total);
  }
  if (done > 0) {
    return QString::number(done);
  }
  return QString();
}

QString ElideTransferName(const QString &name) {
  if (name.length() <= 47) {
    return name;
  }
  return name.left(25) + "..." + name.right(19);
}

QString TakeLogFile(QStringList &args) {
  static const QString kFlag = QStringLiteral("--log-file");
  QString path;
  QStringList kept;
  kept.reserve(args.size());
  for (int i = 0; i < args.size(); ++i) {
    const QString &arg = args.at(i);
    if (arg == QLatin1String("--")) {
      kept += args.mid(i);
      break;
    }
    if (arg == kFlag && i + 1 < args.size()) {
      path = args.at(++i);
      continue;
    }
    if (arg.startsWith(kFlag + QChar('='))) {
      path = arg.mid(kFlag.size() + 1);
      continue;
    }
    kept << arg;
  }
  args = kept;
  return path;
}

} // namespace JobStats
