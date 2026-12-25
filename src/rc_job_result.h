#pragma once

#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QStringList>

// Reads a finished rc job's job/status the same way for every route. A
// sync/* or operations/* job reports failure in "success" and "error". A
// core/command job "succeeds" whenever the daemon ran the command, so the
// child rclone's own failure is only in output.error, with its log in
// output.result and no exit code. A job/batch delete lists each item's
// result in "output".
namespace RcJobResult {

// The card's output pane keeps this many lines, so a log is cut to its
// last ones the same way rather than in one oversized append.
constexpr qsizetype kMaxShownLines = 10000;
// The app's log panel keeps 500 lines.
constexpr qsizetype kMaxProblems = 500;

struct Result {
  // As the CLI route counts it: exits 8, 9 and 10 (a --max-transfer,
  // --error-on-no-transfer or --max-duration stop) are successes.
  bool success = false;
  // The child rclone's exit code, read from its log, for a core/command job;
  // 0 or 1 for the rest.
  int exitCode = 1;
  // Why it failed, for the job card. Empty on success.
  QString error;
  // Lines for the card's output pane: the job's text output, the child
  // rclone's notices, warnings and errors (its per-file and stats lines
  // left out, and only the last of a long log), the batch items that
  // couldn't be deleted.
  QStringList output;
  // The lines worth the app's log panel: the child rclone's warnings and
  // errors, and the batch items that couldn't be deleted.
  QStringList problems;
  // The line where rclone said it stopped at --max-delete, if it did.
  QString deleteCapLine;
  // A core/command job: a child rclone process, outside the daemon's stats.
  bool fromCommand = false;
};

// batchLabels: one label per job/batch input, empty for other jobs.
Result Read(const QJsonObject &status, const QStringList &batchLabels);

// The first line of text that reports a --max-delete stop, as a person
// reads it (a JSON log line gives its message), else empty.
QString DeleteCapLine(const QString &text);

// The exit code a child rclone that failed left, read from its combined
// log. cmd.Run's last line ("Failed to copy: <error>") names the error it
// exits on: 3 or 4 for its cause, 7 when the log has a delete cap stop, 8
// or 10 when the error is the --max-transfer or --max-duration stop, else
// ExitCodeForError, fatal when the log has the fatal retry line or it's
// bisync's "bisync aborted" and no-retry when it has the can't retry one.
// With no such line (a sync/* job's error) a limit stop anywhere in the
// text is 8 or 10, and 9 is for a log that only said there was nothing to
// transfer. 1 for the rest. Errors before rclone's "Attempt N/M succeeded"
// were retried away and don't count.
int ExitCodeFromLog(const QString &log);

// Whether a finished job's answer says rclone set a bisync's listings
// aside, so the next bisync of those paths needs --resync: sync/bisync's
// captured log (output.output) or a core/command child's (output.result)
// has bisync's "Must run --resync to recover" line.
bool BisyncNeedsResync(const QJsonObject &status);

// A finished core/command job's answer with the child's log put back for
// a task whose own --log-file took all of it, which leaves the answer's
// result empty: the file's text from offset on, or from its start when
// it's now shorter than that. status comes back as it was when its
// result isn't empty or logFile is empty. *unreadable is set when the
// log is on a remote daemon (offset -1) or the file can't be opened.
QJsonObject WithChildLog(const QJsonObject &status, const QString &logFile,
                         qint64 offset, bool *unreadable);

// A sync/* job run with --error-on-no-transfer that copied nothing reports
// plain success, where the process route exits 9. Returns 9 for that case
// (exit 0, no transfers, the flag on in args), else exitCode.
int WithNoTransferExit(int exitCode, qint64 transfers, const QStringList &args);

// What cmd.Run makes of an error a sync/* job returned without counting it.
// rclone counts an error in the stats where it happens, but the checks a
// sync makes before it starts return theirs uncounted, and so does its
// delete step ("not deleting files as there were IO errors", "failed to
// delete 2 files"). cmd.Run counts the returned error itself
// (fs.CountError) before it decides on a retry, and the rc route never
// does, so the job card asks here and counts it the same way. Fatal for
// the ones rclone wraps in fserrors.FatalError, Retry for a plain error,
// Unknown for the rest: an error the group counted already, or a remote
// that can't be opened, which the CLI fails before its retry loop starts.
enum class Uncounted { Unknown, Retry, Fatal };
Uncounted ClassifyUncounted(const QString &error);

// Whether a sync/* job's error is one rclone itself marks as not worth a
// retry (fserrors.NoRetryError). A sync returns its fatal error first, then
// its last plain one, and a no-retry error only when it had nothing else.
// That doesn't make the attempt's errors all no-retry ones: rclone also
// counts errors it never hands back, a failed hash or modtime update among
// them. A backend's own no-retry errors aren't known here.
bool IsNoRetryError(const QString &error);

// The code resolveExitCode (cmd/cmd.go, v1.76.0) gives an error ahead of
// the no-retry and fatal ones, as far as its text tells: 3 for a directory
// not found, 4 for a file not found, 5 for an error fserrors.ShouldRetry
// takes as worth retrying, -1 for anything else. rc hands back an error as
// text only, so the cause is read from the end of it, where Go's "%s: %w"
// wrapping leaves it. That makes `--backup-dir` on a server that refused
// the connection a 5, as the CLI exits, though it's a fatal error that
// isn't retried. A backend's own NoLowLevelRetryError mark makes
// ShouldRetry say no, so an error IsNoLowLevelRetryError knows isn't a 5.
int CauseExitCode(const QString &error);

// Whether an error carries a backend's fserrors.NoLowLevelRetryError mark,
// as far as its text tells (rclone v1.76.0): a local file that changed
// while rclone read it, an sftp server whose host key doesn't match the
// pinned one, and a webdav chunk upload whose retries ran out.
// resolveExitCode gives those 6. The mark doesn't stop cmd.Run retrying
// the whole run, as a no-retry error does. OneDrive's mark on an upload
// session it lost can't be told from its text.
bool IsNoLowLevelRetryError(const QString &error);

// All of resolveExitCode for the error a run ended on: the cause's code,
// then 6 for a no-retry or no-low-level-retry error, then 7 for a fatal
// one, else 1. fatal and noRetry are what the caller knows of the error
// beyond its text.
int ExitCodeForError(const QString &error, bool fatal, bool noRetry);

// Milliseconds in a Go duration as time.ParseDuration reads it ("1m29.5s",
// "750ms", "-2s"), rounded half away from zero, or -1 when Go refuses the
// text (padding, a bare number, a value past about 292 years).
qint64 GoDurationMs(const QString &text);

// The wait cmd.Run makes before its next try when a backend asked for one
// (fserrors.ErrorRetryAfter, which v1.76.0's Swift backend raises for a
// Retry-After over a minute and Cloudinary's for its rate limit). core/stats
// doesn't report a group's retry-after time, but the error's text carries it
// as "try again after <RFC3339 time> (<time left>)", the time left worked out
// when the text was made. cmd.Run waits from the end of the try until that
// time, and a text wrapped into another error (Swift's always is) keeps the
// time left it had when it was made, long before the try ended. So with
// `tryEnd`, the job's endTime in the same clock, the wait runs from there,
// to the nanosecond, and `left` is that wait as Go's Duration.String writes
// it ("2.5725768s"); without it, the time left in the text is all there is.
// The longest wait any of `texts` holds, or a zero wait when none of them
// has one still to come. waitMs rounds up, since time.Sleep waits out a
// wait under a millisecond too. The job card passes every retry-after text
// it saw in the try's stats, since core/stats only shows the latest error.
struct RetryAfter {
  qint64 waitMs = 0;
  QString until;
  QString left;
};
RetryAfter RetryAfterWait(const QStringList &texts,
                          const QString &tryEnd = QString());

// The sync/* call for attempt `attempt` of a run the job card retries.
// rclone checks --max-delete, --max-delete-size and --max-transfer against
// the stats group's own counts, and the CLI's one group carries them across
// attempts. A new group starts at zero, so it gets those caps lowered by
// what the earlier attempts used: bytesSoFar and deletesSoFar, read from
// core/stats, and deletedBytesSoFar, the size of those deletes, which only
// core/transferred lists (-1 when it couldn't be told). A cap the payload's
// _config leaves out is the daemon's own setting, from daemonMain
// (options/get's "main", empty when the daemon didn't answer it). A cap
// that can't be lowered exactly keeps the attempt in the current group
// instead (sameGroup), with current's caps: a --max-delete-size run whose
// deleted bytes aren't known, or a daemon that never said what its caps
// are, which may have any. deletedBytesLost says an earlier group's deletes
// were never all listed and the run left that group anyway, which it does
// while no size cap is set. No group holds their size then, so a size cap
// set since gets 0 bytes left: the next attempt refuses every delete with a
// size rather than pass a cap it can't count. When that attempt has to stay
// in the current group, whose count already holds its own deletes, the cap
// is groupListedBytes, the size of the deletes core/transferred listed for
// that group, so a 0-byte delete still goes through as it would in a group
// of its own.
struct NextAttempt {
  QJsonObject payload;
  bool sameGroup = false;
};
NextAttempt PlanNextAttempt(const QJsonObject &original,
                            const QJsonObject &current, int attempt,
                            qint64 bytesSoFar, qint64 deletesSoFar,
                            const QJsonObject &daemonMain,
                            qint64 deletedBytesSoFar = -1,
                            bool deletedBytesLost = false,
                            qint64 groupListedBytes = 0);

// A delete core/transferred listed, with how many entries one answer gave
// it. A --backup-dir delete that replaces an older backup of the same name
// lists two "deleting" entries for that name (the file, then the old backup
// that DeleteFile removes), often with the same times and size.
struct ListedDelete {
  qint64 size = 0;
  int count = 0;
};
using ListedDeletes = QHash<QString, ListedDelete>;

// Adds the deletes a core/transferred answer lists, keyed by name, size and
// times. A later answer lists what's still kept again, so a key counts as
// often as the one answer that listed it most. DeleteFile refuses a file at
// the --max-delete or --max-delete-size threshold before it counts it, so
// those entries are left out.
void AddDeletes(const QJsonObject &transferred, ListedDeletes *deletes);
// How many deletes, and how many bytes, deletes holds.
qint64 DeleteCount(const ListedDeletes &deletes);
qint64 DeletedBytes(const ListedDeletes &deletes);

// The files a stats group finished, as the output pane has shown them.
// rclone keeps only about the last 100 files a group finished or checked,
// so the card reads core/transferred on every poll and shows each entry
// once. The key is the one ListedDeletes uses plus what the entry did, and
// it counts how often one answer listed it, since two entries can share a
// name, a size and both times.
struct FinishedFiles {
  QHash<QString, int> shown;
  // Shown copies or moves, and shown deletes, that ended without an error:
  // the entries core/stats counts as transfers and deletes.
  qint64 transfers = 0;
  qint64 deletes = 0;
  // Finished files the pane has already said rclone no longer lists.
  qint64 unlisted = 0;
};

struct FinishedLine {
  // "name: Copied (3B)", worded like rclone's own log lines.
  QString text;
  // completed_at, as rclone wrote it.
  QString time;
  bool failed = false;
};

// The lines for the entries of a core/transferred answer that files hasn't
// shown yet, in the answer's order. moving words a transfer as a move
// (sync/move). A file that was only checked gets no line unless the check
// failed.
QList<FinishedLine> NewFinishedFiles(const QJsonObject &transferred,
                                     bool moving, FinishedFiles *files);

// How many more files core/stats counts as transferred or deleted than
// files has shown, less those already reported: what rclone dropped from
// its list between two polls. Counts them as reported.
qint64 NewlyUnlisted(const QJsonObject &stats, FinishedFiles *files);

} // namespace RcJobResult
