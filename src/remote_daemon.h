#pragma once

#include "pch.h"
#include "rc_certificate.h"
#include "remote_list_parser.h"
#include <functional>

// Browsing and transferring through an rclone rcd that runs on another
// machine, a NAS or a server say, instead of the daemon the app starts for
// itself. The remotes, the files and every transfer then live on that
// machine: "local" paths are its disks, not this computer's.
namespace RemoteDaemon {

struct Settings {
  bool enabled = false;
  QString url;
  QString user;
  QString password;
  // The SHA-256 fingerprint of a TLS certificate the user chose to trust, in
  // RcCertificate::Normalize's form. A daemon with any other certificate is
  // refused, even one this computer trusts. Empty means only certificates
  // this computer already trusts are accepted.
  QString certificateSha256;
  // Run transfers, deletes and moves as separate rclone processes on that
  // computer (core/command), which apply a global. option its environment
  // sets, as in RCLONE_CONFIG_NAS_GLOBAL.BACKUP_DIR. rclone skips those for a
  // job started over rc, and no rc call shows that environment (measured on
  // v1.76.1: config/dump, config/get, options/get and a `config dump` run
  // there all leave the variable out).
  bool separateProcesses = false;
};

// The explanation Preferences shows beside the separateProcesses switch.
QString SeparateProcessesReason();

// Reads the Remote rclone settings. enabled is only true when an address is
// set too.
Settings Load();
// The password is stored the way saved task secrets are (DPAPI on Windows).
void Save(const Settings &settings);
bool IsEnabled();

// "nas:5572" becomes "http://nas:5572/". Returns an empty string for
// something that isn't an http(s) address with a host.
QString NormalizeUrl(const QString &url);

// True for an http:// address (or one with no scheme) whose host isn't this
// computer. The login then crosses the network in the clear on every request,
// and rclone's rc login is as good as a shell on that machine.
bool IsPlainHttpToNetwork(const QString &url);
// The Preferences warning for such an address, empty for any other.
QString PlainHttpWarning(const QString &url);

// A Call() refused over the daemon's certificate puts the certificate's
// fingerprint (RcCertificate's form) in its result under this key, so
// Preferences can offer to trust it.
inline constexpr char kPresentedCertificateKey[] = "presentedCertificateSha256";

using Callback =
    std::function<void(const QJsonObject &result, const QString &error)>;

// Posts payload to endpoint on the daemon in settings and calls back on the
// event loop. A context that goes away first means no call back. timeoutMs 0
// waits for as long as the call takes, which a folder move can need.
void Call(const Settings &settings, const QString &endpoint,
          const QJsonObject &payload, QObject *context,
          const Callback &callback, int timeoutMs = 30000);
// The same, with the saved settings.
void Call(const QString &endpoint, const QJsonObject &payload,
          QObject *context, const Callback &callback, int timeoutMs = 30000);

using CommandCallback =
    std::function<void(int exitCode, const QByteArray &output)>;

// Runs an rclone command line (args start with the command, "sync" say) on
// the remote rclone's machine and hands back its combined output, the way a
// local QProcess would. The daemon starts that rclone with only these
// arguments, so its config file is added from config/paths. A failure to
// reach the daemon comes back as exit code 1 with the reason as output.
void RunCommand(const QStringList &args, QObject *context,
                const CommandCallback &callback);

// The core/command arg list for args, with the daemon's config file put in
// front unless args already name one.
QJsonArray CommandArguments(const QStringList &args, const QString &config);

// operations/list for one folder. target is what the CLI would be given,
// "remote:path" or ":local:/path". driveShared is --drive-shared-with-me,
// which only exists as a connection string parameter over the API, and so is
// sharedDate (--drive-use-shared-date, only with driveShared).
QJsonObject ListPayload(const QString &target, bool showHidden,
                        bool driveShared, bool recursiveFilesOnly,
                        bool sharedDate = false);

struct Request {
  QString endpoint;
  QJsonObject payload;
};

// `rclone mkdir remote:folder` over the API. The whole path goes in fs,
// because ":local:" with an absolute remote path makes rclone create the
// folder relative to the daemon's working directory instead.
Request Mkdir(const QString &remote, const QString &folder);

// `rclone moveto remote:from remote:to` over the API: one operations/movefile
// for a file, a sync/move that removes the emptied source for a folder.
Request MoveTo(const QString &remote, const QString &from, const QString &to,
               bool isFolder);

// Runs MoveTo's move on the saved daemon and calls back as Call() does.
// rclone ignores a global. option in rclone.conf for a call over rc, where
// the CLI applies it (measured on v1.76.1: a section's global.backup_dir
// kept the replaced file in the backup and global.max_delete = 0 stopped
// `rclone moveto`, while operations/movefile overwrote the file). So when
// the daemon's config holds one, or Settings::separateProcesses is on, the
// move runs as an rclone command line through core/command.
void Move(const QString &remote, const QString &from, const QString &to,
          bool isFolder, QObject *context, const Callback &callback);

// operations/getfile, added in rclone 1.76.0, returns a file's contents in
// its answer, up to this many bytes.
inline constexpr qint64 kGetFileMaxBytes = 2097152;
// True for a core/version "version" of 1.76.0 or later.
bool SupportsGetFile(const QString &daemonVersion);
Request GetFile(const QString &remote, const QString &path);
// The file a getfile answer carries. False when it holds none.
bool DecodeGetFile(const QJsonObject &answer, QByteArray *bytes);

// The remotes in a config/dump answer, sorted by name.
QVector<RemoteListParser::Remote> RemotesFromDump(const QJsonObject &dump);

// One status bar line for a core/version answer.
QString DescribeVersion(const QJsonObject &version, const QString &url);

// Tooltip for an action that needs rclone on this computer.
QString LocalOnlyReason();

} // namespace RemoteDaemon
