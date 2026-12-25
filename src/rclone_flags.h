#pragma once

#include "pch.h"

// Which of rclone's flags take the next argument as their value, the way
// pflag decides it: every flag with no =value does, whatever that argument
// looks like, except the on/off ones here. The names are v1.76.1's, from
// `rclone help flags` and the help of copy, move, sync and bisync, and
// sync_preview_test checks them against the installed rclone.
namespace RcloneFlags {

inline constexpr char kSwitches[] =
    "absolute allow-https-downgrade ask-password auto-confirm "
    "azureblob-archive-tier-delete azureblob-client-send-certificate-chain "
    "azureblob-decompress azureblob-directory-markers "
    "azureblob-disable-checksum azureblob-disable-instance-discovery "
    "azureblob-env-auth azureblob-no-check-container "
    "azureblob-no-head-object azureblob-use-arrow-list azureblob-use-az "
    "azureblob-use-copy-blob azureblob-use-emulator azureblob-use-msi "
    "azurefiles-client-send-certificate-chain "
    "azurefiles-disable-instance-discovery azurefiles-env-auth "
    "azurefiles-use-az azurefiles-use-emulator azurefiles-use-msi "
    "b2-disable-checksum b2-hard-delete b2-versions box-client-credentials "
    "cache-chunk-no-memory cache-db-purge cache-writes check-access "
    "check-first checksum chunker-fail-hard "
    "cloudinary-adjust-media-files-extensions copy-links "
    "create-empty-src-dirs crypt-directory-name-encryption "
    "crypt-no-data-encryption crypt-pass-bad-blocks "
    "crypt-server-side-across-configs crypt-show-mapping crypt-strict-names "
    "csv delete-after delete-before delete-during delete-empty-src-dirs "
    "delete-excluded dir-slash dirs-only disable-http-keep-alives "
    "disable-http2 download-hash drime-hard-delete drive-acknowledge-abuse "
    "drive-allow-import-name-change drive-auth-owner-only "
    "drive-client-credentials drive-copy-shortcut-content "
    "drive-disable-http2 drive-env-auth drive-fast-list-bug-fix "
    "drive-keep-revision-forever drive-metadata-enforce-expansive-access "
    "drive-server-side-across-configs drive-shared-with-me "
    "drive-show-all-gdocs drive-size-as-quota drive-skip-checksum-gphotos "
    "drive-skip-dangling-shortcuts drive-skip-gdocs drive-skip-shortcuts "
    "drive-starred-only drive-stop-on-download-limit "
    "drive-stop-on-upload-limit drive-trashed-only drive-use-created-date "
    "drive-use-shared-date drive-use-trash dropbox-client-credentials "
    "dropbox-shared-files dropbox-shared-folders dropbox-show-all-exports "
    "dropbox-skip-exports dropbox-skip-shared-folders "
    "dropbox-skip-unowned-folders dry-run dump-bodies dump-headers "
    "error-on-no-transfer fast-list fichier-cdn files-only fix-case force "
    "ftp-allow-insecure-tls-ciphers ftp-ask-password ftp-disable-epsv "
    "ftp-disable-mlsd ftp-disable-tls13 ftp-disable-utf8 ftp-explicit-tls "
    "ftp-force-list-hidden ftp-no-check-certificate ftp-no-check-upload "
    "ftp-tls ftp-trust-pasv-ip ftp-writing-mdtm gcs-anonymous "
    "gcs-bucket-policy-only gcs-client-credentials gcs-decompress "
    "gcs-directory-markers gcs-env-auth gcs-no-check-bucket "
    "gphotos-client-credentials gphotos-include-archived gphotos-read-only "
    "gphotos-read-size help hidrive-client-credentials "
    "hidrive-disable-fetching-member-count http-no-escape http-no-head "
    "http-no-slash huaweidrive-client-credentials human-readable "
    "ignore-case ignore-case-sync ignore-checksum ignore-errors "
    "ignore-existing ignore-listing-checksum ignore-size ignore-times "
    "imagekit-versions immutable inplace interactive "
    "internetarchive-disable-checksum internetarchive-item-derive "
    "internxt-skip-hash-validation jottacloud-client-credentials "
    "jottacloud-hard-delete jottacloud-no-versions jottacloud-trashed-only "
    "koofr-setmtime links local-case-insensitive local-case-sensitive "
    "local-fatal-if-no-space local-links "
    "local-metadata-restore-special-bits local-no-check-updated "
    "local-no-clone local-no-preallocate local-no-set-modtime "
    "local-no-sparse local-nounc local-unicode-normalization "
    "local-zero-size-links log-file-compress log-systemd mailru-check-hash "
    "mailru-client-credentials mailru-speedup-enable "
    "max-delete-renames-aware mega-debug mega-hard-delete mega-use-https "
    "memory-discard metadata no-check-certificate no-check-dest no-cleanup "
    "no-console no-gzip-encoding no-slow-hash no-traverse "
    "no-unicode-normalization no-update-dir-modtime no-update-modtime "
    "one-file-system onedrive-av-override onedrive-client-credentials "
    "onedrive-delta onedrive-expose-onenote-files onedrive-hard-delete "
    "onedrive-no-versions onedrive-server-side-across-configs "
    "oos-attempt-resume-upload oos-decompress oos-disable-checksum "
    "oos-leave-parts-on-error oos-no-check-bucket pcloud-client-credentials "
    "pikpak-no-media-link pikpak-trashed-only pikpak-use-trash "
    "premiumizeme-client-credentials progress progress-terminal-title "
    "protondrive-enable-caching protondrive-original-file-size "
    "protondrive-replace-existing-draft putio-client-credentials "
    "qingstor-env-auth quatrix-hard-delete quatrix-skip-project-folders "
    "quiet rc rc-enable-metrics rc-no-auth rc-serve rc-serve-no-modtime "
    "recover refresh-times remove-empty-dirs resilient "
    "s3-bucket-object-lock-enabled s3-bypass-governance-retention "
    "s3-decompress s3-directory-bucket s3-directory-markers "
    "s3-disable-checksum s3-disable-http2 s3-env-auth s3-force-path-style "
    "s3-leave-parts-on-error s3-no-check-bucket s3-no-head "
    "s3-no-head-object s3-no-system-metadata "
    "s3-object-lock-set-after-upload s3-requester-pays "
    "s3-use-accelerate-endpoint s3-use-arn-region s3-use-dual-stack "
    "s3-use-presigned-request s3-v2-auth s3-version-deleted s3-versions "
    "seafile-2fa seafile-create-library server-side-across-configs "
    "sftp-ask-password sftp-copy-is-hardlink sftp-disable-concurrent-reads "
    "sftp-disable-concurrent-writes sftp-disable-hashcheck "
    "sftp-key-use-agent sftp-multithread-upload sftp-pin-host-key "
    "sftp-set-modtime sftp-skip-links sftp-use-fstat "
    "sftp-use-insecure-cipher sharefile-client-credentials size-only "
    "skip-links skip-specials slow-hash-sync-only smb-case-insensitive "
    "smb-hide-special-share smb-use-kerberos stats-one-line "
    "stats-one-line-date suffix-keep-extension sugarsync-hard-delete "
    "swift-env-auth swift-fetch-until-empty-page swift-leave-parts-on-error "
    "swift-no-chunk swift-no-large-objects syslog track-renames update "
    "use-cookies use-json-log use-mmap use-server-modtime verbose "
    "webdav-auth-redirect webdav-owncloud-exclude-mounts "
    "webdav-owncloud-exclude-shares yandex-app-folder "
    "yandex-client-credentials yandex-hard-delete yandex-spoof-ua "
    "zoho-client-credentials ";
inline constexpr char kShortSwitches[] = "ILMPcdhilnquvx";

inline const QSet<QString> &Switches() {
  static const QSet<QString> switches = [] {
    const QStringList names =
        QString::fromLatin1(kSwitches).split(QLatin1Char(' '),
                                             Qt::SkipEmptyParts);
    return QSet<QString>(names.begin(), names.end());
  }();
  return switches;
}

// "-" alone is a path, and "--" ends the flags.
inline bool IsFlag(const QString &arg) {
  return arg.size() > 1 && arg.startsWith(QLatin1Char('-')) &&
         arg != QLatin1String("--");
}

inline bool TakesNext(const QString &arg) {
  if (!IsFlag(arg)) {
    return false;
  }
  if (arg.startsWith(QLatin1String("--"))) {
    return !arg.contains(QLatin1Char('=')) && !Switches().contains(arg.mid(2));
  }
  // -Pv is -P and -v. The first letter that isn't a switch takes the rest
  // of the cluster as its value, or the next argument when nothing is left.
  for (qsizetype i = 1; i < arg.size(); i++) {
    if (i + 1 < arg.size() && arg.at(i + 1) == QLatin1Char('=')) {
      return false;
    }
    if (!QLatin1String(kShortSwitches).contains(arg.at(i))) {
      return i + 1 == arg.size();
    }
  }
  return false;
}

} // namespace RcloneFlags
