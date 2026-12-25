#include "run_report.h"

#include "rc_sync_request.h"

#include <QHash>

namespace RunReport {

QVector<Line> SplitLines(const QString &text) {
  QVector<Line> lines;
  for (QString line : text.split(QLatin1Char('\n'))) {
    if (line.endsWith(QLatin1Char('\r'))) {
      line.chop(1);
    }
    if (line.size() < 3 || line.at(1) != QLatin1Char(' ')) {
      continue;
    }
    const QChar mark = line.at(0);
    if (!QStringLiteral("=-+*!").contains(mark)) {
      continue;
    }
    lines.append(Line{mark, line.mid(2)});
  }
  return lines;
}

QVector<Entry> Read(const QString &text, const QString &command) {
  const bool sync = command == QLatin1String("sync");
  const bool move = command == QLatin1String("move");
  QHash<QString, qsizetype> at;
  QVector<QChar> marks;
  QStringList paths;
  for (const Line &line : SplitLines(text)) {
    const auto known = at.constFind(line.path);
    if (known == at.constEnd()) {
      at.insert(line.path, marks.size());
      marks.append(line.mark);
      paths.append(line.path);
      continue;
    }
    const QChar before = marks.at(known.value());
    // A move lists a file that was the same on both sides with "=" and then
    // "!", though rclone deleted the source and exited 0 (measured on
    // v1.76.1).
    if (move && line.mark == QLatin1Char('!') && before == QLatin1Char('=')) {
      continue;
    }
    // A retry finds what an earlier try copied already the same, so a later
    // "=" only clears an earlier error. What an earlier copy or move try
    // sent is listed as only at the destination once a move took the source.
    if (line.mark == QLatin1Char('=') && before != QLatin1Char('!')) {
      continue;
    }
    if (!sync && line.mark == QLatin1Char('-') &&
        (before == QLatin1Char('+') || before == QLatin1Char('*'))) {
      continue;
    }
    marks[known.value()] = line.mark;
  }
  QVector<Entry> entries;
  for (qsizetype i = 0; i < marks.size(); i++) {
    Entry entry;
    entry.path = paths.at(i);
    switch (marks.at(i).unicode()) {
    case '+':
      entry.change = Change::Added;
      break;
    case '*':
      entry.change = Change::Replaced;
      break;
    case '-':
      entry.change = sync ? Change::Deleted : Change::LeftAtDestination;
      break;
    case '!':
      entry.change = Change::Failed;
      break;
    default:
      continue;
    }
    entries.append(entry);
  }
  return entries;
}

QString Label(Change change) {
  switch (change) {
  case Change::Added:
    return QStringLiteral("Added");
  case Change::Replaced:
    return QStringLiteral("Replaced");
  case Change::Deleted:
    return QStringLiteral("Deleted");
  case Change::LeftAtDestination:
    return QStringLiteral("Only at destination");
  case Change::Failed:
    return QStringLiteral("Failed");
  }
  return QString();
}

QString Kept(const QString &text, const QString &command) {
  QString kept;
  for (const Entry &entry : Read(text, command)) {
    QChar mark;
    switch (entry.change) {
    case Change::Added:
      mark = QLatin1Char('+');
      break;
    case Change::Replaced:
      mark = QLatin1Char('*');
      break;
    case Change::Deleted:
    case Change::LeftAtDestination:
      mark = QLatin1Char('-');
      break;
    case Change::Failed:
      mark = QLatin1Char('!');
      break;
    }
    kept += QString(mark) + QLatin1Char(' ') + entry.path + QLatin1Char('\n');
  }
  return kept;
}

bool Wanted(const QStringList &args) {
  const QString command = args.value(0);
  if (command != QLatin1String("sync") && command != QLatin1String("copy") &&
      command != QLatin1String("move")) {
    return false;
  }
  for (const QString &arg : args) {
    if (arg == QLatin1String("--")) {
      break;
    }
    if (arg == QLatin1String("--combined") ||
        arg.startsWith(QLatin1String("--combined="))) {
      return false;
    }
  }
  return !RcSyncRequest::IsDryRun(args);
}

QStringList WithReport(const QStringList &args, const QString &path) {
  QStringList all = args;
  const qsizetype end = all.indexOf(QStringLiteral("--"));
  all.insert(end < 0 ? all.size() : end, QStringLiteral("--combined=") + path);
  return all;
}

} // namespace RunReport
