#include "mount_options.h"

#include "utils.h"

namespace {

const QString kBalanced = QStringLiteral("balanced");
const QString kStreaming = QStringLiteral("streaming");
const QString kOffline = QStringLiteral("offline");
const QString kCustom = QStringLiteral("custom");

const QVector<MountPreset> &presets() {
  static const QVector<MountPreset> values = {
      {kBalanced, QStringLiteral("Balanced (recommended)"),
       QStringLiteral("--vfs-cache-mode writes --dir-cache-time 5m "
                      "--poll-interval 1m")},
      {kStreaming, QStringLiteral("Streaming / low disk use"),
       QStringLiteral("--vfs-cache-mode off --dir-cache-time 5m "
                      "--poll-interval 1m")},
      {kOffline, QStringLiteral("Offline-friendly / full cache"),
       QStringLiteral("--vfs-cache-mode full --vfs-cache-max-age 24h "
                      "--vfs-cache-max-size 10G --dir-cache-time 5m "
                      "--poll-interval 1m")},
      {kCustom, QStringLiteral("Custom (expert)"), QString()},
  };
  return values;
}

const MountPreset *findPreset(const QString &id) {
  for (const MountPreset &preset : presets()) {
    if (preset.id == id) {
      return &preset;
    }
  }
  return nullptr;
}

QString normalizedFlags(const QStringList &arguments) {
  return arguments.join(QChar('\x1f'));
}

bool hasFlag(const QStringList &arguments, const QString &flag) {
  for (const QString &argument : arguments) {
    if (argument == flag || argument.startsWith(flag + '=')) {
      return true;
    }
  }
  return false;
}

bool hasOptionFamily(const QStringList &arguments, const QString &prefix) {
  for (const QString &argument : arguments) {
    if (argument == prefix || argument.startsWith(prefix + '=')) {
      return true;
    }
  }
  return false;
}

MountOptionValidation invalid(const QString &message) {
  MountOptionValidation result;
  result.valid = false;
  result.error = message;
  return result;
}

} // namespace

QVector<MountPreset> MountPresets() { return presets(); }

MountOptionState LoadMountOptionState(const QSettings &settings) {
  const QString savedPreset =
      settings.value("Settings/mountPreset").toString().trimmed();
  const QString legacyOptions =
      settings.value("Settings/mount").toString().trimmed();

  if (findPreset(savedPreset)) {
    return {savedPreset, legacyOptions};
  }

  if (legacyOptions.isEmpty() ||
      legacyOptions == QStringLiteral("--vfs-cache-mode writes")) {
    return {kBalanced, QString()};
  }

  const QStringList legacyArguments = SplitRcloneOptions(legacyOptions);
  for (const MountPreset &preset : presets()) {
    if (preset.id == kCustom) {
      continue;
    }
    if (normalizedFlags(legacyArguments) ==
        normalizedFlags(MountPresetArguments(preset.id))) {
      return {preset.id, QString()};
    }
  }

  // A pre-preset installation may have arbitrary mount flags here. Keep them
  // as expert options rather than silently replacing or duplicating them.
  return {kCustom, legacyOptions};
}

QStringList MountPresetArguments(const QString &presetId) {
  const MountPreset *preset = findPreset(presetId);
  return preset ? SplitRcloneOptions(preset->flags) : QStringList();
}

QString MountPresetFlags(const QString &presetId) {
  const MountPreset *preset = findPreset(presetId);
  return preset ? preset->flags : QString();
}

MountOptionValidation ValidateMountOptions(const QString &presetId,
                                           const QString &expertOptions,
                                           bool readOnly, bool driveShared) {
  Q_UNUSED(readOnly);
  const MountPreset *preset = findPreset(presetId);
  if (!preset) {
    return invalid(QStringLiteral("Choose a valid mount preset."));
  }

  const QStringList presetArguments = MountPresetArguments(presetId);
  const QStringList expertArguments = SplitRcloneOptions(expertOptions);
  const QStringList allArguments = presetArguments + expertArguments;

  if (presetId != kCustom &&
      hasOptionFamily(expertArguments, QStringLiteral("--vfs-cache-mode"))) {
    return invalid(
        QStringLiteral("Expert options repeat --vfs-cache-mode from the "
                       "selected preset. Choose Custom (expert) or remove "
                       "the duplicate flag."));
  }

  if (driveShared &&
      hasFlag(expertArguments, QStringLiteral("--drive-shared-with-me"))) {
    return invalid(QStringLiteral(
        "Expert options repeat --drive-shared-with-me, which is managed by "
        "the selected shared-drive remote."));
  }

  const bool cacheOff = hasOptionFamily(allArguments,
                                        QStringLiteral("--vfs-cache-mode=off")) ||
                        (allArguments.contains(QStringLiteral("--vfs-cache-mode")) &&
                         allArguments.indexOf(QStringLiteral("--vfs-cache-mode")) +
                                 1 <
                             allArguments.size() &&
                         allArguments.at(allArguments.indexOf(
                                             QStringLiteral("--vfs-cache-mode")) +
                                         1) == QStringLiteral("off"));
  if (cacheOff) {
    const QStringList incompatible = {
        QStringLiteral("--vfs-cache-max-age"),
        QStringLiteral("--vfs-cache-max-size"),
        QStringLiteral("--vfs-cache-min-free-space"),
        QStringLiteral("--vfs-cache-poll-interval"),
    };
    for (const QString &flag : incompatible) {
      if (hasOptionFamily(allArguments, flag)) {
        return invalid(QStringLiteral("%1 is incompatible with "
                                      "--vfs-cache-mode off.")
                           .arg(flag));
      }
    }
  }

  return {};
}

QStringList BuildMountOptions(const QString &presetId,
                              const QString &expertOptions, bool readOnly,
                              bool driveShared, QString *error) {
  const MountOptionValidation validation =
      ValidateMountOptions(presetId, expertOptions, readOnly, driveShared);
  if (error) {
    *error = validation.error;
  }
  if (!validation.valid) {
    return {};
  }

  QStringList result = MountPresetArguments(presetId);
  result.append(SplitRcloneOptions(expertOptions));
  if (driveShared) {
    result << QStringLiteral("--drive-shared-with-me");
    if (!hasFlag(result, QStringLiteral("--read-only"))) {
      result << QStringLiteral("--read-only");
    }
  } else if (readOnly &&
             !hasFlag(result, QStringLiteral("--read-only"))) {
    result << QStringLiteral("--read-only");
  }
  return result;
}

MountOptionValidation ValidateNetworkDrive(const QString &mountPoint,
                                           bool networkMode,
                                           const QString &expertOptions) {
  bool network = networkMode;
  for (const QString &argument : SplitRcloneOptions(expertOptions)) {
    network = network || argument == QLatin1String("--network-mode") ||
              argument.compare(QLatin1String("--network-mode=true"),
                               Qt::CaseInsensitive) == 0;
  }
  const QString point = mountPoint.trimmed();
  static const QRegularExpression driveLetter(
      QStringLiteral("^[A-Za-z]:[\\\\/]?$"));
  if (!network || point == QLatin1String("*") ||
      driveLetter.match(point).hasMatch() ||
      point.startsWith(QLatin1String("\\\\")) ||
      point.startsWith(QLatin1String("//"))) {
    return {};
  }
  return invalid(QStringLiteral(
      "Windows only puts a network drive on a drive letter, like X:, not on "
      "a folder. Pick a drive letter or turn off \"Mount as a network "
      "drive\" (and any --network-mode in the expert options)."));
}

QStringList NetworkDriveArguments(bool networkMode, const QString &volumeLabel,
                                  const QStringList &otherArguments) {
  QStringList result;
  if (networkMode &&
      !hasFlag(otherArguments, QStringLiteral("--network-mode"))) {
    result << QStringLiteral("--network-mode");
  }
  const QString label = volumeLabel.trimmed();
  if (!label.isEmpty() &&
      !hasFlag(otherArguments, QStringLiteral("--volname"))) {
    result << QStringLiteral("--volname") << label;
  }
  return result;
}

QStringList FreeDriveLetters(quint32 usedMask) {
  QStringList letters;
  for (int bit = 25; bit >= 3; --bit) {
    if ((usedMask & (1u << bit)) == 0) {
      letters << QString(QChar('A' + bit)) + QLatin1Char(':');
    }
  }
  return letters;
}

namespace {

// Every path's profile lives in one JSON object, keyed by the path. A
// QSettings key can't hold the "/" a folder path has.
const char kProfilesKey[] = "Settings/mountProfiles";

QJsonObject readProfiles(const QSettings &settings) {
  return QJsonDocument::fromJson(
             settings.value(kProfilesKey).toString().toUtf8())
      .object();
}

MountProfile fromJson(const QJsonObject &object) {
  MountProfile profile;
  profile.saved = true;
  profile.mountPoint = object.value("mountPoint").toString();
  profile.presetId = object.value("preset").toString();
  profile.expertOptions = object.value("options").toString();
  profile.readOnly = object.value("readOnly").toBool();
  profile.driveShared = object.value("driveShared").toBool();
  profile.networkMode = object.value("networkMode").toBool();
  profile.volumeLabel = object.value("volumeLabel").toString();
  profile.savedAt =
      QDateTime::fromString(object.value("savedAt").toString(), Qt::ISODate);
  if (!findPreset(profile.presetId)) {
    profile.presetId = kBalanced;
  }
  return profile;
}

QString remoteOf(const QString &target) {
  const qsizetype colon = target.indexOf(':');
  return colon < 0 ? target : target.left(colon);
}

QString normalizedMountPoint(QString point) {
  point = QDir::fromNativeSeparators(point.trimmed());
  while (point.size() > 1 && point.endsWith('/')) {
    point.chop(1);
  }
#if defined(Q_OS_WIN)
  point = point.toCaseFolded();
#endif
  return point;
}

} // namespace

bool SameMountPoint(const QString &a, const QString &b) {
  return normalizedMountPoint(a) == normalizedMountPoint(b);
}

MountProfile LoadMountProfile(const QSettings &settings,
                              const QString &target) {
  const QJsonObject profiles = readProfiles(settings);
  if (profiles.value(target).isObject()) {
    return fromJson(profiles.value(target).toObject());
  }
  MountProfile profile;
  const MountOptionState state = LoadMountOptionState(settings);
  profile.presetId = state.presetId;
  profile.expertOptions = state.expertOptions;
  profile.readOnly = settings.value("Settings/mountReadOnly", false).toBool();
  // The pre-preset dialog stored --read-only directly in Settings/mount.
  // Keep that legacy command intact instead of reporting a duplicate
  // managed flag.
  if (!settings.contains("Settings/mountPreset") &&
      SplitRcloneOptions(state.expertOptions)
          .contains(QStringLiteral("--read-only"))) {
    profile.readOnly = false;
  }
  profile.driveShared = settings.value("Settings/driveShared", false).toBool();
  profile.mountPoint = settings.value("Settings/lastMountPoint").toString();
  return profile;
}

void SaveMountProfile(QSettings &settings, const QString &target,
                      MountProfile profile) {
  if (!profile.savedAt.isValid()) {
    profile.savedAt = QDateTime::currentDateTimeUtc();
  }
  QJsonObject object;
  object.insert("mountPoint", profile.mountPoint);
  object.insert("preset", profile.presetId);
  object.insert("options", profile.expertOptions.trimmed());
  object.insert("readOnly", profile.readOnly);
  object.insert("driveShared", profile.driveShared);
  object.insert("networkMode", profile.networkMode);
  object.insert("volumeLabel", profile.volumeLabel.trimmed());
  object.insert("savedAt",
                profile.savedAt.toUTC().toString(Qt::ISODateWithMs));
  QJsonObject profiles = readProfiles(settings);
  profiles.insert(target, object);
  settings.setValue(kProfilesKey, QString::fromUtf8(QJsonDocument(profiles)
                                                        .toJson(
                                                            QJsonDocument::
                                                                Compact)));
}

AutoMountPlan PlanAutoMounts(const QSettings &settings,
                             const QStringList &autoMountRemotes,
                             const QStringList &availableRemotes) {
  AutoMountPlan plan;
  const QJsonObject profiles = readProfiles(settings);
  QVector<QPair<QString, QString>> taken;
  for (const QString &name : autoMountRemotes) {
    if (!availableRemotes.contains(name)) {
      continue;
    }
    QString target = name + ':';
    if (!profiles.value(target).isObject()) {
      // Nothing saved for the root: bring back the folder of this remote
      // that was mounted last.
      QDateTime latest;
      for (auto it = profiles.begin(); it != profiles.end(); ++it) {
        if (remoteOf(it.key()) != name || !it.value().isObject()) {
          continue;
        }
        const MountProfile candidate = fromJson(it.value().toObject());
        if (!latest.isValid() || candidate.savedAt > latest) {
          latest = candidate.savedAt;
          target = it.key();
        }
      }
    }
    const MountProfile profile = LoadMountProfile(settings, target);
    if (profile.mountPoint.isEmpty()) {
      continue;
    }
    bool clash = false;
    for (const auto &mount : taken) {
      if (SameMountPoint(mount.second, profile.mountPoint)) {
        plan.problems << QStringLiteral("%1 and %2 are both set to mount at "
                                        "%3, so %2 wasn't mounted.")
                             .arg(mount.first, target, profile.mountPoint);
        clash = true;
        break;
      }
    }
    if (clash) {
      continue;
    }
    taken.append({target, profile.mountPoint});
    plan.mounts.append({target, profile.mountPoint});
  }
  return plan;
}
