#include "bisync_conflicts.h"

#include <QRegularExpression>

namespace BisyncConflicts {

namespace {

// bisync colours its lines even into a file or over rc.
QString PlainLine(const QString &line) {
  static const QRegularExpression colour(
      QStringLiteral("(?:\x1b|\\\\u001b)\\[[0-9;]*m"));
  QString plain = line;
  plain.remove(colour);
  return plain.trimmed();
}

} // namespace

QList<Conflict> Parse(const QString &log) {
  static const QRegularExpression both(
      QStringLiteral("New or changed in both paths\\s+-\\s+(.+)$"));
  static const QRegularExpression renamed(
      QStringLiteral("Renaming Path([12]) copy\\s+-\\s+(.+)$"));

  QList<Conflict> found;
  Conflict current;
  bool open = false;
  const auto close = [&]() {
    if (open && (current.path1Copy != current.name ||
                 current.path2Copy != current.name)) {
      found.append(current);
    }
    open = false;
  };
  for (const QString &raw : log.split(QLatin1Char('\n'))) {
    const QString line = PlainLine(raw);
    QRegularExpressionMatch match = both.match(line);
    if (match.hasMatch()) {
      close();
      current = Conflict();
      current.name = match.captured(1).trimmed();
      current.path1Copy = current.name;
      current.path2Copy = current.name;
      open = true;
      continue;
    }
    if (!open) {
      continue;
    }
    match = renamed.match(line);
    if (!match.hasMatch()) {
      continue;
    }
    // The renamed copy's full path, as the side's root prints it: a local
    // root keeps its backslashes ("C:\p1\sub/d.txt.conflict1") and a
    // remote's root ends in a colon. The copy sits in the file's folder.
    const QString full = match.captured(2).trimmed();
    const qsizetype folderEnd = current.name.lastIndexOf(QLatin1Char('/'));
    qsizetype cut = full.lastIndexOf(QLatin1Char('/'));
    if (folderEnd < 0) {
      cut = qMax(cut, qMax(full.lastIndexOf(QLatin1Char('\\')),
                           full.lastIndexOf(QLatin1Char(':'))));
    }
    const QString copy = current.name.left(folderEnd + 1) + full.mid(cut + 1);
    if (match.captured(1) == QLatin1String("1")) {
      current.path1Copy = copy;
    } else {
      current.path2Copy = copy;
    }
  }
  close();
  return found;
}

QList<QStringList> Commands(const Conflict &conflict, Keep keep,
                            const QString &path1, const QString &path2) {
  QList<QStringList> commands;
  if (keep == Keep::Both) {
    return commands;
  }
  const QString kept =
      keep == Keep::Path1 ? conflict.path1Copy : conflict.path2Copy;
  const QString other =
      keep == Keep::Path1 ? conflict.path2Copy : conflict.path1Copy;
  for (const QString &root : {path1, path2}) {
    // A move onto the name replaces the other version when it holds the
    // name, so that one needs no delete.
    if (kept != conflict.name) {
      commands << QStringList{QStringLiteral("moveto"), Join(root, kept),
                              Join(root, conflict.name)};
    }
    if (other != conflict.name && other != kept) {
      commands << QStringList{QStringLiteral("deletefile"), Join(root, other)};
    }
  }
  return commands;
}

QString Join(const QString &root, const QString &relative) {
  if (relative.isEmpty()) {
    return root;
  }
  if (root.isEmpty()) {
    return relative;
  }
  if (root.endsWith(QLatin1Char('/')) || root.endsWith(QLatin1Char('\\')) ||
      root.endsWith(QLatin1Char(':'))) {
    return root + relative;
  }
  return root + QLatin1Char('/') + relative;
}

} // namespace BisyncConflicts
