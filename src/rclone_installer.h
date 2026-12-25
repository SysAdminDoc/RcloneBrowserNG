#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <functional>
#include <memory>

class QNetworkAccessManager;
class QNetworkReply;
class QProcess;
class QTemporaryDir;
class QTimer;
class QWidget;

// Fetches the current rclone from downloads.rclone.org when none is found,
// checks the PGP signature on rclone's published SHA256SUMS against rclone's
// release key (as `rclone selfupdate` does), checks the archive against that
// list and puts the binary beside the app. A Program Files install can't be
// written without admin rights, so on Windows the app starts an elevated copy
// of itself with
// kHelperFlag to place the file. That helper only ever writes rclone.exe into
// its own folder, and only bytes whose hash matches the one it was given.
namespace RcloneInstaller {

inline constexpr char kHelperFlag[] = "--install-rclone";
inline constexpr char kDefaultBaseUrl[] = "https://downloads.rclone.org";
// The same files on rclone's GitHub releases, asked once when the server
// above doesn't answer.
inline constexpr char kMirrorBaseUrl[] =
    "https://github.com/rclone/rclone/releases";

// rclone's name for this OS and CPU ("windows-amd64", "osx-arm64",
// "linux-arm64"), or empty when rclone publishes no build for it.
QString PlatformTag();
// rclone.exe for a windows-* platform, rclone for the rest.
QString BinaryName(const QString &platform);
// "rclone v1.76.0" (what version.txt holds) gives "1.76.0". Anything else,
// a beta or a captive portal's HTML included, gives an empty string.
QString ParseVersionText(const QByteArray &text);
// rclone-v1.76.0-windows-amd64.zip
QString ArchiveName(const QString &version, const QString &platform);
// The binary's path inside that archive:
// rclone-v1.76.0-windows-amd64/rclone.exe
QString ArchiveMember(const QString &version, const QString &platform);
// The lowercase hex SHA-256 listed for fileName in SHA256SUMS text. The
// download passes only the text a verified signature covers. Empty when the
// file isn't listed or its line is malformed.
QByteArray ChecksumFor(const QByteArray &sums, const QString &fileName);
// The armored keys a download trusts by default: rclone's release key.
QList<QByteArray> RcloneReleaseKeys();

// Where a downloaded rclone goes: the app's own folder on Windows (the
// install or portable folder), a per-user folder elsewhere, since a macOS
// bundle or an AppImage can't take a new file.
QString InstallDir();
// The per-user folder used when the install folder can't be written.
QString FallbackDir();
// An rclone already sitting in InstallDir() or FallbackDir(), else empty.
QString FindDownloaded();
// Whether a file can be created in dir right now (made if missing).
bool CanWriteTo(const QString &dir);

// The config path in what `rclone config file` prints, whether the file is
// there yet or not. Empty when the answer holds no absolute path.
QString ConfigPathFromOutput(const QByteArray &output);
// Asks rclone where its config file is, passing no --config, so the answer
// is rclone's own pick (RCLONE_CONFIG, a file beside rclone, or its default).
// done runs once, with an empty path when rclone gave none.
void AskConfigPath(const QString &rclone, QObject *context,
                   const std::function<void(const QString &)> &done);
// Makes an empty file at path when nothing is there, so a backup has
// something to copy and the app sees rclone's first save. True when a file
// is there afterwards.
bool EnsureConfigFile(const QString &path);
// The rclone.conf path to keep in settings. A portable copy keeps only a
// file beside the app, by its bare name, so the folder can move. Empty
// means leave the setting alone.
QString ConfigPathToStore(const QString &reported, bool portable,
                          const QString &appDir);

// The system's own unzip for this platform: tar.exe from System32 on
// Windows, /usr/bin/tar on macOS, unzip or bsdtar on Linux. An empty program
// means this system has none.
struct Extractor {
  QString program;
  QStringList arguments;
};
Extractor ExtractorFor(const QString &archive, const QString &member,
                       const QString &outDir);

// The elevated half. Arguments after kHelperFlag: the staged binary and its
// expected SHA-256 in hex. Returns the process exit code.
QStringList HelperArguments(const QString &staged, const QByteArray &sha256);
int RunHelper(const QStringList &arguments);
QString HelperExitMessage(int code);
// Tests point the elevated step at a deployed copy of the app.
void SetHelperProgram(const QString &path);

class Download : public QObject {
  Q_OBJECT

public:
  struct Source {
    QUrl base = QUrl(QString::fromLatin1(kDefaultBaseUrl));
    QString platform = PlatformTag();
    // SHA256SUMS must carry a signature from one of these. Only tests add a
    // key of their own.
    QList<QByteArray> trustedKeys = RcloneReleaseKeys();
    // Asked when base doesn't answer, laid out like a GitHub project's
    // releases page. Empty means kMirrorBaseUrl when base is rclone's own
    // server and nothing otherwise.
    QUrl mirror = QUrl();
  };

  explicit Download(const Source &source, QObject *parent = nullptr);
  ~Download() override;

  // Downloads, verifies and installs into destDir. When destDir can't be
  // written, Windows asks once for admin rights if destDir is the helper's
  // own folder, and the binary goes to FallbackDir() if that is refused.
  virtual void start(const QString &destDir);
  void cancel();

  QString version() const { return mVersion; }
  // Set when the binary went somewhere other than the folder asked for.
  QString note() const { return mNote; }

signals:
  void stage(const QString &text);
  void progress(qint64 received, qint64 total);
  void finished(const QString &rclonePath);
  void failed(const QString &error);

  // For a download of something else that shares this one's connection,
  // progress dialog and admin step.
protected:
  void get(const QUrl &url, std::function<void(const QByteArray &)> done,
           bool reportProgress = false);
#if defined(Q_OS_WIN32)
  struct ShellRun {
    QString program;
    QStringList arguments;
    bool elevated = true;
    bool visible = false;
    // 0 waits for as long as the program runs.
    int timeoutMs = 0;
  };
  // Runs a program through the shell, which is what can ask for admin rights.
  // done gets its exit code, or why it never ran or never ended.
  void runThroughShell(
      const ShellRun &run,
      std::function<void(const QString &problem, quint32 code)> done);
#endif
  void succeed(const QString &path);
  void fail(const QString &error);

  QString mVersion;

private:
  const QUrl &base() const;
  // The address of version.txt, or of a file in this version's release.
  QUrl at(const QString &file) const;
  void fetchVersion();
  void fetchSums();
  void fetchArchive();
  void extract(const QByteArray &archive);
  void install(const QString &extracted);
  void installElevated(const QString &staged);
  void installFallback(const QString &reason);
  bool writeBinary(const QString &dir, QString *path, QString *error);
  void stopWork();

  Source mSource;
  QString mDestDir;
  QByteArray mExpected;
  QByteArray mBinary;
  QByteArray mBinarySha;
  QString mNote;
  bool mOnMirror = false;
  // Why the first server didn't do, for when the second doesn't either.
  QString mFirstFailure;
  bool mDone = false;
  QNetworkAccessManager *mNetwork = nullptr;
  QNetworkReply *mReply = nullptr;
  QProcess *mExtractor = nullptr;
  QTimer *mHelperPoll = nullptr;
  void *mHelperProcess = nullptr;
  std::unique_ptr<QTemporaryDir> mWork;
};

enum class SetupChoice { Installed, ChooseManually, Later };

// The question a first start asks when there's no rclone: download it, pick
// one by hand, or not now. Download shows a progress dialog and reports the
// installed path. Failures are shown to the user and come back as
// ChooseManually, so the caller can open Preferences as before.
void OfferDownload(
    QWidget *parent, const Download::Source &source, const QString &destDir,
    std::function<void(SetupChoice choice, const QString &rclonePath)> done);

// The download itself, behind a progress dialog with Cancel: what the
// question's Download button runs, and how the update prompt replaces an
// rclone that selfupdate can't (one in a folder this account can't write).
// Reports Installed, Later on Cancel, or ChooseManually after showing the
// failure.
void RunDownload(
    QWidget *parent, const Download::Source &source, const QString &destDir,
    std::function<void(SetupChoice choice, const QString &rclonePath)> done);
// The same for a job of its own, which it takes over. name is what the dialog
// says is being downloaded, and hint is added to what went wrong.
void RunDownload(
    QWidget *parent, Download *job, const QString &name, const QString &hint,
    const QString &destDir,
    std::function<void(SetupChoice choice, const QString &path)> done);

} // namespace RcloneInstaller
