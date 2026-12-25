#pragma once

#include "rclone_installer.h"

#include <QList>
#include <QString>
#include <QSysInfo>
#include <QUrl>

#include <functional>

class QWidget;

// Updates the app itself from its GitHub releases, the way Help > Check for
// Updates finds them. It takes the file this copy was installed from, checks
// it against the release's SHA256SUMS and then opens the installer (Windows)
// or disk image (macOS), shows a portable copy's zip in its folder, or puts
// the new AppImage in place of the running one (Linux).
namespace AppUpdate {

inline constexpr char kLatestReleaseUrl[] =
    "https://api.github.com/repos/SysAdminDoc/RcloneBrowserNG/releases/latest";
inline constexpr char kReleasesPage[] =
    "https://github.com/SysAdminDoc/RcloneBrowserNG/releases/latest";
inline constexpr char kSumsName[] = "SHA256SUMS";

struct Asset {
  QString name;
  QUrl url;
};

struct Release {
  // "2.2.1". Empty when the answer named no release.
  QString version;
  QList<Asset> assets;
};

// GitHub's answer for a release: its tag without the leading v, and the files
// published with it. A file whose address isn't https (or http on this
// computer, for tests) is left out.
Release ParseRelease(const QByteArray &json);

// How this copy of the app gets a new version.
enum class Kind {
  // A distribution's package, a Flatpak or a build from source. Their own
  // update route applies, so the app only opens the releases page.
  None,
  Installer,
  PortableZip,
  Dmg,
  AppImage,
};
Kind CurrentKind();

// The release's file for kind on this CPU, or an empty asset when there's
// none: "RcloneBrowserNG-2.2.1-ee83a34-windows-x64-setup.exe" for the
// installer, "...-macos-arm64.dmg", "...-linux-x86_64.AppImage".
Asset PickAsset(const Release &release, Kind kind,
                const QString &cpu = QSysInfo::currentCpuArchitecture());

struct Source {
  Kind kind = CurrentKind();
  QString cpu = QSysInfo::currentCpuArchitecture();
  // The AppImage to replace, or the folder the other kinds are saved in.
  // Empty means the running AppImage, or an updates folder in the app's
  // cache.
  QString target;
  // Opens the installer, disk image or folder. Tests record it instead.
  std::function<bool(const QUrl &)> open;
};

// Downloads the release's file for source.kind, checks it against the
// release's SHA256SUMS and saves it. finished() gets the saved file's path.
// Nothing is saved or replaced when the check fails.
// Inside Job a bare Source means Download's own, so this one is named in full.
class Job : public RcloneInstaller::Download {
public:
  Job(const Release &release, const AppUpdate::Source &source,
      QObject *parent = nullptr);
  void start(const QString &destDir) override;

private:
  void save(const QByteArray &body);
  QString saveAppImage(const QString &path, const QByteArray &body);

  const Release mRelease;
  const AppUpdate::Source mSource;
  Asset mAsset;
  QByteArray mExpected;
};

// What the app says once the file is saved, after opening it as its kind
// needs. A file that can't be opened gets a warning that names it.
QString Finish(QWidget *parent, const Source &source, const QString &version,
               const QString &path);

// The download behind a progress dialog with Cancel, then Finish. A failure
// is shown in a message; status gets the line for the status bar after a
// finished update.
void Apply(QWidget *parent, const Release &release, const Source &source,
           const std::function<void(const QString &status)> &status);

} // namespace AppUpdate
