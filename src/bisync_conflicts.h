#pragma once

#include <QList>
#include <QString>
#include <QStringList>

// The files a bisync run found changed on both sides, read from its log, and
// the rclone commands that settle one of them.
namespace BisyncConflicts {

struct Conflict {
  // The file as both sides had it, relative to the two paths.
  QString name;
  // Where each side's version is now, relative to the paths. bisync renames
  // both to name.conflict1 and name.conflict2 by default and copies each to
  // the other side, so both paths end up holding both. A version that kept
  // its name (the winner of --conflict-resolve) is name itself.
  QString path1Copy;
  QString path2Copy;
};

// Reads a bisync log, a job card's output or sync/bisync's
// output["output"], colours and all (measured on v1.76.1):
//   NOTICE: - WARNING  New or changed in both paths       - sub/d.txt
//   NOTICE: - Path1    Renaming Path1 copy                - C:\p1\sub/d.txt.conflict1
//   NOTICE: - Path2    Renaming Path2 copy                - C:\p2\sub/d.txt.conflict2
// A conflict neither side's copy was renamed for was settled by the run
// (--conflict-loser delete) and isn't listed.
QList<Conflict> Parse(const QString &log);

enum class Keep { Path1, Path2, Both };

// The rclone commands, each one job (command first, then its paths), that
// keep one side's version under the file's own name on both paths and
// delete the other's. Keep::Both leaves the two copies as they are and has
// none.
QList<QStringList> Commands(const Conflict &conflict, Keep keep,
                            const QString &path1, const QString &path2);

// root and a path inside it as one rclone path.
QString Join(const QString &root, const QString &relative);

} // namespace BisyncConflicts
