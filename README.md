# Rclone Browser NG

[![Version](https://img.shields.io/badge/version-2.2.1-blue.svg)](https://github.com/SysAdminDoc/RcloneBrowserNG/releases)
[![License](https://img.shields.io/github/license/SysAdminDoc/RcloneBrowserNG.svg)](LICENSE)
[![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20macOS%20%7C%20Linux%20%7C%20BSD-lightgrey.svg)](#build-instructions)
[![Qt](https://img.shields.io/badge/Qt-6.4%2B-green.svg)](https://www.qt.io/)

<p align="center">
  <a href="https://ko-fi.com/X8K126YVER">
    <img height="42" src="https://storage.ko-fi.com/cdn/kofi2.png?v=3" alt="Buy me a coffee on Ko-fi" />
  </a>
</p>

<p align="center">
  <sub><em>If this project helps you, a coffee helps me keep working on it.</em></sub>
</p>

Simple cross-platform GUI for the [rclone](https://rclone.org/) command line tool.

Community continuation of [kapitainsky/RcloneBrowser](https://github.com/kapitainsky/RcloneBrowser) (itself a fork of [mmozeiko/RcloneBrowser](https://github.com/mmozeiko/RcloneBrowser)). Both upstream repositories are abandoned; this fork restores compatibility with modern rclone and Qt 6 and continues fixing bugs and adding features.

Supports Windows, macOS, GNU/Linux and the BSD family.

![Browsing a remote in Rclone Browser NG](docs/screenshots/browse-light.png)

## What NG fixes over the abandoned upstream

*   Works with modern rclone (v1.56+), so transfer progress, size, bandwidth and ETA parse correctly again
*   Builds with Qt 6 (minimum 6.4), which Wayland and current Linux distributions need
*   `rclone config` works with modern terminal emulators (gnome-terminal 3.38+, kitty, alacritty, wezterm, foot, tilix, …)
*   Delete runs as a background job instead of freezing the GUI
*   Multiple simultaneous mounts work on Windows (RC port collision fixed)
*   Cancelled jobs actually terminate the underlying rclone process
*   Many crash, reliability and dark-mode fixes (see [CHANGELOG.md](CHANGELOG.md))

## Features

*   Browse and modify any rclone remote, including encrypted ones
*   Uses the same configuration file as rclone, so there's nothing extra to set up
*   Custom location and encryption support for `rclone.conf`
*   Navigate multiple remotes simultaneously in separate tabs
*   Hierarchical file listing with name, size and modify date
*   Visible path and filter controls for faster browsing without relying on hidden shortcuts
*   All rclone commands run in the background and the window never freezes
*   Lazily cached file hierarchy for fast folder traversal
*   Upload, download, create folders, rename, move and delete files and folders
*   Calculate folder sizes, export file lists, copy rclone commands to clipboard
*   Run multiple jobs in the background, with per-file progress
*   After a run, see what it changed, and settle a bisync's conflicts one file at a time
*   Cohesive light and dark native interface with clear focus states, status badges, context-aware action hints, inline validation and polished empty/loading/error feedback
*   Drag & drop from your file explorer to upload
*   Change a running transfer's speed limit, or let it slow down on its own while other apps use the network
*   On Windows, copy files another program has open (an Outlook data file, a database) by reading them from a shadow copy of the drive
*   Stream media files to a player such as [mpv](https://mpv.io/) or [VLC](https://www.videolan.org)
*   Mount and unmount remotes (Windows needs [WinFsp](https://winfsp.dev/), and the app offers to install it when you mount. Use [WinFsp 2026](https://github.com/winfsp/winfsp/releases/tag/v2.2) or newer, because older versions lack its security fixes and the app warns about them. macOS can use macFUSE 5.2+, fuse-t, or rclone `nfsmount` when available)
*   Put several remotes together as one, so they browse and mount as a single drive
*   Work through an rclone running on another computer, like a NAS, with its remotes and its disks
*   Optional tray icon with finished-transfer notifications, and Stop All Jobs and Unmount All in its menu
*   Portable mode keeps the app, rclone and its config on a memory stick
*   Google Drive "shared with me" support
*   A notice for Google Drive remotes that still sign in through rclone's shared client ID, which is being retired
*   Public link generation for remotes that support sharing
*   Saved tasks let you set up a job once, then run or edit it later (dry runs too). A Copy or Sync task can send one source to several destinations
*   Put a saved task on your system's scheduler (Task Scheduler, launchd, systemd or cron), and have it wait until the computer is plugged in or off a metered network if you like
*   Configurable dark mode on all systems

## How to get it

Windows builds are on the [releases](https://github.com/SysAdminDoc/RcloneBrowserNG/releases/latest) page: an installer, a portable zip, and a source archive. Every release ships a `SHA256SUMS` file, so check your download before running it:

```text
sha256sum -c SHA256SUMS
```

The Windows binaries are **not code-signed**, so SmartScreen warns on first run. Verify the checksum, then choose More info and Run anyway. Signing needs a certificate the project does not have yet.

When a newer version is out, Help > Check for Updates (or the daily check, which Preferences can turn off) offers to fetch it for you. The app downloads the installer, checks it against that release's `SHA256SUMS` and opens it. A portable copy gets the zip, shown in its folder. An AppImage replaces itself and runs the new version on its next start, and a Mac gets the disk image. A download that fails the check is thrown away.

You don't need to install rclone first. If the app can't find it at startup, it offers to download the current release from rclone.org and checks it against rclone's published checksums. On Windows it saves `rclone.exe` next to the app, asking for permission when that's under Program Files. Elsewhere it goes in the app's data folder. To use an rclone you already have, pick it in Preferences. Preferences can also download it later, through your saved proxy, and falls back to rclone's GitHub release when rclone.org doesn't answer.

For macOS, Linux and BSD, build from source with the instructions below. The maintainer builds and publishes artifacts from a local machine, and this repository does not provide a CI build on push or artifact attestation. The one exception is the macOS DMG. There's no Mac on hand, so a workflow that only runs when started by hand builds it on a GitHub-hosted Mac and keeps it as a workflow artifact.

### Local release verification

Before publishing a locally built artifact, run:

```text
python scripts/release_check.py
```

The harness validates version and release disclosures, parses AppStream metadata, checks the local release scripts, builds the selected Release configuration, runs the offscreen CTest suite, and smoke-tests the built executable with `--version`. It prints the CI-only guarantees that are intentionally unavailable here; platform packaging remains an explicit step through the matching script in `scripts/`.

### Package-manager manifest artifacts

After the platform artifacts and a source archive are present in `release/`, generate reviewable, non-submitted package-manager manifests with:

```text
python scripts/generate_package_manifests.py --release-dir release --output release/package-manifests --require windows --require macos --require flatpak
```

The generator writes Chocolatey, Homebrew Cask and Flatpak files with the exact artifact URLs and SHA256 values, and checks each one before it finishes. It also writes `manifest-index.json` with `"submitted": false`. Nothing gets published or submitted until the maintainer does it by hand.

### Signing an AppImage

Set `RCLONE_BROWSER_APPIMAGE_SIGN_KEY` to a GPG key ID or fingerprint from your keyring before running `scripts/release_AppImage.sh`, and it embeds a signature in the AppImage. A key that isn't there stops the script before it builds anything. Anyone can print the signature with `./RcloneBrowserNG-*.AppImage --appimage-signature`.

## Build instructions

### Linux

1.  Install dependencies:
    *   **Debian/Ubuntu**: `sudo apt update && sudo apt -y install git g++ cmake make qt6-base-dev libgl1-mesa-dev`
    *   **Fedora**: `sudo dnf -y install git g++ cmake make qt6-qtbase-devel`
    *   **Arch/Manjaro**: `sudo pacman -Sy --noconfirm --needed git gcc cmake make qt6-base`
2.  `git clone https://github.com/SysAdminDoc/RcloneBrowserNG.git && cd RcloneBrowserNG`
3.  `mkdir build && cd build`
4.  `cmake ..`
5.  `make`
6.  `sudo make install`

Packaging an older tag with a newer compiler or Qt? Add `-DRCLONE_BROWSER_WARNINGS_AS_ERRORS=OFF` to the `cmake` line. The build stops on any compiler warning by default, and a compiler that came out after the tag can bring new ones.

### FreeBSD

1.  `sudo pkg install git cmake qt6-base`
2.  Then follow the Linux steps from step 2.

*Note: for rclone mounts to work you may need `sudo sysctl vfs.usermount=1`. See this rclone forum [thread](https://forum.rclone.org/t/failed-to-mount-fuse-fs-freebsd/7723/9).*

*Note: rclone does not support `mount` on OpenBSD/NetBSD, so the feature is disabled there.*

### macOS

1.  Install [Homebrew](https://brew.sh/) if you don't have it
2.  `brew install git cmake rclone qt@6`
3.  `git clone https://github.com/SysAdminDoc/RcloneBrowserNG.git && cd RcloneBrowserNG`
4.  `mkdir build && cd build`
5.  `cmake .. -DCMAKE_PREFIX_PATH=$(brew --prefix qt@6)`
6.  `make`
7.  Package with Qt libraries to create a self-contained app: `$(brew --prefix qt@6)/bin/macdeployqt build/rclone-browser.app`

For macOS mounts, install a current userspace backend: macFUSE 5.2 or newer, fuse-t, or an rclone build that includes `nfsmount`. Rclone Browser NG detects these at mount time and avoids steering users toward legacy kext-only setups.

### Windows

1.  Install [Visual Studio 2022](https://visualstudio.microsoft.com/) (the "Desktop development with C++" workload is enough, and Build Tools work too)
2.  Install [CMake](https://cmake.org/)
3.  Install Qt 6 (64-bit, MSVC) from the [Qt website](https://www.qt.io/download-open-source/). These steps assume `C:\Qt\6.12.1`, which is also where `scripts\release_windows.cmd` looks by default. Release packaging needs 6.12.1 or newer (see [SECURITY.md](SECURITY.md))
4.  `git clone https://github.com/SysAdminDoc/RcloneBrowserNG.git && cd RcloneBrowserNG`
5.  `mkdir build && cd build`
6.  `cmake -G "Visual Studio 17 2022" -A x64 -DCMAKE_CONFIGURATION_TYPES="Release" -DCMAKE_PREFIX_PATH=C:\Qt\6.12.1\msvc2022_64 .. && cmake --build . --config Release`
7.  `C:\Qt\6.12.1\msvc2022_64\bin\windeployqt.exe --no-translations ".\build\Release\RcloneBrowser.exe"`
8.  `build\Release` now contains `RcloneBrowser.exe` and everything required to run it

### Docker, for a server with no desktop

The image runs the app on a virtual display and serves it as a web page:

```text
docker build -t rclone-browser .
docker run -d --name rclone-browser -p 127.0.0.1:6080:6080 -v rb-config:/config -v /srv:/data rclone-browser
```

Open http://localhost:6080. Settings and `rclone.conf` live in the `/config` volume, and the folder you mount at `/data` is what the app sees of the host. Anyone who reaches the port gets the app and your remotes, so keep it on 127.0.0.1 or add `-e VNC_PASSWORD=...`, which the page asks for before it connects.

### clang-tidy

Configure with `cmake -G Ninja -DRCLONE_BROWSER_CLANG_TIDY=ON ..` and every app source goes through clang-tidy with the rules in `.clang-tidy` as it compiles. A finding fails the build. If clang-tidy isn't on PATH, pass `-DRCLONE_BROWSER_CLANG_TIDY_EXE=<path>`.

### Sanitizers and fuzzing

Use a separate build folder for these. `-DENABLE_SANITIZERS=ON` builds the app and tests with AddressSanitizer, plus UndefinedBehaviorSanitizer on GCC and Clang. `-DENABLE_FUZZING=ON` adds libFuzzer targets for the listing, log and saved-task parsers (it needs Clang or MSVC), seeded from `fuzz/corpus`. For a one-minute run, make an empty folder and try `fuzz_lsjson -max_total_time=60 <that folder> fuzz/corpus/lsjson`. On Windows, MSVC's `bin/Hostx64/x64` folder and Qt's `bin` folder have to be on PATH to run what these build.

## Adding a remote

Click **New Remote...**, name it and pick a type. Local, alias, crypt, S3, B2, Azure Blob, SFTP, FTP, SMB, WebDAV and HTTP remotes get a form built from rclone's own list of options, with the advanced ones on a second tab, and the app saves the remote without a terminal. Passwords and other private values (rclone counts hosts and user names among them) are masked as you type, and a check box under the form shows them. rclone stores passwords obscured, the way its own setup does. Below the form sits the matching `rclone config create` command with a Copy button, for scripting the same setup. Private values show there as placeholders like `<pass>`, so they never end up in a shell history.

The types that sign in through rclone use the same form: Google Drive, OneDrive, Dropbox, Box, pCloud, Google Photos, Google Cloud Storage, HiDrive, Huawei Drive, kDrive, premiumize.me, Put.io, ShareFile, Yandex Disk and Zoho. When rclone has a question partway through, such as Drive's warning about its shared client ID or whether to sign in with a browser on this PC, the window asks it and sends your answer back. Saying yes to the browser sign-in opens the provider's sign-in page, and the window carries on once you've finished there. If you cancel or close the window partway, the half-made remote is deleted, so nothing is left in your config. Every other type opens `rclone config` in a terminal. The form has a button for that too.

With an [rclone on another computer](#using-an-rclone-on-another-computer), **New Remote...** builds the form from that rclone's list of options and saves the remote in its config. Only the types the form covers are listed there, and the command line under the form is hidden because it would run against this computer's config. A browser can't open on that computer, so a sign-in asks for a token instead. Run the `rclone authorize` command the window shows in a terminal on a computer with a browser (the same rclone version is best), sign in, and paste the block of text it prints between the two arrows.

## Combining remotes

To see several remotes as one drive, right-click a remote in the list and choose **Combine With Other Remotes...**, or click **New Remote...** and pick the `combine` type. Tick the remotes you want and name the new one. Each remote becomes a folder inside it, and you can rename that folder or point it at a path inside the remote instead of the whole thing.

Nothing is copied or moved. The app adds an rclone [combine](https://rclone.org/combine/) remote to your `rclone.conf`, which you open like any other remote. Its Mount button puts all of them on one drive letter or mount point.

## Using an rclone on another computer

rclone's remote control login can run any command on the computer it belongs to, so it shouldn't cross the network over plain http. There are two ways to avoid that.

**https with a certificate.** Start the remote control daemon on that computer with a certificate and its key. A self-signed pair is fine:

```text
rclone rcd --rc-addr :5572 --rc-cert cert.pem --rc-key key.pem --rc-min-tls-version tls1.2 --rc-user NAME --rc-pass PASSWORD
```

Then open **Preferences**, go to **Remote rclone**, tick the box and enter its address (`https://nas.local:5572`, say) with the same user name and password. **Test Connection** checks the login before you save. With a self-signed certificate the test stops and shows the certificate's SHA-256 fingerprint. Compare it with what this prints on that computer, then click **Trust Certificate**:

```text
openssl x509 -in cert.pem -noout -fingerprint -sha256
```

After that the app only talks to that certificate. If the computer ever presents a different one, the app won't connect, and the status shows both fingerprints. Clear the trusted fingerprint and test again only if you replaced the certificate yourself.

With rclone 1.77 or later, add `--rc-enable-command` to the `rclone rcd` line too, or deleting a single item and other runs that need a separate rclone won't start. Older versions don't know that flag and won't start with it.

**An SSH tunnel.** Keep the daemon on that computer's own loopback address and reach it through SSH:

```text
rclone rcd --rc-addr localhost:5572 --rc-user NAME --rc-pass PASSWORD
ssh -N -L 5572:localhost:5572 you@nas.local
```

While the tunnel is open, the address is `http://localhost:5572`. A plain `http://` address for any other computer gets a warning under the address field.

Once it's connected, the remotes list, browsing and transfers use that computer's remotes and config, and a local path you type means a folder on that computer. Mounts, streams, `rclone config` in a terminal, most of a remote's right-click tools and the check after a transfer need rclone on this computer, so they're greyed out until you turn it off again. **New Remote...** keeps working, as [Adding a remote](#adding-a-remote) describes.

## Serving a folder

Serve shares a folder at `127.0.0.1:8080`, read-only, with a login the app makes up and shows on the job's card. DLNA is the exception. It has no login and anyone on your network can read the folder.

## Portable vs standard mode

In standard mode, settings and saved tasks live in the usual per-user places:

*   macOS:
    *   preferences: `~/Library/Preferences/com.rclone-browser-ng.rclone-browser-ng.plist`
    *   tasks file: `~/Library/Application Support/rclone-browser-ng/rclone-browser-ng/tasks.json`
*   Linux/BSD:
    *   preferences: `~/.config/rclone-browser-ng/rclone-browser-ng.conf`
    *   tasks file: `~/.local/share/rclone-browser-ng/rclone-browser-ng/tasks.json`
*   Windows:
    *   preferences: registry `HKEY_CURRENT_USER\Software\rclone-browser-ng\rclone-browser-ng`
    *   tasks file: `%LOCALAPPDATA%\rclone-browser-ng\rclone-browser-ng\tasks.json`

The app log is in a `logs` folder beside the tasks file.

NG 2.0.2 and earlier used classic Rclone Browser's `rclone-browser` locations instead, so the two apps overwrote each other's settings. The first time a newer NG starts, it copies from the old locations and leaves them as they were:

*   your preferences, if NG doesn't have any of its own yet
*   NG's `tasks.json` and `job-history.json`
*   the tasks in classic's `tasks.bin`, apart from ones NG already has. The Alkl58 version's `tasks.bin` works too, minus its mount and check tasks, since NG doesn't have those kinds of task.

NG 2.1.0 and 2.2.0 couldn't read the extra fields the Alkl58 version saves, so none of its tasks came over. NG 2.2.1 imports that file one more time on its next start, and skips any task you already made again with the same name, source and destination.

Classic keeps its `tasks.bin`, since NG only reads it. A `tasks.bin.corrupt` left by NG 2.0.2 gets its old name back, unless classic has already made a new one. The copy happens once. After that a change made in one app doesn't reach the other. Going back to 2.0.2 puts you on the old shared settings again, without any task you made after upgrading.

NG doesn't rename or delete a tasks file it can't read. It leaves an unreadable `tasks.bin` where it is. For an unreadable `tasks.json`, it saves a copy called `tasks.json.unreadable` before writing a new one.

To turn on portable mode, put an `.ini` file with the executable's name next to it. For `RcloneBrowser.exe` that's `RcloneBrowser.ini`, and on macOS it goes next to the `.app` bundle. For a Linux AppImage, make a folder named `<appimage>.config` next to the AppImage file, as the [AppImage portable-mode spec](https://docs.appimage.org/user-guide/portable-mode.html) describes.

Portable mode keeps all configuration and the app log next to the application, and the rclone binary and `rclone.conf` paths can be relative to the executable, so everything can live on a USB stick. It uses the same files it always has.

## History

This project keeps a long-running community tool alive. Martins Mozeiko wrote the original Rclone Browser; kapitainsky maintained a widely-used fork through 2020 with many fixes and features; both repositories then went dormant while rclone kept evolving and eventually broke them. RcloneBrowserNG picks up from the kapitainsky line with modern rclone and Qt 6 compatibility.
