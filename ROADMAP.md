# ROADMAP — RcloneBrowserNG

Actionable work only. Historical and completed roadmap material is archived in CHANGELOG.md; blocked work is kept in Roadmap_Blocked.md.

## Research-Driven Additions

Added 2026-09-04 and 2026-11-15 from the research passes. RESEARCH.md holds the 2026-11-15 pass.

### P1

- [ ] P1 Sign Windows releases through SignPath Foundation
  Why: SmartScreen warns on every unsigned download. SignPath Foundation signs open source projects for free and was picked on 2026-12-03 as the signing route for Windows, so this half of the old blocked entry can move. The other routes cost money (Azure Artifact Signing, a Certum certificate) and put a personal name on the certificate.
  Steps: add a "Code signing policy" section to the README with SignPath's credit line, who commits and who approves, and a privacy statement that names every network call the app makes. Then the application at signpath.org/apply, which the maintainer submits himself. After approval, one hand-started release workflow on a GitHub-hosted runner builds the Windows artifacts and hands them to SignPath, which only signs builds whose origin it can check. Each signing request waits for his approval.
  Evidence: signpath.org/terms.html; no code-signing certificate in `Cert:\CurrentUser\My` or `Cert:\LocalMachine\My` on 2026-12-07.
  Touches: `README.md`, a new hand-started workflow under `.github/workflows/`, `scripts/release_windows.cmd`, `scripts/release_check.py`.
  Acceptance: `signtool verify /pa /v` passes on the setup.exe and on the `RcloneBrowser.exe` it installs, with SignPath Foundation as the publisher.
  Complexity: M

### P2

- [ ] P2 — Let a later try in the same stats group delete what the CLI's would
  Why: when a sync's tries share one stats group (a `--max-delete-size` run after a delete, or a daemon that never answered options/get), the group still says it errored from the earlier try. deleteFiles then refuses with "not deleting files as there were IO errors" (fs/sync/sync.go:600-613, v1.76.0) even on a try that had no errors of its own. The CLI calls ResetErrors before each retry (cmd/cmd.go:287-289), so its later try deletes.
  Evidence: `src/rc_job_result.cpp` PlanNextAttempt keeps the group in that case; rc has no call that clears a group's errors and keeps its deletesSize (core/stats-reset clears both). Found by reading the source, not measured.
  Touches: `src/rc_job_widget.cpp`, `src/rc_job_result.{h,cpp}`, `tests/rc_job_widget_test.cpp`
  Acceptance: measured first on the CLI and the daemon with `sync --max-delete-size 1G` and a file locked on try 1 only; if the daemon's try 2 skips deletes the CLI makes, the card gets them made (a new group carrying the counted bytes in _config, say) and a real-rclone row in rc_job_widget_test shows the same files left as the CLI; if it doesn't, the entry is deleted with what was measured.
  Complexity: M

- [ ] P2 — Preview a Copy or Move that carries a delete cap
  Why: the deletion preview runs only for Sync or `--delete-excluded`, yet rclone v1.76.0 counts a Move's moved files against `--max-delete` when one replaces a destination file or crosses remotes, and a Copy with `--backup-dir` counts replaced files' backup moves. A Copy or Move whose extra options carry `--max-delete` can stop partway with no warning. So can a Copy or Move with `--backup-dir`, `--suffix` or `--fix-case` and a cap but `--delete-excluded` off, since nothing else starts the check (the verifier of c8f916a measured the Move case). The dialog's cap control is Sync-only and its tooltip says "Only Sync deletes at the destination", which reads as "Copy and Move can't hit a cap".
  Evidence: `src/transfer_dialog.cpp` acceptWithDeletionPreview gate; measured move_overwrite (local `rclone move` replacing dst/a.txt fails at `--max-delete 0`) and mem_move_excluded (local to memory, 2 files, fails at 0 and 1).
  Touches: `src/transfer_dialog.cpp`, `src/sync_preview.{h,cpp}`, `tests/accessibility_smoke_test.cpp`
  Acceptance: a Copy or Move whose options hold `--max-delete` or `--max-delete-size` gets the dry-run preview, and its summary opens at a cap the measured runs fail at; the tooltip no longer implies Copy and Move are never counted; a smoke test drives a Move over an existing file at cap 0.
  Complexity: M

- [ ] P2 — Read `global.` options from a remote's config section
  Why: rclone v1.76.0 applies a `global.<option>` from a remote's section in rclone.conf when it opens that remote, the same as one in a connection string (fs/newfs.go:98-145). EffectiveArguments reads the connection string's only, so a section carrying `global.fix_case` or `global.backup_dir` reaches the run without the summary knowing. A section's `global.max_delete` also stops the deletion check's own dry run partway, since the dry run renames that option only where a path spells it out. The summary then quotes rclone's error instead of listing every file. The review of c305041 measured that with the cap inside an alias's value (`remote = :local,global.max_delete=1:D`): the dry run exits 7 after listing 1 of 5 deletes. A path held in an `RCLONE_` variable does the same to the dry run, though the summary now reads its cap. `RCLONE_COMPARE_DEST` set to `":local,global.max_delete=1:C"` stopped a `--dry-run` sync after 1 of 5 deletes (v1.76.0, 2026-11-16), and DryRunEnvironment only drops `RCLONE_MAX_DELETE` and `RCLONE_MAX_DELETE_SIZE`.
  Evidence: `src/sync_preview.cpp` EffectiveArguments and ConnectionOptions; `src/job_options.cpp` DryRunArguments; read in fs/newfs.go, not measured for the config section.
  Touches: `src/sync_preview.{h,cpp}`, `src/transfer_dialog.cpp`, `tests/sync_preview_test.cpp`
  Acceptance: measured first with a section holding `global.fix_case = true` on v1.76.0; the summary reads the section's `global.` options (through `config/get` or `rclone config dump` on the run's own config, password included), and a section's `global.max_delete` or `global.max_delete_size` doesn't stop the check's dry run, nor does one in a path an `RCLONE_` variable holds, with real-rclone rows in sync_preview_test for both.
  Complexity: M

- [ ] P2 — Keep a dry run dry when rclone.conf or the environment sets `global.dry_run`
  Why: a dry run renames `global.dry_run` in its arguments (JobOptions::KeepDryRunOn), but rclone also reads it from the opened remote's config section and from `RCLONE_CONFIG_<REMOTE>_GLOBAL.DRY_RUN`. Measured on v1.76.0 (2026-11-16): `sync --dry-run src dd:` deleted for real with `global.dry_run = false` in `[dd]`, through an alias pointing at that section too, and with `RCLONE_CONFIG_DD_GLOBAL.DRY_RUN=false` set. A CLI preview, the task list's and history's Dry Run and the dialog's Dry Run button all go through rclone's own config. rc jobs (sync/*) skip `global.` options (IsRCRequest), core/command children don't. Three more forms went real in the same measurements. A plain local path reads a `[local]` section (no `type` needed) and `RCLONE_CONFIG_LOCAL_GLOBAL.DRY_RUN`. A `--config` in a task's extra options or the default options replaces the app's own, since the last one wins. An environment variable that holds a path, like `RCLONE_BACKUP_DIR` or `RCLONE_ALIAS_REMOTE` set to `:local,global.dry_run=false:D`, carries the option past the rename, which only reads arguments.
  Evidence: `src/job_options.cpp` KeepDryRunOn; each case reproduced with a throwaway rclone.conf and a local destination of three files; addConfigToContext in fs/newfs.go reads config.Get, which takes the section and env.
  Touches: `src/job_options.{h,cpp}`, `src/sync_preview.{h,cpp}`, `src/main_window.cpp`, `tests/dryrun_contract_test.cpp`
  Acceptance: before any dry run, the app reads the sections of every remote its paths name (nested ones too, and `local` for a plain path, through `config dump` on the run's own config, which is the last `--config` in its arguments) and its environment, path-valued `RCLONE_` variables included, and refuses the dry run with a message naming the remote when one turns `global.dry_run` off (or passes `--config` with the section's key renamed, if that's measured to work); real-rclone rows cover the section, the alias, `[local]`, an extra-options `--config` and the env forms.
  Complexity: M

- [ ] P2 — Word a Dropbox or Koofr `--suffix` replace as a delete
  Why: on a remote that can't set a file's time without deleting it (backend/dropbox and backend/koofr return ErrorCantSetModTimeWithoutDelete), equal() removes the old file when `--backup-dir` is empty (fs/operations/operations.go:338-348, v1.76.0) instead of renaming it to the `--suffix` name, and that remove isn't counted against the caps. The summary says the old copy moves into the backup and warns about a cap it can't reach.
  Evidence: `src/sync_preview.cpp` NoDeleteDetail and CapWarnings treat every re-upload under a backup the same way; read in the source, not measured (no Dropbox or Koofr account).
  Touches: `src/sync_preview.{h,cpp}`, `tests/sync_preview_test.cpp`
  Acceptance: measured first on a Dropbox or Koofr remote with `--suffix .old` and a file whose time differs; the summary says the old copy is removed, not backed up, and gives no cap warning for it, as a fixture row.
  Complexity: S

- [ ] P2 — Word `rclone move`'s source deletes as source deletes in the preview
  Why: under `rclone move`, a source file that already matches the destination is deleted from the source, and the dry run logs that as "delete". The summary words every "delete" as a destination delete ("Move will delete N files"), which is wrong about where the files go missing.
  Evidence: `src/sync_preview.cpp` Parse counts every "delete" into toDelete and DeletionTitle says "will delete"; rclone `fs/sync` move path deletes matched source objects.
  Touches: `src/sync_preview.{h,cpp}`, `src/transfer_dialog.cpp`, `tests/sync_preview_test.cpp`
  Acceptance: a measured `rclone move --dry-run` log with a matching source file yields a summary that says the file leaves the source, not the destination; the count still feeds the cap warning; a fixture test covers it.
  Complexity: S

- [ ] P2 — Skip the deletion preview for `--delete-excluded` under Copy and Move
  Why: rclone v1.76.0 deletes nothing at the destination for `--delete-excluded` under `copy` or `move` (measured: no delete lines in the dry run), yet the option alone makes the dialog run a dry-run preview first, which costs a full listing for nothing.
  Evidence: `src/transfer_dialog.cpp` acceptWithDeletionPreview treats `--delete-excluded` as a delete trigger for every mode; measured move_overwrite dry run with `--exclude *.log --delete-excluded` logs only the move.
  Touches: `src/transfer_dialog.cpp`, `tests/accessibility_smoke_test.cpp`
  Acceptance: Copy or Move with only `--delete-excluded` runs without a preview (unless the cap item above applies); Sync keeps it; a smoke test checks both.
  Complexity: S

- [ ] P2 — Keep live progress for a job with its own speed limit
  Why: the daemon has one bandwidth and TPS limit for every job and drops a job's own, so a task with `--bwlimit`, `--tpslimit` or `--tpslimit-burst` (and every transfer while the status bar Limit is set) now runs on core/command, where its stats never reach the card until it ends.
  Evidence: `src/rc_sync_request.cpp` `sharedLimitReason`; `src/rclone_rc_engine.cpp` startTransfer routes those to startCommand with a route note; `src/rc_job_widget.cpp` setStartedJob prints "Live progress isn't shown for this run".
  Touches: `src/main_window.cpp` route choice, `src/rclone_rc_engine.{h,cpp}`, `src/job_widget.cpp`
  Acceptance: a local Copy with `--bwlimit 1M` shows live bytes, speed and ETA on its card while it runs and still honors the limit; a remote-daemon job keeps core/command with the route note; a test drives the limited job and sees at least one progress update before the end.
  Complexity: M

- [ ] P2 — Offer "finish current files, then stop" alongside kill
  Why: the only stop today terminates the process mid-file, wasting partial transfers. Moved from Roadmap_Blocked.md for the same reason as the item above.
  Evidence: `src/job_widget.cpp` stop path terminates the process; rclone.org/rc `job/stop` and `job/stopgroup` stop scheduling new work rather than killing in-flight transfers; rclone#966.
  Touches: `src/job_widget.cpp`, `src/rc_job_widget.cpp`, `src/rclone_rc_engine.{h,cpp}`
  Acceptance: RC-backed jobs show both Stop and Finish current files; the latter posts `job/stopgroup` and the panel reports "finishing" until the in-flight transfers complete; process-backed jobs continue to show Stop only.
  Complexity: M

- [ ] P2 — Retrofit `tr()` across the UI and generate an English translation template
  Why: `QTranslator` is loaded and `LinguistTools` is found, but there are two `tr()` calls in hand-written code, so the i18n scaffolding has nothing to translate; both live competitors ship eight and thirty languages. The Weblate enrolment recorded in Roadmap_Blocked.md blocks translator onboarding, not the retrofit itself.
  Evidence: `src/main_window.cpp:2709-2710` are the only `tr()` calls in `src/`; `src/main.cpp:43-54` loads translations from a `translations/` directory that does not exist; `src/CMakeLists.txt:31` finds `LinguistTools` as an optional component with no `lupdate`/`lrelease` target.
  Touches: every `src/*.cpp` with user-visible strings, `src/CMakeLists.txt`, new `translations/rclonebrowser_en.ts`, `src/resources.qrc`
  Acceptance: all `QMessageBox` text, `setText`/`setToolTip`/`setAccessibleName` literals and status strings are wrapped in `tr()`; `qt_add_translations` (or `lupdate`/`lrelease` targets) regenerates `translations/rclonebrowser_en.ts`; the generated `.qm` is embedded via `resources.qrc` and loads at startup; a test asserts the `.ts` contains more than 400 source strings.
  Complexity: L

- [ ] P2 — Expose the transfer-efficiency flags the dialog is missing
  Why: the transfer dialog covers filtering and retries but omits the flags that decide how long a large sync takes and whether it is safe to interrupt.
  Evidence: `src/job_options.cpp` builds arguments from a fixed set that contains no `--track-renames`, `--check-first`, `--order-by`, `--max-duration`, `--cutoff-mode`, `--max-transfer`, `--partial-suffix` or `--inplace`; all are documented global flags in rclone v1.75.
  Touches: `src/transfer_dialog.{ui,cpp}`, `src/job_options.{h,cpp}`, `src/job_options_store.cpp`, `tests/job_options_store_test.cpp`, `tests/dryrun_contract_test.cpp`
  Acceptance: each flag has a control on the transfer dialog's performance tab, round-trips through the saved-task store with a schema bump and migration, and appears in the copy-command-to-clipboard output; the dry-run contract test covers the new flags.
  Complexity: M

- [ ] P2 — Preserve metadata on transfers
  Why: without `--metadata`, permissions, ownership and extended timestamps are dropped on backends that support them, which quietly breaks backup-and-restore use.
  Evidence: no `--metadata` or `--metadata-set` in `src/job_options.cpp`; `rclone lsjson --metadata` and the `--metadata` transfer flag are supported by the backends this app already lists; `operations/fsinfo` reports per-backend metadata capability.
  Touches: `src/transfer_dialog.{ui,cpp}`, `src/job_options.{h,cpp}`, `src/rclone_capabilities.{h,cpp}`
  Acceptance: a "Preserve metadata" checkbox adds `--metadata` and is enabled only when both ends report metadata support; the File Properties dialog shows metadata read via `lsjson --metadata`.
  Complexity: M

- [ ] P2 — Add Windows network-drive mount controls
  Why: mounting to a drive letter without `--network-mode` presents a local disk that several Windows applications refuse to treat as a share, and there is no way to set the volume label; the flag exists only as placeholder text.
  Evidence: `src/preferences_dialog.cpp:65` and `src/remote_widget.cpp:1243` mention `--network-mode` only in a placeholder string; `--volname` appears nowhere; `kapitainsky#210`.
  Touches: `src/mount_options.{h,cpp}`, `src/mount_widget.{ui,cpp}`, `src/preferences_dialog.{ui,cpp}`, `tests/mount_backend_test.cpp`
  Acceptance: on Windows the mount dialog offers a network-drive toggle, a drive-letter picker restricted to free letters, and a volume label field, producing `--network-mode` and `--volname`; the controls are absent on other platforms; the preset validator rejects a network-mode mount to a directory path.
  Complexity: M

- [ ] P2 — Warm and inspect the VFS cache on active mounts
  Why: first access to a large mounted directory is slow because the listing is cold, and pending uploads are invisible until unmount warns about them; both are already solved by rc endpoints the app does not call.
  Evidence: `src/mount_widget.cpp` and `src/vfs_upload_state.cpp` use no rc endpoints; rclone.org/rc documents `vfs/refresh`, `vfs/queue`, `vfs/stats` and `mount/listmounts`; `mmozeiko#132`.
  Touches: `src/mount_widget.{ui,cpp}`, `src/rclone_rc_engine.{h,cpp}`, `src/vfs_upload_state.{h,cpp}`
  Acceptance: a mounted remote's panel offers "Refresh listing" (posting `vfs/refresh` with `recursive`) and shows the pending-upload count and cache size from `vfs/queue` and `vfs/stats`, refreshed on a timer; the existing dirty-cache unmount warning quotes the same numbers.
  Complexity: M
  Note (2026-11-15): the author of Monti, another rclone GUI, wrote it after a "VFS cache that had grown to 40 GB" went unnoticed (forum.rclone.org topic 54504).

- [ ] P2 — Fan a saved task out to several destinations
  Why: one source to many destinations is a paid feature in the closest direct competitor and maps cleanly onto the existing saved-task and staged-queue model.
  Evidence: rcloneview.com lists "1:N cloud synchronization" in its paid tier; `src/job_options.h` carries a single `dest`; `src/staged_transfer.cpp` already sequences multiple queued transfers.
  Touches: `src/job_options.{h,cpp}`, `src/job_options_store.cpp`, `src/transfer_dialog.{ui,cpp}`, `src/main_window.cpp`, `tests/job_options_store_test.cpp`
  Acceptance: a saved task accepts an ordered destination list; running it enqueues one job per destination sharing the source and flags; the store bumps its schema with migration from the single-destination form; job history records each destination separately.
  Complexity: M

- [ ] P2 — Build the remote-creation form from `config/providers` instead of handing off to a terminal
  Why: the dialog already fetches the full provider schema and then throws it away, telling the user it will open rclone's interactive setup in a terminal — which is the single largest source of friction for anyone who came to a GUI to avoid the CLI, and it is the reason `rclone config` needs a working terminal emulator at all.
  Evidence: `src/main_window.cpp:2330-2334` runs `rclone rc --loopback config/providers`; `showCreateRemoteDialog` (from `src/main_window.cpp:2339`) uses it only for the provider list and description. `fs/registry.go` in the rclone tree shows `fs.Option` marshalling `Type`, `DefaultStr`, `ValueStr` next to `Required`, `Advanced`, `Exclusive`, `Sensitive`, `IsPassword` and `Examples`; `fs/backend_config.go` documents `MatchProvider` (comma-separated list, leading `!` negates, blank matches all). Multi-step and OAuth backends are drivable through `rclone config create --non-interactive` then `rclone config update --continue --state <s> --result <r>`, with a reference loop in rclone's `bin/config.py`.
  Touches: `src/remote_provider.{h,cpp}`, `src/main_window.cpp`, new `src/provider_form.{h,cpp}`, `CMakeLists.txt`, new `tests/provider_form_test.cpp`
  Acceptance: choosing a provider renders a form generated from its options, with the widget picked by `Type`, advanced options on a second tab, `Exclusive` options as a closed combo of `Examples`, `Sensitive` and `IsPassword` fields masked and excluded from the copy-command output, and options filtered by `MatchProvider` against the selected provider variant; simple backends (local, alias, crypt, S3, SFTP, WebDAV) are created entirely in-app; backends that need OAuth or extra steps fall into the `--continue` state loop and surface each question in the same form, still opening a browser for OAuth; the terminal handoff remains as the explicit fallback; a test drives the form against a recorded `config/providers` payload and asserts widget type, visibility and masking per option.
  Complexity: L

- [ ] P2 — Use fuse-t's FSKit backend only when its extension is enabled
  Why: on macOS 26 the app adds `-o backend=fskit` to every fuse-t mount where the user hasn't picked a backend, but fuse-t calls FSKit experimental and has the user enable the extension by hand.
  Evidence: `src/mount_backend.cpp:160-167` (Verified); fuse-t 1.1.0 release notes: "Run fuse-t.app from /Applications and follow instructions to manually enable the FSKit extension" (Verified); what a mount does with the extension off (Needs live validation, Open Question 4 in RESEARCH.md); detecting the extension through `pluginkit` (Assumption).
  Touches: `src/mount_backend.{h,cpp}`, `tests/mount_backend_test.cpp`
  Acceptance: with the extension enabled the mount uses `backend=fskit`; with it off the app uses fuse-t's default backend and the mount card shows one line on enabling FSKit; checked on a macOS 26 Mac with fuse-t 1.2.9.
  Complexity: S

- [ ] P2 — Keep the computer awake while jobs run
  Why: a laptop that sleeps mid-sync stops the job, and both a native rclone GUI and a mature backup GUI now block sleep while they work.
  Evidence: no `SetThreadExecutionState`, IOKit power assertion or inhibit call in `src/` (Verified); Vorta v0.12.0 "Block system sleep while a backup is running (#2410)" (Verified); RcloneExplorer 5.4.3 "the computer stays awake during transfers through the desktop portal" (Verified); Rclone Manager v0.3.3 power management (Verified).
  Touches: new `src/sleep_inhibitor.{h,cpp}`, `src/main_window.cpp` (job start and finish), `src/preferences_dialog.{ui,cpp}`, `src/CMakeLists.txt` (IOKit on macOS, QtDBus on Linux)
  Acceptance: a "Keep the computer awake while transfers run" preference, on by default, holds one inhibitor from the first job start to the last job end, and mounts alone don't hold it; Windows uses `SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED)`, macOS an `IOPMAssertionCreateWithName` assertion of type `PreventUserIdleSystemSleep`, Linux the `org.freedesktop.portal.Inhibit` portal; `powercfg /requests`, `pmset -g assertions` and `systemd-inhibit --list` show it during a job and not after.
  Complexity: M

- [ ] P2 — Start RcloneBrowserNG at login
  Why: auto-mount on launch only survives a reboot if the app starts by itself, and users of four other projects ask for exactly that.
  Evidence (Verified): auto-mount at `src/main_window.cpp:350-363` and `--minimized` at `src/main.cpp:449-453`, but no login entry anywhere (LaunchAgents are written only for schedules, `src/schedule_manager.cpp:459`); kapitainsky/RcloneBrowser #250; Reddit r/rclone 1wayift; rclone #9245; Zarestia-Dev/rclone-manager #91; HN 46075442 on paying for "auto-remount on login". PR #14 made start-minimized depend on always-show-in-tray.
  Touches: new `src/login_item.{h,cpp}`, `src/preferences_dialog.{ui,cpp}`, `src/main_window.cpp`, new `tests/login_item_test.cpp`, `CMakeLists.txt`
  Acceptance: a "Start at login" preference writes `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` on Windows, a LaunchAgent plist on macOS and `~/.config/autostart/rclone-browser-ng.desktop` on Linux, each launching this binary with `--minimized`, and turns on always-show-in-tray with it; the checkbox reads its state from the entry and repairs one that points at a moved binary; a portable copy registers its own path; an auto-mount that fails at login shows a tray message naming the remote and rclone's error (rclone #9899); tests cover entry generation per platform.
  Complexity: M

- [ ] P2 — Announce job start, progress and finish to screen readers
  Why: a blind user asked for a screen-reader-accessible rclone app with "accurate progress info", and NG's job cards change without telling assistive technology.
  Evidence: Reddit r/rclone 1v14e3v (Verified); `QAccessibleAnnouncementEvent` is "Since: Qt 6.8", while source builds floor at Qt 6.4 (`CMakeLists.txt:17`) (Verified); `src/` sets accessible names but posts no announcements (Verified).
  Touches: `src/job_widget.cpp`, `src/rc_job_widget.cpp`, `src/main_window.cpp`, `tests/accessibility_smoke_test.cpp`
  Acceptance: on Qt 6.8 and newer, starting, finishing and failing a job each post a polite `QAccessibleAnnouncementEvent` naming the job and result, and progress is announced at most every 25%; on older Qt a status label's accessible-name change carries the same text; an NVDA and Narrator pass on Windows 11 (add remote, browse, upload, job finish) hears each one, with findings recorded in CHANGELOG or as ROADMAP items; the smoke test asserts the events fire.
  Complexity: M

- [ ] P2 — Show what a finished sync, copy or move changed
  Why: after a run the job card gives counts but not which files were added, replaced or deleted, which a per-run report in Rclone Manager v0.3.6 and a forum request both cover.
  Evidence (Verified): `rclone sync --combined FILE` writes one line per file marked `=`, `-`, `+`, `*` or `!` (rclone_sync.md at v1.76.0); rclone 1.76.0 added report parameters (`combined`, `missingOnSrc`, `missingOnDst`, `match`, `differ`, `error`, `destAfter`) to `sync/sync`, `sync/copy` and `sync/move`; `src/folder_compare.cpp:315` already reads `check --combined -` output; Rclone Manager v0.3.6 File Report; forum.rclone.org topic 53728.
  Touches: `src/job_options.cpp`, `src/rc_sync_request.cpp`, `src/job_widget.cpp`, `src/rc_job_widget.cpp`, `src/job_history.cpp`, `src/folder_compare.cpp` (share the parser), new `tests/run_report_test.cpp`
  Acceptance: each sync, copy or move keeps a report in the app data folder (CLI `--combined`, rc `combined` on rclone 1.76.0 and later); the job card's "Changes" view lists added, replaced, deleted and failed files with a filter; reports are pruned with job history; with an older rc daemon the view says the report needs rclone 1.76.0.
  Complexity: M

- [ ] P2 — Add "Download rclone" to Preferences
  Why: after "Not now" the only way back to the download is restarting the app, and a deleted or broken rclone can't be replaced without finding a binary by hand.
  Evidence (Verified): the "Not now" status in `src/main_window.cpp` (`offerRcloneDownload`) says "restart the app to download it"; `src/preferences_dialog.cpp` has no download entry; `RcloneInstaller::RunDownload` already takes any parent and folder.
  Touches: `src/preferences_dialog.{ui,cpp}`, `src/main_window.cpp`, `tests/accessibility_smoke_test.cpp`
  Acceptance: Preferences shows "Download rclone" beside the rclone path; it runs the same download into the app folder (or the per-user folder), fills the path field, and the remotes load after OK; the "Not now" status points to Preferences instead of a restart.
  Complexity: S

- [ ] P2 — Send the rclone download through the proxy, with GitHub as a second source
  Why: on a network that needs a proxy, or one that blocks downloads.rclone.org, the download fails even when a proxy is saved in Preferences.
  Evidence (Verified): `src/rclone_installer.cpp` has no proxy handling, while `src/main_window.cpp:673-680` saves `useProxy`, `http_proxy`, `https_proxy`, `no_proxy` and `socksProxy`; `Download::Source` holds one base URL; `github.com/rclone/rclone/releases/download/v1.76.0/SHA256SUMS` serves the same signed list.
  Touches: `src/rclone_installer.{h,cpp}`, `tests/rclone_installer_test.cpp`
  Acceptance: with a proxy saved, every download request goes through it (a local proxy stub in the test sees them), and the system proxy is used otherwise; when rclone.org can't be reached or answers 404, the download tries the GitHub release once with the same checks, the signature check from the P1 item included.
  Complexity: S

- [ ] P2 — Offer to install WinFsp when a mount needs it
  Why: mounting on Windows without WinFsp opens the WinFsp download page in a browser and stops, so a new user still has to find, download and run an installer by hand before the mount works.
  Evidence (Verified): `src/main_window.cpp:5244-5254` shows "WinFsp required" and calls `QDesktopServices::openUrl(WinFspFloor::kDownloadUrl)`; `src/winfsp_floor.cpp` already knows the minimum safe WinFsp version.
  Touches: `src/main_window.cpp`, `src/winfsp_floor.{h,cpp}`, `src/rclone_installer.{h,cpp}` (shared download and progress code), `tests/winfsp_floor_test.cpp`
  Acceptance: the dialog offers "Install WinFsp", downloads the current stable MSI from WinFsp's GitHub release, checks its Authenticode signature and publisher, runs it elevated with basic UI and carries on with the mount when it finishes; Cancel keeps today's behavior.
  Complexity: M

### P3

- [ ] P3 Give `rclone rcd` longer than 5 seconds to start on a busy PC
  Why: `RcloneRcEngine` gives a fresh daemon 5 seconds (`kRcStartTimeoutMs`) to answer `rc/noopauth`, then reports "rclone rcd did not become ready" and the transfer never starts. On 2026-12-07, with under 2 GB of RAM free, three test rows hit it (`aDryRunStaysOnTheDaemonWhenTheConfigTurnsItOff`, `aTransferLimitStopReadsAsFinishedOnEveryRoute`, `theExitCodeIsWhatTheErrorWas(sync, backup dir refused)`) and all three passed when rerun alone. A user on a slow or loaded machine would see the same refusal.
  Evidence: `src/rclone_rc_engine.cpp` line 7 and `pollUntilReady`.
  Touches: `src/rclone_rc_engine.cpp`, `tests/rc_route_test.cpp`
  Acceptance: a test that starts rcd behind a stub that answers after 8 seconds still starts its job, and a daemon that never answers still fails with rclone's own output, in a bounded time.
  Complexity: S

- [ ] P3 — Match the CLI on six retry-loop edge cases a review of f2446c8 measured
  Why: the review of f2446c8 (2026-11-16) found the card and cmd.Run part ways in six places, each measured on a fake daemon or real rclone. (1) A try whose live core/stats showed counted errors but whose final stats read fails records Completed with exit 0, where the CLI retries and exits 1 (countedError requires haveStats). (2) A bisync that returns success with only no-retry counted errors exits 1, where the CLI exits 6 (the bisync branch never passes the stats' no-retry state to ExitCodeForError). (3) The wait line's "left" text and the wait itself use millisecond precision, so the card prints "2.572s" where Go prints "2.5725768s" and skips waits under 1 ms; the readingARetryAfterWait rows pin the truncated text. (4) A retry-after error followed by a plain error in the same try starts the next try at once, about 40 s early in the measured Swift run, because core/stats only reports the latest error and never the hold-off time. (5) Cancel during the pause after a try that a transfer limit stopped records Cancelled with exit 1, where the same click during the final stats read records Transfer limit reached with exit 8. (6) A default sync whose deletes are skipped after an IO error names the chtimes error and 1 error in its attempt lines, where the CLI names "not deleting files as there were IO errors" and 2.
  Evidence: `src/rc_job_widget.cpp` countedError (~417), the bisync branch (~559), cancel()'s mRetryPending branch (~927), the failed-job count (~590); `src/rc_job_result.cpp` Rfc3339Ms, GoDurationText and RetryAfterWait; rclone v1.76.0 cmd/cmd.go:256-289 and fs/accounting/stats.go:775-797.
  Touches: `src/rc_job_widget.cpp`, `src/rc_job_result.{h,cpp}`, `tests/rc_job_widget_test.cpp`
  Acceptance: fake-daemon rows for (1), (2) and (5) give the CLI's exit codes and labels; (3) RetryAfterWait keeps the fraction to the nanosecond, prints Go's Duration.String text and the test rows expect "2.5725768s" and "1m30.6725768s"; (4) the card keeps the latest retry-after time it saw in any live stats read of the try and waits for it, with a fake-daemon row where a 500 follows the 429; (6) a failed sync whose job error is ErrorNotDeleting counts it and names it as cmd.Run does.
  Complexity: M

- [ ] P3 — Close the last gaps between the card's retry loop and the CLI's
  Why: a run that stays in one stats group (`--max-delete-size` after a delete, or a daemon that never answered options/get) keeps an earlier try's retry flag, since rc has no call that clears a group's errors and keeps its deletes. The card then judges the try by the error its job returned, and knows only rclone's own no-retry errors (`immutable file modified`, `context deadline exceeded`). A backend's own no-retry error in that mode gets one try more than the CLI gives it. Separately, a try that hits a soft `--max-transfer` stop along with a retryable error hasn't been measured against the CLI on the daemon route. And a run that stays in its group with no size left gets MaxDeleteSize "0b" in that group's _config (PlanNextAttempt), where deletesSize is already above 0, so Stats.DeleteFile refuses even a 0-byte delete (fs/accounting/stats.go:677-678). A new group starts at 0 and lets those through. No v1.76.0 input reaches the same-group case today, since options/get gives every cap or none. In that same-group mode a try that ends at a soft `--max-transfer` stop next to a retryable error also gets one try fewer than the CLI gives it. The carried flag makes the card judge the second try by the stop it returned, while cmd.Run's ResetErrors clears the flag and the next try raises it again (measured on a fake daemon only). On the last try the CLI logs "Received retry after error" and sleeps out a backend's hold-off before it exits, and the card does neither, which changes only the elapsed time and one log line. GoDurationMs also takes padded text and overflow values that Go's time.ParseDuration refuses, none of which rclone prints.
  Evidence: `src/rc_job_widget.cpp` retryAfterFailure (`mRetryFlagCarried`) and noteLimitStop; `src/rc_job_result.cpp` IsNoRetryError; rclone v1.76.0 `fs/accounting/stats.go` ResetErrors runs only from cmd.Run, and core/stats-reset also clears deletesSize.
  Touches: `src/rc_job_widget.cpp`, `src/rc_job_result.{h,cpp}`, `tests/rc_job_widget_test.cpp`
  Acceptance: the CLI and the card print the same attempt lines and exit code for (a) `sync --max-delete-size 1G` where try 2 hits only a backend no-retry error, and (b) `copy --max-transfer 1k --cutoff-mode soft` with a locked file in the same try; both are rows in rc_job_widget_test against real rclone or a fake daemon fed the measured stats. (c) A same-group run with no size left lets a 0-byte delete through, in a fake-daemon row that reaches PlanNextAttempt's same-group path. (d) The same-group soft stop with a retryable error on every try gets 3 tries on the card, as on the CLI, in a fake-daemon row. (e) A hold-off on the last try is logged and waited out as the CLI does, in a fake-daemon row. (f) GoDurationMs refuses what time.ParseDuration refuses, in readingARetryAfterWait rows.
  Complexity: M

- [ ] P3 — Read a core/command child's exit code when the task logs to its own file
  Why: a task whose extra options carry `--log-file` sends the child rclone's whole log to that file, so core/command hands back an empty result and the card falls back to exit 1. Measured on v1.76.0 (2026-11-16): `copy <missing> <dst> --retries 1 --use-json-log -v --log-file child.log` exits 3 on the command line, and core/command with the same arguments returned an empty result with its error flag set.
  Evidence: `src/rc_job_result.cpp` ExitCodeFromLog reads output.result only; `src/job_options.cpp` appends the extra options as typed, and nothing in `src/` strips `--log-file`.
  Touches: `src/rc_job_widget.cpp`, `src/rc_job_result.{h,cpp}`, `tests/rc_route_test.cpp`
  Acceptance: on a local daemon the card reads the task's log file from the size it had before the run and records 3 for that copy, in a real-rcd row. On a remote daemon, whose files can't be read, the card says the code came from a run with no log.
  Complexity: S

- [ ] P3 — Measure a bisync that returns success after counting errors
  Why: when a command returns nil after the stats counted an error, cmd.Run exits on the stats' last error (cmd/cmd.go:257 and 326 on v1.76.0). sync/bisync reports success in that case. The card now follows cmd.Run there and records a failure on the group's last error, as it does for a copy or sync, but no bisync input known today does it, so that path has no row and its exit code hasn't been compared with the command line's.
  Evidence: rclone v1.76.0 `cmd/cmd.go` Run; `src/rc_job_widget.cpp` the final stats read's `countedError`, which covers sync/bisync.
  Touches: `tests/rc_job_widget_test.cpp`, and `src/rc_job_widget.cpp` if the code differs
  Acceptance: a bisync input that counts an error and still returns nil is found and measured on v1.76.0, and the card records the command line's code for it, in a real-rclone row. If no such input turns up in cmd/bisync, this item goes.
  Complexity: S

- [ ] P3 — Tell a prefix `--name-transform` backup move from a rename
  Why: `sync --name-transform file,prefix=x_ --backup-dir bak --track-renames` with an older dst/x_a.txt logs "x_a.txt move to x_x_a.txt" beside "a.txt copy", and the real run puts x_x_a.txt into bak (measured on v1.76.0 by the verifier of c8f916a). The summary calls it a rename ("Sync will rename 1 file") and warns at caps 0 and 1, which the real local run never hits. It over-warns only.
  Evidence: `src/sync_preview.cpp` LooksLikeBackupName tries splits at dots only, so a prefix inserted before the name isn't recognized, and Parse's non-Move branch counts it as renamed.
  Touches: `src/sync_preview.{h,cpp}`, `tests/sync_preview_test.cpp`
  Acceptance: the measured log gives "move old copies of 1 file into the backup" under `--track-renames`, the same as without it, as a fixture row; a real `--track-renames` rename still reads as one.
  Complexity: S

- [ ] P3 — Read flag values in FlagsIn the way pflag does
  Why: FlagsIn skips the token after `--exclude`, `--include` or `--filter` even when that token is the value of an earlier string flag, and it doesn't skip the values of other string flags. With `--user-agent --exclude --fix-case`, rclone takes `--exclude` as the user agent and turns `--fix-case` on, while FlagsIn reads it off (measured on the CLI by the verifier of c8f916a). It needs a nonsense argument list, but it under-warns when it happens.
  Evidence: `src/sync_preview.cpp` FlagsIn kPatternFlags skip.
  Touches: `src/sync_preview.{h,cpp}`, `tests/sync_preview_test.cpp`
  Acceptance: FlagsIn knows which rclone flags take a value (from `rclone help flags` on v1.76.0, or a list checked against it) and skips exactly those values; the measured case reads `--fix-case` on, as a data row. EffectiveArguments makes the same guess about which tokens are paths and should use the same list.
  Complexity: S

- [ ] P3 — Keep the Move check's one-file-at-a-time rule when the user's filters hold `!`
  Why: DryRunExtras adds `--filter "- /.rclone-browser-ng-dry-run-matches-nothing"` so a Move's dry run lists each file instead of one server-side folder move. A `!` rule clears every rule before it (fs/filter/rules.go:296), and `--filter` rules come before `--filter-from` ones, so a `!` in the user's filter file drops the added rule. The check then shows a folder move where the real run, into an existing folder, moves file by file. A `--max-size` near 4 EiB keeps the filter active without a rule (MaxSize ≥ 0 makes InActive false, and a file of unknown size stays in), but a command-line `--max-size` overrides an `RCLONE_MAX_SIZE` variable, so the check would list files the real run leaves alone.
  Evidence: `src/sync_preview.cpp` DryRunExtras; read in fs/filter, not measured.
  Touches: `src/sync_preview.{h,cpp}`, `tests/dryrun_contract_test.cpp`
  Acceptance: measured first on v1.76.0 with a filter file holding `!` and a Move into a missing and an existing folder; the check lists each file in both, and a `--max-size` from the task, the environment or a path still applies to it, as real-rclone rows.
  Complexity: S

- [ ] P3 — Drop the cap warning for a Move rclone does as one folder move
  Why: a Move into a destination folder that doesn't exist yet, with no filters, is one server-side DirMove (fs/sync/sync.go:1282 when the filter is inactive), which counts no deletes. The check still lists it file by file and warns that a cap could stop the run.
  Evidence: `src/sync_preview.cpp` DryRunExtras and CapWarnings; read in fs/sync, not measured against a capped run.
  Touches: `src/sync_preview.{h,cpp}`, `src/transfer_dialog.cpp`, `tests/sync_preview_test.cpp`
  Acceptance: measured first with `move --max-delete 0` into a missing folder on a local and a memory remote; where the real run passes, the summary gives no cap warning, as a data row.
  Complexity: S

- [ ] P3 — Read a bisync's conflict renames in the check
  Why: bisync renames a conflict's two copies (to `..path1` and `..path2` unless `--conflict-suffix` says otherwise), and its dry run logs those as renames that Parse skips, so the summary doesn't mention them.
  Evidence: `src/sync_preview.cpp` Parse; not measured.
  Touches: `src/sync_preview.{h,cpp}`, `tests/sync_preview_test.cpp`
  Acceptance: measured first with a bisync dry run over a file changed on both sides; the summary says how many files it renames, from a captured log as a fixture row.
  Complexity: S

- [ ] P3 — Check pane moves and delete batches for `global.` options in rclone.conf
  Why: transfers now read the daemon's `config/dump` and run as a separate rclone when a section, a section's variable or a path in an `RCLONE_` variable sets a `global.` option, because a job the daemon runs itself skips it. Two other rc calls go straight to the daemon. A drag between panes on a remote daemon posts sync/move or operations/movefile, and a multi-item delete posts job/batch with operations/deletefile and operations/purge. A section's `global.backup_dir` or `global.max_delete` would then do nothing there, while the CLI form of the same action applies it.
  Evidence: `src/remote_daemon.cpp` builds sync/move and operations/movefile; `src/rc_delete_batch.cpp` builds the batch; neither reads the config. Not measured.
  Touches: `src/remote_daemon.cpp`, `src/rc_delete_batch.cpp`, `src/rclone_rc_engine.cpp`, `tests/rc_route_test.cpp`
  Acceptance: measured first on v1.76.0 with `[bk] global.max_delete = 1` and a two-item delete; if the CLI stops where the batch doesn't, both calls take the core/command route on the same check RcSyncRequest::ConfigGlobalsReason makes, with a real-rcd row.
  Complexity: S

- [ ] P3 — Cover a retry and a remote daemon's environment in the `global.` check
  Why: a transfer reads the daemon's config/dump once, in startTransfer, and the card's retries post the same sync/* call again. A section that gains a `global.` option between tries (rclone.conf edited, or Preferences pointed at another config mid-run) is skipped on the next try. On a remote daemon, a `global.` option its host sets through `RCLONE_CONFIG_<REMOTE>_GLOBAL.<OPTION>` never shows in config/dump. Measured on v1.76.0 (2026-11-16) with an rcd started under `RCLONE_CONFIG_BK_GLOBAL.BACKUP_DIR=bk:bak`: config/dump listed only `remote` and `type` for `[bk]`, sync/sync deleted the four destination files, and the CLI and core/command moved them into `bak`.
  Evidence: `src/rclone_rc_engine.cpp` startTransfer (the environment is empty when isRemote()) and resubmit; the retry case read in source, not run.
  Touches: `src/rclone_rc_engine.cpp`, `src/rc_job_widget.cpp`, `tests/rc_route_test.cpp`
  Acceptance: a retry reads config/dump again and runs on core/command when a section gained a `global.` option, with a real-rcd row that edits rclone.conf between tries. For a remote daemon, its settings offer a switch (off by default, with the reason beside it) that runs its transfers as separate rclone processes, unless a measured way to read the host's environment over rc turns up first.
  Complexity: M

- [ ] P3 — Keep a look-alike folder name in a dry run behind an alias, a union or a `:`
  Why: a dry run renames `global.dry_run` and the cap options wherever a path or pattern spells one. A folder that only looks like the option keeps its name when a path names it straight, with no `:` after the key, and gets renamed otherwise. Measured on v1.76.0 (2026-11-16): through `:alias,remote='<base>/dst,global.dry_run=1':` the real sync deleted 2 files and copied 1, while the dry run opened the renamed `dst,ignored.global.dry_run=1` path and listed no deletes. A `:union` upstream did the same, and so did a folder `dst,global.dry_run=1:x` (Windows stores that `:` as U+FF1A) and an `--include "x,global.dry_run=1:y"` pattern. The dry run under-reports there and never deletes.
  Evidence: `src/job_options.cpp` KeepDryRunOn; each form reproduced with a throwaway rclone.conf and a two-file destination.
  Touches: `src/job_options.{h,cpp}`, `tests/dryrun_contract_test.cpp`
  Acceptance: the rename fires only where rclone reads the text as a connection string's option, measured per form, with real-rclone rows for the alias, the union, the folder with a `:` and the pattern with one.
  Complexity: S

- [ ] P3 — Read path `global.` options where rclone's open order isn't the list order
  Why: the preview reads `global.` options from paths in one fixed order, and three v1.76.0 cases break it (measured 2026-11-16). rclone's fs cache hands back a path whose text matches one it already opened without applying its globals again, so `sync --compare-dest ":local,global.max_delete=100:S" ":local,global.max_delete=100:S" ":local,global.max_delete=0:D"` stops at cap 0 while the preview says 100. A union or combine opens its upstreams at the same time, so which upstream's cap wins changes from run to run (an upstream behind an alias won in 30 of 30 runs, two plain ones in 11 to 20 of 30). And `sync --delete-before` sets the run up a second time after its delete pass, so a backup or compare folder's `global.suffix`, `global.backup_dir` or `global.fix_case` counts there too. A compare folder's suffix turned on a backup, and a backup folder's backup_dir sent the second pass to a folder whose cap stopped the run. Two smaller gaps sit beside these. A configured combine remote's dir that holds a ',' or ':' is missed, since its type is in rclone.conf and the preview can't tell it from a union. Any other option's value is read as a remote too, so `:local,description=':local,global.max_delete=0:X':D` gives a false warning.
  Evidence: `src/sync_preview.cpp` AppendGlobals and EffectiveArguments. rclone v1.76.0 `fs/newfs.go` applies a path's globals as it opens it, `backend/union/union.go` and `backend/combine/combine.go` open upstreams concurrently, and `fs/sync/sync.go` runs a `--delete-before` sync as a delete pass and then a copy pass.
  Touches: `src/sync_preview.{h,cpp}`, `tests/sync_preview_test.cpp`
  Acceptance: the preview skips the globals of a path whose text matches one rclone already opened. When upstreams set the same cap to different values, the warning uses the lowest. Under `--delete-before` a backup or compare folder's globals count the way the second pass reads them. `description=` and other plain options aren't opened. Each gets a sync_preview_test row with the measured input.
  Complexity: M

- [ ] P3 — Replace the Open/Edit nested event loop with a callback flow
  Why: `remoteFingerprint()` spins a nested `QEventLoop` on the Open/Edit path. It is window-modal with a working Cancel and a 30-second timeout, so the window stays responsive and this is not a freeze, but a nested loop still re-enters the stack and is the last one left on a user-click path.
  Evidence: `src/remote_widget.cpp:211` (`QEventLoop loop; ... loop.exec()`), reached from `src/remote_widget.cpp:174`, `:297` and `:333`. Assessed and deliberately deferred on 2026-09-05 when the rest of the blocking work landed: the RC engine freeze it was grouped with is fixed, and converting this one changes three call sites into continuations for no user-visible gain. Everything else left in `src/` is destructor teardown (`folder_compare.cpp:271`, `rclone_rc_engine.cpp:19`) or the headless `--run-task` CLI (`main.cpp:324`).
  Touches: `src/remote_widget.cpp`
  Acceptance: `remoteFingerprint` takes a completion callback and returns immediately; the three call sites continue from that callback; the progress dialog, its Cancel and the 30-second timeout still behave as they do now; no `QEventLoop::exec` remains in `src/remote_widget.cpp`.
  Complexity: M

- [ ] P3 — Kill immediately on Windows instead of waiting out a terminate that cannot arrive
  Why: `QProcess::terminate()` posts `WM_CLOSE` to top-level windows and the main thread, which a console child such as rclone never receives, so every cancel on Windows sits through the full five-second fallback before anything happens.
  Evidence: doc.qt.io/qt-6/qprocess.html states terminate has no effect on a process with no event loop or window; `src/job_widget.cpp:538` calls `terminate()` then `kill()` after 5000 ms, and the same pattern appears at `src/mount_widget.cpp:399`, `src/remote_widget.cpp:1927` and `src/stream_widget.cpp:118-119`.
  Touches: `src/job_widget.cpp`, `src/mount_widget.cpp`, `src/remote_widget.cpp`, `src/stream_widget.cpp`
  Acceptance: on Windows the cancel path calls `kill()` directly and the "Stopping" state clears within a second; on POSIX `terminate()` plus the existing fallback is retained so `SIGTERM` still gets its chance; mount unmount keeps its existing dirty-VFS-cache warning ahead of either path.
  Complexity: S

- [ ] P3 — Surface bisync conflicts as a resolvable list
  Why: bisync conflicts are exposed only as a `--conflict-resolve` policy chosen before the run, so a user who picks "none (report only)" gets a log line and no way to act; the field's best-documented model is a per-file conflict list with a stated remedy.
  Evidence: `src/transfer_dialog.cpp:322-330` offers the policy combo and nothing else; Mountain Duck documents nine conflict scenarios each mapped to a state and a manual remedy (docs.mountainduck.io/mountainduck/connect/sync/); rclone writes `..path1`/`..path2` conflict copies.
  Touches: `src/folder_compare.{h,cpp}`, `src/job_widget.cpp`, new conflict dialog
  Acceptance: after a bisync run that reported conflicts, the job panel offers "Review conflicts", listing each pair with size, modification time and hash, and per-file keep-path1 / keep-path2 / keep-both actions that issue the corresponding copy or delete.
  Complexity: L
  Note (2026-11-15): Rclone Manager v0.3.6 shipped resolution of Check and BiSync conflicts, and Bisync Hub (forum.rclone.org topic 54406) asks for the same thing.

- [ ] P3 — Add an in-app update path for the application itself
  Why: the app checks GitHub and opens a browser, which is the least likely of the update routes to be followed through; rclone gets `selfupdate` but the GUI does not.
  Evidence: `src/main_window.cpp:4450` and `:4486` fetch the latest release and open the releases page; `kapitainsky#249`. The AppImage already embeds `gh-releases-zsync` metadata (`scripts/release_AppImage.sh`).
  Touches: `src/main_window.cpp`, `scripts/release_AppImage.sh`, `scripts/release_windows.cmd`
  Acceptance: on Linux the AppImage offers "Download and apply update" using the embedded zsync metadata and verifies the SHA256 before swapping; on Windows and macOS the app downloads the release asset, verifies its `SHA256SUMS` entry, and opens the verified installer; a failed hash aborts with a visible error.
  Complexity: M
  Note (2026-11-15): the release-publishing dependency is met. v2.0.2 was published on 2026-09-05 with a `SHA256SUMS` file, so there is something to update to.

- [ ] P3 — Fix the latent memory-safety and lifetime defects found in the audit
  Why: none is reachable today, but each is one call-site change away from an out-of-bounds access or a per-invocation leak, and the project has no sanitizer build to catch them.
  Evidence: `src/item_model.cpp:8-16` computes `(int)((size_t)text.length() - 2)` with no length guard and can index `spinner[5]` on a four-element array; `src/job_widget.cpp:225` computes a percentage with no clamp; `src/remote_widget.cpp:1906-1916` allocates an unused second `QProcess` per `serve` invocation and never deletes it; `src/item_model.cpp:399-412` returns `false` from `dropMimeData` after emitting `drop(...)`.
  Touches: `src/item_model.cpp`, `src/job_widget.cpp`, `src/remote_widget.cpp`
  Acceptance: `advanceSpinner` returns unchanged for inputs shorter than two characters and clamps the index; the percentage is bounded to 0-100; the serve path constructs no unused process; `dropMimeData` returns `true` when it emitted `drop`; each fix has a test that fails before it.
  Complexity: S

- [ ] P3 — Add a sanitizer build option and local fuzz targets for the three parsers
  Why: the listing parser, the stats parser and the task-store loader are the historically broken surfaces and all three consume input the app does not control; no sanitizer or fuzzing configuration exists. Moved from Roadmap_Blocked.md — its prerequisite (parser test infrastructure) exists once the P1 parser-extraction item lands, and local targets need no CI.
  Evidence: `-fsanitize` appears nowhere in `CMakeLists.txt` or `src/CMakeLists.txt`; the parsers live in `src/item_model.cpp`, `src/job_widget.cpp` and `src/job_options_store.cpp`.
  Touches: `CMakeLists.txt`, new `fuzz/` directory, `scripts/release_check.py`
  Acceptance: `-DENABLE_SANITIZERS=ON` builds the app and tests with ASan and UBSan on GCC/Clang and the full suite passes under them; three libFuzzer targets build behind `-DENABLE_FUZZING=ON` with seed corpora taken from the recorded fixtures; each runs 60 seconds clean.
  Complexity: M

- [ ] P3 — Bring MSVC and GCC warning policy into line
  Why: unused locals are a build failure on Linux and invisible on Windows, so the two legs of the build disagree about what counts as a warning and Windows-only code drifts.
  Evidence: `src/CMakeLists.txt:11` sets `/W4 /WX /wd4100 /wd4189 /wd4996`; `src/CMakeLists.txt:16` sets `-pedantic -Wall -Wextra -Werror -Wno-deprecated-declarations`.
  Touches: `src/CMakeLists.txt`, whichever sources the newly enabled warnings flag
  Acceptance: `/wd4189` is removed and the resulting warnings are fixed rather than suppressed; `/wd4100` is either removed or matched by `-Wno-unused-parameter` on the other compilers so both legs agree; a Release build is clean on MSVC and GCC.
  Complexity: S
  Note (2026-11-15): PR #19 (giflw, merged 2026-11-14) needed source changes to build with warnings as errors, so outside contributors do build that way.

- [ ] P3 — Require Qt Test only when tests are being built
  Why: `find_package` demands the Test component unconditionally, so a Qt installation without QtTest cannot configure the application even with testing disabled.
  Evidence: `CMakeLists.txt:11` lists `Test` among required components outside any `BUILD_TESTING` guard.
  Touches: `CMakeLists.txt`
  Acceptance: configuring with `-DBUILD_TESTING=OFF` succeeds against a Qt install lacking QtTest and still builds the application; with testing on, a missing QtTest fails with a message naming the component.
  Complexity: S

- [ ] P3 — Give the CLI a `--help` and reject unknown arguments
  Why: the app accepts six command-line flags, prints none of them, and silently launches the GUI when given a typo, which contradicts the project's own rule that failures must not be silent.
  Evidence: `src/main.cpp:55` handles `--version` before `QApplication` exists; `:295` `--run-task`; `:393` `--list-tasks`; `:438` `--send-to`; `:450-451` `--minimized` and `--tray`; no `--help` and no unknown-argument branch. `--help` belongs with `--version`, so it works with no display.
  Touches: `src/main.cpp`
  Acceptance: `--help` prints every supported flag with one line each and exits 0; an unrecognised argument beginning with `--` prints the same list to stderr and exits non-zero; a smoke test asserts both exit codes.
  Complexity: S

- [ ] P3 — Keep test runs out of the developer's real app data folder
  Why: six QTest targets rename the app (`rclone-browser-log-test`, `-layout-test`, `-remotes-test` and others) without test mode and then write logs and `job-history.json` through `AppLocalDataLocation`, so every run leaves folders in `%LOCALAPPDATA%` that nothing removes. The two that use test mode leave theirs under `%LOCALAPPDATA%\qttest`. Six such folders were found and cleared on 2026-11-15, the oldest from 2026-09-05.
  Evidence: `setApplicationName` without `QStandardPaths::setTestModeEnabled` in `tests/app_log_test.cpp`, `async_helpers_test.cpp`, `layout_regression_test.cpp`, `rc_route_test.cpp`, `remote_daemon_test.cpp` and `remotes_list_test.cpp`; `accessibility_smoke_test.cpp` and `adaptive_bandwidth_test.cpp` use test mode, and none of the eight removes its folder. The writers are `src/app_log.cpp:133`, `src/job_history.cpp:84` and `src/identity_migration.cpp:205`.
  Touches: those eight tests (test mode in `initTestCase` where it's missing, `removeRecursively()` of the app's own folder in `cleanupTestCase`); `identity_migration_test.cpp` needs care because it sets the legacy name on purpose.
  Acceptance: a full `ctest` run leaves `%LOCALAPPDATA%` with no folder it didn't have before (compare a listing before and after), and every touched test still passes.
  Complexity: S

- [ ] P3 — Add "Stop all jobs" and "Unmount all" to the tray menu
  Why: when a remote stops answering, every running job and mount has to be stopped one card at a time from the main window, and a mount that can't reach its remote can make Windows Explorer very unresponsive.
  Evidence (Verified): the tray menu has only Show, Job History, Watch Folders and Quit (`src/main_window.cpp:1641-1661`); Rclone Manager v0.3.3 "Emergency Stop" ("immediately unmounts all remotes and halts all active serves"); forum.rclone.org topic 54067.
  Touches: `src/main_window.cpp`, `src/job_widget.cpp`, `src/mount_widget.cpp`, `src/stream_widget.cpp`, `src/remote_widget.cpp` (serves)
  Acceptance: both actions run at once with no dialog and finish with a tray message giving the count stopped; "Unmount all" skips any mount whose VFS cache still has uploads pending and names it in that message, so the existing dirty-cache warning is never bypassed; both entries are disabled when there's nothing to stop.
  Complexity: S

- [ ] P3 — Preview files in remote mode through `operations/getfile`
  Why: preview is local-only today, so a user browsing a remote daemon sees the action disabled, and rclone 1.76.0 added an rc call that returns a file's contents.
  Evidence (Verified): `src/remote_widget.cpp:1828-1836` (the local-only tooltip); rclone 1.76.0 rc docs for `operations/getfile`: `maxSize` "can only lower the built-in maximum" (default 2097152, 2 MiB) and `base64` returns the contents base64-encoded.
  Touches: `src/remote_daemon.{h,cpp}`, `src/remote_widget.cpp`, `tests/remote_daemon_test.cpp`
  Acceptance: against a daemon at 1.76.0 or newer, preview fetches files of 2 MiB or less with `base64` and shows them in the existing preview; a larger file says it's over the limit; an older daemon keeps the local-only tooltip; tests cover the version gate and base64 decoding.
  Complexity: S

- [ ] P3: Give the browser's buttons one icon set
  Why: the 2026-11-16 polish pass found the remote browser's buttons using Qt's standard icons, which don't match each other in style. Size, Tree, Export and Filter use the file dialog's view-mode icons, which say nothing about the action, and Public Link and Path use the file and folder shortcut icons. The file icon was redrawn in the accent color (`UiPolish::FileIcon`) because it fell under 3:1 on a light button, and the rest look out of place next to it.
  Evidence: `src/remote_widget.cpp:585-597`, `:695`, `:703` (`standardIcon` calls); the gallery's browse captures in both themes.
  Touches: `src/interface_polish.{h,cpp}` (painted icons drawn from the theme tokens, like FileIcon), `src/remote_widget.cpp`, `tests/interface_polish_test.cpp`
  Acceptance: every browser button icon is drawn from the theme tokens, reaches 3:1 against the button in both themes (the same check as `fileIconStandsOutOnButtons`), and each one shows its action rather than a view mode or a shortcut.
  Complexity: M

- [ ] P3: Make the Copy command icon on the Tasks bar readable
  Why: `buttonCopyTaskCmd` uses `SP_FileLinkIcon`, the same pale page as the old file icon with a small arrow, so it nearly disappears on a light button. The label still reads, so it's cosmetic.
  Evidence: `src/main_window.cpp:1470`.
  Touches: `src/main_window.cpp`, `src/interface_polish.{h,cpp}`
  Acceptance: the icon reaches 3:1 against the button in both themes, checked the way `fileIconStandsOutOnButtons` checks the file icon.
  Complexity: S

## Research-Driven Additions (2026-12-24)

Added 2026-12-24 from the research pass now in RESEARCH.md. Items above this section are unchanged.

### P0

- [ ] P0 — Serve on loopback with generated credentials, read-only by default
  Why: the browse menu's Serve action starts a listener that the whole network can reach, with no authentication, writable for webdav, ftp, s3 and nfs, and its info box shows a `localhost` URL. Flaw class: insecure default exposure.
  Evidence (Verified): `src/remote_widget.cpp`, Serve branch in the `RemoteWidget` constructor (`chosen == serveAction`, about :2019-2075). The default address is `":8080"`, and the `serve` arguments it builds carry no user, password, auth key or `--read-only`. A Grep of `src/remote_widget.cpp` for `--user`, `--pass`, `--auth-key`, `--read-only` and `8080` finds only the two `":8080"` defaults. rclone v1.76.1's GHSA-m37p-m8f8-xmgf and GHSA-4676-56q3-3xcf both affect serve paths.
  Touches: `src/remote_widget.cpp`, a new serve-arguments unit (`src/serve_args.{h,cpp}`) with `tests/serve_args_test.cpp`, `CMakeLists.txt`, README
  Acceptance: the default address is `127.0.0.1:8080`. http, webdav and ftp get a generated user and password, and s3 a generated auth key, all passed through the environment and shown on the serve card. `--read-only` is on unless the user turns writes on. nfs stays on loopback unless the address is changed. dlna keeps a LAN address, because discovery needs one, and its card says that anyone on the network can read the served path. The test covers each protocol's default argument list.
  Complexity: M

### P1

- [ ] P1 — Raise the rclone floor to 1.76.1
  Why: rclone v1.76.1 (2026-12-09) fixed 13 advisories, all listed as affecting `<= 1.76.0`, and the floor still accepts 1.76.0. Three of them reach the app's own features: serve s3 (GHSA-4676-56q3-3xcf), serving local paths over webdav or ftp (GHSA-m37p-m8f8-xmgf), and seafile or gofile remotes whose config values can add lines to rclone.conf (GHSA-3q5q-6wjr-539h, high).
  Evidence (Verified): `src/rclone_security_floor.cpp:10-11` (`kMinimumVersion` "1.76.0", `kReviewedDate` "2026-11-15") and `RcloneSecurityFloor::AdvisorySummary` (:48); rclone's GitHub advisories, published 2026-12-09 at 15:23-15:24 EST; the v1.76.1 release.
  Touches: `src/rclone_security_floor.{h,cpp}`, `tests/rclone_security_floor_test.cpp` (the 1.76.0 rows move below the floor)
  Acceptance: 1.76.0 and its betas warn, and 1.76.1 and newer don't. The advisory summary names the three advisories above. `kReviewedDate` is 2026-12-24 or later, and `scripts/release_check.py`'s floor-age check passes.
  Complexity: S

- [ ] P1 — Keep remote-daemon mode working on rclone 1.77
  Why: rclone master (v1.77, milestone due 2027-02-05) turns `core/command` off unless the daemon starts with `--rc-enable-command`, which can only be set on its command line or in its environment. It also refuses options marked Global in a call's `_config`, on every daemon, local ones included. On a remote daemon the app falls back to `core/command` for runs `sync/*` can't take, runs the `config dump` check before those dry runs through it, and runs the transfer dialog's previews through it. The README and Preferences tell users to start `rclone rcd` without the new flag. The local daemon never posts `core/command` (local fallbacks run as the app's own process), so it shouldn't get the flag.
  Evidence: rclone commits 7ae2c7d462 and 1170dcf969 (2026-12-14 08:28 EST) and 5417c54210 (`--max-errors`, exit code 11) (Verified). `RcloneRcEngine::startTransfer` sends a usable request to `sync/*` and otherwise calls `startCommandRoute` (`src/rclone_rc_engine.cpp:439-452`). `startCommandRoute` returns the run to its caller for local `Fallback::OwnProcess` (:689); remote dry runs post `core/command` (`config dump`) at :725, and other remote runs reach `RcloneRcEngine::startCommand` (:782). `MainWindow::startRemoteDaemonTransfer` calls `runCommand` at `src/main_window.cpp:4330`, and `RemoteDaemon::RunCommand` (`src/remote_daemon.cpp:259`, posting `core/command` at :278) runs the dialog's previews (`src/transfer_dialog.cpp:850`, `:1237`) and the remote `config dump` check in `DryRunCheck::Run` (`src/dry_run_check.cpp:50`) (Verified). The `ui.remoteDaemonInfo` text is at `src/preferences_dialog.cpp:459-462`, and `RcloneExitCode::Describe` stops at 10 (`src/rclone_exit_code.cpp`) (Verified). Which `options/info` entries 1.77 marks Global (Needs live validation on a v1.77.0 beta).
  Touches: `src/rc_sync_request.{h,cpp}` (keep Global-marked options out of `_config`), `src/transfer_dialog.cpp` (run a remote preview as a `sync/*` dry run when the request is usable), `src/remote_daemon.cpp` and `src/rclone_rc_engine.cpp` (recognise the `core/command` refusal), `src/preferences_dialog.cpp`, README, `src/rclone_exit_code.cpp`, `tests/rc_route_test.cpp`, `tests/exit_code_test.cpp`
  Acceptance: against a v1.77.0 beta, local runs and remote runs that `sync/*` can take start without the daemon enabling `core/command`, and no flag rclone marks Global goes into `_config`. A remote preview of a usable request runs as a `sync/*` dry run. A remote run that still needs `core/command` gets a message naming `--rc-enable-command`, not a failed job. The Preferences and README command lines explain the flag and note that rclone before 1.77 rejects it. Exit code 11 has its own wording.
  Complexity: M

- [ ] P1 — List each finished file on native rc runs (Refs #23)
  Why: on 2.2.1, the reporter of #23 saw size, speed and counts fill in during a native run to Google Drive, but the output pane showed only "Started through rclone rc job N." The rc card appends `job/status` output only when the job finishes, and reads rclone's finished-file list only to carry deletes across retries.
  Evidence (Verified): #23 comment of 2026-12-12 12:32 EST. `src/rc_job_widget.cpp:63` writes the start line. `RcJobWidget::readGroup` (:451) calls `RcloneRcEngine::transferred` (`src/rclone_rc_engine.cpp:920`) only when `mTrackDeletes` is set (:456, set at :539 for retried runs). rclone v1.76.1's rc docs say `core/transferred` returns "only the last 100 completed transfers", with fields name, size, bytes, checked, what, timestamp, error and jobid. `RcJobResult::AddDeletes` already builds a per-entry key from name, size, started_at and completed_at (`src/rc_job_result.cpp:866-869`).
  Touches: `src/rc_job_widget.{h,cpp}`, `src/rc_job_result.{h,cpp}` (reuse that key to dedupe), `tests/rc_job_widget_test.cpp` with `tests/fake_rc_server.h`. Related: P2 "Show what a finished sync, copy or move changed".
  Acceptance: during a native run, each stats poll appends newly finished files (name, size and any error) to the output pane, once each. When the group's transfer count rises by more than the new entries returned, the pane says how many weren't listed. The history detail matches the pane. The test drives the fake rc server through two polls.
  Complexity: M

- [ ] P1 — Pass rc credentials through the environment, not the command line
  Why: the local rc daemon (every platform) gets the rc user and password as arguments, and so do the Windows mount's rc and its unmount and VFS helpers. Flaw class: credentials in process arguments, readable by other local users on Linux and the BSDs, where the daemon is the exposed site. Rclone Manager fixed the same class in GHSA-5q5w-3j5f-v425 (published 2026-11-17).
  Evidence (Verified): `src/rclone_rc_engine.cpp:259-260` (`RcloneRcEngine::spawnDaemon`, all platforms); Windows-only: `src/main_window.cpp:5707-5708` (`MainWindow::launchMount`), `src/mount_widget.cpp:224-227` (`MountWidget::runRcCommandAsync`) and `:439-442` (`MountWidget::beginUnmount`, the `Q_OS_WIN32` branch). `UseRclonePassword` (`src/utils.cpp`) already sets `RCLONE_CONFIG_PASS` in a child's environment.
  Touches: those four sites, `src/utils.{h,cpp}`, `tests/rc_auth_regression_test.cpp` (it scans these sites for `--rc-user`/`--rc-pass` and has to check the environment instead)
  Acceptance: no rclone child the app starts carries `--rc-user` or `--rc-pass` in its arguments, and each gets `RCLONE_RC_USER` and `RCLONE_RC_PASS` in its environment. `rc_auth_regression_test` asserts this. A native run and a Windows mount still authenticate.
  Complexity: S

- [ ] P1 — Fix the clang build: `kHelperTimeoutMs` is unused outside Windows
  Why: clang's `-Wall` includes `-Wunused-const-variable`, and the project adds `-Werror` off MSVC. `kHelperTimeoutMs` is read only inside the Windows-only elevated helper. It arrived in c48650f (2026-11-15 16:59 EST), after the last successful macOS workflow run (fa8678db, 2026-11-15 03:21 EST). No macOS build has run since, and the releases since then have shipped Windows builds only. PR #24 and ovlerfork's patch 0003 both fix it.
  Evidence: `src/rclone_installer.cpp:43` (`constexpr int kHelperTimeoutMs` in the anonymous namespace), whose only use is at :706 in `Download::installElevated` inside `#if defined(Q_OS_WIN32)` (Verified). `src/CMakeLists.txt:16` (`-pedantic -Wall -Wextra -Werror`) (Verified). clang's diagnostics reference: `-Wall` ⊃ `-Wmost` ⊃ `-Wunused` ⊃ `-Wunused-variable`, which also controls `-Wunused-const-variable` (Verified). The failure itself on a Mac (Likely: no Mac was available, but both downstream fixes point to it).
  Touches: `src/rclone_installer.cpp`
  Acceptance: a clang build with the project's flags (macOS, or Linux with `CXX=clang++`) compiles `rclone_installer.cpp` without a warning, and MSVC and GCC builds are unchanged.
  Complexity: S

- [ ] P1 — Tell Google Drive users when a remote relies on rclone's shared client ID
  Why: rclone's Drive docs (v1.76.1 and master) say the shared client_id "is being retired and will stop working during 2026" and that making your own "is now required". A Drive remote set up with the defaults has an empty `client_id` and will start failing with an auth error the app can't explain. Rclone Manager v0.3.9 (2026-12-21) shipped a notice for this.
  Evidence: rclone `docs/content/drive.md` at v1.76.1 and master (Verified). A case-insensitive Grep of `src/` for `client_id|clientId` finds nothing (Verified). `MainWindow::rcloneListRemotes` (`src/main_window.cpp:3168`) already reads `config dump`/`config/dump` for the crypt-backend check (Verified). What the failure looks like on a live remote (Needs live validation).
  Touches: `src/main_window.cpp` (`rcloneListRemotes`), a small `src/drive_client_id.{h,cpp}` with `tests/drive_client_id_test.cpp`, README
  Acceptance: a `type = drive` remote with an empty `client_id` and no `service_account_file` gets a one-line notice in the remotes list that links rclone's "Making your own client_id" section. Remotes with their own client_id or a service account (`service_account_file` or `service_account_credentials`) get no notice. Secret values from the dump are never logged. The test covers all three cases, locally and on a remote daemon.
  Complexity: S

- [ ] P1 — Raise the WinFsp floor to the WinFsp 2026 stable release
  Why: WinFsp 2026 (v2.2, 2.2.26323) came out on 2026-11-19 with one more vulnerability fix than Beta5 ("Fixes vulnerability reported by Opr4."), and winget's `WinFsp.WinFsp` now installs it. The floor still names Beta5. The install advice says winget and winfsp.dev offer only WinFsp 2025, and the version warning calls Beta5 the only build with every fix.
  Evidence (Verified): `src/winfsp_floor.h:14-27` (`kMinimumVersion` "2.2.26286", `kRecommendedRelease` "WinFsp 2026 Beta5", `kDownloadUrl` for v2.2B5, `kReviewedDate` "2026-11-15", and the winget comment at :17-20). `WinFspFloor::Warning` (`src/winfsp_floor.cpp:23-40`) and `WinFspFloor::InstallAdvice` (:42-46). WinFsp's v2.2 and v2.2B5 release notes. `winget show WinFsp.WinFsp` on 2026-12-24 reported Version 2.2.26323, Release Date 2026-11-19.
  Touches: `src/winfsp_floor.{h,cpp}`, `tests/winfsp_floor_test.cpp`, README's WinFsp line
  Acceptance: 2.2.26286 warns and 2.2.26323 doesn't. Both texts recommend WinFsp 2026, link the v2.2 release, drop the beta wording, and say winget now installs it.
  Complexity: S

### P2

- [ ] P2 — Close Qt CVE-2026-134946 (HTTP/2 use-after-free) before Qt 6.12.2
  Why: on 2026-12-21 Qt posted two qtbase 6.12 diffs for CVE-2026-134946. After an HTTP/2 reconnect, a reply deleted by `abortRequest()` stays registered and is used after free when HEADERS or GOAWAY arrives (QTBUG-143289). Release builds ship Qt 6.12.1, and 6.12.2 is planned for 2027-01-14. The CVE isn't on Qt's advisory list yet, so `scripts/validate_qt_version.py` doesn't know it. The app's unpinned HTTPS requests can negotiate HTTP/2, and its download and heartbeat code abort replies.
  Evidence: download.qt.io `official_releases/qt/6.12/` lists `CVE-2026-134946-qtbase-6.12-0001.diff` and `-0002.diff` (Verified, both read). The Qt 6.12 Release wiki gives the dates (Verified). `reply->abort()` is called in `Download::get` (`src/rclone_installer.cpp:494`), in `src/task_notify.cpp:89`, in the `MainWindow` update-check, heartbeat and webhook handlers (`src/main_window.cpp:5243`, `:5273`, `:5301`, `:5436`), and on a timed-out daemon call (`src/rclone_rc_engine.cpp:1105`) (Verified). `RcCertificate::Prepare` (`src/rc_certificate.cpp:98`) turns HTTP/2 off only when a certificate is pinned, so an HTTPS remote daemon with a CA-valid certificate (`RemoteDaemon` requests, `src/remote_daemon.cpp:165-173`; `RcloneRcEngine::request`, `src/rclone_rc_engine.cpp:1139-1146`) can negotiate HTTP/2 (Verified). Reachability from a real server (Needs live validation).
  Touches: `scripts/build_patched_qt.py` (a 6.12.1 base with the two diffs) and `scripts/validate_qt_version.py`; or, until 6.12.2, `Http2AllowedAttribute` false on the requests in `src/rclone_installer.cpp`, `src/task_notify.cpp`, `MainWindow::checkRcloneUpdate`, `checkBrowserUpdate`, `sendHeartbeat` and `sendWebhook`, and on every daemon request in `src/rc_certificate.cpp`, `src/remote_daemon.cpp` and `src/rclone_rc_engine.cpp`; plus SECURITY.md
  Acceptance: either the release Qt carries both diffs and the validator records CVE-2026-134946, or every unpinned request sets `Http2AllowedAttribute` false and a test checks the attribute. SECURITY.md names the CVE and the route taken, and the move to 6.12.2 removes the workaround.
  Complexity: S

- [ ] P2 — Stop a native bisync without forcing `--resync`
  Why: rclone#10558 (opened 2026-12-06, still open) reports that stopping a sync/bisync rc job with `job/stop` forces `--resync` on the next run. The rc card's Stop calls `job/stop`, and the rc card has no Resync action. Resync exists only on the process card.
  Evidence: rclone#10558 (Verified). `RcJobWidget::cancel` (`src/rc_job_widget.cpp:925`) calls `RcloneRcEngine::stopJob` (:955) (Verified). The Resync button is in `src/job_widget.cpp:411-418` and its handler in `MainWindow` (`JobWidget::resyncRequested`, `src/main_window.cpp:4624-4628`) (Verified). Whether the app's native bisync on 1.76.1 is affected (Needs live validation).
  Touches: `src/rc_job_widget.{h,cpp}`, `src/main_window.cpp`, `src/rclone_rc_engine.cpp` (route bisync to the own-process route if that's the fix), `tests/rc_job_widget_test.cpp`
  Acceptance: measured on 1.76.1 by stopping a native bisync mid-run and running it again. If rclone then demands `--resync`, either bisync runs as its own process so that Stop interrupts it cleanly, or the rc card offers Resync after a stopped bisync and says why. A test covers the path taken.
  Complexity: M

- [ ] P2 — Follow macOS dark mode, taking PR #24's macOS parts
  Why: on macOS the app always applies the light tone's stylesheet over the native style, so in dark mode the app's own widgets get light-tone colors (Likely). PR #24 (opened 2026-12-20, mergeable, no review) follows the system scheme, but it also changes the shared light and dark tokens on every platform, and its author didn't test it on Windows.
  Evidence (Verified): `src/main_window.cpp:167-172` (`UiPolish::ApplyApplicationStyle(false)` under `Q_OS_MACOS`); `ApplyApplicationStyle` (`src/interface_polish.cpp:1122-1135`) skips Fusion on macOS but sets the stylesheet. PR #24's diff changes tokens such as window `#f4f6fa`→`#f5f5f5` and dark `#1e2228`→`#202020`, and adds `colorSchemeChanged` handling.
  Touches: `src/main_window.cpp`, `src/interface_polish.{h,cpp}`, `tests/interface_polish_test.cpp`
  Acceptance: macOS follows the system scheme as it changes. The Windows and Linux tokens stay as they are unless re-measured against WCAG 2.2 AA, and `interface_polish_test` passes on Windows. The macOS-only changes sit behind `Q_OS_MACOS`. PR #24 is merged, or answered with what was taken.
  Complexity: M

### P3

- [ ] P3 — Take ovlerfork's portability fixes for the macOS build and tests
  Why: ovlerfork/RcloneBrowserNG keeps a `patchset` branch, a patch queue whose `upstream.json` pins this repo at 4c83d3d with Qt 6.12.1 (updated 2026-12-09). Its patches 0001 and 0003 fix six things master still has: a deployment target that can't be overridden, a source-scanning test that finds `src/` only relative to the current directory, a VSS path test that passes only on Windows, two accessibility tests that look for message-box titles macOS doesn't show, a log test that removes the live log folder, and a mount test that trips on overlay/tmpfs and macOS's `/System/Volumes` paths.
  Evidence (Verified, each checked against master): `src/CMakeLists.txt:34` (unconditional `CMAKE_OSX_DEPLOYMENT_TARGET 11.0`). `CMakeLists.txt:559` (`add_test(NAME rc_auth_regression_test ...)` with no `WORKING_DIRECTORY`) together with `tests/rc_auth_regression_test.cpp:46-52`. `VssSnapshot::PathInSnapshot` (`src/vss_snapshot.cpp:31-41`) keeps backslashes off Windows and is tested on every platform (`CMakeLists.txt:463-472`). `tests/accessibility_smoke_test.cpp:382` and `:493` (window-title lookups). `tests/app_log_test.cpp:46`. `tests/mount_backend_test.cpp:173`.
  Touches: those files
  Acceptance: `ctest` passes from any working directory on Windows, Linux and macOS, and a packager can set `CMAKE_OSX_DEPLOYMENT_TARGET`. The commit or CHANGELOG credits the fork's patches. Patch 0002 (macOS packaging) is a separate decision and isn't part of this item. The `app_log_test` change has to agree with P3 "Keep test runs out of the developer's real app data folder".
  Complexity: S

- [ ] P3 — Let users clear job history
  Why: job history keeps up to 200 runs with their arguments and per-file detail. The dialog can view, export, restart and dry-run a row, but it can't remove one or clear the list. RcloneExplorer v5.6.0 (2026-12-19) added a persistent transfer history with Clear, and Airclone v1.1.0 (2026-12-14) added "Clear completed" to its transfer list.
  Evidence (Verified): `JobHistoryStore::Append` (`src/job_history.h`, `maxEntries = 200`); `JobHistoryEntry::args` and `transferDetail`. `MainWindow::showJobHistory` (`src/main_window.cpp:4657`) has View Detail, Export Detail, Restart and Dry Run buttons. `src/job_history.cpp` removes entries only when it trims the oldest one (:196).
  Touches: `src/job_history.{h,cpp}`, `src/main_window.cpp` (`showJobHistory`), `tests/job_history_test.cpp`
  Acceptance: "Remove" and "Clear History" act at once and report in the status bar (no confirmation dialog, per project policy). They rewrite the store the way `Append` does, and the test covers both.
  Complexity: S

### Notes on existing items (2026-12-24)

- P2 "Offer to install WinFsp when a mount needs it": WinFsp 2026 is now a stable release (2.2.26323, 2026-11-19), and winget's `WinFsp.WinFsp` installs it, so the offer can install the stable MSI.
- P2 "Build the remote-creation form from `config/providers`": rclone#10651 (opened 2026-12-17) reports that `config/create` deletes an existing remote when creation fails, on v1.77.0-DEV. rclone 1.76.1 keeps a token passed to `config create`/`config update`, and rclone master refuses Exec options over `config/create` and `config/update` (commit 1170dcf969).
- P2 "Show what a finished sync, copy or move changed": rclone's v1.76.1 rc docs say that when an operation fails, its reports are only available if it ran with `_async`, as part of the job output.
- P2 "Keep the computer awake while jobs run": rclone#10519 (opened 2026-12-02) reports that on Linux, in-flight FUSE requests already block suspend.
- P2 "Start RcloneBrowserNG at login": Rclone Manager v0.3.8 (2026-12-07) added "Start Early at Sign-In (Windows)" through Task Scheduler.
- P2 "Warm and inspect the VFS cache on active mounts": its evidence line ("use no rc endpoints") is out of date. `MountWidget::confirmNoPendingVfsUploads` (`src/mount_widget.cpp:279`) already posts `vfs/queue` (:320) and `vfs/stats` (:337) before unmounting a Windows mount. What's still missing is the live display and `vfs/refresh`. RaiDrive 2026.10.49 lists files waiting to upload at the top of its monitor, and rclone#10445 asks rclone for upload progress on mounts.
- P2 "Add Windows network-drive mount controls": Rclone Manager v0.3.7 (2026-11-27) offers mount targets shown as "Automatic · X:".
- P3 "Read a core/command child's exit code when the task logs to its own file" and the other `core/command` items: on rclone 1.77, `core/command` needs `--rc-enable-command` (see the P1 item above).

## Research-Driven Additions (2026-12-25)

Added 2026-12-25 from a read of every open issue and pull request on the classic tracker (kapitainsky/RcloneBrowser, 129 issues and 10 pull requests) against this code. Items above this section are unchanged. "Verified" means the cited code was read at the lines named. "Code reading" means the behaviour follows from the code and wasn't reproduced in a running build. Line numbers are from 864b125.

### P1

- [ ] P1 — Quote copied and exported rclone commands for the shell they go to
  Why: a path or pattern with a shell character and no space is written bare, so a copied or exported command can run against a different folder than the one the app used. An exported Sync to `remote:R&D` reaches `sh` as `remote:R`.
  Evidence (Verified): kapitainsky#226 ("Command copied to clipboard not working", a Windows path ending in a backslash swallows its closing quote), kapitainsky#176 (asks for the button to escape `--exclude /R&D/`), kapitainsky#123 and kapitainsky#194 (the command is wanted for cron and for mounts). Quoting happens only when an argument holds a space or a double quote, in four copies of one loop: `src/main_window.cpp:1376`, `src/job_widget.cpp:172`, `src/rc_job_widget.cpp:96`, `src/mount_widget.cpp:72`. The script export (`src/main_window.cpp:1424-1442`) has the same rule for `.bat`, `.sh` and `.ps1`.
  Touches: `src/utils.{h,cpp}` (one quoting function each for sh, cmd and PowerShell), `src/main_window.cpp`, `src/job_widget.cpp`, `src/rc_job_widget.cpp`, `src/mount_widget.cpp`, a new test in `tests/`
  Acceptance: for the arguments `remote:R&D`, `*.tmp`, `a$b`, `50%`, `it's`, a path ending in a backslash and one with a double quote, each exported `.sh`, `.bat` and `.ps1` starts a stub program that receives exactly those arguments, with the stub in a folder whose name holds a space. The four copy buttons use the same functions.
  Complexity: M

- [ ] P1 — Give each mount its own mount point, preset and flags
  Why: every auto-mount remote is started on the one mount point that was last used by hand, so two of them collide, and a remount can pick up the flags last chosen for a different remote.
  Evidence (Verified): kapitainsky#215 ("remember last used mountpoint"), kapitainsky#185 (two mounts of one remote, flags wanted on one), kapitainsky#60 and kapitainsky#52 (auto-mount chosen remotes with their own options), kapitainsky#250. `Settings/lastMountPoint` is a single value, read for every auto-mount remote at `src/main_window.cpp:3453` and written at `src/remote_widget.cpp:1393`. The preset, read-only setting and flags are saved the same way.
  Touches: `src/mount_options.{h,cpp}`, `src/main_window.cpp`, `src/remote_widget.cpp`, `tests/mount_backend_test.cpp`
  Acceptance: remote A mounted at X: read-only and remote B at Y: writable, both set to auto-mount, come back at X: read-only and Y: writable after a restart. Mounting C by hand at Z: changes neither. Two folders of one remote keep their own flags. A remote with nothing saved starts from the current global values. Two remotes saved to one mount point show an error naming both and the second isn't started.
  Complexity: M

- [ ] P1 — Open bookmarks at their saved folder and let the Path field open any path
  Why: a bookmark to a deep folder opens the top of the remote under the bookmark's name, files dropped on that tab go to a path that doesn't exist, and a folder the tree hasn't loaded can't be reached by typing it.
  Evidence (Verified): kapitainsky#153 (an SFTP remote can't get above the login folder), kapitainsky#157, kapitainsky#16 and kapitainsky#148 (type or paste a path). The bookmark action drops the path (`SplitRemoteTarget(bm, &remoteName, nullptr)`, `src/main_window.cpp:1756`) and titles the tab with the whole bookmark, and a drop on a tab builds its destination from the tab title plus `:` (`src/main_window.cpp:3671-3679`). The Path field answers "Path not loaded" for anything the tree hasn't listed (`src/remote_widget.cpp:778`).
  Touches: `src/main_window.cpp`, `src/remote_widget.{h,cpp}`, `src/item_model.{h,cpp}`, `src/remote_path.{h,cpp}`, `tests/remote_path_test.cpp`
  Acceptance: clicking a bookmark for `remote:a/b/c` opens a tab showing the contents of `a/b/c`, and files dropped on it land there. Typing an unloaded path and pressing Enter lists only what's needed to reach it, or shows rclone's error and keeps the text. Typing `/etc` on an SFTP remote lists `remote:/etc`. A folder named "x " (with the trailing space) opens when typed that way.
  Complexity: M

### P2

- [ ] P2 — Show no size for files whose size rclone doesn't know
  Why: rclone reports Google Docs with a size of -1, and the app turns that into about 16 exabytes, which also sorts every Doc as the largest file.
  Evidence (Verified): kapitainsky#140. `entry.size = static_cast<quint64>(object.value("Size").toDouble())` at `src/lsjson_parser.cpp:80`. The same cast is in the list export and the cross-remote search (code reading).
  Touches: `src/lsjson_parser.{h,cpp}`, `src/item_model.cpp`, `src/export_list_writer.cpp`, `src/cross_remote_search.cpp`, `src/remote_widget.cpp`, `tests/export_list_writer_test.cpp`
  Acceptance: an lsjson entry with `"Size":-1` shows an empty Size cell in the tree and in search, sorts below a 0-byte file, reads "Unknown" in Properties and is blank in an exported list.
  Complexity: S

- [ ] P2 — Keep the job card working when a task's options hold `--log-file`
  Why: with that flag rclone sends its log to the file and nothing to the app, so size, speed, time left, errors and output stay empty for the whole run.
  Evidence: kapitainsky#142 ("Size, Bandwidth and Remaining Time always empty when using --log-file option"). Nothing in `src/` handles the flag (a search for `log-file` in `src/*.cpp` finds no line). The existing P3 "Read a core/command child's exit code when the task logs to its own file" covers the exit code only.
  Touches: `src/job_options.{h,cpp}`, `src/job_widget.cpp`, `src/main_window.cpp`, `tests/rc_route_test.cpp`
  Acceptance: a Copy with `--log-file C:\logs\a b.txt`, written as two words or with `=`, on a task or in the default options, shows live bytes, speed and errors, and the file gains the same log lines, appended to what was there. A file that can't be opened puts one line on the card and the transfer still runs.
  Complexity: M

- [ ] P2 — Honor `--password-command` from the default rclone options when loading remotes
  Why: someone with their own password command in the default options is still asked for the config password at every start.
  Evidence (Code reading): kapitainsky#79. The remotes are listed with the arguments from `GetRcloneConf()` only, which adds `--password-command` for the OS credential store (`src/utils.cpp:391`) and never reads the default options.
  Touches: `src/utils.cpp` (`GetRcloneConf`), `src/main_window.cpp`, `src/transfer_dialog.cpp`, a test in `tests/`
  Acceptance: with an encrypted config, "Use OS credential manager" off and `--password-command` in the default options, remotes load with no password prompt. When the credential manager box is on, its command is the only one passed.
  Complexity: S

- [ ] P2 — Say why the rclone config window didn't open, and use the right flag for `$TERMINAL`
  Why: when the terminal fails to start, or rclone exits with an error inside it, the Config button does nothing the user can see.
  Evidence (Code reading): kapitainsky#239 ("Configure doesn't work", Windows 11), kapitainsky#104 (the window vanished, the cause was an unreadable rclone.conf), kapitainsky#163 and kapitainsky#172. `startDetachedTerminalCommand` (`src/main_window.cpp`) connects only `finished` and acts on exit code 0, and a terminal named by `$TERMINAL` always gets `-e` whatever the table below it says for that terminal.
  Touches: `src/main_window.cpp`, a test in `tests/` for the argument table
  Acceptance: with the rclone path pointing at a missing file, Config shows an error naming the program and the reason. With an unreadable rclone.conf the window stays open showing rclone's error until Enter is pressed. `TERMINAL=gnome-terminal` or `TERMINAL=/usr/bin/kitty` gets its flag from the same table as the built-in list.
  Complexity: M

- [ ] P2 — Let a saved task's source and destination be edited
  Why: after a folder is renamed or moved, the task has to be built again from nothing.
  Evidence (Verified): kapitainsky#143, kapitainsky#87 ("allow editing of source & destination for saved tasks"), kapitainsky#139. The transfer dialog hides the choosers and disables both fields in edit mode, with the comment "changing the dest or src seems to have problems so we will not allow it" (`src/transfer_dialog.cpp:1003`).
  Touches: `src/transfer_dialog.cpp`, `src/main_window.cpp` (`editSelectedTask`), `tests/job_options_store_test.cpp`
  Acceptance: changing either path, the remote name included, saves under the same task id, so its schedule, watch folder and history link stay. The next run and "Copy Command" use the new paths.
  Complexity: M

- [ ] P2 — Duplicate a saved task
  Why: a second task that differs in one field needs every option set by hand again.
  Evidence (Code reading): kapitainsky#143 ("copy that work to another task"), kapitainsky#139 ("clone tasks"). The task menu has no Duplicate entry.
  Touches: `src/main_window.cpp`, `src/list_of_job_options.cpp`, `src/job_options.{h,cpp}`, `tests/job_options_store_test.cpp`
  Acceptance: "Duplicate" in the task menu adds "<name> (copy)" right after the original with every option equal and a new id, selects it, and gives it no system schedule and no active folder watch.
  Complexity: S

- [ ] P2 — Upload several files and folders from one transfer dialog
  Why: the file chooser takes one file, and dropping ten files opens ten dialogs in a row.
  Evidence (Verified): kapitainsky#42 ("Select multiple files in file upload/download mode") and kapitainsky#121. `QFileDialog::getOpenFileName` at `src/transfer_dialog.cpp:877`. Downloads already take a selection through `src/selection_arguments.cpp`.
  Touches: `src/transfer_dialog.{h,cpp}`, `src/item_model.{h,cpp}`, `src/remote_widget.cpp`, `src/selection_arguments.cpp`, `tests/selection_arguments_test.cpp`
  Acceptance: dropping two files and a folder from one local folder opens one dialog that lists three items and starts one job that uploads exactly those three. The file chooser accepts a multiple selection.
  Complexity: M

- [ ] P2 — Share the status bar Limit across all running transfers
  Why: the Limit is handed to each job separately, so three uploads at a limit of 5M use 15M.
  Evidence (Verified): kapitainsky#116 ("Global upload limit"). `GetGlobalBandwidthLimit()` is added to each job's own arguments (`src/job_options.cpp:341-346`). Goes with the existing P2 "Keep live progress for a job with its own speed limit".
  Touches: `src/job_options.cpp`, `src/rc_sync_request.cpp`, `src/rclone_rc_engine.{h,cpp}`, `src/main_window.cpp`, `tests/rc_route_test.cpp`
  Acceptance: with the Limit at 1M and no per-task limit, three local copies running together move 1 MiB/s in total, within 10 percent over 30 seconds. Changing the Limit applies to the running ones within 5 seconds. A task with its own limit keeps it.
  Complexity: M

- [ ] P2 — Catch exclude patterns typed with quotes around them
  Why: a pattern copied from rclone's docs with its quotes matches nothing, so the files it names get uploaded with no warning.
  Evidence (Code reading): kapitainsky#179 ("The exclude option is never being applied to transfers"). Each exclude line goes to `--exclude` as typed (`src/job_options.cpp`).
  Touches: `src/job_options.cpp`, `src/filter_pattern.cpp`, `src/transfer_dialog.cpp`, `src/preferences_dialog.cpp`, `tests/filter_pattern_test.cpp`
  Acceptance: a line wrapped in matching quotes shows "quotes are part of this pattern" under the editor with a button that removes them. After pressing it `"._*"` excludes `._foo` in a dry run. The default excludes in Preferences get the same check.
  Complexity: S

- [ ] P2 — Delete only the selected Google Drive duplicate
  Why: two files can share a name on Google Drive, and deleting one row removes both while the other row stays on screen.
  Evidence (Code reading): kapitainsky#238 ("Duplicates on Google Drive are silently both deleted"). The app warns first, then deletes by path, and the object ID rclone lists isn't kept.
  Touches: `src/lsjson_parser.{h,cpp}`, `src/item_model.{h,cpp}`, `src/remote_widget.cpp`, `tests/remote_path_test.cpp`
  Acceptance: with two files of the same name in one folder, deleting one leaves the other in place, and the view matches a fresh listing. `rclone backend moveid` to a unique name followed by `deletefile` is a candidate route that hasn't been tried on an account.
  Complexity: M

- [ ] P2 — Add Cancel to the New Folder, Rename and Move progress windows
  Why: when rclone stalls, the window blocks the app and its only button is greyed out.
  Evidence (Code reading): kapitainsky#220 ("'Create folder in' (1) confuses, (2) hangs"). `src/progress_dialog.ui` keeps Close disabled until rclone exits, and the windows are modal.
  Touches: `src/progress_dialog.{h,cpp,ui}`, `src/remote_widget.cpp`, `tests/interface_polish_test.cpp`
  Acceptance: while rclone runs the button reads Cancel and is enabled. Pressing it ends that rclone process within 5 seconds, the window reads "Cancelled", and the folder listing refreshes.
  Complexity: S

- [ ] P2 — Hold a running job card's height steady as files come and go
  Why: rows are added and deleted on every stats line, so the cards below move under the mouse.
  Evidence (Code reading): kapitainsky#169 ("Job Widget UI issues when sending multiple small files"). `src/job_widget.cpp` adds a row for each new file and deletes it when the file ends.
  Touches: `src/job_widget.{h,cpp}`, `tests/interface_polish_test.cpp`
  Acceptance: during a run of 200 small files with 4 transfers the card's height never shrinks before the job ends. A finished file's row is reused for the next file, and the rows go away when the job ends.
  Complexity: S

- [ ] P2 — Hand "Send to" files to the window that is already open
  Why: with the app running, Explorer's Send to entry raises the window and drops the files without a word.
  Evidence (Verified): found while checking kapitainsky#214. A second launch writes "raise" to the running copy and returns (`src/main.cpp:508-516`) before `--send-to` is read (`src/main.cpp:536`).
  Touches: `src/main.cpp`, `src/main_window.{h,cpp}`
  Acceptance: with the app open, sending three files from Explorer opens the same upload dialog a cold start does, holding all three paths.
  Complexity: S

### P3

- [ ] P3 — Retry an FTP remote at `/` when its server rejects MLSD
  Why: some NAS FTP servers answer "500 MLSD command not understood" for `ftp:` but list `ftp:/`, and the app has no way to use the second form.
  Evidence (Code reading): kapitainsky#119 (Synology) and kapitainsky#128 (TerraMaster, mounts empty). Not checked against such a server on a current rclone. Today's way round is `disable_mlsd` on the remote.
  Touches: `src/item_model.cpp`, `src/remote_widget.cpp`, `src/main_window.cpp` (`startMount`)
  Acceptance: with a stub rclone that fails `lsjson ftp:` with "500 MLSD command not understood" and answers `lsjson ftp:/`, the tab lists the files, and transfers and mounts from that tab use `ftp:/`. Other errors and other remote types are unchanged.
  Complexity: S

- [ ] P3 — Reorder and sort saved tasks
  Why: tasks stay in the order they were saved, so a long list can't be arranged.
  Evidence (Code reading): kapitainsky#21 ("Sorting Task list and Search box"). The search half exists already.
  Touches: `src/main_window.cpp`, `src/list_of_job_options.{h,cpp}`, `tests/job_options_store_test.cpp`
  Acceptance: a task dragged to a new place stays there after a restart, and "Sort by name" writes that order once. Dragging is off while the filter box holds text.
  Complexity: S

- [ ] P3 — Move files by dragging them to another folder of the same remote
  Why: a drag inside the tree is refused, so a move needs the Move action and a typed path.
  Evidence (Code reading): kapitainsky#28. `src/item_model.cpp` accepts only local file URLs on a drop.
  Touches: `src/item_model.{h,cpp}`, `src/remote_widget.cpp`
  Acceptance: dropping two selected files on a folder in the same tab moves both and refreshes both folders. Dropping a folder on itself or inside itself is refused with a status message, and so is a name that already exists there. A status message offers Undo, which moves them back.
  Complexity: M

- [ ] P3 — Run an action when the last queued job finishes
  Why: people start a long batch at night and want the PC to sleep or shut down when it's done.
  Evidence (Code reading): kapitainsky#80, where one user wrote a separate launcher for this. The post-run command is per task only.
  Touches: `src/main_window.cpp`, a new `src/queue_finished_action.{h,cpp}`
  Acceptance: a "When everything finishes" menu on the Jobs tab offers Nothing, Quit, Sleep, Shut down and Run command. The choice fires once, when no job runs and the staging queue is empty, then returns to Nothing. A 60-second countdown with a Cancel button is shown before Sleep and Shut down. Mounts don't count as running jobs.
  Complexity: M

- [ ] P3 — Show the clock time a job will finish
  Why: with several long jobs, the time of day is easier to plan around than "3h12m".
  Evidence (Code reading): kapitainsky#112 ("ETA field in transfers"). The card shows a duration only.
  Touches: `src/job_stats.{h,cpp}`, `src/job_widget.cpp`, `src/rc_job_widget.cpp`, `tests/rc_job_widget_test.cpp`
  Acceptance: a job with 3h12m left at 2:00 PM shows "3h12m (5:12 PM)" in the system's own time format, with the weekday added when it ends on another day, and nothing in brackets while rclone gives no estimate.
  Complexity: S

- [ ] P3 — Split the transfer totals into uploaded and downloaded, with a session figure and a reset
  Why: providers cap uploads and downloads separately, and today's total mixes them and can't be cleared.
  Evidence (Code reading): kapitainsky#111. The app keeps one `Stats/totalBytes`.
  Touches: `src/main_window.cpp`, `src/job_history.{h,cpp}`, `tests/job_history_test.cpp`
  Acceptance: after a 10 MB upload and a 4 MB download the status bar reads 10 MB up and 4 MB down for the session. Its tooltip gives the all-time pair and the date counting began, and its menu has "Reset totals". Remote to remote jobs count as both.
  Complexity: S

- [ ] P3 — Group remotes under named headings
  Why: a config with dozens of remotes is one flat list.
  Evidence (Code reading): kapitainsky#19 ("Multiple Config Files and Remotes arrangement"). The config-file half exists already.
  Touches: `src/main_window.{h,cpp,ui}`, `tests/remotes_list_test.cpp`
  Acceptance: "Move to group" in a remote's menu puts it under that heading, and headings collapse. The layout survives a restart and a refresh, is kept per config file and never writes to rclone.conf. The filter box searches collapsed groups too.
  Complexity: M

- [ ] P3 — Add "Retry failed" and "Clear finished" to the Jobs tab
  Why: after a batch, every card has to be retried or closed one by one.
  Evidence (Code reading): kapitainsky#118 ("Restart Jobs") and a commenter in kapitainsky#139. Retry and close exist per card only.
  Touches: `src/main_window.{ui,cpp}`, `src/job_widget.{h,cpp}`, `src/rc_job_widget.{h,cpp}`
  Acceptance: with two failed, one finished and one running job, "Retry failed" starts both failed ones within the concurrent-transfer cap, and "Clear finished" removes the successful card only. Each button is disabled when it has nothing to do.
  Complexity: S

- [ ] P3 — Let an open output box fill the free height of the Jobs tab
  Why: reading `-vv` output happens in about a third of the window while the rest stays empty.
  Evidence (Code reading): kapitainsky#108 ("a bigger "show output" ?") and a commenter in kapitainsky#139.
  Touches: `src/main_window.cpp`, `src/job_widget.cpp`, `src/rc_job_widget.cpp`
  Acceptance: in a 1000 px tall window with one card, opening its output leaves under 40 px empty below it. With three cards open, each output keeps at least 150 px and the tab scrolls.
  Complexity: S

- [ ] P3 — Sort "Shared with me" by the date each file was shared
  Why: new shared files are hard to find when the only date is the last edit.
  Evidence (Code reading): kapitainsky#122 asks for last opened, which rclone doesn't report. rclone has `--drive-use-shared-date`, and the app doesn't use it.
  Touches: `src/item_model.cpp`, `src/remote_widget.cpp`
  Acceptance: a "Show shared date" toggle on a Drive remote in shared mode adds the flag to that tab's listing calls only and renames the column to "Shared". Transfers started from the tab don't carry the flag.
  Complexity: S

- [ ] P3 — Leave the macOS Dock icon to the app bundle
  Why: setting the icon in code replaces a custom icon a user gave the app.
  Evidence (Code reading): kapitainsky#186. `src/main.cpp` calls `app.setWindowIcon` with no platform check. Not tested on a Mac.
  Touches: `src/main.cpp`
  Acceptance: on macOS an icon pasted into the app's Get Info window stays in the Dock while the app runs. Windows and Linux windows keep their icon.
  Complexity: S

- [ ] P3 — Quit without asking about running jobs
  Why: the prompt appears on every quit while a mount is up, and some users want to turn it off.
  Evidence (Code reading): kapitainsky#218. The close handler always shows "Stop and Quit / Keep Running" when a job is running.
  Touches: `src/main_window.cpp`, `src/preferences_dialog.{ui,cpp}`, `tests/preferences_layout_test.cpp`
  Acceptance: a preference, off by default, makes Quit stop the jobs and exit with no prompt. Stopped jobs are in job history as cancelled at the next start. A mount with uploads still waiting keeps its existing unmount warning.
  Complexity: S

- [ ] P3 — Export and import saved tasks
  Why: there is no way in the app to carry tasks to another computer or keep them through a reset.
  Evidence (Code reading): kapitainsky#176 and kapitainsky#157. Backup Config copies only `rclone.conf`, and the script export handles one task.
  Touches: `src/list_of_job_options.{h,cpp}`, `src/job_options_store.cpp`, `src/main_window.cpp`, `tests/job_options_store_test.cpp`
  Acceptance: Export writes the selected tasks, or all of them, to one JSON file and leaves out any saved secret. Import adds them beside the existing ones without replacing any. A task whose remote isn't configured here is listed with a choice of local remote to use.
  Complexity: M

- [ ] P3 — Hide chosen remotes from the Remotes list
  Why: remotes that only feed a union, a combine or an alias clutter the list, and the existing option hides crypt sources only.
  Evidence (Code reading): kapitainsky#178 ("Hidden Remotes").
  Touches: `src/main_window.{h,cpp}`, `src/preferences_dialog.{ui,cpp}`, `tests/remotes_list_test.cpp`
  Acceptance: right-clicking a remote offers "Hide from list". Hidden remotes stay hidden after a restart and still work as sources for other remotes. The existing hidden-remotes notice counts them and offers "Show hidden".
  Complexity: S

- [ ] P3 — Add "Check for updates" to the Help menu
  Why: the check runs once a day at start, so someone who turned it off or pressed Later has no way to ask.
  Evidence (Code reading): kapitainsky#195. Related: P3 "Add an in-app update path for the application itself".
  Touches: `src/main_window.{h,cpp,ui}`
  Acceptance: Help > Check for updates checks at once whatever the daily limit or preference says, and reports "up to date", the newer version with its download button, or the network error.
  Complexity: S
