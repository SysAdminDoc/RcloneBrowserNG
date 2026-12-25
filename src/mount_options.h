#pragma once

#include "pch.h"

struct MountPreset {
  QString id;
  QString label;
  QString flags;
};

struct MountOptionState {
  QString presetId;
  QString expertOptions;
};

struct MountOptionValidation {
  bool valid = true;
  QString error;
};

QVector<MountPreset> MountPresets();
MountOptionState LoadMountOptionState(const QSettings &settings);
QStringList MountPresetArguments(const QString &presetId);
QString MountPresetFlags(const QString &presetId);
MountOptionValidation ValidateMountOptions(const QString &presetId,
                                           const QString &expertOptions,
                                           bool readOnly, bool driveShared);
QStringList BuildMountOptions(const QString &presetId,
                              const QString &expertOptions, bool readOnly,
                              bool driveShared, QString *error = nullptr);

// What one mount was last started with, kept per mounted path ("remote:" or
// "remote:folder"), so two mounts never share a mount point or flags because
// one of them was mounted more recently.
struct MountProfile {
  // False when nothing was saved for the path and the values are the global
  // defaults (Preferences and the last mount made by hand).
  bool saved = false;
  QString mountPoint;
  QString presetId;
  QString expertOptions;
  bool readOnly = false;
  bool driveShared = false;
  // When it was saved, so auto-mount can pick a remote's latest folder.
  QDateTime savedAt;
};

MountProfile LoadMountProfile(const QSettings &settings,
                              const QString &target);
void SaveMountProfile(QSettings &settings, const QString &target,
                      MountProfile profile);

struct AutoMountPlan {
  // Path to mount and where, in the order the remotes were chosen.
  QVector<QPair<QString, QString>> mounts;
  // One line per remote that wasn't started, naming what was in its way.
  QStringList problems;
};

// The mounts to start for the remotes set to auto-mount. Each remote mounts
// its own root with what was saved for it, or else the folder it was last
// mounted at. A remote with nothing saved uses the global mount point. Two
// remotes on one mount point: the first one starts, the second is reported.
AutoMountPlan PlanAutoMounts(const QSettings &settings,
                             const QStringList &autoMountRemotes,
                             const QStringList &availableRemotes);

// Mount points compared the way the OS will: case doesn't count on Windows,
// and a trailing separator doesn't count anywhere.
bool SameMountPoint(const QString &a, const QString &b);
