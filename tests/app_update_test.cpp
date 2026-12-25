#include "app_update.h"
#include "fake_rclone_release.h"
#include "http1_request.h"
#include "utils.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

namespace {

// GitHub's answer for a release whose files the fake server holds.
QByteArray ReleaseJson(const QString &tag, const QUrl &base,
                       const QStringList &names) {
  QJsonArray assets;
  for (const QString &name : names) {
    assets.append(QJsonObject{
        {"name", name},
        {"browser_download_url",
         base.toString() + QStringLiteral("/download/%1/%2").arg(tag, name)}});
  }
  return QJsonDocument(QJsonObject{{"tag_name", tag}, {"assets", assets}})
      .toJson();
}

QByteArray ReadAll(const QString &path) {
  QFile file(path);
  return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool WriteAll(const QString &path, const QByteArray &bytes) {
  QFile file(path);
  return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

constexpr char kSetup[] = "RcloneBrowserNG-9.9.9-abc1234-windows-x64-setup.exe";
constexpr char kAppImage[] = "RcloneBrowserNG-9.9.9-abc1234-linux-x86_64.AppImage";

} // namespace

class AppUpdateTest : public QObject {
  Q_OBJECT

private:
  // A release on the fake server with an installer and an AppImage, and a
  // SHA256SUMS that lists listedSetup's hash for the installer.
  AppUpdate::Release publish(FakeRelease &server, const QByteArray &setup,
                             const QByteArray &appImage,
                             const QByteArray &listedSetup) {
    const QString tag = QStringLiteral("v9.9.9");
    const QStringList names{kSetup, kAppImage, AppUpdate::kSumsName};
    server.serve(QStringLiteral("/download/v9.9.9/") + kSetup, setup);
    server.serve(QStringLiteral("/download/v9.9.9/") + kAppImage, appImage);
    server.serve(QStringLiteral("/download/v9.9.9/SHA256SUMS"),
                 Sha256Hex(listedSetup) + "  " + kSetup + "\n" +
                     Sha256Hex(appImage) + "  " + kAppImage + "\n");
    return AppUpdate::ParseRelease(ReleaseJson(tag, server.base(), names));
  }

  // Runs the job to its end. Empty error and the saved path, or the error.
  static QPair<QString, QString> run(AppUpdate::Job &job) {
    QSignalSpy finished(&job, &RcloneInstaller::Download::finished);
    QSignalSpy failed(&job, &RcloneInstaller::Download::failed);
    job.start(QString());
    if (!QTest::qWaitFor([&]() { return !finished.isEmpty() || !failed.isEmpty(); },
                         60000)) {
      return {QStringLiteral("no answer"), QString()};
    }
    if (!failed.isEmpty()) {
      return {failed.first().first().toString(), QString()};
    }
    return {QString(), finished.first().first().toString()};
  }

private slots:
  void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

  void readsTheReleaseAndPicksThisSystemsFile() {
    // The files of v2.2.1 as GitHub listed them, with an AppImage, a disk
    // image outside GitHub and a name that climbs out of its folder added.
    // (Built here rather than as one raw string, which moc misreads.)
    const QString github = QStringLiteral(
        "https://github.com/SysAdminDoc/RcloneBrowserNG/releases/download/v2.2.1/");
    QJsonArray assets;
    const auto add = [&assets](const QString &name, const QString &url) {
      assets.append(QJsonObject{{"name", name}, {"browser_download_url", url}});
    };
    for (const QString &name :
         {QStringLiteral("RcloneBrowserNG-2.2.1-ee83a34-windows-x64-setup.exe"),
          QStringLiteral("RcloneBrowserNG-2.2.1-ee83a34-windows-x64.zip"),
          QStringLiteral("RcloneBrowserNG-2.2.1-ee83a34-linux-x86_64.AppImage")}) {
      add(name, github + name);
    }
    add(QStringLiteral("RcloneBrowserNG-2.2.1-ee83a34-macos-arm64.dmg"),
        QStringLiteral("http://example.com/RcloneBrowserNG-2.2.1-ee83a34-macos-arm64.dmg"));
    add(QStringLiteral("RcloneBrowserNG-../../evil-windows-x64-setup.exe"),
        QStringLiteral("https://example.com/evil.exe"));
    add(QStringLiteral("SHA256SUMS"), github + QStringLiteral("SHA256SUMS"));
    const QByteArray json =
        QJsonDocument(QJsonObject{{"tag_name", "v2.2.1"}, {"assets", assets}})
            .toJson();
    const AppUpdate::Release release = AppUpdate::ParseRelease(json);
    QCOMPARE(release.version, QStringLiteral("2.2.1"));
    // Plain http away from this computer is left out, and so is a name that
    // would leave the download folder.
    QCOMPARE(release.assets.size(), 4);

    using AppUpdate::Kind;
    QCOMPARE(AppUpdate::PickAsset(release, Kind::Installer, "x86_64").name,
             QStringLiteral("RcloneBrowserNG-2.2.1-ee83a34-windows-x64-setup.exe"));
    // No ARM build, so an ARM PC takes the x64 one.
    QCOMPARE(AppUpdate::PickAsset(release, Kind::Installer, "arm64").name,
             QStringLiteral("RcloneBrowserNG-2.2.1-ee83a34-windows-x64-setup.exe"));
    QCOMPARE(AppUpdate::PickAsset(release, Kind::PortableZip, "x86_64").name,
             QStringLiteral("RcloneBrowserNG-2.2.1-ee83a34-windows-x64.zip"));
    QCOMPARE(AppUpdate::PickAsset(release, Kind::AppImage, "x86_64").name,
             QStringLiteral("RcloneBrowserNG-2.2.1-ee83a34-linux-x86_64.AppImage"));
    QVERIFY(AppUpdate::PickAsset(release, Kind::AppImage, "arm64").name.isEmpty());
    QVERIFY(AppUpdate::PickAsset(release, Kind::Dmg, "arm64").name.isEmpty());
    QVERIFY(AppUpdate::PickAsset(release, Kind::None, "x86_64").name.isEmpty());

    QVERIFY(AppUpdate::ParseRelease("<html>rate limited</html>").version.isEmpty());
  }

  void savesTheCheckedInstallerAndOpensIt() {
    FakeRelease server;
    const QByteArray setup("MZ new installer");
    const AppUpdate::Release release =
        publish(server, setup, "new appimage", setup);
    QTemporaryDir folder;
    QVERIFY(WriteAll(folder.filePath("RcloneBrowserNG-9.9.8-old-setup.exe"),
                     "old"));

    AppUpdate::Source source;
    source.kind = AppUpdate::Kind::Installer;
    source.cpu = QStringLiteral("x86_64");
    source.target = folder.path();
    QList<QUrl> opened;
    source.open = [&opened](const QUrl &url) {
      opened << url;
      return true;
    };
    AppUpdate::Job job(release, source);
    const auto [error, path] = run(job);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(QFileInfo(path).fileName(), QString(kSetup));
    QCOMPARE(ReadAll(path), setup);
    QVERIFY(!QFile::exists(folder.filePath("RcloneBrowserNG-9.9.8-old-setup.exe")));

    const QString said = AppUpdate::Finish(nullptr, source, release.version, path);
    QCOMPARE(opened, QList<QUrl>{QUrl::fromLocalFile(path)});
    QCOMPARE(said, QStringLiteral("Opened the v9.9.9 installer."));
  }

  void aDownloadThatFailsItsCheckChangesNothing() {
    FakeRelease server;
    const AppUpdate::Release release =
        publish(server, "MZ tampered", "new appimage", "MZ what was published");
    QTemporaryDir folder;
    AppUpdate::Source source;
    source.kind = AppUpdate::Kind::Installer;
    source.cpu = QStringLiteral("x86_64");
    source.target = folder.path();
    AppUpdate::Job job(release, source);
    const auto [error, path] = run(job);
    QVERIFY2(error.contains("didn't match the SHA256SUMS of v9.9.9"),
             qPrintable(error));
    QVERIFY(path.isEmpty());
    QCOMPARE(QDir(folder.path()).entryList(QDir::Files), QStringList());
    QCOMPARE(server.hits(QStringLiteral("/download/v9.9.9/") + kSetup), 1);

    // A release without a checksum list isn't downloaded at all.
    AppUpdate::Release unlisted = release;
    unlisted.assets.removeLast();
    AppUpdate::Job second(unlisted, source);
    QVERIFY(run(second).first.contains("has no SHA256SUMS"));
    QCOMPARE(server.hits(QStringLiteral("/download/v9.9.9/") + kSetup), 1);
  }

  void replacesTheAppImageInPlace() {
    FakeRelease server;
    const QByteArray appImage("\x7f" "ELF new appimage");
    const AppUpdate::Release release =
        publish(server, "MZ installer", appImage, "MZ installer");
    QTemporaryDir folder;
    const QString running = folder.filePath("Rclone_Browser_NG.AppImage");
    QVERIFY(WriteAll(running, "\x7f" "ELF old appimage"));
    QFile::setPermissions(running, QFileDevice::ReadOwner |
                                       QFileDevice::WriteOwner |
                                       QFileDevice::ExeOwner);

    AppUpdate::Source source;
    source.kind = AppUpdate::Kind::AppImage;
    source.cpu = QStringLiteral("x86_64");
    source.target = running;
    AppUpdate::Job job(release, source);
    const auto [error, path] = run(job);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(path, running);
    QCOMPARE(ReadAll(running), appImage);
#if !defined(Q_OS_WIN32)
    QVERIFY(QFileInfo(running).isExecutable());
#endif
    QCOMPARE(QDir(folder.path()).entryList(QDir::Files),
             QStringList{"Rclone_Browser_NG.AppImage"});
    QCOMPARE(AppUpdate::Finish(nullptr, source, release.version, path),
             QStringLiteral("Updated to v9.9.9. Restart Rclone Browser NG to "
                            "use it."));
  }

  // GitHub's real answer and the real installer, nothing faked. It needs
  // the network, so it runs only when RCLONE_BROWSER_LIVE_UPDATE_CHECK is set.
  void theLiveReleaseFeed() {
    if (qEnvironmentVariableIsEmpty("RCLONE_BROWSER_LIVE_UPDATE_CHECK")) {
      QSKIP("set RCLONE_BROWSER_LIVE_UPDATE_CHECK=1 to ask GitHub");
    }
    QNetworkAccessManager network;
    // Asked the way the app's own check asks.
    QNetworkReply *reply = network.get(
        Http1Request(QUrl(QString::fromLatin1(AppUpdate::kLatestReleaseUrl))));
    QVERIFY(QTest::qWaitFor([reply]() { return reply->isFinished(); }, 30000));
    QVERIFY2(reply->error() == QNetworkReply::NoError,
             qPrintable(reply->errorString()));
    const AppUpdate::Release release = AppUpdate::ParseRelease(reply->readAll());
    reply->deleteLater();
    qInfo() << "latest release" << release.version << "with"
            << release.assets.size() << "files";
    QVERIFY(!release.version.isEmpty());
    QVERIFY(compareVersion(release.version.toStdString(), "2.2.1") != 2);

    QTemporaryDir folder;
    AppUpdate::Source source;
    source.kind = AppUpdate::Kind::Installer;
    source.cpu = QStringLiteral("x86_64");
    source.target = folder.path();
    AppUpdate::Job job(release, source);
    const auto [error, path] = run(job);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    qInfo() << "saved and checked" << path << QFileInfo(path).size() << "bytes";
    QVERIFY(QFileInfo(path).size() > 1024 * 1024);
  }
};

QTEST_MAIN(AppUpdateTest)
#include "app_update_test.moc"
