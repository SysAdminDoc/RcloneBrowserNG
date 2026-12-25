#pragma once

#include "pch.h"

// Turns the CLI argument list the app already builds into a native rclone
// remote-control call (sync/copy, sync/move, sync/sync, sync/bisync).
//
// The reason this exists is that the engine used to hand the whole command to
// core/command, which runs the CLI inside the daemon. That works, but it gives
// no per-job stats group, so live bandwidth tuning, graceful stop and batched
// operations have nothing to attach to.
//
// The flag-to-option mapping is NOT hard-coded. rclone reports its own option
// metadata over options/info, and that is where the mapping comes from, for a
// specific reason found while probing rclone v1.75.0: an unknown key inside
// _config is accepted with HTTP 200 and silently ignored. A hand-written table
// with one stale name would therefore drop a flag with no error at all, and
// the flag it dropped could be --dry-run. Deriving the table from the running
// daemon means a name this rclone does not know is never sent; the request is
// refused instead and the caller falls back to core/command.
namespace RcSyncRequest {

struct OptionSpec {
  // "main" lands in _config, "filter" lands in _filter, and "bisync" is a
  // top-level sync/bisync parameter.
  QString section;
  // The JSON key. rclone reports embedded fields as "RulesOpt.ExcludeRule",
  // but the wire form is flat: "ExcludeRule". Sending the nested shape was
  // accepted with 200 and quietly did nothing, so only the last segment is
  // used.
  QString key;
  // rclone's own type name, which decides the JSON shape of the value.
  QString type;
  // Why one job can't set it, empty when it can. rclone 1.77 marks these
  // Global (one value for the whole daemon) or Exec (it runs a program) in
  // options/info and refuses a _config that carries one.
  QString refusal;
};

// Flag ("--dry-run") to spec, built from an options/info response.
using OptionIndex = QHash<QString, OptionSpec>;

OptionIndex IndexOptions(const QJsonObject &optionsInfo);

// options/info has no entry for --delete-before, --delete-during or
// --delete-after, which set ConfigInfo.DeleteMode. They're added to the
// index only when the daemon's options/get reports main.DeleteMode as a
// number, so a rclone that renamed it keeps those runs on core/command.
void AddDeleteModes(OptionIndex *index, const QJsonObject &optionsGet);

// bisync's own flags (--resync, --workdir, --conflict-resolve...) aren't in
// options/info. sync/bisync takes them as top-level parameters, and the
// daemon's rc/list help for sync/bisync names each one with its type
// ("- resync - (bool) ..."), so they're added from there as section
// "bisync", the flag being the name in kebab case. sync/bisync ignores a
// parameter it doesn't know with no error (measured on v1.76.1), so a flag
// the help doesn't name is never sent. -1 is --resync's short form.
void AddBisyncFlags(OptionIndex *index, const QString &bisyncHelp);

// CLI flags turned into the _config and _filter objects, and the sync/bisync
// parameters when bisync is true (any other call refuses a bisync flag).
// Anything that isn't a flag comes back in positional. ok is false, with
// reason set, as soon as one flag can't be mapped.
struct Options {
  bool ok = false;
  QString reason;
  QJsonObject config;
  QJsonObject filter;
  QStringList positional;
  // --retries and --retries-sleep, which never reach _config: rclone's sync
  // calls don't retry, so the caller has to. 3 attempts and no pause are
  // rclone's defaults.
  int retries = 3;
  qint64 retriesSleepMs = 0;
  // The same two as _config would carry them, only those given. Build puts
  // them into a bisync's _config for --resilient's copy retry, which reads
  // them there. --resilient itself is refused (see AddBisyncFlags), so they
  // change nothing until it can be sent.
  QJsonObject retryConfig;
  // The sync/bisync parameters, keyed the way the daemon names them.
  QJsonObject bisync;
};

Options MapOptions(const QStringList &tokens, const OptionIndex &index,
                   bool bisync = false);

struct Request {
  bool usable = false;
  // "sync/copy" and friends.
  QString endpoint;
  QJsonObject payload;
  // The two positional paths, so the caller can check the source is a
  // directory before committing to this route.
  QString source;
  QString dest;
  // Why the request cannot be built, for the log and the tests.
  QString reason;
  // How many times to run the call before giving up, and the pause between
  // runs, from --retries and --retries-sleep.
  int retries = 3;
  qint64 retriesSleepMs = 0;
};

Request Build(const QStringList &args, const QString &group,
              const OptionIndex &index);

// What a run on a remote daemon gets when it needs core/command, which
// rclone 1.77 turns off unless the daemon started with --rc-enable-command.
// reason is why sync/* can't take the run, when that's known. One line,
// since the transfer dialog shows an error's last line.
inline QString CommandDisabledMessage(const QString &reason = QString()) {
  return QString("This needs a separate rclone on the remote computer%1, and "
                 "rclone 1.77 and later only start one when the daemon runs "
                 "with --rc-enable-command. Add that to the rclone rcd "
                 "command there and restart it.")
      .arg(reason.isEmpty() ? QString() : QString(" (%1)").arg(reason));
}

// Why a request Build allows still has to run as a separate rclone, given
// the daemon's config/dump answer and the NAME=value environment the daemon
// runs with, or empty when it can go to sync/*. A remote's section (a key or
// a value), an RCLONE_CONFIG_<REMOTE>_GLOBAL.<OPTION> variable or a path in
// an RCLONE_ variable can set a global. option, which rclone applies on the
// command line and skips for a job started over rc.
QString ConfigGlobalsReason(const QJsonObject &dump,
                            const QStringList &environment);

// True when the arguments (the command and its flags) turn --dry-run on:
// --dry-run, -n, a short flag cluster holding n, or --dry-run= with a value
// Go reads as true. Everything after a "--" is a path.
bool IsDryRun(const QStringList &args);

// What in the daemon's config/dump answer or the NAME=value environment sets
// global.dry_run to anything Go doesn't read as true, or empty when nothing
// does. The CLI applies it over --dry-run, so a dry run it turns off would
// run for real.
QString DryRunGlobalReason(const QJsonObject &dump,
                           const QStringList &environment);

// "config", "dump", --ask-password=false and the command's own --config
// and --password-command, in either form and before a "--", so `rclone
// config dump` run the way the command runs reads the rclone.conf the
// command reads.
QStringList ConfigDumpArguments(const QStringList &args);

// The object `rclone config dump` printed, from output that may carry log
// lines too. False when there is none.
bool ParseConfigDump(const QByteArray &output, QJsonObject *dump);

// Why a job whose _config is config can't run on a daemon whose own
// settings are daemonMain (options/get's "main"), or empty. A job keeps
// every setting its _config leaves out at the daemon's value, so the
// daemon's --compare-dest or --copy-dest (an RCLONE_ variable it started
// with, say) and the task's other one make the pair the CLI refuses.
QString DaemonConflictReason(const QJsonObject &config,
                             const QJsonObject &daemonMain);

// The index of the ':' that ends a path's remote part, found the way
// rclone's fs/fspath.Parse finds it, or -1 for a local path.
qsizetype RemoteColon(const QString &path);

// Where operations/stat looks to see what a path is: the fs holding it and
// its name there. An empty remote means the path is a root. An empty fs
// with a remote is a local path with no folder in it.
struct StatTarget {
  QString fs;
  QString remote;
};
StatTarget StatTargetFor(const QString &path);

} // namespace RcSyncRequest
