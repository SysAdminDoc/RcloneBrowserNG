#include "rclone_security_floor.h"
#include "utils.h"

namespace RcloneSecurityFloor {

// rclone 1.76.1 (2026-12-09) closed 13 advisories, and every one lists
// 1.76.0, the previous floor, as affected. Three reach what this app does:
// serving a local folder over webdav or ftp, serve s3, and seafile or gofile
// remotes.
const char kMinimumVersion[] = "1.76.1";
const char kReviewedDate[] = "2026-12-25";
const int kReviewIntervalDays = 180;

namespace {

// "rclone v1.76.0-DEV" and "  1.76.0 " both become "1.76.0-DEV" or
// "1.76.0". Empty when there is no version number to read.
QString Normalized(const QString &version) {
  QString trimmed = version.trimmed();
  if (trimmed.startsWith("rclone ")) {
    trimmed.remove(0, 7);
  }
  if (trimmed.startsWith('v')) {
    trimmed.remove(0, 1);
  }
  if (trimmed.isEmpty() || !trimmed.at(0).isDigit()) {
    return QString();
  }
  return trimmed;
}

} // namespace

bool IsBelowFloor(const QString &version) {
  const QString trimmed = Normalized(version);
  if (trimmed.isEmpty()) {
    return false;
  }
  const qsizetype suffix = trimmed.indexOf('-');
  if (suffix != -1) {
    // A dev or beta build of the floor release may predate the fixes.
    return compareVersion(trimmed.left(suffix).toStdString(),
                          kMinimumVersion) != 1;
  }
  return compareVersion(trimmed.toStdString(), kMinimumVersion) == 2;
}

QString AdvisorySummary() {
  // Each batch names the release that fixed it, so a 1.76.0 or 1.75.2 user
  // isn't told about holes they no longer have.
  return QString(
             "rclone %1 fixes three holes in features this app uses. Serving "
             "a local folder over WebDAV or FTP follows hidden symlinks out "
             "of that folder (GHSA-m37p-m8f8-xmgf). Serve S3 can hand out "
             "files that aren't in any bucket (GHSA-4676-56q3-3xcf). A "
             "Seafile or Gofile server can add lines to rclone.conf "
             "(GHSA-3q5q-6wjr-539h). In versions before 1.76.0, the "
             "remote-control daemon this app starts also reads a request of "
             "any size before checking the login "
             "(GHSA-f8p4-8g4j-q3m2). Versions before 1.75.2 also have holes "
             "in other features this app uses. Serve WebDAV can create, "
             "overwrite and delete files outside the shared folder "
             "(GHSA-44pm-2q5p-fm63) and skips the login for OPTIONS requests "
             "(GHSA-gj73-fh6v-92fj). Serve S3 lets a presigned upload link "
             "read any bucket (GHSA-w3h7-jxxq-vfrp) and can run past its "
             "memory limit (GHSA-qjw8-8hmp-c3m6). rclone selfupdate trusts a "
             "download hash nobody signed (GHSA-w33h-3qgq-8mv8).")
      .arg(kMinimumVersion);
}

QString WarnedKey(const QString &version) {
  const QString normalized = Normalized(version);
  return QString("%1 < %2")
      .arg(normalized.isEmpty() ? version.trimmed() : normalized,
           kMinimumVersion);
}

bool SelfUpdateIsSafe(const QString &version) {
  const QString trimmed = Normalized(version);
  if (trimmed.isEmpty()) {
    return false;
  }
  const qsizetype suffix = trimmed.indexOf('-');
  if (suffix != -1) {
    // A pre-release of 1.76.0 or earlier may have been built before the
    // fix landed. Anything leading up to a later release was built after
    // 1.76.0 shipped with it.
    return compareVersion(trimmed.left(suffix).toStdString(), "1.76.0") == 1;
  }
  return compareVersion(trimmed.toStdString(), kSelfUpdateFixedVersion) != 2;
}

QString SelfUpdateUnsafeReason() {
  return QString("The updater in this rclone can be tricked into installing "
                 "a tampered download (GHSA-w33h-3qgq-8mv8), so get the new "
                 "version from rclone.org instead of running selfupdate.");
}

} // namespace RcloneSecurityFloor
