#include "remote_preview.h"
#include "dry_run_check.h"
#include "rclone_rc_engine.h"
#include "sync_preview.h"

namespace RemotePreview {

namespace {

constexpr int kPollMs = 400;

using Finish = std::function<void(int code, const QByteArray &output)>;

int countOf(const QJsonArray &transferred, const QString &what) {
  int count = 0;
  for (const QJsonValue &entry : transferred) {
    if (entry.toObject().value("what").toString() == what) {
      count++;
    }
  }
  return count;
}

QByteArray logLine(const QString &level, const QString &message,
                   const QString &skipped = QString(),
                   const QString &name = QString(), qint64 size = 0) {
  QJsonObject line{{"level", level}, {"msg", message}};
  if (!skipped.isEmpty()) {
    line.insert("skipped", skipped);
    line.insert("object", name);
    line.insert("size", size);
  }
  return QJsonDocument(line).toJson(QJsonDocument::Compact) + '\n';
}

// Asks for what the finished job did and hands the log over.
void Collect(RcloneRcEngine *engine, const RemoteDaemon::Settings &settings,
             const RcloneRcEngine::StartedJob &job, const QJsonObject &status,
             const Finish &finish) {
  engine->coreStats(job.group, engine, [=](const QJsonObject &stats,
                                           const QString &statsError) {
    if (!statsError.isEmpty()) {
      finish(1, statsError.toUtf8());
      return;
    }
    engine->transferred(job.group, engine, [=](const QJsonObject &listed,
                                               const QString &listError) {
      if (!listError.isEmpty()) {
        finish(1, listError.toUtf8());
        return;
      }
      Finished run;
      run.endpoint = job.endpoint;
      run.config = job.payload.value("_config").toObject();
      run.status = status;
      run.stats = stats;
      run.transferred = listed.value("transferred").toArray();
      const int code = status.value("success").toBool() ? 0 : 1;
      if (run.endpoint != QLatin1String("sync/sync") ||
          UnlistedDeletes(run) == 0) {
        finish(code, LogFor(run));
        return;
      }
      // The deletion check adds up what would go, so the files past the last
      // 100 need their sizes from a listing.
      QJsonObject payload{{"fs", job.payload.value("dstFs")},
                          {"remote", QString()},
                          {"opt", QJsonObject{{"recurse", true},
                                              {"filesOnly", true},
                                              {"noModTime", true},
                                              {"noMimeType", true}}}};
      const QJsonObject filter = job.payload.value("_filter").toObject();
      if (!filter.isEmpty() && !filter.value("DeleteExcluded").toBool()) {
        payload.insert("_filter", filter);
      }
      RemoteDaemon::Call(
          settings, "operations/list", payload, engine,
          [=](const QJsonObject &list, const QString &sizesError) {
            if (!sizesError.isEmpty()) {
              finish(1, sizesError.toUtf8());
              return;
            }
            Finished sized = run;
            for (const QJsonValue &entry : list.value("list").toArray()) {
              const QJsonObject file = entry.toObject();
              sized.deleteSizes.insert(file.value("Path").toString(),
                                       file.value("Size").toInteger());
            }
            finish(code, LogFor(sized));
          },
          0);
    });
  });
}

void Watch(RcloneRcEngine *engine, const RemoteDaemon::Settings &settings,
           const RcloneRcEngine::StartedJob &job, const Finish &finish) {
  engine->jobStatus(
      job.jobId, engine,
      [=](const QJsonObject &status, const QString &error) {
        if (!error.isEmpty()) {
          finish(1, error.toUtf8());
          return;
        }
        if (!status.value("finished").toBool()) {
          QTimer::singleShot(kPollMs, engine, [=]() {
            Watch(engine, settings, job, finish);
          });
          return;
        }
        Collect(engine, settings, job, status, finish);
      });
}

} // namespace

void Run(const QStringList &args, QObject *context,
         const RemoteDaemon::CommandCallback &callback) {
  const RemoteDaemon::Settings settings = RemoteDaemon::Load();
  auto *engine = new RcloneRcEngine(context);
  engine->useRemoteDaemon(settings.url, settings.user, settings.password,
                          settings.certificateSha256);
  engine->setReportChanges(true);
  const Finish finish = [engine, callback](int code,
                                           const QByteArray &output) {
    engine->deleteLater();
    if (callback) {
      callback(code, output);
    }
  };

  // A move into an empty or missing folder is one step on many remotes, and
  // then its dry run names no files. The deletion check's rule stops that.
  QStringList syncArgs = args;
  if (args.value(0) == QLatin1String("move")) {
    syncArgs = args.mid(0, 1) +
               SyncPreview::DryRunExtras(SyncPreview::Command::Move, args) +
               args.mid(1);
  }
  engine->runCommand(
      syncArgs, engine,
      [=](const RcloneRcEngine::StartedJob &job) {
        if (job.ownProcess) {
          engine->deleteLater();
          // A separate rclone, where a section's global.dry_run would turn
          // the preview into a real run.
          DryRunCheck::Run(
              args, QProcessEnvironment(), context,
              [args, context, callback](const QString &refusal) {
                if (!refusal.isEmpty()) {
                  callback(1, refusal.toUtf8());
                  return;
                }
                RemoteDaemon::RunCommand(args, context, callback);
              });
          return;
        }
        if (job.jobId < 0) {
          finish(1, job.error.toUtf8());
          return;
        }
        Watch(engine, settings, job, finish);
      },
      RcloneRcEngine::Fallback::Caller);
}

int UnlistedDeletes(const Finished &run) {
  return qMax(0, run.stats.value("deletes").toInt() -
                     countOf(run.transferred, QStringLiteral("deleting")));
}

QByteArray LogFor(const Finished &run) {
  const bool sync = run.endpoint == QLatin1String("sync/sync");
  const bool backup = !run.config.value("BackupDir").toString().isEmpty() ||
                      !run.config.value("Suffix").toString().isEmpty();
  // What rclone logs for each kind of step (v1.76.1 and v1.77.0-beta). Only
  // a sync deletes at the destination, where a backup takes the file. A
  // move's deletes are source files the destination already has.
  const QString copied = run.endpoint == QLatin1String("sync/move")
                             ? QStringLiteral("move")
                             : QStringLiteral("copy");
  const QString deleted = sync && backup
                              ? QStringLiteral("move into backup dir")
                              : QStringLiteral("delete");
  const QString renamed = QStringLiteral("move to a new name");

  QByteArray log;
  bool any = false;
  const auto add = [&](const QString &skipped, const QString &name,
                       qint64 size) {
    any = true;
    log += logLine(QStringLiteral("notice"),
                   QString("%1: %2").arg(name, skipped), skipped, name, size);
  };

  // --track-renames lists a rename twice, as "renaming" and as the "moving"
  // that does it. Every other "moving" is an old copy going into the backup,
  // or --fix-case's rename when there's no backup.
  QSet<QString> listed;
  QSet<QString> renames;
  for (const QJsonValue &entry : run.transferred) {
    const QJsonObject file = entry.toObject();
    const QString what = file.value("what").toString();
    if (what == QLatin1String("renaming")) {
      renames.insert(file.value("name").toString());
    }
  }
  for (const QJsonValue &entry : run.transferred) {
    const QJsonObject file = entry.toObject();
    const QString what = file.value("what").toString();
    const QString name = file.value("name").toString();
    const qint64 size = file.value("size").toInteger();
    const QString error = file.value("error").toString();
    if (!error.isEmpty()) {
      log += logLine(QStringLiteral("error"),
                     QString("%1: %2").arg(name, error));
      continue;
    }
    if (what == QLatin1String("transferring")) {
      listed.insert(name);
      add(copied, name, size);
    } else if (what == QLatin1String("deleting")) {
      listed.insert(name);
      add(deleted, name, size);
    } else if (what == QLatin1String("moving")) {
      listed.insert(name);
      add(backup && !renames.contains(name) ? QStringLiteral("move") : renamed,
          name, size);
    }
  }

  // The rest come from the "combined" report, one "- name", "+ name" or
  // "* name" per file. It calls both halves of a rename changes, so with
  // --track-renames it can't say which files those are.
  QStringList moreDeletes;
  QStringList moreCopies;
  if (!run.config.value("TrackRenames").toBool()) {
    const QJsonArray report =
        run.status.value("output").toObject().value("combined").toArray();
    for (const QJsonValue &entry : report) {
      const QString text = entry.toString();
      const QString name = text.mid(2);
      if (listed.contains(name)) {
        continue;
      }
      if (text.startsWith(QLatin1String("- ")) && sync) {
        moreDeletes << name;
      } else if (text.startsWith(QLatin1String("+ ")) ||
                 text.startsWith(QLatin1String("* "))) {
        moreCopies << name;
      }
    }
  }
  const auto addUnlisted = [&](int count, const QStringList &names,
                               const QString &skipped,
                               const QHash<QString, qint64> &sizes) {
    for (int i = 0; i < count; i++) {
      const QString name =
          i < names.size() ? names.at(i)
                           : QStringLiteral("(a file rclone didn't name)");
      add(skipped, name, sizes.value(name, -1)); // -1 is rclone's "unknown"
    }
  };
  addUnlisted(UnlistedDeletes(run), moreDeletes, deleted, run.deleteSizes);
  addUnlisted(run.stats.value("transfers").toInt() -
                  countOf(run.transferred, QStringLiteral("transferring")),
              moreCopies, copied, {});

  const QString error = run.status.value("error").toString();
  if (!error.isEmpty()) {
    log += logLine(QStringLiteral("error"), error);
  } else {
    const QString untold =
        QStringLiteral("Files that only get a new timestamp aren't listed by "
                       "a remote rclone.");
    log += logLine(QStringLiteral("notice"),
                   any ? untold
                       : QStringLiteral("No files to copy, move or delete. ") +
                             untold);
  }
  return log;
}

} // namespace RemotePreview
