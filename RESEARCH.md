# Research — RcloneBrowserNG

Date: 2026-12-24 — replaces all prior research.

## Executive Summary

RcloneBrowserNG 2.2.1 (released 2026-12-07) is a native Qt 6 desktop front end for rclone that runs transfers through rclone's own rc API where it can, mounts with WinFsp, macFUSE, fuse-t or nfsmount, schedules saved tasks through the OS, and can drive an `rclone rcd` on another machine. Since the 2026-11-15 pass the ground has moved under it in four places. rclone 1.76.1 (2026-12-09) fixed 13 advisories, and the app's floor still accepts 1.76.0. rclone's next release (v1.77, milestone due 2027-02-05) turns `core/command` off by default and refuses Global options in `_config`. On a remote daemon the app uses `core/command` for runs `sync/*` can't take, for transfer-dialog previews and for the `config dump` check before dry runs. WinFsp 2026 went stable with one more vulnerability fix than the Beta5 the app recommends. Google Drive's shared client ID is due to stop working during 2026. The one open issue (#23) has a residual problem: native rc runs show no per-file output until they end. The code also has an insecure default in the Serve action and passes rc credentials on the command line. Since c48650f, the code no longer builds with clang's `-Werror`, and no macOS build has run since 2026-11-15. Competitors released quickly in this window. Rclone Manager shipped three releases in four weeks, RcloneExplorer six, and RcloneExplorer now imports classic Rclone Browser's settings, which puts it in competition for the same users. NG still does two things they don't: remote-daemon mode, which rclone-ui v4 dropped, and the safety work around native rc runs.

Top opportunities:

1. Serve on loopback with generated credentials and read-only by default (`src/remote_widget.cpp`, Serve action). P0.
2. Raise the rclone floor to 1.76.1, naming the three advisories that reach the app's features. P1.
3. Keep remote-daemon mode working on rclone 1.77 (remote previews as `sync/*` dry runs, a clear `--rc-enable-command` message, Global options kept out of `_config`). P1.
4. List each finished file on the rc card from `core/transferred` (#23 residual). P1.
5. Pass rc credentials through `RCLONE_RC_USER`/`RCLONE_RC_PASS`, not argv. P1.
6. Fix the clang `-Werror` break on `kHelperTimeoutMs` so macOS and FreeBSD build again. P1.
7. Warn Google Drive remotes that rely on rclone's retiring shared client ID. P1.
8. Raise the WinFsp floor to the 2026 stable release, now also in winget. P1.
9. Close Qt CVE-2026-134946 (HTTP/2 use-after-free) before Qt 6.12.2 ships. P2.
10. Make Stop on a native bisync safe (rclone#10558), and follow macOS dark mode using PR #24's macOS parts. P2.

## Product Map

- **Core workflows.** Browse remotes in tabs or a dual pane. Build copy, move, sync and bisync transfers with a dry-run deletion preview and a default delete cap of 100 on new syncs (CHANGELOG). Save and schedule tasks. Mount, and Serve a remote over http, webdav, ftp, dlna, s3 or nfs. Stream, compare folders, combine remotes, keep job history, send webhooks and heartbeats, and drive a remote `rclone rcd` with a pinned TLS certificate (`RcCertificate`, `src/rc_certificate.cpp`). Verified in code.
- **Run routes.** A local `rclone rcd` started by `RcloneRcEngine::spawnDaemon` (`src/rclone_rc_engine.cpp:236`). Native `sync/*` calls whose `_config` and `_filter` are built from the daemon's `options/info` (`src/rc_sync_request.cpp`). On a remote daemon, `core/command` takes the runs `sync/*` can't (`RcloneRcEngine::startCommand`, :774), the transfer dialog's previews (`RemoteDaemon::RunCommand`, `src/remote_daemon.cpp:259`) and, before a dry run, a `config dump` that catches `global.dry_run` (`RcloneRcEngine::startCommandRoute`, :725, and `DryRunCheck::Run`, `src/dry_run_check.cpp:50`). Locally, `Fallback::OwnProcess` hands runs that `sync/*` can't take back to a watched process card (`MainWindow::runJobOptions`, `src/main_window.cpp:3791`, and `MainWindow::addTransfer`, :4168), and the local daemon never posts `core/command` (`startCommandRoute`, :689). Verified.
- **Personas.** Classic Rclone Browser users looking for a maintained build (kapitainsky/RcloneBrowser has 2,969 stars and is unmaintained; NG imports its saved tasks, `importClassicTasks` in `src/identity_migration.cpp`). Operators running unattended scheduled syncs. NAS owners using remote-daemon mode. Screen-reader users (existing P2 item). Verified for the sources, Likely for the split.
- **Platforms and distribution.** The v2.2.1 release ships a Windows setup exe, a Windows zip, a source tarball and `SHA256SUMS`. It has no macOS or Linux binary, although the README covers Windows, macOS, Linux and BSD. The macOS DMG comes from a hand-started workflow (`.github/workflows/macos-build.yml`) whose last success was fa8678db on 2026-11-15 at 03:21 EST. Release builds use Qt 6.12.1 (`scripts/validate_qt_version.py` `RECOMMENDED`), and source builds floor at Qt 6.4 (`CMakeLists.txt`). There is also a `Dockerfile`. Verified.
- **Size.** `src/main_window.cpp` is 5,949 lines, up from 5,597 at the last pass. `src/remote_widget.cpp` is 2,817 lines. `tests/` holds about 54 files.

## Competitive Landscape

**Zarestia-Dev/rclone-manager** (1,274 stars). v0.3.7 (2026-11-27) added a name-conflict prompt, Windows mount targets shown as "Automatic · X:" and a multi-source sync fix. v0.3.8 (2026-12-07) added sign-in from another device, notification rules, a notification when rclone stops responding, "Start Early at Sign-In (Windows)" through Task Scheduler, and CLI import. v0.3.9 (2026-12-21) added a config file editor checked with rclone, settings searchable by flag, Windows VSS with boot sync, and a "Notice for rclone's Shared Client ID". Its advisory GHSA-5q5w-3j5f-v425 (low, published 2026-11-17) reported RC credentials exposed through process arguments on Linux, fixed in #358/#359 by moving them to `RCLONE_RC_USER`/`RCLONE_RC_PASS`. Learn: the credential fix, the Drive client ID notice and sign-in start each map to NG items. Avoid: the name-conflict prompt (a confirmation dialog) and the raw config editor. Verified.

**rclone/rclone-ui** (2,613 stars). v4.0.0 (2026-12-09) says "Bug squashing & improvements". On #265 (2026-11-23) the maintainer said v4 was rewritten in Go with rclone embedded and has no remote-host setting, so users should switch to Rclone Cloud, use `rclone gui`, or stay on v3. Learn: driving an rclone on another machine is now a gap in the best-known GUI, and NG's remote-daemon mode fills it. Avoid: embedding rclone. Verified.

**Jackpison/RcloneExplorer** (C++, 102 stars). Six releases between 2026-11-22 and 2026-12-24. v5.4.4 added folder sizes, a global speed limit with a timetable, and Linux notifications. v5.5.1 says when WinFsp is missing. v5.6.0 (2026-12-19) added a settings window with "Find a setting", quota states on Home ("Almost full", "Sign-in expired") and persistent transfer history with Clear. v5.7.0 (2026-12-23) added two-way mirroring with a stop on mass-missing files. v6.0.0 shipped on 2026-12-24. On kapitainsky/RcloneBrowser #254 (2026-12-16) its author announced that it picks up RcloneBrowser's settings and saved tasks. Learn: this is the closest native competitor, and it is going after the classic Rclone Browser users directly. NG already imports their tasks, and clearing history is a gap (P3 item). Avoid: chasing its release pace feature by feature. Verified.

**GigaionLLC/Airclone** (68 stars). v1.0.0 (2026-12-05), v1.1.0 (2026-12-14, "Done (retried)", "Failed (N tries)", "Clear completed"), v1.2.0 (2026-12-23). Learn: retry outcomes and a clearable transfer list are table stakes. NG's cards already word retried outcomes. Verified.

**Joey-Magnus/rclone-desk** (Python with KDE/Qt, 0 stars, created 2026-12-05, v1.3.1 on 2026-12-22). Its author filed rclone#10558: stopping a bisync rc job with `job/stop` forces `--resync`. Learn: that bug sits on NG's native route too (P2 item). Verified.

**RaiDrive 2026.10.49** (commercial, 2026-12-02). "Warns of files not yet uploaded on Windows shutdown, app exit, or drive disconnect", and its Process Monitor shows files waiting to upload at the top. Learn: upload-queue visibility matters on mounts. NG checks `vfs/queue` only at unmount (`MountWidget::confirmNoPendingVfsUploads`, `src/mount_widget.cpp:279`), and the existing VFS cache item covers showing it. Avoid: shutdown prompts (Rejected Ideas). Verified.

**RcloneView v1.7** (commercial, November 2026). Lets you run a job straight from its Dry Run preview, adds a Mount Manager table that says why a mount isn't working, detects renamed files, and stops Drive uploads at the daily limit. Learn: mount diagnostics. Verified.

**rclone itself.** Rclone Cloud (forum 54568, 2026-12-01) is a commercial data-transfer platform for organizations with SSO, secret vaults, logging, alerting and a GUI. Forum 54651 (2026-12-20) asks why the web GUI is still labelled experimental. Learn: upstream's GUI effort is going to organizations, which leaves the native single-user desktop niche to tools like NG. Avoid: org features. Verified.

**Single-purpose newcomers.** CryptBridge (forum 54415, 2026-10-29) is a Windows 11 tray app that mounts crypt vaults as drive letters. Monti (forum 54504, 2026-11-15) is a Linux GUI over `rclone rcd`. GDrive Backup Tiger (forum 54621, 2026-12-12) is a macOS AppKit and Linux wrapper for versioned Drive backups. Learn: one-job tools keep appearing around mounts and backups. Verified.

**Discoverability.** A web search for "Rclone Browser NG" or "RcloneBrowserNG" (2026-12-24) returns only the classic project and its forks, and awesome-rclone's Desktop GUI section doesn't list NG. GitHub Pages isn't enabled for the repo (API 404) even though `_config.yml` sets a Jekyll theme. Verified. Whether to submit NG to lists is under Open Questions.

## Reported Issues

**This repository** (read with `gh` on 2026-12-24: 1 open issue, 1 open PR).

- **#23** "Directory copies fall back to separate rclone process and don't show live progress" (unpacman, opened 2026-12-05). The folder-taken-for-a-file cause was fixed in 2.2.1. On 2026-12-12 at 12:32 EST the reporter wrote that on 2.2.1, during a transfer to Google Drive, size, speed and counts filled in, but the output pane showed only the start message. Cause, verified in code: `RcJobWidget` writes "Started through rclone rc job %1." (`src/rc_job_widget.cpp:63`) and appends `job/status` output only when the job finishes. `RcJobWidget::readGroup` (:451) asks `core/transferred` for the finished-file list only when `mTrackDeletes` is set, which happens for retried runs that carry deletes (:539). Roadmap P1.
- **PR #24** "Visual fixes for macOS" (Gamnn, opened 2026-12-20 02:44 EST, +199/−23, mergeable, no review). Uses the macOS-native style, follows light/dark changes through `colorSchemeChanged`, refreshes remote icons, and draws empty-state labels in pure black or white. It also changes the shared `kLight`/`kDark` tokens for every platform (for example window `#f4f6fa`→`#f5f5f5`, dark `#1e2228`→`#202020`) and guards `kHelperTimeoutMs` with `#if defined(Q_OS_WIN32)`. The author hadn't tested it on Windows. Roadmap P2 (macOS parts) and P1 (the build fix). Verified from the diff.
- **Closed since the last pass:** #18 (2026-12-07), #22 (2026-12-09), #16 and #21 (2026-12-11). Verified.
- **Downstream fork.** ovlerfork/RcloneBrowserNG keeps a `patchset` branch, a patch queue whose `upstream.json` pins this repo at 4c83d3d with Qt 6.12.1 (updated 2026-12-09). Patch 0001 lets a packager set `CMAKE_OSX_DEPLOYMENT_TARGET`. Patch 0002 is macOS packaging. Patch 0003 fixes portability in `kHelperTimeoutMs`, `rc_auth_regression_test`'s working directory, `vss_snapshot`'s separators, the macOS message-box tests, `app_log_test` and `mount_backend_test`. Each fix was checked against master and is still needed. Roadmap P1 and P3. Verified.

**Upstream rclone issues that touch NG** (all open on 2026-12-24, verified):

- rclone#10558 (2026-12-06): `job/stop` on a sync/bisync job forces `--resync`. Roadmap P2.
- rclone#10651 (2026-12-17): `config/create` deletes an existing remote when creation fails (v1.77.0-DEV). Bears on the existing remote-creation P2 item.
- rclone#10564 (2026-12-07): `core/log` with a 2000-line buffer, which would give native runs a log stream. Open Questions.
- rclone#10519 (2026-12-02): in-flight FUSE requests block suspend on Linux. Bears on the existing keep-awake item.
- rclone#10445 (2026-11-24): progress for uploads to a mounted drive. Bears on the existing VFS cache item.

**Already met.** RcloneExplorer's classic-settings import is matched by NG's own (`importClassicTasks`, `src/identity_migration.cpp:32`, plus the Alkl58 `tasks.bin` fix in CHANGELOG). The deletion-cap default asked about in the last pass shipped at 100.

## Security, Privacy, and Reliability

- **rclone 1.76.1.** Released 2026-12-09 at 15:24 EST. Its 13 advisories were all published within that minute and all list `<= 1.76.0`. Three reach features of the app: GHSA-4676-56q3-3xcf (serve s3, medium, `>= 1.65.0`), GHSA-m37p-m8f8-xmgf (hidden local symlinks followed through webdav, ftp, sftp and restic serve, medium) and GHSA-3q5q-6wjr-539h (config values with embedded newlines from seafile or gofile written into rclone.conf, high). The rc advisories (GHSA-78p8-rcgv-5g28, GHSA-5vmm-fpmj-hqm4, GHSA-2cg3-8p9w-22jx) need an unauthenticated rc, and the app's daemons and its remote-daemon instructions both use `--rc-user/--rc-pass`. The app doesn't pass `--links`, `--auth-proxy` or the cache or gitannex backends. The floor is `kMinimumVersion` "1.76.0" (`src/rclone_security_floor.cpp:10`). Verified against each advisory's own range.
- **Serve defaults.** Flaw class: insecure default exposure. The Serve action defaults to a listener on all interfaces with no authentication, writable for webdav, ftp, s3 and nfs (`src/remote_widget.cpp`, Serve branch of the `RemoteWidget` constructor, about :2019-2075). Fix: bind `127.0.0.1` by default, generate per-serve credentials (passed through the environment), and default to `--read-only`. Roadmap P0. Verified.
- **rc credentials in process arguments.** Flaw class: credential exposure through the command line on multi-user Linux and BSD systems. Sites: `RcloneRcEngine::spawnDaemon` (`src/rclone_rc_engine.cpp:259-260`, every platform, and the one exposed on Linux and the BSDs), plus the Windows-only `MainWindow::launchMount` (`src/main_window.cpp:5707-5708`), `MountWidget::runRcCommandAsync` and `MountWidget::beginUnmount` (`src/mount_widget.cpp:224-227`, `:439-442`). Fix: `RCLONE_RC_USER`/`RCLONE_RC_PASS` in the child's environment, as `UseRclonePassword` (`src/utils.cpp`) already does for `RCLONE_CONFIG_PASS`. Rclone Manager fixed the same class in GHSA-5q5w-3j5f-v425. Roadmap P1. Verified.
- **rclone 1.77 hardening.** Commits 7ae2c7d462 and 1170dcf969 (2026-12-14 08:28 EST) make `core/command` opt-in through `--rc-enable-command`, which can only be set on the command line or in the environment. They also refuse Exec options (metadata_mapper, password_command, auth_proxy, sftp ssh, webdav bearer_token_command) over rc, including `config/create` and `config/update`, and refuse Global options in `_config`, pointing to `options/set`. Commit e9dc845aca makes `options/set` all-or-nothing. 5417c54210 (2026-11-25) adds `--max-errors N` with exit code 11, which `RcloneExitCode::Describe` (`src/rclone_exit_code.cpp`) doesn't know. These are good for users and break the app's remote-daemon route as it stands. Roadmap P1. Verified for the commits, needs live validation for the app's behaviour on a beta.
- **Google Drive shared client ID.** rclone's Drive docs (v1.76.1 and master) say the shared client_id "is being retired and will stop working during 2026" and that making your own "is now required". The app has no client_id handling: a case-insensitive Grep of `src/` for `client_id|clientId` found nothing. Roadmap P1. Verified for the docs and the code, needs live validation for the failure users will see.
- **WinFsp.** WinFsp 2026 (v2.2, `winfsp-2.2.26323.msi`) went stable on 2026-11-19 at 06:52 EST, with every Beta5 fix plus "Fixes vulnerability reported by Opr4." `winget show WinFsp.WinFsp` reports 2.2.26323 (Release Date 2026-11-19). The floor still names Beta5 (2.2.26286). The header comment (`src/winfsp_floor.h:17-20`) and `WinFspFloor::InstallAdvice` (`src/winfsp_floor.cpp:42-46`) still say winget offers only WinFsp 2025, and `WinFspFloor::Warning` (:23-40) calls Beta5 the only build with every fix. Roadmap P1. Verified.
- **Qt.** CVE-2026-124650 (font loading stack overflow, 6.9.0 to 6.12.1, fixed in 6.12.2 and 6.8.10; announced 2026-12-14) isn't reachable: the app loads only `QFontDatabase::systemFont(FixedFont)` (`src/interface_polish.cpp:1334`, `src/item_model.cpp:97`). CVE-2026-134946: download.qt.io's 6.12 folder lists two qtbase diffs dated 2026-12-21. One adds a test, and the other sets `switchedToHttp2` on an h2 reconnect so that a reply deleted by `abortRequest()` isn't used after free when HEADERS or GOAWAY arrives (QTBUG-143289). The CVE record isn't published yet (cveawg returned no record). The app's unpinned HTTPS requests can negotiate HTTP/2, and `Download::get` (`src/rclone_installer.cpp:494`) and `src/task_notify.cpp:89` abort replies. `RcCertificate::Prepare` (`src/rc_certificate.cpp:98`) disables HTTP/2 only when a certificate is pinned, so an HTTPS remote daemon with a CA-valid certificate can negotiate it too. Qt 6.12.2 is planned for 2027-01-14 (Qt wiki). Roadmap P2. Verified for the diffs and the code, needs live validation for reachability.
- **Build health.** `kHelperTimeoutMs` (`src/rclone_installer.cpp:43`) is read only inside the Windows-only `Download::installElevated` (:706). Under clang's `-Wall`, `-Wunused-const-variable` is on (clang diagnostics reference: `-Wall` ⊃ `-Wmost` ⊃ `-Wunused` ⊃ `-Wunused-variable`, which also controls `-Wunused-const-variable`), and `src/CMakeLists.txt:16` adds `-Werror`. GCC doesn't warn on an unused namespace-scope const in C++, so Linux GCC builds pass. The constant arrived in c48650f (2026-11-15 16:59 EST), after the last green macOS run. Both PR #24 and ovlerfork's patch 0003 fix it. Likely broken on macOS and FreeBSD (no Mac here).
- **Bisync stop.** rclone#10558 applies to the native route's Stop (`RcJobWidget::cancel`, `src/rc_job_widget.cpp:925`, which calls `stopJob` at :955), and the rc card has no Resync action (Resync exists on `JobWidget`, `src/job_widget.cpp:415-418`). Needs live validation.
- **Privacy.** Job history keeps up to 200 runs with arguments and per-file detail (`JobHistoryStore::Append`, `maxEntries = 200`, `src/job_history.h`), and there's no way to clear it from the app. P3. Verified.

## Architecture Assessment

- **`core/command` is load-bearing for remote-daemon mode.** It carries remote runs that `sync/*` can't take (`RcloneRcEngine::startTransfer` → `startCommandRoute` → `startCommand`, `src/rclone_rc_engine.cpp:439-452`, :782), the remote dry-run `config dump` check (:725, `src/dry_run_check.cpp:50`) and the transfer dialog's remote previews (`src/transfer_dialog.cpp:850`, `:1237`). The local daemon never posts it, because local fallbacks run as the app's own process (:689), so local mode is unaffected by rclone 1.77's opt-in. Running remote previews as `sync/*` dry runs where the request is usable shrinks the dependency. What remains needs a message that names `--rc-enable-command`, because the app can't add the flag to a daemon the user started.
- **`_config` mapping.** `src/rc_sync_request.cpp` builds `_config` from `options/info` and refuses flags it can't map. In 1.77, options marked Global are refused in `_config`, so the mapper has to read that marking and route those flags elsewhere (the own-process route locally). 1.76.1 documented the missing `options/info` fields ("rc: Document the missing fields returned by config/providers and options/info"), which gives the mapper a spec to follow.
- **Two job-card models.** `JobWidget` (process) shows live output, and `RcJobWidget` (rc) shows stats only. #23 shows that users expect the same output pane on both. `core/transferred` keeps only the last 100 completed transfers (rclone rc docs), so the rc card has to poll it with each stats tick and dedupe.
- **Version gates are now four.** `src/rclone_security_floor.cpp`, `src/winfsp_floor.{h,cpp}`, `src/mount_backend.cpp` (macFUSE and macOS gates) and the new 1.77 gate. The floor units each have a review date that `scripts/release_check.py` enforces. That pattern worked: both floors are now visibly stale, and the release check will catch them.
- **Theme.** macOS always calls `ApplyApplicationStyle(false)` (`src/main_window.cpp:167-172`). The function skips Fusion on macOS but still sets the light tone's stylesheet (`src/interface_polish.cpp:1122-1135`), so macOS dark mode gets light-tone stylesheet colors. Likely visible. PR #24 addresses it.
- **Tests that assume Windows or one working directory.** `rc_auth_regression_test` looks for `src/` only relative to the current directory (`../src`, `./src`, `../../src`, `tests/rc_auth_regression_test.cpp:46-52`), and its `add_test` (`CMakeLists.txt:559`) sets no `WORKING_DIRECTORY`. `vss_snapshot_test` runs on every platform, but `VssSnapshot::PathInSnapshot` keeps backslashes off Windows (`src/vss_snapshot.cpp:31-41`). `rc_auth_regression_test` also scans for `--rc-user`/`--rc-pass` at rc start sites, so the credential item has to change it.
- **Categories with no new item.** Translation stays with the existing P2 `tr()` retrofit and the Weblate entry in Roadmap_Blocked.md. Plugins and a mobile app stay rejected. Multi-user setups come up only through the argv credential item. Offline and resilience work is in the bisync-stop item and existing items (keep awake, VFS cache, retries). Upgrade strategy is covered by the 1.77 item, Qt 6.12.2 (Open Questions) and the existing in-app update item. Migration from classic Rclone Browser is already met.

## Rejected Ideas

- **Name-conflict "ask first" prompt.** Source: Rclone Manager v0.3.7. It's a confirmation dialog, which project policy rules out. rclone's own `--backup-dir`/`--suffix` handle conflicts without one.
- **A raw rclone.conf editor.** Source: Rclone Manager v0.3.9. It puts OAuth tokens in an editable text box, and rclone 1.77 refuses Exec options over `config/create`/`config/update` anyway. The existing remote-creation P2 item is the typed path.
- **Settings search.** Source: Rclone Manager v0.3.9, RcloneExplorer v5.6.0. Preferences has five tabs and 35 input widgets (`src/preferences_dialog.ui`), which doesn't need search.
- **Warning at Windows shutdown or app exit about queued uploads.** Source: RaiDrive 2026.10.49. It would be a confirmation prompt. Quitting with jobs or mounts running already stops at `MainWindow::canClose` (`src/main_window.cpp:3537`), and unmounting checks `vfs/queue` first. Showing the queue live is the existing VFS cache item.
- **Embedding rclone.** Source: rclone-ui v4.0.0 and #265. It would end remote-daemon mode, which is exactly what v4 lost.
- **Organization features (SSO, secret vaults, central logging).** Source: Rclone Cloud (forum 54568). That's a different product for a different buyer.
- **Acting on CVE-2026-124650.** Source: Qt announce 2026-12-14. The app loads no font files, so there's nothing to reach.
- **A Drive daily-upload-limit switch.** Source: RcloneView v1.7. rclone's `--drive-stop-on-upload-limit` already works through the default or per-task options, and nothing app-specific is needed.
- **Carried from the 2026-11-15 pass, still rejected:** an RC console, a visual workflow canvas, Windows Cloud Files placeholders, a mobile app, paid tiers, Telegram-specific notifications, directory listing pages, embedding librclone, a rewrite in Tauri, Electron or Rust, a web UI, stats for terminal-started syncs, and keyboard shortcuts and confirmation dialogs (project policy).

## Sources

### Repository and tracker
- https://github.com/SysAdminDoc/RcloneBrowserNG/issues/23
- https://github.com/SysAdminDoc/RcloneBrowserNG/pull/24
- https://github.com/SysAdminDoc/RcloneBrowserNG/issues?q=is%3Aissue+is%3Aclosed
- https://github.com/SysAdminDoc/RcloneBrowserNG/releases
- https://github.com/SysAdminDoc/RcloneBrowserNG/actions/workflows/macos-build.yml
- https://github.com/SysAdminDoc/RcloneBrowserNG/forks
- https://github.com/ovlerfork/RcloneBrowserNG/tree/patchset/patches

### rclone releases, docs and commits
- https://github.com/rclone/rclone/releases/tag/v1.76.1
- https://raw.githubusercontent.com/rclone/rclone/master/docs/content/changelog.md
- https://raw.githubusercontent.com/rclone/rclone/v1.76.1/docs/content/rc.md
- https://raw.githubusercontent.com/rclone/rclone/v1.76.1/docs/content/drive.md
- https://raw.githubusercontent.com/rclone/rclone/master/docs/content/drive.md
- https://github.com/rclone/rclone/milestones
- https://github.com/rclone/rclone/commit/7ae2c7d462
- https://github.com/rclone/rclone/commit/1170dcf969
- https://github.com/rclone/rclone/commit/e9dc845aca
- https://github.com/rclone/rclone/commit/4e5d04b05d
- https://github.com/rclone/rclone/commit/f3f90a2794
- https://github.com/rclone/rclone/commit/5417c54210
- https://github.com/rclone/rclone/commit/64c536e441

### rclone issues
- https://github.com/rclone/rclone/issues/10558
- https://github.com/rclone/rclone/issues/10564
- https://github.com/rclone/rclone/issues/10651
- https://github.com/rclone/rclone/issues/10519
- https://github.com/rclone/rclone/issues/10445

### Security advisories
- https://github.com/rclone/rclone/security/advisories/GHSA-m37p-m8f8-xmgf
- https://github.com/rclone/rclone/security/advisories/GHSA-4676-56q3-3xcf
- https://github.com/rclone/rclone/security/advisories/GHSA-78p8-rcgv-5g28
- https://github.com/rclone/rclone/security/advisories/GHSA-5wv3-crj9-jw4r
- https://github.com/rclone/rclone/security/advisories/GHSA-hr55-97hj-34hr
- https://github.com/rclone/rclone/security/advisories/GHSA-3q5q-6wjr-539h
- https://github.com/rclone/rclone/security/advisories/GHSA-5f2f-778v-7g74
- https://github.com/rclone/rclone/security/advisories/GHSA-vmj2-h639-gg4g
- https://github.com/rclone/rclone/security/advisories/GHSA-5vmm-fpmj-hqm4
- https://github.com/rclone/rclone/security/advisories/GHSA-v5v6-qgjq-r9hx
- https://github.com/rclone/rclone/security/advisories/GHSA-gfgg-6j9x-grfq
- https://github.com/rclone/rclone/security/advisories/GHSA-g3mf-7mc3-g25h
- https://github.com/rclone/rclone/security/advisories/GHSA-2cg3-8p9w-22jx
- https://github.com/Zarestia-Dev/rclone-manager/security/advisories/GHSA-5q5w-3j5f-v425
- https://github.com/Zarestia-Dev/rclone-manager/issues/359

### Qt
- https://lists.qt-project.org/pipermail/announce/2026-December/000714.html
- https://download.qt.io/official_releases/qt/6.12/
- https://download.qt.io/official_releases/qt/6.12/CVE-2026-134946-qtbase-6.12-0001.diff
- https://download.qt.io/official_releases/qt/6.12/CVE-2026-134946-qtbase-6.12-0002.diff
- https://cveawg.mitre.org/api/cve/CVE-2026-134946
- https://wiki.qt.io/Qt_6.12_Release
- https://wiki.qt.io/List_of_known_vulnerabilities_in_Qt_products

### Mount backends
- https://github.com/winfsp/winfsp/releases/tag/v2.2
- https://github.com/winfsp/winfsp/releases/tag/v2.2B5
- https://github.com/macfuse/macfuse/releases
- https://github.com/macos-fuse-t/fuse-t/releases

### OSS competitors
- https://github.com/Zarestia-Dev/rclone-manager/releases/tag/v0.3.7
- https://github.com/Zarestia-Dev/rclone-manager/releases/tag/v0.3.8
- https://github.com/Zarestia-Dev/rclone-manager/releases/tag/v0.3.9
- https://github.com/rclone/rclone-ui/releases/tag/v4.0.0
- https://github.com/rclone/rclone-ui/issues/265
- https://github.com/Jackpison/RcloneExplorer/releases
- https://github.com/GigaionLLC/Airclone/releases/tag/v1.1.0
- https://github.com/Joey-Magnus/rclone-desk
- https://github.com/kapitainsky/RcloneBrowser/issues/254

### Commercial
- https://www.raidrive.com/update/
- https://rcloneview.com/support/release-notes/v1.7

### Awesome lists and discovery
- https://raw.githubusercontent.com/awesome-rclone/awesome-rclone/main/README.md
- https://forum.rclone.org/search.json?q=RcloneBrowserNG
- https://forum.rclone.org/search.json?q=gui%20after%3A2026-11-20%20order%3Alatest

### Community
- https://forum.rclone.org/t/54607
- https://forum.rclone.org/t/54651
- https://forum.rclone.org/t/54568
- https://forum.rclone.org/t/54415
- https://forum.rclone.org/t/54504
- https://forum.rclone.org/t/54621

### Platform and compiler docs
- https://clang.llvm.org/docs/DiagnosticsReference.html

## Open Questions

1. **Qt 6.12.2.** It's planned for 2027-01-14 (Qt wiki) and should carry the CVE-2026-124650 and CVE-2026-134946 fixes. Moving release builds to it waits on Qt's release. Roadmap_Blocked.md is where this repo keeps waits on someone else's release, and this pass didn't write that file. The P2 item covers the interim.
2. **rclone 1.77 behaviour.** Does `core/command` without `--rc-enable-command` return a distinct, parseable error? Which `options/info` entries come back marked Global? Both need a v1.77.0 beta, and the P1 item measures them first.
3. **A log stream for native runs.** rclone#10564 (`core/log`) would give the rc card real log lines, not just finished-file entries. It's unmerged as of 2026-12-24.
4. **fuse-t FSKit, carried from 2026-11-15.** With fuse-t 1.2.9 on macOS 26, does `-o backend=fskit` fail or fall back when the FSKit extension hasn't been enabled? This needs a Mac. fuse-t has published nothing after 1.2.9, and macFUSE nothing after 5.5.0.
5. **Listing NG on awesome-rclone.** It isn't listed, and web search doesn't find NG by name. Opening that pull request is the maintainer's call, made from their own account.
6. **Answered.** The deletion-cap default from the last pass shipped: new syncs start with `--max-delete 100` (CHANGELOG).
