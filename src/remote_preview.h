#pragma once

#include "pch.h"
#include "remote_daemon.h"

// The dry runs behind the transfer dialog's Preview Changes and its deletion
// check, when the paths are on the remote rclone's machine.
//
// rclone 1.77 turns core/command off unless the daemon was started with
// --rc-enable-command, so a dry run goes to sync/* whenever that can take it,
// the way the run itself does. Only a dry run sync/* can't take still needs
// core/command, after the DryRunCheck a separate rclone needs.
namespace RemotePreview {

// args are the command and its flags, --dry-run among them. callback gets 0
// and a --use-json-log log, or a non-zero code and the log or the reason.
void Run(const QStringList &args, QObject *context,
         const RemoteDaemon::CommandCallback &callback);

// What a finished sync/* dry run would have logged with --use-json-log, one
// "skipped" line per file, for SyncPreview::Parse. A sync/* call logs to the
// daemon's own console, so this is put together from what rc hands back.
struct Finished {
  // "sync/sync" and friends, and the _config the call carried.
  QString endpoint;
  QJsonObject config;
  // job/status, core/stats and core/transferred's list. core/transferred
  // keeps the last 100 files. The counts in core/stats cover every file, and
  // so does the "combined" report in the job's output, which has no sizes.
  QJsonObject status;
  QJsonObject stats;
  QJsonArray transferred;
  // What the destination holds, for the deletes core/transferred left out. A
  // copy it left out has no size in the log.
  QHash<QString, qint64> deleteSizes;
};
QByteArray LogFor(const Finished &run);

// How many of the files the dry run would delete core/transferred left out.
int UnlistedDeletes(const Finished &run);

} // namespace RemotePreview
