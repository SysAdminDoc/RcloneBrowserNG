#include "mount_backend.h"
#include "mount_health.h"
#include "mount_options.h"
#include "test_rclone.h"

#include <QProcess>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTest>

class MountBackendTest : public QObject {
  Q_OBJECT

private slots:
  void macFuse52() {
    MacMountBackendFacts facts;
    facts.macFuseVersion = "5.2.0";
    facts.nfsMountSupported = true;
    MountBackendPlan plan = PlanMacMountBackend(facts);
    QVERIFY2(plan.command == "mount",
             "macFUSE 5.2 should use rclone mount");
    QVERIFY2(plan.argsBeforeRemote.isEmpty(),
             "macFUSE should not get fuse-t-specific options");
    QVERIFY2(plan.warningText.isEmpty(),
             "macFUSE 5.2 should not warn");
  }

  void fuseTOnMacOS26() {
    MacMountBackendFacts facts;
    facts.fuseTInstalled = true;
    facts.macOsMajorVersion = 26;
    facts.nfsMountSupported = true;
    facts.fuseTFsKitEnabled = true;
    MountBackendPlan plan = PlanMacMountBackend(facts);
    QVERIFY2(plan.command == "mount",
             "fuse-t should use rclone mount");
    QVERIFY2(plan.argsBeforeRemote == (QStringList() << "-o" << "backend=fskit"),
             "fuse-t on macOS 26+ should request FSKit");
    QVERIFY(plan.note.isEmpty());
  }

  // fuse-t calls FSKit experimental and has the user turn its extension on
  // by hand, so the app asked for backend=fskit on Macs where it was off.
  void fuseTWithItsExtensionOffKeepsItsOwnBackend() {
    QVERIFY(FuseTFsKitEnabledIn(
        "+    org.fuse-t.fskit(1.2.9)\n     com.apple.fskit.msdos(1.0)\n"));
    QVERIFY(!FuseTFsKitEnabledIn("-    org.fuse-t.fskit(1.2.9)\n"));
    QVERIFY(!FuseTFsKitEnabledIn("     org.fuse-t.fskit(1.2.9)\n"));
    QVERIFY(!FuseTFsKitEnabledIn("+    com.apple.fskit.msdos(1.0)\n"));
    QVERIFY(!FuseTFsKitEnabledIn(QString()));

    MacMountBackendFacts facts;
    facts.fuseTInstalled = true;
    facts.macOsMajorVersion = 26;
    facts.fuseTFsKitEnabled = false;
    const MountBackendPlan plan = PlanMacMountBackend(facts);
    QCOMPARE(plan.command, QString("mount"));
    QVERIFY(plan.argsBeforeRemote.isEmpty());
    QCOMPARE(plan.backendName, QString("fuse-t mount"));
    QVERIFY(plan.note.contains("FSKit"));
  }

  void userExplicitFuseBackend() {
    MacMountBackendFacts facts;
    facts.fuseTInstalled = true;
    facts.macOsMajorVersion = 26;
    facts.nfsMountSupported = true;
    facts.userMountOptions = QStringList() << "-o" << "backend=nfs";
    MountBackendPlan plan = PlanMacMountBackend(facts);
    QVERIFY2(plan.argsBeforeRemote.isEmpty(),
             "explicit user fuse backend should not be overridden");
  }

  void unrelatedBackendOption() {
    MacMountBackendFacts facts;
    facts.fuseTInstalled = true;
    facts.macOsMajorVersion = 26;
    facts.nfsMountSupported = true;
    facts.userMountOptions = QStringList() << "--some-backend=not-fuse";
    facts.fuseTFsKitEnabled = true;
    MountBackendPlan plan = PlanMacMountBackend(facts);
    QVERIFY2(plan.argsBeforeRemote == (QStringList() << "-o" << "backend=fskit"),
             "unrelated backend option should not suppress fuse-t FSKit");
  }

  void oldMacFuseWithNfsmount() {
    MacMountBackendFacts facts;
    facts.macFuseVersion = "5.1.3";
    facts.nfsMountSupported = true;
    MountBackendPlan plan = PlanMacMountBackend(facts);
    QVERIFY2(plan.command == "nfsmount",
             "old macFUSE should fall back to nfsmount when available");
    QVERIFY2(plan.warningText.isEmpty(),
             "nfsmount fallback should avoid warning");
  }

  void oldMacFuseWithoutAlternatives() {
    MacMountBackendFacts facts;
    facts.macFuseVersion = "5.1.3";
    facts.nfsMountSupported = false;
    MountBackendPlan plan = PlanMacMountBackend(facts);
    QVERIFY2(plan.command == "mount",
             "old macFUSE without alternatives should still attempt mount");
    QVERIFY2(!plan.warningText.isEmpty(),
             "old macFUSE without alternatives should warn");
  }

  void missingBackendWithoutNfsmount() {
    MacMountBackendFacts facts;
    facts.nfsMountSupported = false;
    MountBackendPlan plan = PlanMacMountBackend(facts);
    QVERIFY2(plan.command == "mount",
             "missing backend without nfsmount should still attempt mount");
    QVERIFY2(!plan.warningText.isEmpty(),
             "missing backend without nfsmount should warn");
  }

  void mountPresetsExposeExactFlags() {
    const QVector<MountPreset> presets = MountPresets();
    QCOMPARE(presets.size(), 4);
    QCOMPARE(presets.at(0).id, QStringLiteral("balanced"));
    QCOMPARE(MountPresetFlags(QStringLiteral("streaming")),
             QStringLiteral("--vfs-cache-mode off --dir-cache-time 5m "
                            "--poll-interval 1m"));
    QVERIFY(MountPresetArguments(QStringLiteral("offline"))
                .contains(QStringLiteral("--vfs-cache-max-size")));
  }

  void legacyDefaultMigratesToBalanced() {
    QTemporaryFile file;
    QVERIFY(file.open());
    QSettings settings(file.fileName(), QSettings::IniFormat);
    settings.setValue("Settings/mount", "--vfs-cache-mode writes");
    const MountOptionState state = LoadMountOptionState(settings);
    QCOMPARE(state.presetId, QStringLiteral("balanced"));
    QVERIFY(state.expertOptions.isEmpty());
  }

  void legacyCustomOptionsArePreserved() {
    QTemporaryFile file;
    QVERIFY(file.open());
    QSettings settings(file.fileName(), QSettings::IniFormat);
    const QString custom = "--network-mode --dir-cache-time 30s";
    settings.setValue("Settings/mount", custom);
    const MountOptionState state = LoadMountOptionState(settings);
    QCOMPARE(state.presetId, QStringLiteral("custom"));
    QCOMPARE(state.expertOptions, custom);
  }

  void incompatibleExpertFlagsAreRejected() {
    const MountOptionValidation validation = ValidateMountOptions(
        QStringLiteral("balanced"), "--vfs-cache-mode full", false, false);
    QVERIFY(!validation.valid);
    QVERIFY(validation.error.contains("--vfs-cache-mode"));

    const MountOptionValidation cacheValidation = ValidateMountOptions(
        QStringLiteral("streaming"), "--vfs-cache-max-size 5G", false,
        false);
    QVERIFY(!cacheValidation.valid);
    QVERIFY(cacheValidation.error.contains("incompatible"));
  }

  // kapitainsky#215 and #185: every auto-mount used the last mount point
  // anyone picked by hand, with the flags of whatever was mounted last.
  void eachMountKeepsItsOwnPointAndFlags() {
    QTemporaryFile file;
    QVERIFY(file.open());
    QSettings settings(file.fileName(), QSettings::IniFormat);
    MountProfile a;
    a.mountPoint = "X:";
    a.presetId = "balanced";
    a.readOnly = true;
    SaveMountProfile(settings, "A:", a);
    MountProfile b;
    b.mountPoint = "Y:";
    b.presetId = "streaming";
    SaveMountProfile(settings, "B:", b);
    // Two folders of one remote keep their own flags.
    MountProfile docs;
    docs.mountPoint = "/mnt/docs";
    docs.presetId = "custom";
    docs.expertOptions = "--network-mode";
    SaveMountProfile(settings, "C:docs/2026", docs);
    // Mounting C by hand at Z: also moves the global values. A and B
    // don't follow.
    MountProfile c;
    c.mountPoint = "Z:";
    c.presetId = "offline";
    SaveMountProfile(settings, "C:", c);
    settings.setValue("Settings/lastMountPoint", "Z:");
    settings.setValue("Settings/mountPreset", "offline");
    settings.setValue("Settings/mountReadOnly", false);

    const MountProfile gotA = LoadMountProfile(settings, "A:");
    QVERIFY(gotA.saved);
    QCOMPARE(gotA.mountPoint, QString("X:"));
    QCOMPARE(gotA.presetId, QString("balanced"));
    QVERIFY(gotA.readOnly);
    const MountProfile gotB = LoadMountProfile(settings, "B:");
    QCOMPARE(gotB.mountPoint, QString("Y:"));
    QCOMPARE(gotB.presetId, QString("streaming"));
    QVERIFY(!gotB.readOnly);
    const MountProfile gotDocs = LoadMountProfile(settings, "C:docs/2026");
    QCOMPARE(gotDocs.mountPoint, QString("/mnt/docs"));
    QCOMPARE(gotDocs.expertOptions, QString("--network-mode"));
    QCOMPARE(LoadMountProfile(settings, "C:").presetId, QString("offline"));

    // Nothing saved: the current global values.
    const MountProfile fresh = LoadMountProfile(settings, "D:");
    QVERIFY(!fresh.saved);
    QCOMPARE(fresh.mountPoint, QString("Z:"));
    QCOMPARE(fresh.presetId, QString("offline"));

    const AutoMountPlan plan = PlanAutoMounts(
        settings, {"A", "B", "Gone"}, {"A", "B", "C", "D"});
    QCOMPARE(plan.mounts.size(), 2);
    QCOMPARE(plan.mounts.at(0).first, QString("A:"));
    QCOMPARE(plan.mounts.at(0).second, QString("X:"));
    QCOMPARE(plan.mounts.at(1).first, QString("B:"));
    QCOMPARE(plan.mounts.at(1).second, QString("Y:"));
    QVERIFY(plan.problems.isEmpty());
  }

  // Windows refuses a network drive on a folder, so the dialog and the
  // auto-mount path both check it before rclone runs.
  void networkDriveControlsBecomeRcloneFlags() {
    QVERIFY(ValidateNetworkDrive("X:", true, QString()).valid);
    QVERIFY(ValidateNetworkDrive("x:\\", true, QString()).valid);
    QVERIFY(ValidateNetworkDrive("\\\\cloud\\remote", true, QString()).valid);
    QVERIFY(ValidateNetworkDrive("C:/mnt/remote", false, QString()).valid);
    QVERIFY(!ValidateNetworkDrive("C:/mnt/remote", true, QString()).valid);
    QVERIFY(
        !ValidateNetworkDrive("C:/mnt/remote", false, "--network-mode").valid);
    QVERIFY(ValidateNetworkDrive("C:/mnt/remote", false,
                                 "--network-mode=false")
                .valid);

    QCOMPARE(NetworkDriveArguments(true, " Photos ", {}),
             (QStringList{"--network-mode", "--volname", "Photos"}));
    QCOMPARE(NetworkDriveArguments(true, "Photos", {"--network-mode"}),
             (QStringList{"--volname", "Photos"}));
    QVERIFY(NetworkDriveArguments(false, QString(), {}).isEmpty());

    // A:, C: and Z: taken (bits 0, 2 and 25), so the list runs Y: to D:.
    const QStringList letters =
        FreeDriveLetters((1u << 0) | (1u << 2) | (1u << 25));
    QCOMPARE(letters.first(), QString("Y:"));
    QCOMPARE(letters.last(), QString("D:"));
    QCOMPARE(letters.size(), 22);
    QVERIFY(!letters.contains("C:"));

    QTemporaryFile file;
    QVERIFY(file.open());
    QSettings settings(file.fileName(), QSettings::IniFormat);
    MountProfile drive;
    drive.mountPoint = "X:";
    drive.presetId = "balanced";
    drive.networkMode = true;
    drive.volumeLabel = "Photos";
    SaveMountProfile(settings, "photos:", drive);
    const MountProfile back = LoadMountProfile(settings, "photos:");
    QVERIFY(back.networkMode);
    QCOMPARE(back.volumeLabel, QString("Photos"));
  }

  // The two flags have to be ones the bundled rclone's mount takes.
  void rcloneMountKnowsTheNetworkDriveFlags() {
    const QString rclone = FindRcloneForTests();
    if (rclone.isEmpty()) {
      QSKIP("no rclone; set RCLONE_BROWSER_TEST_RCLONE");
    }
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(rclone, {"mount", "--help"});
    QVERIFY(process.waitForFinished(60000));
    const QString help = QString::fromUtf8(process.readAll());
    QVERIFY2(help.contains("--network-mode"), qPrintable(help.left(400)));
    QVERIFY2(help.contains("--volname"), qPrintable(help.left(400)));
  }

  void twoRemotesOnOneMountPointStartOnlyTheFirst() {
    QTemporaryFile file;
    QVERIFY(file.open());
    QSettings settings(file.fileName(), QSettings::IniFormat);
    MountProfile one;
    one.mountPoint = "/mnt/shared";
    one.presetId = "balanced";
    SaveMountProfile(settings, "First:", one);
    MountProfile two = one;
    two.mountPoint = "/mnt/shared/";
    SaveMountProfile(settings, "Second:", two);

    const AutoMountPlan plan =
        PlanAutoMounts(settings, {"First", "Second"}, {"First", "Second"});
    QCOMPARE(plan.mounts.size(), 1);
    QCOMPARE(plan.mounts.at(0).first, QString("First:"));
    QCOMPARE(plan.problems.size(), 1);
    QVERIFY2(plan.problems.at(0).contains("First:") &&
                 plan.problems.at(0).contains("Second:"),
             qPrintable(plan.problems.at(0)));
  }

  void mountOptionsPreserveExpertFlags() {
    QString error;
    const QStringList options = BuildMountOptions(
        QStringLiteral("balanced"), "--network-mode", true, false, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(options.contains(QStringLiteral("--vfs-cache-mode")));
    QVERIFY(options.contains(QStringLiteral("--network-mode")));
    QVERIFY(options.contains(QStringLiteral("--read-only")));
  }

  void mountHealthRejectsMissingPoint() {
    const MountHealthProbeResult result =
        ProbeMountPoint(QDir::temp().filePath("rclone-browser-ng-missing"));
    QVERIFY(!result.healthy);
    QVERIFY(!result.detail.isEmpty());
  }

  void mountHealthAcceptsReadyDirectory() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const MountHealthProbeResult result = ProbeMountPoint(directory.path());
    QVERIFY2(result.healthy, qPrintable(result.detail));
  }

  // Remote Health's Local Disks table read rclone core/disks, which returns
  // names only, so it never showed a row.
  void localDisksListTheSystemDrive() {
    const QList<LocalDiskInfo> disks = ListLocalDisks();
    QVERIFY2(!disks.isEmpty(), "no local disk listed");
    for (const LocalDiskInfo &disk : disks) {
      QVERIFY(!disk.path.isEmpty());
      QVERIFY(disk.total > 0);
      QVERIFY(disk.used >= 0);
      QVERIFY(disk.used <= disk.total);
    }
    // The system drive, not the temp folder's: /tmp can be tmpfs, and on
    // macOS it sits on a /System/Volumes volume the list leaves out.
    const QStorageInfo system = QStorageInfo::root();
    const QByteArray type = system.fileSystemType().toLower();
    if (type == "overlay" || type == "tmpfs") {
      QSKIP("the system root is an overlay or tmpfs here, which the list "
            "leaves out on purpose");
    }
    const QString systemRoot = QDir::toNativeSeparators(system.rootPath());
    bool found = false;
    for (const LocalDiskInfo &disk : disks) {
      found = found || disk.path == systemRoot;
    }
    QVERIFY2(found, qPrintable("the system drive is missing: " + systemRoot));
  }
};

QTEST_MAIN(MountBackendTest)
#include "mount_backend_test.moc"
