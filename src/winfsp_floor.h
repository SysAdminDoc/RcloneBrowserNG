#pragma once

#include "pch.h"

// The oldest WinFsp the app mounts with without warning.
namespace WinFspFloor {

// The first build carrying every published fix: WinFsp 2026, the stable
// release from 2026-11-19. Checked against
// https://github.com/winfsp/winfsp/releases on 2026-12-25. Its last beta,
// 2.2.26286, still lacks one fix and WinFsp 2025 (2.1.25156) has none.
inline constexpr char kMinimumVersion[] = "2.2.26323";
inline constexpr char kRecommendedRelease[] = "WinFsp 2026";

// The recommended build's release page.
inline constexpr char kDownloadUrl[] =
    "https://github.com/winfsp/winfsp/releases/tag/v2.2";

// When the floor was last checked against the WinFsp releases, and how long
// that check stays good. scripts/release_check.py refuses to publish once it
// is older, as it does for the rclone floor.
inline constexpr char kReviewedDate[] = "2026-12-25";
inline constexpr int kReviewIntervalDays = 180;

// True when the DLL's file version ("2.2.26112.0") is below the floor. An
// empty, unreadable or all-zero version is not reported, so a failed read
// never sends anyone after an update they may not need.
bool IsBelowFloor(const QString &fileVersion);

// The warning shown once per installed version and floor. Names what the
// installed build is missing and where to get the fixed one.
QString Warning(const QString &fileVersion);

// What to tell someone who has no WinFsp at all: the build to install and
// where it is.
QString InstallAdvice();

// What "already warned" is keyed on. Includes the floor, so raising it warns
// people again who were told about an older recommendation.
QString WarnedKey(const QString &fileVersion);

// Where to look for the WinFsp DLL, best first: the bin folder under
// installDir (the folder the installer records), then the default install
// folders. Every architecture's DLL is in bin, ARM64 included.
QStringList DllCandidates(const QString &installDir);

#if defined(Q_OS_WIN32)
// The InstallDir the installer writes to the 32-bit registry view, or empty
// when WinFsp isn't installed. Only reads: a missing key stays missing.
QString InstallDirFromRegistry();
#endif

} // namespace WinFspFloor
