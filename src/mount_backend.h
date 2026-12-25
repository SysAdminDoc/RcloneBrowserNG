#pragma once

#include "pch.h"
#include <functional>

struct MacMountBackendFacts {
  QString macFuseVersion;
  bool fuseTInstalled = false;
  bool nfsMountSupported = false;
  int macOsMajorVersion = 0;
  QStringList userMountOptions;
  // fuse-t's FSKit extension is turned on. fuse-t calls FSKit experimental
  // and has the user enable the extension by hand.
  bool fuseTFsKitEnabled = false;
};

struct MountBackendPlan {
  QString command = "mount";
  QStringList argsBeforeRemote;
  QString backendName;
  QString warningKey;
  QString warningVersion;
  QString warningTitle;
  QString warningText;
  // One line for the mount card, such as how to turn FSKit on.
  QString note;
};

// True when pluginkit's list of FSKit modules (pluginkit -m -p
// com.apple.fskit.fsmodule) marks fuse-t's extension enabled with "+".
bool FuseTFsKitEnabledIn(const QString &pluginkitOutput);
// Runs that listing and hands the answer to callback: false off macOS, or
// when pluginkit fails or takes more than five seconds.
void DetectFuseTFsKitEnabledAsync(QObject *context,
                                  std::function<void(bool)> callback);

QString DetectMacFuseVersion();
bool DetectFuseTInstalled();
bool IsMacOs26OrNewer();
void RcloneCommandSupportedAsync(const QString &rclone, const QString &command,
                                 QObject *context,
                                 std::function<void(bool)> callback);
bool MountOptionsContainFuseBackend(const QStringList &options);
MountBackendPlan PlanMacMountBackend(const MacMountBackendFacts &facts);
