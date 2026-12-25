#pragma once

#include <QChar>
#include <QString>
#include <QStringList>
#include <QVector>

// What a finished sync, copy or move changed, from rclone's combined report:
// `--combined FILE` on the CLI, or the "combined" list in a sync/* job's
// output on rclone 1.76.0 and later. Each line is a mark, a space and a path
// (measured on v1.76.1):
//   = same.txt          the same on both sides
//   + new.txt           copied over, the destination didn't have it
//   * sub/changed.txt   replaced, the destination's copy differed
//   - extra.txt         only the destination had it
//   ! new.txt           an error with this file
namespace RunReport {

// One line of a combined report. rclone check writes the same format, so the
// folder comparison reads its output with this too.
struct Line {
  QChar mark;
  QString path;
};
QVector<Line> SplitLines(const QString &text);

enum class Change { Added, Replaced, Deleted, LeftAtDestination, Failed };

struct Entry {
  Change change = Change::Added;
  QString path;
};

// What each file came to, by its last line, since a retry reports a file
// again (a later "=" only clears an error, and a copy or move's later "-"
// leaves what an earlier try sent standing). command is the rclone command: a
// file only the destination had was deleted by a sync and left alone by a
// copy or move. Files that were the same aren't listed.
QVector<Entry> Read(const QString &text, const QString &command);
QString Label(Change change);

// The report as it's kept: one line per file that changed, in the same
// format, the unchanged files dropped, since a large folder lists every one
// of them.
QString Kept(const QString &text, const QString &command);

// True for a sync, copy or move that changes files (not a dry run) and
// doesn't already write a report of its own.
bool Wanted(const QStringList &args);
// args with --combined=path where it applies, ahead of a "--".
QStringList WithReport(const QStringList &args, const QString &path);

} // namespace RunReport
