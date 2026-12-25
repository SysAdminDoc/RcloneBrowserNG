#include "sync_preview.h"
#include "connection_string.h"
#include "rclone_flags.h"
#include "rclone_number.h"
#include <algorithm>
#include <limits>

namespace SyncPreview {

namespace {

// A replaced file's old copy is logged under its name at the destination,
// and the copy that replaces it under the source's name. The two can differ
// in case on a case-insensitive remote (Windows), in Unicode normalization,
// or through --name-transform (measured on v1.76.0: A.txt copied over a.txt,
// and a.txt copied as A.TXT with all,uppercase), so they're paired the way
// rclone's march pairs names: NFC, then Go's strings.ToLower, which lowers
// each character on its own (I with a dot above becomes a plain i). Unicode
// case folding leaves that one alone, and so does QChar::toLower, which
// skips a character whose full lowercase is longer than one character. In
// Unicode only U+0130 has one.
QString PairKey(const QString &path) {
  const QList<uint> points =
      path.normalized(QString::NormalizationForm_C).toUcs4();
  std::u32string lowered;
  lowered.reserve(static_cast<size_t>(points.size()));
  for (const uint point : points) {
    lowered.push_back(point == 0x130
                          ? U'i'
                          : QChar::toLower(static_cast<char32_t>(point)));
  }
  return QString::fromStdU32String(lowered);
}

// With --suffix the old copy moves to its own name plus the suffix, or with
// --suffix-keep-extension to the suffix before the extensions ("a.tar.gz"
// to "a-old.tar.gz", measured).
bool LooksLikeBackupName(const QString &object, const QString &target) {
  const QString from = PairKey(object);
  const QString to = PairKey(target);
  if (to.size() <= from.size()) {
    return false;
  }
  const qsizetype name = from.lastIndexOf(QChar('/')) + 1;
  qsizetype split = from.size();
  while (split >= name) {
    if (to.startsWith(QStringView(from).left(split)) &&
        to.endsWith(QStringView(from).mid(split))) {
      return true;
    }
    if (split == 0) {
      break;
    }
    split = from.lastIndexOf(QChar('.'), split - 1);
  }
  return false;
}

// The values Go's strconv.ParseBool reads as false, which pflag uses for a
// bool flag's =value.
bool IsGoFalse(QStringView value) {
  return value == u"0" || value == u"f" || value == u"F" ||
         value == u"false" || value == u"FALSE" || value == u"False";
}

// The options EffectiveArguments carries over, by flag, with the name a
// connection string's global. option uses for it. Bisync's own flags and
// the filter's aren't in rclone's main config, which is all global. sets.
struct ReadOption {
  const char *flag;
  const char *global;
  bool list; // a stringArray, whose environment value is a CSV list
};
const ReadOption kReadOptions[] = {
    {"backup-dir", "backup_dir", false},
    {"backup-dir1", nullptr, false},
    {"backup-dir2", nullptr, false},
    {"suffix", "suffix", false},
    {"track-renames", "track_renames", false},
    {"fix-case", "fix_case", false},
    {"delete-excluded", nullptr, false},
    {"delete-before", nullptr, false},
    {"max-delete", "max_delete", false},
    {"max-delete-size", "max_delete_size", false},
    {"files-from", nullptr, true},
    {"files-from-raw", nullptr, true},
    {"files-from0", nullptr, true},
    {"compare-dest", "compare_dest", true},
    {"copy-dest", "copy_dest", true},
};

using ConnectionString::ListFields;

// The variable that sets a remote's option (ConfigToEnv in fs/config.go).
QString SectionVariable(const QString &section, const QString &key) {
  return "RCLONE_CONFIG_" +
         (section + QLatin1Char('_') +
          QString(key).replace(QLatin1Char('-'), QLatin1Char('_')))
             .toUpper();
}

// The text an alias or a crypt opens for path below its own remote
// (fspath.JoinRootPath).
QString JoinRootPath(const QString &remote, const QString &path) {
  const QString from = QDir::fromNativeSeparators(remote);
  if (path.isEmpty()) {
    return from;
  }
  const QString root = ConnectionString::Parse(from).path;
  return from.left(from.size() - root.size()) +
         QDir::cleanPath(root.isEmpty() ? path : root + "/" + path);
}

// The local folder path names, through any alias or local remotes in
// config, or an empty string when it names anything else. A remote with a
// setting of its own can work differently, so only these keys pass.
QString LocalFolderOf(const QString &path, const QJsonObject &config,
                      int depth = 0) {
  const ConnectionString::Parsed parsed = ConnectionString::Parse(path);
  if (!parsed.valid || !parsed.options.isEmpty() || depth >= 16) {
    return QString();
  }
  if (parsed.name.isEmpty()) {
    return path;
  }
  const QJsonObject section = config.value(parsed.name).toObject();
  for (auto it = section.constBegin(); it != section.constEnd(); ++it) {
    if (it.key() != QLatin1String("type") &&
        it.key() != QLatin1String("remote") &&
        it.key() != QLatin1String("description") &&
        !it.key().startsWith(QLatin1String("global."))) {
      return QString();
    }
  }
  const QString type = section.value(QStringLiteral("type")).toString();
  const QString remote = section.value(QStringLiteral("remote")).toString();
  if (type == QLatin1String("local") && remote.isEmpty()) {
    return parsed.path;
  }
  if (type != QLatin1String("alias") || remote.isEmpty()) {
    return QString();
  }
  return LocalFolderOf(JoinRootPath(remote, parsed.path), config, depth + 1);
}

// The deletes a --max-delete= or --max-delete-size= lets through.
qint64 CapIn(const QString &option) {
  const QString value = option.section(QLatin1Char('='), 1);
  qint64 cap = -1;
  const bool read =
      option.startsWith(QLatin1String("--max-delete-size="))
          ? RcloneNumber::ParseSize(value, &cap) ==
                RcloneNumber::SizeError::None
          : RcloneNumber::ScanInt(value, &cap);
  return read && cap >= 0 ? cap : std::numeric_limits<qint64>::max();
}

// Reads the global. options rclone sets from the paths it opens: those in
// the path's connection string, and those rclone.conf or the environment
// gives its remote.
class PathGlobals {
public:
  PathGlobals(const QProcessEnvironment &environment, const QJsonObject &config)
      : mEnvironment(environment), mConfig(config) {}

  // Appends a --flag=value for each global. option of path, then those of
  // the remotes its options name (an alias's remote=, say), which rclone
  // opens after it.
  void open(const QString &path, QStringList &globals, int depth = 0) {
    // rclone hands back a path whose text it already opened, without setting
    // its options again (fs/cache). The two limits end remotes that name each
    // other.
    const ConnectionString::Parsed parsed = ConnectionString::Parse(path);
    if (!parsed.valid || depth >= 16 || mOpened.size() >= 256 ||
        mOpened.contains(path)) {
      return;
    }
    mOpened.insert(path);
    // The backend an on-the-fly path names (":combine,..."), or the type a
    // configured remote has, which is empty when nothing here gives it.
    QString type = QStringLiteral("local");
    if (parsed.name.startsWith(QLatin1Char(':'))) {
      type = parsed.name.mid(1);
    } else if (!parsed.name.isEmpty()) {
      type = read(parsed, QString(), QStringLiteral("type"));
    }
    for (const ReadOption &known : kReadOptions) {
      if (known.global != nullptr) {
        const QString value =
            read(parsed, QString(),
                 QStringLiteral("global.") + QLatin1String(known.global));
        if (!value.isNull()) {
          globals << "--" + QString::fromLatin1(known.flag) + "=" + value;
        }
      }
    }

    // The backends that open another remote. No other option is opened, so a
    // path in a description or a global.backup_dir isn't.
    static const QStringList kOneRemote{
        QStringLiteral("alias"),    QStringLiteral("archive"),
        QStringLiteral("cache"),    QStringLiteral("chunker"),
        QStringLiteral("compress"), QStringLiteral("crypt"),
        QStringLiteral("hasher")};
    if (type.isEmpty() || kOneRemote.contains(type)) {
      const QString remote = read(parsed, type, QStringLiteral("remote"));
      if (!remote.isEmpty()) {
        open(JoinRootPath(remote, parsed.path), globals, depth + 1);
      }
    }
    const bool combine = type == QLatin1String("combine");
    if (!type.isEmpty() && !combine && type != QLatin1String("union")) {
      return;
    }
    // A union's or a combine's upstreams is a list, and rclone opens every
    // entry. A union reads its older remotes only when upstreams is empty
    // (backend/union NewFs), and a combine has none.
    QString upstreams = read(parsed, type, QStringLiteral("upstreams"));
    if (upstreams.isEmpty() && !combine) {
      upstreams = read(parsed, type, QStringLiteral("remotes"));
    }
    QStringList caps[2];
    for (QString upstream : ListFields(upstreams, QLatin1Char(' '))) {
      const qsizetype equals = upstream.indexOf(QLatin1Char('='));
      if (combine) {
        // backend/combine splits an entry at its first '=', so the dir
        // before it can hold a ',' or a ':'.
        upstream = upstream.mid(equals + 1);
      } else if (type.isEmpty()) {
        // It may be a union or a combine. A dir= that comes before any ':'
        // or ',' can only be a combine's.
        qsizetype stop = 0;
        while (stop < upstream.size() &&
               upstream.at(stop) != QLatin1Char(':') &&
               upstream.at(stop) != QLatin1Char(',')) {
          stop++;
        }
        if (equals > 0 && equals < stop) {
          upstream = upstream.mid(equals + 1);
        }
      }
      QStringList set;
      open(upstream, set, depth + 1);
      globals << set;
      const QStringList counts = set.filter(QStringLiteral("--max-delete="));
      const QStringList sizes =
          set.filter(QStringLiteral("--max-delete-size="));
      caps[0] << counts.mid(counts.size() - 1);
      caps[1] << sizes.mid(sizes.size() - 1);
    }
    // rclone opens them at the same time, so the cap any of them sets can be
    // the one that stays (measured on v1.76.1: caps 0 and 100 stopped five
    // runs of six). The lowest is the one to warn about.
    for (const QStringList &each : caps) {
      const auto lowest =
          std::min_element(each.begin(), each.end(),
                           [](const QString &a, const QString &b) {
                             return CapIn(a) < CapIn(b);
                           });
      if (lowest != each.end() && *lowest != each.last()) {
        globals << *lowest;
      }
    }
  }

private:
  // The value rclone takes for one of the remote's options, null when
  // nothing sets it: the last one in the connection string, then
  // RCLONE_<TYPE>_<KEY> for the backend's own options, then the remote's
  // variable, then its section in rclone.conf, where an empty value counts
  // as none (fs/configmap.go, measured on v1.76.1). A plain path reads
  // [local].
  QString read(const ConnectionString::Parsed &parsed, const QString &type,
               const QString &key) const {
    for (qsizetype i = parsed.options.size() - 1; i >= 0; i--) {
      if (parsed.options.at(i).key == key) {
        const QString value = parsed.options.at(i).value;
        return value.isNull() ? QStringLiteral("") : value;
      }
    }
    const QString name =
        parsed.name.isEmpty() ? QStringLiteral("local") : parsed.name;
    for (const QString &variable :
         {type.isEmpty() ? QString()
                         : "RCLONE_" + (type + QLatin1Char('_') + key).toUpper(),
          SectionVariable(name, key)}) {
      if (!variable.isEmpty() && mEnvironment.contains(variable)) {
        const QString value = mEnvironment.value(variable);
        return value.isNull() ? QStringLiteral("") : value;
      }
    }
    const QString value =
        mConfig.value(name).toObject().value(key).toString();
    return value.isEmpty() ? QString() : value;
  }

  const QProcessEnvironment &mEnvironment;
  const QJsonObject &mConfig;
  QSet<QString> mOpened;
};

// The flags that make a removed file go into a backup instead, as the
// summary names them.
QString BackupFlagNames(Command command) {
  return command == Command::Bisync
             ? QStringLiteral("--backup-dir, --backup-dir1, --backup-dir2 or "
                              "--suffix")
             : QStringLiteral("--backup-dir or --suffix");
}

} // namespace

QString CommandName(Command command) {
  switch (command) {
  case Command::Copy:
    return QStringLiteral("Copy");
  case Command::Move:
    return QStringLiteral("Move");
  case Command::Bisync:
    return QStringLiteral("Bisync");
  case Command::Sync:
    break;
  }
  return QStringLiteral("Sync");
}

RunFlags FlagsIn(const QStringList &arguments) {
  static const QStringList kStringFlags{
      QStringLiteral("--backup-dir"), QStringLiteral("--backup-dir1"),
      QStringLiteral("--backup-dir2"), QStringLiteral("--suffix")};
  static const QStringList kBoolFlags{QStringLiteral("--track-renames"),
                                      QStringLiteral("--fix-case"),
                                      QStringLiteral("--delete-excluded"),
                                      QStringLiteral("--delete-before")};
  // The last value of each, by its place in the lists above.
  bool strings[4] = {false, false, false, false};
  bool bools[4] = {false, false, false, false};
  for (qsizetype i = 0; i < arguments.size(); i++) {
    const QString &arg = arguments.at(i);
    const qsizetype equals = arg.indexOf(QLatin1Char('='));
    const QString name = equals > 0 ? arg.left(equals) : arg;
    QString value = equals > 0 ? arg.mid(equals + 1) : QString();
    if (RcloneFlags::TakesNext(arg) && i + 1 < arguments.size()) {
      value = arguments.at(++i); // even one that looks like a flag
    }
    const qsizetype stringAt = kStringFlags.indexOf(name);
    const qsizetype boolAt = kBoolFlags.indexOf(name);
    if (stringAt >= 0) {
      strings[stringAt] = !value.isEmpty();
    } else if (boolAt >= 0) {
      bools[boolAt] = equals < 0 || !IsGoFalse(value);
    }
  }
  RunFlags flags;
  flags.backup = strings[0] || strings[1] || strings[2] || strings[3];
  flags.renames = bools[0] || bools[1];
  flags.deleteExcluded = bools[2];
  flags.deleteBefore = bools[3];
  return flags;
}

QStringList EffectiveArguments(const QStringList &arguments,
                               const QProcessEnvironment &environment,
                               const QJsonObject &config) {
  QStringList defaults;
  for (const ReadOption &option : kReadOptions) {
    const QString flag = QString::fromLatin1(option.flag);
    const QString key =
        "RCLONE_" + flag.toUpper().replace(QLatin1Char('-'), QLatin1Char('_'));
    if (!environment.contains(key)) {
      continue;
    }
    const QString value = environment.value(key);
    if (option.list && value.isEmpty()) {
      continue; // an empty list
    }
    defaults << "--" + flag + "=" + value;
  }

  // rclone sets a path's global. options when it opens the path, so one
  // from a later path wins. It opens the source and the destination first
  // (cmd.NewFsSrcDst), and the rest come below. Only these flags name a
  // path, and no other flag's value is opened, whatever it looks like. The
  // first argument that's neither a flag nor a flag's value is the command.
  enum PathFlag { BackupDir, BackupDir1, BackupDir2, CompareDest, CopyDest };
  static const QStringList kPathFlags{
      QStringLiteral("--backup-dir"), QStringLiteral("--backup-dir1"),
      QStringLiteral("--backup-dir2"), QStringLiteral("--compare-dest"),
      QStringLiteral("--copy-dest")};
  QStringList positional;
  QString backupDirs[3]; // the last value of each, as a string flag keeps
  QStringList compareDests;
  QStringList copyDests;
  const QStringList all = defaults + arguments;
  for (qsizetype i = 0; i < all.size(); i++) {
    const QString &arg = all.at(i);
    if (!arg.startsWith(QLatin1Char('-'))) {
      positional << arg;
      continue;
    }
    const qsizetype equals = arg.indexOf(QLatin1Char('='));
    QString value = equals > 0 ? arg.mid(equals + 1) : QString();
    if (RcloneFlags::TakesNext(arg) && i + 1 < all.size()) {
      value = all.at(++i); // even one that starts with -
    }
    const qsizetype flag = kPathFlags.indexOf(equals > 0 ? arg.left(equals)
                                                         : arg);
    if (flag < 0) {
      continue;
    }
    // Both are lists. An environment variable's value is a CSV list, and
    // each one on the command line adds to it.
    const QStringList values =
        i < defaults.size() ? ListFields(value, QLatin1Char(','))
                            : QStringList{value};
    if (flag == CompareDest) {
      compareDests << values;
    } else if (flag == CopyDest) {
      copyDests << values;
    } else {
      backupDirs[flag] = value;
    }
  }

  PathGlobals opener(environment, config);
  QStringList globals;
  for (const QString &path : positional.mid(1)) {
    opener.open(path, globals);
  }
  if (arguments.value(0) == QLatin1String("bisync")) {
    // Bisync runs on a copy of the config made once both paths are open
    // (fs.AddConfig in cmd/bisync/operations.go), and a backup folder it
    // opens later sets its options on the process's own config, which the
    // run doesn't read. Measured on v1.76.0: --backup-dir2 with
    // global.max_delete_size=1b moved every file and stopped nothing.
    return defaults + arguments + globals;
  }
  // A path's global.backup_dir, global.compare_dest or global.copy_dest
  // replaces the flag's value, a list for the last two, and then rclone
  // never opens what the flag names.
  QString backup = backupDirs[BackupDir];
  const auto replacePaths = [&backup, &compareDests,
                             &copyDests](const QStringList &set) {
    for (const QString &global : set) {
      const QString name = global.section(QLatin1Char('='), 0, 0);
      const QString value = global.section(QLatin1Char('='), 1);
      if (name == QLatin1String("--backup-dir")) {
        backup = value;
      } else if (name == QLatin1String("--compare-dest")) {
        compareDests = ListFields(value, QLatin1Char(','));
      } else if (name == QLatin1String("--copy-dest")) {
        copyDests = ListFields(value, QLatin1Char(','));
      }
    }
  };
  replacePaths(globals);
  // newSyncCopyMove (fs/sync/sync.go) takes --track-renames and settles the
  // backup folder before it opens that folder, then reads the --compare-dest
  // list, or else the --copy-dest one, and opens each entry. So what those
  // folders set counts only where rclone reads it later, which is those two
  // lists (from the backup folder), the caps and --fix-case. Measured on
  // v1.76.0: a backup folder's global.track_renames left the rename
  // untracked, and its global.fix_case fixed the case.
  const auto openFolders = [&](bool again) {
    QStringList later;
    if (!backup.isEmpty()) {
      opener.open(backup, later);
    }
    replacePaths(later);
    for (const QString &path :
         compareDests.isEmpty() ? copyDests : compareDests) {
      opener.open(path, later);
    }
    for (const QString &global : std::as_const(later)) {
      const QString name = global.section(QLatin1Char('='), 0, 0);
      if (name == QLatin1String("--max-delete") ||
          name == QLatin1String("--max-delete-size") ||
          name == QLatin1String("--fix-case") ||
          (again && name != QLatin1String("--track-renames"))) {
        globals << global;
      }
    }
    replacePaths(later);
  };
  // A --delete-before sync builds the run a second time after its delete
  // pass, and reads everything those folders set but --track-renames, which
  // the copy pass has no use for. That can name another backup or compare
  // folder, and rclone opens it then (measured on v1.76.1: a compare
  // folder's global.suffix turned a backup on, and the cap of a folder named
  // by a backup folder's global.backup_dir stopped the run).
  const bool twice = arguments.value(0) == QLatin1String("sync") &&
                     FlagsIn(defaults + arguments).deleteBefore;
  openFolders(twice);
  if (twice) {
    openFolders(false);
  }
  return defaults + arguments + globals;
}

QStringList DryRunExtras(Command command,
                         const QStringList &effectiveArguments) {
  if (command != Command::Move) {
    return {};
  }
  for (const QString &arg : effectiveArguments) {
    const QString name = arg.section(QLatin1Char('='), 0, 0);
    if (name == QLatin1String("--files-from") ||
        name == QLatin1String("--files-from-raw") ||
        name == QLatin1String("--files-from0")) {
      return {};
    }
  }
  // No real file has this name.
  return {QStringLiteral("--exclude-if-present"),
          QStringLiteral(".rclone-browser-ng-dry-run-matches-nothing")};
}

bool MoveOnlyRenames(const QString &source, const QString &dest,
                     const QJsonObject &config) {
  const QString from = LocalFolderOf(source, config);
  const QString into = LocalFolderOf(dest, config);
  if (from.isEmpty() || into.isEmpty()) {
    return false; // not a folder on this PC
  }
  const QFileInfo target(into);
  if (target.exists() || target.isSymLink()) {
    return false;
  }
  // rclone makes the missing parents, so the closest one that's there says
  // which drive the files land on.
  QString above = target.absolutePath();
  while (!QFileInfo::exists(above)) {
    const QString next = QFileInfo(above).absolutePath();
    if (next == above) {
      return false;
    }
    above = next;
  }
  const QStorageInfo fromDrive(QFileInfo(from).canonicalFilePath());
  const QStorageInfo toDrive(QFileInfo(above).canonicalFilePath());
  return fromDrive.isValid() && toDrive.isValid() &&
         fromDrive.device() == toDrive.device();
}

QProcessEnvironment DryRunEnvironment(QProcessEnvironment environment,
                                      Command command,
                                      const QJsonObject &config) {
  if (command == Command::Bisync) {
    return environment;
  }
  environment.remove(QStringLiteral("RCLONE_MAX_DELETE"));
  environment.remove(QStringLiteral("RCLONE_MAX_DELETE_SIZE"));
  static const QStringList kCaps{QStringLiteral("global.max_delete"),
                                 QStringLiteral("global.max_delete_size")};
  // A remote's variable wins over its section, so a cap there is lifted
  // with a value that means no cap, and one inside a path is renamed.
  const auto uncapped = [](const QString &name, const QString &value) {
    const QString upper = name.toUpper();
    return upper.endsWith(QLatin1String("GLOBAL.MAX_DELETE"))
               ? QStringLiteral("-1")
           : upper.endsWith(QLatin1String("GLOBAL.MAX_DELETE_SIZE"))
               ? QStringLiteral("off")
               : ConnectionString::IgnoreOptionsInValue(name, value, kCaps);
  };
  for (const QString &name : environment.keys()) {
    if (name.startsWith(QLatin1String("RCLONE_"), Qt::CaseInsensitive)) {
      const QString value = environment.value(name);
      const QString kept = uncapped(name, value);
      if (kept != value) {
        environment.insert(name, kept);
      }
    }
  }
  for (auto it = config.constBegin(); it != config.constEnd(); ++it) {
    const QJsonObject section = it.value().toObject();
    for (auto key = section.constBegin(); key != section.constEnd(); ++key) {
      const QString variable = SectionVariable(it.key(), key.key());
      const QString value = key.value().toString();
      const QString kept = uncapped(key.key(), value);
      if (kept != value && !environment.contains(variable)) {
        environment.insert(variable, kept);
      }
    }
  }
  return environment;
}

Summary Parse(const QByteArray &jsonLog, int maxDeletionsListed,
              Command command, RunFlags flags) {
  Summary summary;
  summary.command = command;
  summary.flags = flags;
  // A replaced file's old copy going into the backup is a "move" (or "move
  // to a.txt.bak" with --suffix) next to the "copy" that replaces it. A
  // --track-renames or --fix-case rename is a "move to <new name>" with no
  // copy, and under `rclone move` the transfer itself is a move, logged
  // after the old copy's when there is one (all measured on v1.76.0).
  struct LoggedMove {
    QString object;
    QString target; // empty for a plain "move"
    qint64 size = 0;
  };
  QList<LoggedMove> moves;
  QSet<QString> copied;

  const QList<QByteArray> lines = jsonLog.split('\n');
  for (const QByteArray &rawLine : lines) {
    const QByteArray line = rawLine.trimmed();
    if (line.isEmpty()) {
      continue;
    }

    const QJsonDocument document = QJsonDocument::fromJson(line);
    if (!document.isObject()) {
      continue; // plain-text noise from an older rclone
    }
    const QJsonObject object = document.object();

    if (object.value("level").toString() == QLatin1String("error")) {
      const QString message = object.value("msg").toString().trimmed();
      if (!message.isEmpty() && summary.error.isEmpty()) {
        summary.error = message;
      }
      continue;
    }

    const QString skipped = object.value("skipped").toString();
    if (skipped.isEmpty()) {
      continue;
    }

    const qint64 size = static_cast<qint64>(object.value("size").toDouble());
    const QString path = object.value("object").toString();

    const bool toBackup = skipped == QLatin1String("move into backup dir");
    if (skipped == QLatin1String("delete") || toBackup) {
      summary.toDelete++;
      if (toBackup) {
        summary.toBackup++;
      }
      if (size > 0) {
        summary.deleteBytes += size;
      }
      if (summary.deletions.size() < maxDeletionsListed) {
        summary.deletions << path;
      } else {
        summary.moreDeletions++;
      }
    } else if (skipped == QLatin1String("move")) {
      moves.append({path, QString(), size});
    } else if (skipped.startsWith(QLatin1String("move to "))) {
      moves.append({path, skipped.mid(8), size});
    } else if (skipped == QLatin1String("copy")) {
      copied.insert(PairKey(path));
      summary.toTransfer++;
      if (size > 0) {
        summary.transferBytes += size;
      }
    } else if (skipped == QLatin1String("rename")) {
      // A bisync logs one for each copy of a conflict it renames, two by
      // default (measured on v1.76.1).
      summary.renamed++;
    } else if (skipped == QLatin1String("update modification time")) {
      // Not "update directory metadata", which -M logs for a folder.
      summary.toUpdate++;
    }
  }

  // --fix-case renames a destination file whose name differs from the
  // source's only in case or Unicode form "to" the source's name. When the
  // file is replaced too, the real run then moves the renamed file's old
  // copy into the backup, which the dry run doesn't log: its rename hands
  // the replace no file to back up (measured on v1.76.0).
  QList<LoggedMove> others;
  QSet<QString> caseRenamed;
  for (const LoggedMove &move : std::as_const(moves)) {
    if (flags.renames && !move.target.isEmpty() &&
        move.target != move.object &&
        PairKey(move.target) == PairKey(move.object)) {
      summary.renamed++;
      caseRenamed.insert(PairKey(move.object));
    } else {
      others.append(move);
    }
  }

  QSet<QString> transferred;
  if (command == Command::Move) {
    // One move per file is the transfer, the last one logged for it. Any
    // other is its old copy going into the backup.
    QHash<QString, qint64> lastSize;
    QHash<QString, int> count;
    for (const LoggedMove &move : std::as_const(others)) {
      const QString key = PairKey(move.object);
      lastSize.insert(key, move.size);
      count[key]++;
    }
    for (auto it = count.constBegin(); it != count.constEnd(); ++it) {
      transferred.insert(it.key());
      summary.moved++;
      summary.replacedIntoBackup += it.value() - 1;
      summary.toTransfer++;
      const qint64 size = lastSize.value(it.key());
      if (size > 0) {
        summary.transferBytes += size;
      }
    }
  } else {
    transferred = copied;
    for (const LoggedMove &move : std::as_const(others)) {
      // A rename is always "move to" another name, so a plain move without
      // a copy found for it is still an old copy going into the backup.
      // Without --track-renames or --fix-case nothing renames, so a "move
      // to" a name --name-transform made is one too.
      if (!flags.renames || copied.contains(PairKey(move.object)) ||
          move.target.isEmpty() ||
          LooksLikeBackupName(move.object, move.target)) {
        summary.replacedIntoBackup++;
      } else {
        summary.renamed++;
      }
    }
  }

  if (flags.backup) {
    for (const QString &key : std::as_const(caseRenamed)) {
      if (transferred.contains(key)) {
        summary.replacedIntoBackup++;
      }
    }
  }
  return summary;
}

namespace {

// `rclone move` deletes nothing at the destination by itself. What its dry
// run logs as a delete is a source file that needs no transfer, which the
// real run removes from the source (measured on v1.76.1).
QString FromSource(const Summary &summary) {
  return summary.command == Command::Move ? QStringLiteral(" from the source")
                                          : QString();
}

} // namespace

QString Headline(const Summary &summary) {
  QStringList parts;
  if (summary.toTransfer > 0) {
    parts << QString("%1 to transfer").arg(summary.toTransfer);
  }
  if (summary.toUpdate > 0) {
    parts << QString("%1 timestamp update%2")
                 .arg(summary.toUpdate)
                 .arg(summary.toUpdate == 1 ? "" : "s");
  }
  if (summary.renamed > 0) {
    parts << QString("%1 to rename").arg(summary.renamed);
  }
  const int deleted = summary.toDelete - summary.toBackup;
  if (deleted > 0) {
    parts << QString("%1 to delete%2").arg(deleted).arg(FromSource(summary));
  }
  if (summary.toBackup > 0) {
    parts << QString("%1 to move into the backup").arg(summary.toBackup);
  }
  if (parts.isEmpty()) {
    return QStringLiteral("Nothing to do: the destination already matches.");
  }
  return parts.join(", ") + ".";
}

namespace {

QString Files(int count) {
  return QString("%1 file%2").arg(count).arg(count == 1 ? "" : "s");
}

QString Removing(const Summary &summary) {
  if (summary.toBackup == 0) {
    return QStringLiteral("deleting");
  }
  return summary.toDelete > summary.toBackup
             ? QStringLiteral("deleting or moving")
             : QStringLiteral("moving");
}

// "a", "a and b", "a, b and c".
QString JoinWithAnd(const QStringList &parts) {
  if (parts.size() < 2) {
    return parts.join(QString());
  }
  return parts.mid(0, parts.size() - 1).join(", ") + " and " + parts.last();
}

// With a backup, a timestamp update can be an upload: on a remote that
// can't set a file's time in place, rclone uploads the file again and its
// old copy goes into the backup, which counts like a replaced file's
// (measured on v1.76.0 against rclone's own WebDAV server). The dry run
// logs only the update.
int Reuploads(const Summary &summary) {
  return summary.flags.backup ? summary.toUpdate : 0;
}

} // namespace

QString DeletionTitle(const Summary &summary) {
  const QString run = CommandName(summary.command);
  const int moved = summary.toBackup;
  const int deleted = summary.toDelete - moved;
  if (summary.toDelete == 0) {
    QStringList parts;
    if (summary.moved > 0) {
      parts << "move " + Files(summary.moved);
    }
    if (summary.renamed > 0) {
      parts << "rename " + Files(summary.renamed);
    }
    if (summary.replacedIntoBackup > 0) {
      parts << "move old copies of " + Files(summary.replacedIntoBackup) +
                   " into the backup";
    }
    if (Reuploads(summary) > 0) {
      parts << "update the time on " + Files(Reuploads(summary));
    }
    if (parts.isEmpty()) {
      return run + " could stop at a delete cap";
    }
    return run + " will " + JoinWithAnd(parts);
  }
  if (moved == 0) {
    return run + " will delete " + Files(deleted) + FromSource(summary);
  }
  if (deleted == 0) {
    return run + " will move " + Files(moved) + " into the backup";
  }
  return QString("%1 will delete %2 and move %3 into the backup")
      .arg(run, Files(deleted))
      .arg(moved);
}

QString NoDeleteDetail(const Summary &summary) {
  QStringList lines;
  lines << "Nothing is removed from the destination, but rclone can count "
           "parts of this " +
               CommandName(summary.command).toLower() +
               " against the delete cap.";
  if (summary.replacedIntoBackup > 0) {
    lines << "Each file it replaces has its old copy moved into the backup "
             "(--backup-dir or --suffix).";
  }
  if (summary.renamed > 0) {
    lines << (summary.command == Command::Bisync
                  ? "A rename counts on a remote that can't move files."
                  : "A rename at the destination counts on a remote that "
                    "can't move files.");
  }
  if (summary.moved > 0) {
    lines << "A moved file counts when it replaces one at the destination, "
             "or when rclone has to copy it and delete the original, as it "
             "does between two different remotes.";
  }
  if (Reuploads(summary) > 0) {
    lines << "A remote that can't change a file's time uploads the file "
             "again, and its old copy moves into the backup.";
  }
  return lines.join(' ');
}

QString RemovalDetail(const Summary &summary, const QString &size) {
  const bool moves = summary.toBackup > 0;
  const bool deletes = summary.toDelete > summary.toBackup;
  // Only a sync is sure why: a bisync removes a file to match the other
  // side, or for reasons of its own (with --delete-excluded it lists files
  // that are on both sides).
  QString why;
  if (summary.command == Command::Move) {
    return "These files don't need copying, since the destination already "
           "has them or an option like --update or --compare-dest skips "
           "them, so Move deletes them from the source. Recovering them "
           "depends on whether the source keeps a trash or versions. Freed: " +
           size + ".";
  }
  if (summary.command != Command::Sync) {
    why = "rclone's dry run lists these files, and this " +
          CommandName(summary.command).toLower() + " ";
  } else if (summary.flags.deleteExcluded) {
    why = "These files exist at the destination and not at the source, or "
          "a filter leaves them out and --delete-excluded is on, so Sync ";
  } else {
    why = "These files exist at the destination and not at the source, so "
          "Sync ";
  }
  if (!moves) {
    return why +
           "removes them. Recovering them depends on whether the remote "
           "keeps a trash or versions. Freed: " +
           size + ".";
  }
  if (!deletes) {
    return why + "moves them into the backup (" +
           BackupFlagNames(summary.command) +
           ") instead of deleting them. rclone still counts each one as a "
           "delete for the delete cap. Size: " +
           size + ".";
  }
  return why + "keeps some of them in the backup (" +
         BackupFlagNames(summary.command) +
         ") and removes the rest, and rclone counts every one as a delete "
         "for the delete cap. Size: " +
         size + ".";
}

QString RemovalListTitle(const Summary &summary) {
  const QString run = CommandName(summary.command).toLower();
  if (summary.toBackup == 0) {
    return "Files this " + run + " will delete" + FromSource(summary);
  }
  if (summary.toDelete == summary.toBackup) {
    return "Files this " + run + " will move into the backup";
  }
  return "Files this " + run + " will delete or move into the backup";
}

QStringList CapWarnings(const Summary &summary, qint64 countCap,
                        qint64 bytesCap,
                        const std::function<QString(qint64)> &niceSize) {
  QStringList warnings;
  // A bisync's dry run kept both caps. rclone turns the count cap off for
  // the bisync's own deletes, since bisync reads --max-delete as a
  // percentage and checks it before changing anything. The dry run stops
  // at --max-delete-size on the same file the real run does, but it can't
  // see what moving a file into the backup deletes first (measured on
  // v1.76.0: the real run then aborts and needs --resync).
  const bool bisync = summary.command == Command::Bisync;
  if (bisync) {
    countCap = -1;
  }
  const QString run = CommandName(summary.command).toLower();
  const QString removing = Removing(summary);
  // A move can count against both caps, and the dry run logs none of it
  // (measured on v1.76.0):
  //  - before a move lands on a file that's already there (an older copy
  //    in the backup, or the file a Move replaces), rclone's
  //    operations.move deletes that file and counts it, when the remote
  //    can move files;
  //  - a remote that can copy but not move (S3, or the memory backend)
  //    copies the file and then deletes the original, which counts, while
  //    a file already there is overwritten without a count;
  //  - a move the remote refuses, like a rename onto another drive, does
  //    both: the file already there is deleted first, then the copy and
  //    delete;
  //  - a rename that only changes case or Unicode normalization goes
  //    through a temporary name, two moves, so a copy and delete each on a
  //    remote that can't move.
  //  - a --fix-case rename hands rclone no file at the new name, so it
  //    deletes nothing first.
  // So a file moved into the backup counts at most three times (once for
  // being removed), and any other move, a replaced file's old copy, a
  // rename, a Move transfer or the old copy of a file uploaded again for
  // its time, at most twice.
  const qint64 reuploads = Reuploads(summary);
  const qint64 otherMoves = static_cast<qint64>(summary.replacedIntoBackup) +
                            summary.renamed + summary.moved + reuploads;
  const bool extra = summary.toBackup > 0 || otherMoves > 0;
  const qint64 mostCounted =
      static_cast<qint64>(summary.toDelete - summary.toBackup) +
      3 * static_cast<qint64>(summary.toBackup) + 2 * otherMoves;
  QStringList could;
  if (countCap >= 0) {
    if (summary.toDelete > countCap && !extra) {
      warnings << QString("The delete cap is %1, so this %2 stops with an "
                          "error after deleting %1 of them. Raise the cap if "
                          "all of these should go.")
                      .arg(countCap)
                      .arg(run);
    } else if (summary.toDelete > countCap) {
      // How many get through first depends on the counts above.
      warnings << QString("The delete cap is %1, so this %2 stops with an "
                          "error partway through %3 them. Raise the cap if "
                          "all of these should go.")
                      .arg(countCap)
                      .arg(run, removing);
    } else if (mostCounted > countCap) {
      could << QString("the delete cap of %1").arg(countCap);
    }
  }
  if (bytesCap >= 0) {
    if (summary.deleteBytes > bytesCap && !bisync) {
      warnings << QString("--max-delete-size is %1, and these files come to "
                          "%2, so this %3 stops with an error before %4 "
                          "them all.")
                      .arg(niceSize(bytesCap), niceSize(summary.deleteBytes),
                           run, removing);
    } else if (extra) {
      could << QString("--max-delete-size (%1)").arg(niceSize(bytesCap));
    }
  }
  if (!could.isEmpty()) {
    QStringList why;
    if (summary.toBackup > 0 || summary.replacedIntoBackup > 0) {
      why << "Moving a file into the backup can count as more than one "
             "delete. rclone also counts an older copy of the same name that "
             "it removes from the backup, and on a remote that can't move "
             "files it copies each one and then deletes it.";
    }
    if (summary.renamed > 0) {
      why << "A rename counts too on a remote that can't move files, since "
             "rclone copies the file to its new name and deletes the old "
             "one.";
    }
    if (summary.moved > 0) {
      why << "Move counts a file when it replaces one at the destination, "
             "and when it has to copy the file and delete the original, as "
             "it does between two different remotes.";
    }
    if (reuploads > 0) {
      why << "On a remote that can't change a file's time, rclone uploads "
             "the file again and counts moving its old copy into the backup.";
    }
    warnings << QString("%1 This %2 could stop at %3 before it's done.")
                    .arg(why.join(' '), run, could.join(" or "));
  }
  return warnings;
}

} // namespace SyncPreview
