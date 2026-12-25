#include "mount_backend.h"

namespace {

bool versionAtLeast(const QString &version, const QString &minimum) {
  const auto parse = [](const QString &value) {
    QVector<int> parts;
    const QStringList raw = value.split('.');
    parts.reserve(raw.size());
    for (const QString &part : raw) {
      int number = 0;
      for (const QChar ch : part) {
        if (!ch.isDigit()) {
          break;
        }
        number = number * 10 + ch.digitValue();
      }
      parts.append(number);
    }
    return parts;
  };

  QVector<int> left = parse(version);
  QVector<int> right = parse(minimum);
  const qsizetype size = qMax(left.size(), right.size());
  left.resize(size);
  right.resize(size);
  for (int i = 0; i < size; ++i) {
    if (left[i] > right[i]) {
      return true;
    }
    if (left[i] < right[i]) {
      return false;
    }
  }
  return true;
}

QString macFuseOldWarningVersion(const QString &version) {
  return version.isEmpty() ? QString("missing") : version;
}

} // namespace

QString DetectMacFuseVersion() {
#if defined(Q_OS_MACOS)
  const QStringList plists = {
      "/Library/Filesystems/macfuse.fs/Contents/Info.plist",
      "/Library/Filesystems/osxfuse.fs/Contents/Info.plist",
  };

  for (const QString &path : plists) {
    if (!QFileInfo::exists(path)) {
      continue;
    }
    QSettings plist(path, QSettings::NativeFormat);
    const QString version =
        plist.value("CFBundleShortVersionString").toString().trimmed();
    if (!version.isEmpty()) {
      return version;
    }
  }
#endif
  return QString();
}

bool DetectFuseTInstalled() {
#if defined(Q_OS_MACOS)
  const QStringList candidates = {
      "/Applications/fuse-t.app",
      "/Library/Application Support/fuse-t",
      "/Library/Filesystems/fuse-t.fs",
      "/usr/local/lib/libfuse-t.dylib",
      "/opt/homebrew/lib/libfuse-t.dylib",
  };

  for (const QString &path : candidates) {
    if (QFileInfo::exists(path)) {
      return true;
    }
  }
#endif
  return false;
}

bool IsMacOs26OrNewer() {
#if defined(Q_OS_MACOS)
  return QOperatingSystemVersion::current().majorVersion() >= 26;
#else
  return false;
#endif
}

void RcloneCommandSupportedAsync(const QString &rclone, const QString &command,
                                 QObject *context,
                                 std::function<void(bool)> callback) {
  auto *process = new QProcess(context);
  process->setProperty("supportCheckFinished", false);

  auto complete = [process, callback = std::move(callback)](bool supported) mutable {
    if (process->property("supportCheckFinished").toBool()) {
      return;
    }
    process->setProperty("supportCheckFinished", true);
    if (callback) {
      callback(supported);
    }
    process->deleteLater();
  };

  QObject::connect(
      process,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      process, [complete](int exitCode, QProcess::ExitStatus exitStatus) mutable {
        complete(exitStatus == QProcess::NormalExit && exitCode == 0);
      });
  QObject::connect(process, &QProcess::errorOccurred, process,
                   [complete](QProcess::ProcessError error) mutable {
                     if (error == QProcess::FailedToStart) {
                       complete(false);
                     }
                   });
  QTimer::singleShot(5000, process, [process, complete]() mutable {
    if (process->state() != QProcess::NotRunning) {
      process->kill();
      complete(false);
    }
  });

  process->start(rclone, QStringList() << command << "--help",
                 QIODevice::ReadOnly);
}

bool FuseTFsKitEnabledIn(const QString &pluginkitOutput) {
  // Each line is an election mark ("+" enabled, "-" disabled, a space for
  // the default) and then the extension's bundle id and version.
  const QStringList lines = pluginkitOutput.split('\n');
  for (const QString &raw : lines) {
    const QString line = raw.trimmed();
    if (!line.startsWith('+')) {
      continue;
    }
    const QString id = line.mid(1).trimmed().toLower();
    if (id.contains("fuse-t") || id.contains("fuset")) {
      return true;
    }
  }
  return false;
}

void DetectFuseTFsKitEnabledAsync(QObject *context,
                                  std::function<void(bool)> callback) {
#if defined(Q_OS_MACOS)
  auto *process = new QProcess(context);
  auto done = std::make_shared<bool>(false);
  auto complete = [process, done, callback](bool enabled) {
    if (*done) {
      return;
    }
    *done = true;
    if (callback) {
      callback(enabled);
    }
    process->deleteLater();
  };
  QObject::connect(
      process,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      process, [process, complete](int exitCode, QProcess::ExitStatus status) {
        complete(status == QProcess::NormalExit && exitCode == 0 &&
                 FuseTFsKitEnabledIn(
                     QString::fromUtf8(process->readAllStandardOutput())));
      });
  QObject::connect(process, &QProcess::errorOccurred, process,
                   [complete](QProcess::ProcessError error) {
                     if (error == QProcess::FailedToStart) {
                       complete(false);
                     }
                   });
  QTimer::singleShot(5000, process, [process, complete]() {
    if (process->state() != QProcess::NotRunning) {
      process->kill();
      complete(false);
    }
  });
  process->start("pluginkit",
                 QStringList() << "-m" << "-p" << "com.apple.fskit.fsmodule",
                 QIODevice::ReadOnly);
#else
  Q_UNUSED(context);
  if (callback) {
    callback(false);
  }
#endif
}

bool MountOptionsContainFuseBackend(const QStringList &options) {
  for (int i = 0; i < options.size(); ++i) {
    const QString option = options[i].trimmed();
    if ((option == "-o" || option == "--fuse-flag") &&
        i + 1 < options.size() &&
        options[i + 1].contains("backend=", Qt::CaseInsensitive)) {
      return true;
    }
    if ((option.startsWith("-o") || option.startsWith("--fuse-flag=")) &&
        option.contains("backend=", Qt::CaseInsensitive)) {
      return true;
    }
  }
  return false;
}

MountBackendPlan PlanMacMountBackend(const MacMountBackendFacts &facts) {
  MountBackendPlan plan;
  plan.backendName = "rclone mount";

  if (!facts.macFuseVersion.isEmpty() &&
      versionAtLeast(facts.macFuseVersion, "5.2")) {
    plan.backendName = "macFUSE FSKit-capable mount";
    return plan;
  }

  if (facts.fuseTInstalled) {
    plan.backendName = "fuse-t mount";
    if (facts.macOsMajorVersion >= 26 &&
        !MountOptionsContainFuseBackend(facts.userMountOptions)) {
      if (facts.fuseTFsKitEnabled) {
        plan.argsBeforeRemote << "-o" << "backend=fskit";
        plan.backendName = "fuse-t FSKit mount";
      } else {
        plan.note = "fuse-t can mount through FSKit on this Mac once its "
                    "extension is on. Open fuse-t from Applications and "
                    "follow its steps to turn it on.";
      }
    }
    return plan;
  }

  if (facts.nfsMountSupported) {
    plan.command = "nfsmount";
    plan.backendName = "rclone nfsmount";
    return plan;
  }

  if (facts.macFuseVersion.isEmpty() ||
      !versionAtLeast(facts.macFuseVersion, "5.2")) {
    plan.warningKey = "Settings/macFuseWarnedVersion";
    plan.warningVersion = macFuseOldWarningVersion(facts.macFuseVersion);
    plan.warningTitle = "macOS mount backend recommended";
    if (facts.macFuseVersion.isEmpty()) {
      plan.warningText =
          "No FSKit-capable macOS mount backend was detected.\n\n"
          "Install macFUSE 5.2 or newer, install fuse-t, or update rclone to a "
          "build that includes nfsmount before relying on long-running mounts.";
    } else {
      plan.warningText =
          QString("Detected macFUSE %1.\n\nmacFUSE versions before 5.2 do "
                  "not provide the current FSKit mount API. Install macFUSE "
                  "5.2 or newer, use fuse-t, or use an rclone build with "
                  "nfsmount before relying on long-running mounts.")
              .arg(facts.macFuseVersion);
    }
  }

  return plan;
}
