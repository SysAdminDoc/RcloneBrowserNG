#include "app_update.h"

#include "utils.h"

#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QSaveFile>
#include <QStandardPaths>

namespace AppUpdate {

namespace {

bool Fetchable(const QUrl &url) {
  if (url.scheme() == QLatin1String("https")) {
    return !url.host().isEmpty();
  }
  return url.scheme() == QLatin1String("http") &&
         (url.host() == QLatin1String("localhost") ||
          QHostAddress(url.host()).isLoopback());
}

// The names the release scripts give each file, after the version and commit.
QStringList Suffixes(Kind kind, const QString &cpu) {
  const bool arm = cpu == QLatin1String("arm64");
  switch (kind) {
  case Kind::Installer:
    // An ARM PC runs the x64 build when there's no ARM one.
    return arm ? QStringList{QStringLiteral("-windows-arm64-setup.exe"),
                             QStringLiteral("-windows-x64-setup.exe")}
               : QStringList{QStringLiteral("-windows-x64-setup.exe")};
  case Kind::PortableZip:
    return arm ? QStringList{QStringLiteral("-windows-arm64.zip"),
                             QStringLiteral("-windows-x64.zip")}
               : QStringList{QStringLiteral("-windows-x64.zip")};
  case Kind::Dmg:
    // uname -m on the Mac that built it.
    return {QStringLiteral("-macos-%1.dmg").arg(arm ? QStringLiteral("arm64")
                                                    : QStringLiteral("x86_64"))};
  case Kind::AppImage:
    // uname -m again, which says aarch64 where Qt says arm64.
    return {QStringLiteral("-linux-%1.AppImage")
                .arg(arm ? QStringLiteral("aarch64") : cpu)};
  case Kind::None:
    break;
  }
  return {};
}

// A portable copy keeps its download beside its own data, on the same stick.
QString UpdatesFolder(Kind kind) {
  const QString base =
      kind == Kind::PortableZip
          ? PortableDataDirectory()
          : QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
  return QDir(base).filePath(QStringLiteral("updates"));
}

QString RunningAppImage() { return qEnvironmentVariable("APPIMAGE"); }

// The download's own settings: no rclone mirror to fall back on.
RcloneInstaller::Download::Source ReleaseSource() {
  RcloneInstaller::Download::Source source;
  source.base = QUrl(QString::fromLatin1(kLatestReleaseUrl));
  return source;
}

} // namespace

Release ParseRelease(const QByteArray &json) {
  Release release;
  const QJsonObject object = QJsonDocument::fromJson(json).object();
  QString tag = object.value(QStringLiteral("tag_name")).toString().trimmed();
  if (tag.startsWith(QLatin1Char('v'), Qt::CaseInsensitive)) {
    tag.remove(0, 1);
  }
  release.version = tag;
  for (const QJsonValue &value :
       object.value(QStringLiteral("assets")).toArray()) {
    const QJsonObject asset = value.toObject();
    const QString name = asset.value(QStringLiteral("name")).toString();
    const QUrl url(
        asset.value(QStringLiteral("browser_download_url")).toString());
    // The name becomes a file name, so it can't climb out of its folder.
    const bool plainName = !name.isEmpty() && !name.contains(QLatin1Char('/')) &&
                           !name.contains(QLatin1Char('\\')) &&
                           !name.contains(QLatin1String(".."));
    if (plainName && url.isValid() && Fetchable(url)) {
      release.assets.append({name, url});
    }
  }
  return release;
}

Kind CurrentKind() {
#if defined(Q_OS_WIN32)
  return IsPortableMode() ? Kind::PortableZip : Kind::Installer;
#elif defined(Q_OS_MACOS)
  return Kind::Dmg;
#else
  const QString appImage = RunningAppImage();
  return !appImage.isEmpty() && QFileInfo(appImage).isFile() ? Kind::AppImage
                                                              : Kind::None;
#endif
}

Asset PickAsset(const Release &release, Kind kind, const QString &cpu) {
  for (const QString &suffix : Suffixes(kind, cpu)) {
    for (const Asset &asset : release.assets) {
      if (asset.name.startsWith(QLatin1String("RcloneBrowserNG-")) &&
          asset.name.endsWith(suffix)) {
        return asset;
      }
    }
  }
  return {};
}

Job::Job(const Release &release, const AppUpdate::Source &source,
         QObject *parent)
    : Download(ReleaseSource(), parent), mRelease(release), mSource(source) {
  mVersion = release.version;
}

void Job::start(const QString &) {
  mAsset = PickAsset(mRelease, mSource.kind, mSource.cpu);
  if (mAsset.name.isEmpty()) {
    fail(QStringLiteral("Release v%1 has no download for this system (%2 on "
                        "%3).")
             .arg(mVersion, mSource.cpu, QSysInfo::prettyProductName()));
    return;
  }
  QUrl sums;
  for (const Asset &asset : mRelease.assets) {
    if (asset.name == QLatin1String(kSumsName)) {
      sums = asset.url;
    }
  }
  if (sums.isEmpty()) {
    fail(QStringLiteral("Release v%1 has no SHA256SUMS, so the download "
                        "couldn't be checked. Nothing was changed.")
             .arg(mVersion));
    return;
  }
  emit stage(QStringLiteral("Checking Rclone Browser NG v%1...").arg(mVersion));
  get(sums, [this](const QByteArray &body) {
    mExpected = RcloneInstaller::ChecksumFor(body, mAsset.name);
    if (mExpected.isEmpty()) {
      fail(QStringLiteral("The SHA256SUMS of v%1 has no entry for %2. "
                          "Nothing was changed.")
               .arg(mVersion, mAsset.name));
      return;
    }
    emit stage(
        QStringLiteral("Downloading Rclone Browser NG v%1...").arg(mVersion));
    get(
        mAsset.url, [this](const QByteArray &file) { save(file); }, true);
  });
}

void Job::save(const QByteArray &body) {
  const QByteArray actual =
      QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex();
  if (actual != mExpected) {
    fail(QStringLiteral("%1 didn't match the SHA256SUMS of v%2, so it was "
                        "thrown away. Nothing was changed.")
             .arg(mAsset.name, mVersion));
    return;
  }

  if (mSource.kind == Kind::AppImage) {
    const QString path =
        mSource.target.isEmpty() ? RunningAppImage() : mSource.target;
    const QString problem = saveAppImage(path, body);
    if (problem.isEmpty()) {
      succeed(path);
    } else {
      fail(problem);
    }
    return;
  }

  const QString folder =
      mSource.target.isEmpty() ? UpdatesFolder(mSource.kind) : mSource.target;
  QDir dir(folder);
  if (!dir.mkpath(QStringLiteral("."))) {
    fail(QStringLiteral("Couldn't make the folder %1 for the download.")
             .arg(QDir::toNativeSeparators(folder)));
    return;
  }
  // An earlier update's files have done their job.
  for (const QString &old :
       dir.entryList({QStringLiteral("RcloneBrowserNG-*")}, QDir::Files)) {
    dir.remove(old);
  }
  const QString path = dir.filePath(mAsset.name);
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write(body) != body.size() ||
      !file.commit()) {
    fail(QStringLiteral("Couldn't save the download to %1: %2")
             .arg(QDir::toNativeSeparators(path), file.errorString()));
    return;
  }
  succeed(path);
}

QString Job::saveAppImage(const QString &path, const QByteArray &body) {
  const QFileInfo current(path);
  if (path.isEmpty() || !current.isFile()) {
    return QStringLiteral("Couldn't find the running AppImage to replace.");
  }
  // Written beside the old one and renamed over it, so the AppImage is
  // whole at every moment. The copy that's running keeps the file it opened.
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write(body) != body.size()) {
    return QStringLiteral("Couldn't write the new AppImage next to %1: %2. "
                          "Download it from the releases page instead.")
        .arg(QDir::toNativeSeparators(path), file.errorString());
  }
  const QFileDevice::Permissions permissions =
      current.permissions() | QFileDevice::ReadOwner | QFileDevice::WriteOwner |
      QFileDevice::ExeOwner;
  (void)file.setPermissions(permissions);
  if (!file.commit()) {
    return QStringLiteral("Couldn't replace %1: %2. Download it from the "
                          "releases page instead.")
        .arg(QDir::toNativeSeparators(path), file.errorString());
  }
  // Again on the file now in place, in case the rename didn't carry them.
  if (!QFile::setPermissions(path, permissions)) {
    return QStringLiteral("The new AppImage is in place at %1 but couldn't be "
                          "made executable. Run chmod +x on it.")
        .arg(QDir::toNativeSeparators(path));
  }
  return QString();
}

QString Finish(QWidget *parent, const Source &source, const QString &version,
               const QString &path) {
  std::function<bool(const QUrl &)> open = source.open;
  if (!open) {
    open = [](const QUrl &url) { return QDesktopServices::openUrl(url); };
  }
  const QString shown = QDir::toNativeSeparators(path);
  switch (source.kind) {
  case Kind::AppImage:
    return QStringLiteral("Updated to v%1. Restart Rclone Browser NG to use "
                          "it.")
        .arg(version);
  case Kind::PortableZip: {
    const QString folder = QFileInfo(path).absolutePath();
    if (!open(QUrl::fromLocalFile(folder))) {
      QMessageBox::warning(parent, QStringLiteral("Update downloaded"),
                           QStringLiteral("v%1 is saved and checked at %2. "
                                          "Unzip it over this copy's folder "
                                          "to finish.")
                               .arg(version, shown));
    }
    return QStringLiteral("v%1 is saved and checked at %2. Unzip it over this "
                          "copy's folder to finish.")
        .arg(version, shown);
  }
  case Kind::Installer:
  case Kind::Dmg:
    if (!open(QUrl::fromLocalFile(path))) {
      QMessageBox::warning(parent, QStringLiteral("Update downloaded"),
                           QStringLiteral("The v%1 download passed its check "
                                          "but couldn't be opened. Open %2 "
                                          "yourself to finish.")
                               .arg(version, shown));
      return QStringLiteral("v%1 is saved and checked at %2.")
          .arg(version, shown);
    }
    return source.kind == Kind::Dmg
               ? QStringLiteral("Opened the v%1 disk image. Drag Rclone "
                                "Browser NG to Applications to finish.")
                     .arg(version)
               : QStringLiteral("Opened the v%1 installer.").arg(version);
  case Kind::None:
    break;
  }
  return QString();
}

void Apply(QWidget *parent, const Release &release, const Source &source,
           const std::function<void(const QString &status)> &status) {
  RcloneInstaller::RunDownload(
      parent, new Job(release, source, parent),
      QStringLiteral("Rclone Browser NG"),
      QStringLiteral("You can also download it from %1")
          .arg(QLatin1String(kReleasesPage)),
      QString(),
      [parent, release, source, status](RcloneInstaller::SetupChoice choice,
                                        const QString &path) {
        if (choice == RcloneInstaller::SetupChoice::Installed && status) {
          status(Finish(parent, source, release.version, path));
        }
      });
}

} // namespace AppUpdate
