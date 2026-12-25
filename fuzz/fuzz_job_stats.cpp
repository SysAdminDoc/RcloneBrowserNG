// rclone's `--use-json-log` lines, as a job card reads them: one line at a
// time, then the figures it shows.
#include "fuzz_common.h"

#include "job_stats.h"

#include <QDateTime>
#include <QList>
#include <QStringList>

extern "C" int LLVMFuzzerInitialize(int *, char ***) {
  Fuzz::Init();
  return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  const QByteArray input = Fuzz::Bytes(data, size);
  const QDateTime now(QDate(2026, 12, 25), QTime(14, 0));
  for (const QByteArray &raw : input.split('\n')) {
    const JobStats::LogLine line = JobStats::ParseLogLine(raw);
    JobStats::LogText(line);
    const JobStats::Stats &stats = line.stats;
    const int percent = JobStats::PercentComplete(stats.bytes, stats.totalBytes);
    Fuzz::Require(percent >= 0 && percent <= 100, "a percentage outside 0-100");
    JobStats::FormatDuration(stats.elapsedTime);
    JobStats::FormatEta(stats.eta, now);
    JobStats::FormatCount(stats.transfers, stats.totalTransfers);
    JobStats::FormatCount(stats.checks, stats.totalChecks);
    for (const JobStats::TransferringFile &file : stats.transferring) {
      Fuzz::Require(!file.name.isEmpty(), "a transfer row with no name");
      JobStats::ElideTransferName(file.name);
      JobStats::FormatEta(file.eta, now);
    }
  }
  // A task's extra options, split into words the way the app splits them.
  QStringList args = QString::fromUtf8(input).split(QLatin1Char(' '));
  JobStats::TakeLogFile(args);
  return 0;
}
