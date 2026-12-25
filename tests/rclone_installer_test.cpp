#include "rclone_installer.h"
#include "fake_rclone_release.h"
#include "pgp_test_signer.h"
#include "rclone_security_floor.h"

#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QMessageBox>
#include <QPixmap>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <memory>

namespace {

struct Outcome {
  QString path;
  QString error;
  bool ended = false;
};

Outcome Run(RcloneInstaller::Download &download, const QString &dest,
            int timeoutMs = 30000) {
  auto outcome = std::make_shared<Outcome>();
  QObject::connect(&download, &RcloneInstaller::Download::finished,
                   [outcome](const QString &path) {
                     outcome->path = path;
                     outcome->ended = true;
                   });
  QObject::connect(&download, &RcloneInstaller::Download::failed,
                   [outcome](const QString &error) {
                     outcome->error = error;
                     outcome->ended = true;
                   });
  download.start(dest);
  if (!QTest::qWaitFor([outcome]() { return outcome->ended; }, timeoutMs)) {
    outcome->error = QStringLiteral("timed out");
  }
  return *outcome;
}

// The helper's command line as Windows hands it over: program first.
QStringList HelperCall(const QString &staged, const QByteArray &sha256) {
  return QStringList{QCoreApplication::applicationFilePath()} +
         RcloneInstaller::HelperArguments(staged, sha256);
}

QByteArray ReadAll(const QString &path) {
  QFile file(path);
  return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// Clicks the button labelled text on the first message box that has one,
// after saving a picture of the box when RB_GRAB_DIR names a folder. Boxes
// without that button are left for another answer.
void AnswerNextQuestion(const QString &text, const QString &grabAs) {
  auto *poll = new QTimer(qApp);
  auto waited = std::make_shared<QElapsedTimer>();
  waited->start();
  poll->setInterval(20);
  QObject::connect(poll, &QTimer::timeout, poll, [poll, waited, text, grabAs]() {
    if (waited->hasExpired(60000)) {
      poll->stop();
      poll->deleteLater();
      return;
    }
    auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
    if (box == nullptr) {
      return;
    }
    for (QAbstractButton *button : box->buttons()) {
      if (button->text().remove(QLatin1Char('&')) != text) {
        continue;
      }
      poll->stop();
      poll->deleteLater();
      const QString grabDir = qEnvironmentVariable("RB_GRAB_DIR");
      if (!grabDir.isEmpty() && !grabAs.isEmpty()) {
        box->grab().save(QDir(grabDir).filePath(grabAs));
      }
      button->click();
      return;
    }
  });
  poll->start();
}

} // namespace

class RcloneInstallerTest : public QObject {
  Q_OBJECT

private:
  QTemporaryDir mSettingsDir;

private slots:
  void initTestCase() {
    QVERIFY(mSettingsDir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                       mSettingsDir.path());
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName(QStringLiteral("rbng-test"));
    QCoreApplication::setApplicationName(QStringLiteral("rclone_installer_test"));
    QDir(RcloneInstaller::FallbackDir()).removeRecursively();
  }

  void cleanupTestCase() {
    QDir(RcloneInstaller::FallbackDir()).removeRecursively();
  }

  void parsesTheVersionFile() {
    QCOMPARE(RcloneInstaller::ParseVersionText("rclone v1.76.0\n"),
             QStringLiteral("1.76.0"));
    QCOMPARE(RcloneInstaller::ParseVersionText("  rclone v1.80.12\r\n"),
             QStringLiteral("1.80.12"));
    QVERIFY(RcloneInstaller::ParseVersionText("rclone v1.77.0-beta.9000")
                .isEmpty());
    QVERIFY(RcloneInstaller::ParseVersionText("<html>Sign in</html>")
                .isEmpty());
    QVERIFY(RcloneInstaller::ParseVersionText("").isEmpty());
  }

  void namesTheArchiveTheWayRcloneDoes() {
    QCOMPARE(RcloneInstaller::ArchiveName("1.76.0", "windows-amd64"),
             QStringLiteral("rclone-v1.76.0-windows-amd64.zip"));
    QCOMPARE(RcloneInstaller::ArchiveMember("1.76.0", "windows-amd64"),
             QStringLiteral("rclone-v1.76.0-windows-amd64/rclone.exe"));
    QCOMPARE(RcloneInstaller::ArchiveMember("1.76.0", "osx-arm64"),
             QStringLiteral("rclone-v1.76.0-osx-arm64/rclone"));
  }

  void readsTheChecksumFromASignedList() {
    // Lines from rclone's real v1.76.0 SHA256SUMS.
    const QByteArray sums =
        "-----BEGIN PGP SIGNED MESSAGE-----\n"
        "Hash: SHA1\n\n"
        "b9c8d062ff61e2addfc31c1981219d90f99e0012cba45b649f728082ad810d5c  "
        "rclone-v1.76.0-windows-386.zip\n"
        "8B4FD2737ADE4E70C057EF4A49DEB7CFFE94B0FB9D7587C189D149823F21A1DC  "
        "rclone-v1.76.0-windows-amd64.zip\r\n"
        "0123  rclone-v1.76.0-windows-arm64.zip\n"
        "-----BEGIN PGP SIGNATURE-----\n";
    QCOMPARE(RcloneInstaller::ChecksumFor(sums, "rclone-v1.76.0-windows-amd64.zip"),
             QByteArray("8b4fd2737ade4e70c057ef4a49deb7cffe94b0fb9d7587c189d149823f21a1dc"));
    QVERIFY(RcloneInstaller::ChecksumFor(sums, "rclone-v1.76.0-windows-arm64.zip")
                .isEmpty());
    QVERIFY(RcloneInstaller::ChecksumFor(sums, "rclone-v1.76.0-linux-amd64.zip")
                .isEmpty());
    QVERIFY(RcloneInstaller::ChecksumFor(sums, "windows-amd64.zip").isEmpty());
  }

  void knowsThisMachine() {
    const QString platform = RcloneInstaller::PlatformTag();
#if defined(Q_OS_WIN32)
    QVERIFY2(platform.startsWith("windows-"), qPrintable(platform));
    QCOMPARE(RcloneInstaller::BinaryName(platform), QStringLiteral("rclone.exe"));
    QCOMPARE(RcloneInstaller::InstallDir(), QCoreApplication::applicationDirPath());
#else
    QCOMPARE(RcloneInstaller::BinaryName(platform), QStringLiteral("rclone"));
    QCOMPARE(RcloneInstaller::InstallDir(), RcloneInstaller::FallbackDir());
#endif
    QVERIFY2(!platform.isEmpty(), "rclone builds for every machine this test runs on");
  }

  void readsTheConfigPathRclonePrints() {
    // What rclone v1.76.0's `config file` prints, for a file that's there
    // and for one it hasn't made yet.
#if defined(Q_OS_WIN32)
    QCOMPARE(RcloneInstaller::ConfigPathFromOutput(
                 "Configuration file is stored at:\r\n"
                 "C:\\Users\\matt\\AppData\\Roaming\\rclone\\rclone.conf\r\n"),
             QStringLiteral("C:/Users/matt/AppData/Roaming/rclone/rclone.conf"));
    QCOMPARE(RcloneInstaller::ConfigPathFromOutput(
                 "Configuration file doesn't exist, but rclone will use this "
                 "path:\nC:\\Users\\matt\\AppData\\Roaming\\rclone\\rclone.conf\n"),
             QStringLiteral("C:/Users/matt/AppData/Roaming/rclone/rclone.conf"));
#else
    QCOMPARE(RcloneInstaller::ConfigPathFromOutput(
                 "Configuration file is stored at:\n"
                 "/home/matt/.config/rclone/rclone.conf\n"),
             QStringLiteral("/home/matt/.config/rclone/rclone.conf"));
#endif
    QVERIFY(RcloneInstaller::ConfigPathFromOutput(
                "Configuration file is stored at:\nrclone.conf\n")
                .isEmpty());
    QVERIFY(RcloneInstaller::ConfigPathFromOutput("Configuration is in memory only")
                .isEmpty());
    QVERIFY(RcloneInstaller::ConfigPathFromOutput("<html>Sign in</html>").isEmpty());
    QVERIFY(RcloneInstaller::ConfigPathFromOutput("").isEmpty());
  }

  void makesAnEmptyConfigWhereRcloneWillLook() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString fresh = dir.filePath("rclone/rclone.conf");
    QVERIFY(RcloneInstaller::EnsureConfigFile(fresh));
    QVERIFY(QFileInfo(fresh).isFile());
    QCOMPARE(QFileInfo(fresh).size(), qint64(0));

    const QString existing = dir.filePath("kept.conf");
    const QByteArray remotes("[gdrive]\ntype = drive\n");
    {
      QFile file(existing);
      QVERIFY(file.open(QIODevice::WriteOnly));
      file.write(remotes);
    }
    QVERIFY(RcloneInstaller::EnsureConfigFile(existing));
    QFile kept(existing);
    QVERIFY(kept.open(QIODevice::ReadOnly));
    QCOMPARE(kept.readAll(), remotes);

    const QString folder = dir.filePath("folder.conf");
    QVERIFY(QDir().mkpath(folder));
    QVERIFY(!RcloneInstaller::EnsureConfigFile(folder));
    QVERIFY(!RcloneInstaller::EnsureConfigFile(QString()));
  }

  void storesTheConfigSoAPortableCopyCanMove() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString appDir = dir.filePath("app");
    const QString beside = appDir + "/rclone.conf";
    const QString home = dir.filePath("home/rclone/rclone.conf");

    QCOMPARE(RcloneInstaller::ConfigPathToStore(home, false, appDir),
             QDir::toNativeSeparators(home));
    QCOMPARE(RcloneInstaller::ConfigPathToStore(beside, false, appDir),
             QDir::toNativeSeparators(beside));
    QCOMPARE(RcloneInstaller::ConfigPathToStore(beside, true, appDir),
             QStringLiteral("rclone.conf"));
    QVERIFY(RcloneInstaller::ConfigPathToStore(home, true, appDir).isEmpty());
#if defined(Q_OS_WIN32)
    QCOMPARE(RcloneInstaller::ConfigPathToStore(beside, true, appDir.toUpper()),
             QStringLiteral("rclone.conf"));
#endif
    QVERIFY(RcloneInstaller::ConfigPathToStore(QString(), false, appDir).isEmpty());
  }

  void asksTheRealRcloneWhereItsConfigIs() {
    const QString rclone = qEnvironmentVariable(
        "RB_RCLONE_EXE", QStandardPaths::findExecutable("rclone"));
    if (rclone.isEmpty()) {
      QSKIP("No rclone on PATH. Set RB_RCLONE_EXE to run this.");
    }
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath("cfg/rclone.conf");
    const QByteArray before = qgetenv("RCLONE_CONFIG");
    const bool hadBefore = qEnvironmentVariableIsSet("RCLONE_CONFIG");
    qputenv("RCLONE_CONFIG", QDir::toNativeSeparators(path).toUtf8());
    const auto restore = qScopeGuard([&]() {
      if (hadBefore) {
        qputenv("RCLONE_CONFIG", before);
      } else {
        qunsetenv("RCLONE_CONFIG");
      }
    });

    QObject context;
    QStringList answers;
    const auto record = [&answers](const QString &reported) {
      answers << reported;
    };
    // Once before the file exists and once after, since rclone words the
    // two answers differently.
    RcloneInstaller::AskConfigPath(rclone, &context, record);
    QTRY_COMPARE_WITH_TIMEOUT(answers.size(), 1, 30000);
    QCOMPARE(answers.at(0), path);
    QVERIFY(RcloneInstaller::EnsureConfigFile(path));
    RcloneInstaller::AskConfigPath(rclone, &context, record);
    QTRY_COMPARE_WITH_TIMEOUT(answers.size(), 2, 30000);
    QCOMPARE(answers.at(1), path);

    // An rclone that isn't there still answers, with nothing.
    RcloneInstaller::AskConfigPath(dir.filePath("missing/rclone.exe"), &context,
                                   record);
    QTRY_COMPARE_WITH_TIMEOUT(answers.size(), 3, 30000);
    QVERIFY(answers.at(2).isEmpty());
  }

  void downloadsChecksAndInstalls() {
    const QString platform = RcloneInstaller::PlatformTag();
    if (RcloneInstaller::ExtractorFor("a.zip", "m", "out").program.isEmpty()) {
      QSKIP("This system has no unzip or bsdtar.");
    }
    FakeRelease release;
    const QByteArray binary = "the rclone binary, more or less\n";
    release.publish("9.9.9", platform, binary);
    QTemporaryDir dest;
    QVERIFY(dest.isValid());

    RcloneInstaller::Download download(Trusting(release, platform));
    QSignalSpy progress(&download, &RcloneInstaller::Download::progress);
    const Outcome outcome = Run(download, dest.path());
    QVERIFY2(outcome.error.isEmpty(), qPrintable(outcome.error));
    const QString expected = QDir(dest.path()).filePath(
        RcloneInstaller::BinaryName(platform));
    QCOMPARE(QDir::cleanPath(outcome.path), QDir::cleanPath(expected));
    QCOMPARE(ReadAll(expected), binary);
    QVERIFY(download.note().isEmpty());
    QCOMPARE(download.version(), QStringLiteral("9.9.9"));
    QVERIFY(progress.count() > 0);
    // Only the binary lands in the folder, not the docs beside it.
    QCOMPARE(QDir(dest.path()).entryList(QDir::Files | QDir::NoDotAndDotDot),
             QStringList{RcloneInstaller::BinaryName(platform)});
#if !defined(Q_OS_WIN32)
    QVERIFY(QFileInfo(expected).isExecutable());
#endif
  }

  void throwsAwayADownloadThatDoesNotMatch() {
    const QString platform = RcloneInstaller::PlatformTag();
    FakeRelease release;
    release.publish("9.9.9", platform, "tampered", true);
    QTemporaryDir dest;
    RcloneInstaller::Download download(Trusting(release, platform));
    const Outcome outcome = Run(download, dest.path());
    QVERIFY(outcome.path.isEmpty());
    QVERIFY2(outcome.error.contains("checksum"), qPrintable(outcome.error));
    QVERIFY(QDir(dest.path()).isEmpty());
    QCOMPARE(release.hits(QStringLiteral("/v9.9.9/") +
                          RcloneInstaller::ArchiveName("9.9.9", platform)),
             1);
  }

  void stopsWhenTheReleaseIsNotListed() {
    const QString platform = RcloneInstaller::PlatformTag();
    FakeRelease release;
    release.publish("9.9.9", platform, "x");
    release.serve("/v9.9.9/SHA256SUMS",
                  PgpTestSigner::Clearsign(
                      Sha256Hex("x") + "  rclone-v9.9.9-plan9-amd64.zip\n"));
    QTemporaryDir dest;
    RcloneInstaller::Download download(Trusting(release, platform));
    const Outcome outcome = Run(download, dest.path());
    QVERIFY2(outcome.error.contains("no entry"), qPrintable(outcome.error));
    QCOMPARE(release.hits(QStringLiteral("/v9.9.9/") +
                          RcloneInstaller::ArchiveName("9.9.9", platform)),
             0);
  }

  // The app trusts rclone's key alone, so a list signed by any other key,
  // here the test key, stops the download before the zip is fetched.
  void refusesAListRcloneDidNotSign() {
    const QString platform = RcloneInstaller::PlatformTag();
    FakeRelease release;
    release.publish("9.9.9", platform, "signed by someone else");
    QTemporaryDir dest;
    RcloneInstaller::Download download({release.base(), platform});
    const Outcome outcome = Run(download, dest.path());
    QVERIFY(outcome.path.isEmpty());
    QVERIFY2(outcome.error.contains("signature check"),
             qPrintable(outcome.error));
    QVERIFY(QDir(dest.path()).isEmpty());
    QCOMPARE(release.hits(QStringLiteral("/v9.9.9/") +
                          RcloneInstaller::ArchiveName("9.9.9", platform)),
             0);
  }

  // A server that swaps the zip and the hash beside it. The new hash
  // matches the new zip, so only the signature can catch it.
  void refusesAListChangedAfterSigning() {
    const QString platform = RcloneInstaller::PlatformTag();
    FakeRelease release;
    const QByteArray zip = release.publish("9.9.9", platform, "swapped in");
    const QString archive = RcloneInstaller::ArchiveName("9.9.9", platform);
    const QByteArray genuine = Sha256Hex("the zip that was signed");
    QByteArray tampered = PgpTestSigner::Clearsign(
        FakeRelease::SumsText("9.9.9", archive, genuine));
    QVERIFY(tampered.contains(genuine));
    tampered.replace(genuine, Sha256Hex(zip));
    release.serve("/v9.9.9/SHA256SUMS", tampered);
    QTemporaryDir dest;
    RcloneInstaller::Download download(Trusting(release, platform));
    const Outcome outcome = Run(download, dest.path());
    QVERIFY(outcome.path.isEmpty());
    QVERIFY2(outcome.error.contains("signature check"),
             qPrintable(outcome.error));
    QVERIFY(QDir(dest.path()).isEmpty());
    QCOMPARE(release.hits(QStringLiteral("/v9.9.9/") + archive), 0);
  }

  void refusesAnUnsignedList() {
    const QString platform = RcloneInstaller::PlatformTag();
    FakeRelease release;
    const QByteArray zip = release.publish("9.9.9", platform, "unsigned");
    const QString archive = RcloneInstaller::ArchiveName("9.9.9", platform);
    release.serve("/v9.9.9/SHA256SUMS",
                  FakeRelease::SumsText("9.9.9", archive, Sha256Hex(zip)));
    QTemporaryDir dest;
    RcloneInstaller::Download download(Trusting(release, platform));
    const Outcome outcome = Run(download, dest.path());
    QVERIFY2(outcome.error.contains("signature check"),
             qPrintable(outcome.error));
    QVERIFY(QDir(dest.path()).isEmpty());
    QCOMPARE(release.hits(QStringLiteral("/v9.9.9/") + archive), 0);
  }

  // version.txt isn't signed and old releases carry real signatures, so a
  // server could otherwise steer the download back to an rclone with known
  // holes. Nothing below the security floor is fetched.
  void refusesAnRcloneBelowTheSecurityFloor() {
    const QString platform = RcloneInstaller::PlatformTag();
    FakeRelease release;
    release.publish("1.70.0", platform, "an old rclone");
    QTemporaryDir dest;
    RcloneInstaller::Download download(Trusting(release, platform));
    const Outcome outcome = Run(download, dest.path());
    QVERIFY(outcome.path.isEmpty());
    QVERIFY(RcloneSecurityFloor::IsBelowFloor("1.70.0"));
    QVERIFY2(outcome.error.contains(
                 "older than v" +
                 QString::fromLatin1(RcloneSecurityFloor::kMinimumVersion)),
             qPrintable(outcome.error));
    QVERIFY(QDir(dest.path()).isEmpty());
    QCOMPARE(release.hits(QStringLiteral("/v1.70.0/SHA256SUMS")), 0);
  }

  void reportsAServerWithoutRclone() {
    FakeRelease release;
    QTemporaryDir dest;
    RcloneInstaller::Download missing({release.base(), "windows-amd64"});
    const Outcome gone = Run(missing, dest.path());
    QVERIFY2(gone.error.startsWith("Couldn't download"), qPrintable(gone.error));

    release.serve("/version.txt", "<html>Please sign in to the Wi-Fi</html>");
    RcloneInstaller::Download portal({release.base(), "windows-amd64"});
    const Outcome captive = Run(portal, dest.path());
    QVERIFY2(captive.error.contains("didn't answer with an rclone version"),
             qPrintable(captive.error));
    QVERIFY(QDir(dest.path()).isEmpty());
  }

  // A saved proxy used to reach rclone but not the download that gets
  // rclone. The host here doesn't exist, so only a proxy can answer for it.
  void everyRequestGoesThroughTheSavedProxy() {
    const QString platform = RcloneInstaller::PlatformTag();
    if (RcloneInstaller::ExtractorFor("a.zip", "m", "out").program.isEmpty()) {
      QSKIP("This system has no unzip or bsdtar.");
    }
    FakeRelease proxy;
    proxy.publish("9.9.9", platform, "through the proxy");
    RcloneInstaller::Download::Source source = Trusting(proxy, platform);
    source.base = QUrl("http://downloads.invalid");
    QSettings settings;
    const auto restore = qScopeGuard([&settings]() { settings.clear(); });
    settings.setValue("Settings/useProxy", true);
    settings.setValue("Settings/http_proxy", proxy.base().toString());
    settings.sync();

    QTemporaryDir dest;
    RcloneInstaller::Download download(source);
    const Outcome outcome = Run(download, dest.path());
    QVERIFY2(outcome.error.isEmpty(), qPrintable(outcome.error));
    QCOMPARE(ReadAll(outcome.path), QByteArray("through the proxy"));
    QCOMPARE(proxy.proxied(),
             (QStringList{"http://downloads.invalid/version.txt",
                          "http://downloads.invalid/v9.9.9/SHA256SUMS",
                          "http://downloads.invalid/v9.9.9/" +
                              RcloneInstaller::ArchiveName("9.9.9", platform)}));

    // A host on the no-proxy list is asked directly, and with the proxy off
    // nothing reaches it either.
    for (const bool proxyOn : {true, false}) {
      settings.setValue("Settings/useProxy", proxyOn);
      settings.setValue("Settings/no_proxy", "localhost, downloads.invalid");
      settings.sync();
      RcloneInstaller::Download direct(source);
      QVERIFY(!Run(direct, dest.path()).error.isEmpty());
      QCOMPARE(proxy.proxied().size(), 3);
    }
  }

  void triesGitHubOnceWhenRcloneOrgDoesNotAnswer_data() {
    QTest::addColumn<bool>("reachable");
    QTest::addColumn<bool>("signedByRclone");
    QTest::newRow("404") << true << true;
    QTest::newRow("no answer") << false << true;
    QTest::newRow("404, GitHub's list isn't signed") << true << false;
  }

  void triesGitHubOnceWhenRcloneOrgDoesNotAnswer() {
    QFETCH(bool, reachable);
    QFETCH(bool, signedByRclone);
    const QString platform = RcloneInstaller::PlatformTag();
    if (RcloneInstaller::ExtractorFor("a.zip", "m", "out").program.isEmpty()) {
      QSKIP("This system has no unzip or bsdtar.");
    }
    FakeRelease rcloneOrg;
    FakeRelease gitHub;
    gitHub.publish("9.9.9", platform, "from GitHub", false, true);
    if (!signedByRclone) {
      gitHub.serve("/download/v9.9.9/SHA256SUMS", "no signature here");
    }
    RcloneInstaller::Download::Source source = Trusting(rcloneOrg, platform);
    if (!reachable) {
      // Nothing listens on the port of a server that's gone.
      source.base = FakeRelease().base();
    }
    source.mirror = gitHub.base();
    QTemporaryDir dest;
    RcloneInstaller::Download download(source);
    const Outcome outcome = Run(download, dest.path());
    QCOMPARE(gitHub.hits("/latest/download/version.txt"), 1);
    if (signedByRclone) {
      QVERIFY2(outcome.error.isEmpty(), qPrintable(outcome.error));
      QCOMPARE(ReadAll(outcome.path), QByteArray("from GitHub"));
    } else {
      QVERIFY2(outcome.error.contains("signature check"),
               qPrintable(outcome.error));
      QVERIFY(QDir(dest.path()).isEmpty());
    }
  }

  void refusesAMachineRcloneDoesNotBuildFor() {
    RcloneInstaller::Download download(
        {QUrl("http://127.0.0.1:9"), QString()});
    QTemporaryDir dest;
    const Outcome outcome = Run(download, dest.path());
    QVERIFY2(outcome.error.contains("doesn't publish a build"),
             qPrintable(outcome.error));
  }

  void savesToTheUserFolderWhenTheTargetCannotBeWritten() {
    const QString platform = RcloneInstaller::PlatformTag();
    if (RcloneInstaller::ExtractorFor("a.zip", "m", "out").program.isEmpty()) {
      QSKIP("This system has no unzip or bsdtar.");
    }
    FakeRelease release;
    release.publish("9.9.9", platform, "fallback binary");
    QTemporaryDir scratch;
    // A folder inside a file can never be made.
    const QString blocker = scratch.filePath("plain-file");
    {
      QFile file(blocker);
      QVERIFY(file.open(QIODevice::WriteOnly));
    }
    const QString dest = blocker + "/rclone-here";
    QVERIFY(!RcloneInstaller::CanWriteTo(dest));

    RcloneInstaller::Download download(Trusting(release, platform));
    const Outcome outcome = Run(download, dest);
    QVERIFY2(outcome.error.isEmpty(), qPrintable(outcome.error));
    const QString expected = QDir(RcloneInstaller::FallbackDir())
                                 .filePath(RcloneInstaller::BinaryName(platform));
    QCOMPARE(QDir::cleanPath(outcome.path), QDir::cleanPath(expected));
    QCOMPARE(ReadAll(expected), QByteArray("fallback binary"));
    QVERIFY2(download.note().contains("instead"), qPrintable(download.note()));
    QCOMPARE(QDir::cleanPath(RcloneInstaller::FindDownloaded()),
             QDir::cleanPath(expected));
    QDir(RcloneInstaller::FallbackDir()).removeRecursively();
  }

  void helperWritesOnlyWhatItWasToldTo() {
    const QString target = QDir(QCoreApplication::applicationDirPath())
                               .filePath(RcloneInstaller::BinaryName(
                                   RcloneInstaller::PlatformTag()));
    if (QFileInfo::exists(target)) {
      QSKIP("An rclone already sits beside this test; leaving it alone.");
    }
    QTemporaryDir scratch;
    const QString staged = scratch.filePath("staged");
    const QByteArray data = "staged rclone";
    {
      QFile file(staged);
      QVERIFY(file.open(QIODevice::WriteOnly));
      file.write(data);
    }
    QCOMPARE(RcloneInstaller::RunHelper(
                 {QCoreApplication::applicationFilePath(),
                  QString::fromLatin1(RcloneInstaller::kHelperFlag)}),
             2);
    QCOMPARE(RcloneInstaller::RunHelper(HelperCall(staged, "abc")), 2);
    QCOMPARE(RcloneInstaller::RunHelper(HelperCall(staged, Sha256Hex("other"))),
             3);
    QVERIFY(!QFileInfo::exists(target));
    QCOMPARE(RcloneInstaller::RunHelper(
                 HelperCall(scratch.filePath("gone"), Sha256Hex(data))),
             4);

    QCOMPARE(RcloneInstaller::RunHelper(
                 HelperCall(staged, Sha256Hex(data).toUpper())),
             0);
    const QByteArray written = ReadAll(target);
    QFile::remove(target);
    QCOMPARE(written, data);
    QVERIFY(RcloneInstaller::HelperExitMessage(3).contains("changed"));
  }

  void theQuestionDownloadsWhenAsked() {
    const QString platform = RcloneInstaller::PlatformTag();
    if (RcloneInstaller::ExtractorFor("a.zip", "m", "out").program.isEmpty()) {
      QSKIP("This system has no unzip or bsdtar.");
    }
    FakeRelease release;
    release.publish("9.9.9", platform, "asked for");
    QTemporaryDir dest;
    auto choice = std::make_shared<int>(-1);
    auto path = std::make_shared<QString>();
    AnswerNextQuestion("Download rclone", "rclone-not-found.png");
    RcloneInstaller::OfferDownload(
        nullptr, Trusting(release, platform), dest.path(),
        [choice, path](RcloneInstaller::SetupChoice made, const QString &where) {
          *choice = static_cast<int>(made);
          *path = where;
        });
    QTRY_VERIFY_WITH_TIMEOUT(*choice != -1, 30000);
    QCOMPARE(*choice, static_cast<int>(RcloneInstaller::SetupChoice::Installed));
    QCOMPARE(ReadAll(*path), QByteArray("asked for"));
  }

  // The update prompt's path: an older rclone in the folder gets replaced.
  void anUpdateReplacesTheOlderRclone() {
    const QString platform = RcloneInstaller::PlatformTag();
    if (RcloneInstaller::ExtractorFor("a.zip", "m", "out").program.isEmpty()) {
      QSKIP("This system has no unzip or bsdtar.");
    }
    FakeRelease release;
    release.publish("9.9.9", platform, "the newer one");
    QTemporaryDir dest;
    const QString old = dest.filePath(RcloneInstaller::BinaryName(platform));
    {
      QFile file(old);
      QVERIFY(file.open(QIODevice::WriteOnly));
      file.write("the older one");
    }
    auto choice = std::make_shared<int>(-1);
    auto path = std::make_shared<QString>();
    RcloneInstaller::RunDownload(
        nullptr, Trusting(release, platform), dest.path(),
        [choice, path](RcloneInstaller::SetupChoice made, const QString &where) {
          *choice = static_cast<int>(made);
          *path = where;
        });
    QTRY_VERIFY_WITH_TIMEOUT(*choice != -1, 30000);
    QCOMPARE(*choice, static_cast<int>(RcloneInstaller::SetupChoice::Installed));
    QCOMPARE(QDir::cleanPath(*path), QDir::cleanPath(old));
    QCOMPARE(ReadAll(old), QByteArray("the newer one"));
  }

  void theQuestionCanBeAnsweredOtherwise() {
    QTemporaryDir dest;
    auto choice = std::make_shared<int>(-1);
    auto record = [choice](RcloneInstaller::SetupChoice made, const QString &) {
      *choice = static_cast<int>(made);
    };
    AnswerNextQuestion("Choose rclone...", QString());
    RcloneInstaller::OfferDownload(nullptr, {QUrl("http://127.0.0.1:9"), "windows-amd64"},
                                   dest.path(), record);
    QCOMPARE(*choice,
             static_cast<int>(RcloneInstaller::SetupChoice::ChooseManually));

    *choice = -1;
    AnswerNextQuestion("Not now", QString());
    RcloneInstaller::OfferDownload(nullptr, {QUrl("http://127.0.0.1:9"), "windows-amd64"},
                                   dest.path(), record);
    QCOMPARE(*choice, static_cast<int>(RcloneInstaller::SetupChoice::Later));
    QVERIFY(QDir(dest.path()).isEmpty());
  }

  void aFailedDownloadSendsYouToPreferences() {
    FakeRelease release;
    QTemporaryDir dest;
    auto choice = std::make_shared<int>(-1);
    AnswerNextQuestion("Download rclone", QString());
    AnswerNextQuestion("OK", "rclone-download-failed.png");
    RcloneInstaller::OfferDownload(
        nullptr, {release.base(), "windows-amd64"}, dest.path(),
        [choice](RcloneInstaller::SetupChoice made, const QString &) {
          *choice = static_cast<int>(made);
        });
    QTRY_VERIFY_WITH_TIMEOUT(*choice != -1, 30000);
    QCOMPARE(*choice,
             static_cast<int>(RcloneInstaller::SetupChoice::ChooseManually));
  }

  // Needs a deployed copy of the app (windeployqt) in a folder this account
  // can't write, such as one under Program Files. Elevation shows a UAC
  // prompt unless the machine is set to elevate without one.
  void elevatedHelperFillsAProtectedFolder() {
#if defined(Q_OS_WIN32)
    const QString app = qEnvironmentVariable("RB_RCLONE_INSTALL_E2E_APP");
    if (app.isEmpty()) {
      QSKIP("Set RB_RCLONE_INSTALL_E2E_APP to a deployed RcloneBrowser.exe in "
            "a protected folder to run this.");
    }
    const QString folder = QFileInfo(app).absolutePath();
    QVERIFY2(!RcloneInstaller::CanWriteTo(folder),
             "The folder has to be one this account can't write.");
    RcloneInstaller::SetHelperProgram(app);
    auto restore = qScopeGuard([] { RcloneInstaller::SetHelperProgram(QString()); });
    // The second round replaces the first, the way an update does.
    for (const QByteArray &round : {QByteArray("first"), QByteArray("second")}) {
      FakeRelease release;
      const QByteArray binary =
          round + " " + QByteArray::number(QDateTime::currentMSecsSinceEpoch());
      release.publish("9.9.9", RcloneInstaller::PlatformTag(), binary);
      RcloneInstaller::Download download(
          Trusting(release, RcloneInstaller::PlatformTag()));
      const Outcome outcome = Run(download, folder, 90000);
      QVERIFY2(outcome.error.isEmpty(), qPrintable(outcome.error));
      QVERIFY2(download.note().isEmpty(), qPrintable(download.note()));
      QCOMPARE(QDir::cleanPath(outcome.path),
               QDir::cleanPath(QDir(folder).filePath("rclone.exe")));
      QCOMPARE(ReadAll(outcome.path), binary);
    }
#else
    QSKIP("Windows only.");
#endif
  }

  // The real thing, from downloads.rclone.org. Off unless asked for.
  void downloadsTheRealRclone() {
    if (qEnvironmentVariable("RB_RCLONE_LIVE_DOWNLOAD") != "1") {
      QSKIP("Set RB_RCLONE_LIVE_DOWNLOAD=1 to fetch rclone from rclone.org.");
    }
    QTemporaryDir dest;
    RcloneInstaller::Download download(RcloneInstaller::Download::Source{});
    const Outcome outcome = Run(download, dest.path(), 600000);
    QVERIFY2(outcome.error.isEmpty(), qPrintable(outcome.error));
    QProcess rclone;
    rclone.start(outcome.path, {"version"});
    QVERIFY(rclone.waitForFinished(60000));
    const QString printed = QString::fromUtf8(rclone.readAllStandardOutput());
    QVERIFY2(printed.startsWith("rclone v" + download.version()),
             qPrintable(printed));
  }
};

QTEST_MAIN(RcloneInstallerTest)
#include "rclone_installer_test.moc"
