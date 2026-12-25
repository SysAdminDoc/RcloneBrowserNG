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

- [ ] P2 — Word a Dropbox or Koofr `--suffix` replace as a delete
  Why: on a remote that can't set a file's time without deleting it (backend/dropbox and backend/koofr return ErrorCantSetModTimeWithoutDelete), equal() removes the old file when `--backup-dir` is empty (fs/operations/operations.go:338-348, v1.76.0) instead of renaming it to the `--suffix` name, and that remove isn't counted against the caps. The summary says the old copy moves into the backup and warns about a cap it can't reach.
  Evidence: `src/sync_preview.cpp` NoDeleteDetail and CapWarnings treat every re-upload under a backup the same way; read in the source, not measured (no Dropbox or Koofr account).
  Touches: `src/sync_preview.{h,cpp}`, `tests/sync_preview_test.cpp`
  Acceptance: measured first on a Dropbox or Koofr remote with `--suffix .old` and a file whose time differs; the summary says the old copy is removed, not backed up, and gives no cap warning for it, as a fixture row.
  Complexity: S

- [ ] P2 — Retrofit `tr()` across the UI and generate an English translation template
  Why: `QTranslator` is loaded and `LinguistTools` is found, but there are two `tr()` calls in hand-written code, so the i18n scaffolding has nothing to translate; both live competitors ship eight and thirty languages. The Weblate enrolment recorded in Roadmap_Blocked.md blocks translator onboarding, not the retrofit itself.
  Evidence: `src/main_window.cpp:2709-2710` are the only `tr()` calls in `src/`; `src/main.cpp:43-54` loads translations from a `translations/` directory that does not exist; `src/CMakeLists.txt:31` finds `LinguistTools` as an optional component with no `lupdate`/`lrelease` target.
  Touches: every `src/*.cpp` with user-visible strings, `src/CMakeLists.txt`, new `translations/rclonebrowser_en.ts`, `src/resources.qrc`
  Acceptance: all `QMessageBox` text, `setText`/`setToolTip`/`setAccessibleName` literals and status strings are wrapped in `tr()`; `qt_add_translations` (or `lupdate`/`lrelease` targets) regenerates `translations/rclonebrowser_en.ts`; the generated `.qm` is embedded via `resources.qrc` and loads at startup; a test asserts the `.ts` contains more than 400 source strings.
  Complexity: L

- [ ] P3 — Give Linux and macOS mounts the rc endpoint Windows mounts have
  Why: a mount card's cache line (uploads waiting, cache size) and its Refresh listing button read the mount's rc, and only a Windows mount is started with one, so on Linux and macOS the card has neither and unmounting can't warn about uploads still waiting.
  Evidence: `MainWindow::launchMount` adds `--rc --rc-addr` and the per-mount rc login only under `Q_OS_WIN32`; `MountWidget` builds the cache line only when it has an rc address; `MountWidget::cancel` asks `confirmNoPendingVfsUploads` only on Windows.
  Touches: `src/main_window.cpp`, `src/mount_widget.cpp`
  Acceptance: a FUSE mount on Linux and an nfsmount or FUSE mount on macOS start with the same random rc login and port as Windows, their cards show the cache line and Refresh listing, and unmounting one with uploads waiting asks first; checked on a Linux and a macOS machine.
  Complexity: S

- [ ] P2 — Build the remote-creation form from `config/providers` instead of handing off to a terminal
  Why: the dialog already fetches the full provider schema and then throws it away, telling the user it will open rclone's interactive setup in a terminal — which is the single largest source of friction for anyone who came to a GUI to avoid the CLI, and it is the reason `rclone config` needs a working terminal emulator at all.
  Evidence: `src/main_window.cpp:2330-2334` runs `rclone rc --loopback config/providers`; `showCreateRemoteDialog` (from `src/main_window.cpp:2339`) uses it only for the provider list and description. `fs/registry.go` in the rclone tree shows `fs.Option` marshalling `Type`, `DefaultStr`, `ValueStr` next to `Required`, `Advanced`, `Exclusive`, `Sensitive`, `IsPassword` and `Examples`; `fs/backend_config.go` documents `MatchProvider` (comma-separated list, leading `!` negates, blank matches all). Multi-step and OAuth backends are drivable through `rclone config create --non-interactive` then `rclone config update --continue --state <s> --result <r>`, with a reference loop in rclone's `bin/config.py`.
  Touches: `src/remote_provider.{h,cpp}`, `src/main_window.cpp`, new `src/provider_form.{h,cpp}`, `CMakeLists.txt`, new `tests/provider_form_test.cpp`
  Acceptance: choosing a provider renders a form generated from its options, with the widget picked by `Type`, advanced options on a second tab, `Exclusive` options as a closed combo of `Examples`, `Sensitive` and `IsPassword` fields masked and excluded from the copy-command output, and options filtered by `MatchProvider` against the selected provider variant; simple backends (local, alias, crypt, S3, SFTP, WebDAV) are created entirely in-app; backends that need OAuth or extra steps fall into the `--continue` state loop and surface each question in the same form, still opening a browser for OAuth; the terminal handoff remains as the explicit fallback; a test drives the form against a recorded `config/providers` payload and asserts widget type, visibility and masking per option.
  Complexity: L

- [ ] P2 — Show what a finished sync, copy or move changed
  Why: after a run the job card gives counts but not which files were added, replaced or deleted, which a per-run report in Rclone Manager v0.3.6 and a forum request both cover.
  Evidence (Verified): `rclone sync --combined FILE` writes one line per file marked `=`, `-`, `+`, `*` or `!` (rclone_sync.md at v1.76.0); rclone 1.76.0 added report parameters (`combined`, `missingOnSrc`, `missingOnDst`, `match`, `differ`, `error`, `destAfter`) to `sync/sync`, `sync/copy` and `sync/move`; `src/folder_compare.cpp:315` already reads `check --combined -` output; Rclone Manager v0.3.6 File Report; forum.rclone.org topic 53728.
  Touches: `src/job_options.cpp`, `src/rc_sync_request.cpp`, `src/job_widget.cpp`, `src/rc_job_widget.cpp`, `src/job_history.cpp`, `src/folder_compare.cpp` (share the parser), new `tests/run_report_test.cpp`
  Acceptance: each sync, copy or move keeps a report in the app data folder (CLI `--combined`, rc `combined` on rclone 1.76.0 and later); the job card's "Changes" view lists added, replaced, deleted and failed files with a filter; reports are pruned with job history; with an older rc daemon the view says the report needs rclone 1.76.0.
  Complexity: M

### P3

- [ ] P3 — Finish the deletion preview's config-section and folder-move cases
  Why: three cases are still off after the preview learned to read config sections. On a remote daemon a delete cap in a remote's section still ends the check early. A cap that exists only in a section doesn't start the Copy or Move check at all. A Move between two remotes or aliases on one local drive can still warn about a cap when rclone would do it as one folder move.
  Evidence: `src/transfer_dialog.cpp` acceptWithDeletionPreview reads `givenCaps` from EffectiveArguments without the config dump, which only arrives in DryRunCheck::RunWithConfig's callback. The folder-move test in `src/sync_preview.cpp` only treats a plain local path as one drive.
  Touches: `src/transfer_dialog.cpp`, `src/sync_preview.{h,cpp}`, `src/dry_run_check.{h,cpp}`, `tests/sync_preview_test.cpp`, `tests/accessibility_smoke_test.cpp`
  Acceptance: measured first on v1.76.1. A Copy to a remote whose section holds `global.max_delete = 0` runs the check and warns. With a remote daemon the same section's cap comes from its config/dump and the check lists every delete. A Move from alias `a:` to alias `b:` on one local drive into a missing folder runs with no cap warning.
  Complexity: M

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

## Research-Driven Additions (2026-12-24)

Added 2026-12-24 from the research pass now in RESEARCH.md. Items above this section are unchanged.

### P0

### P1

### P2

### P3

### Notes on existing items (2026-12-24)

- P2 "Build the remote-creation form from `config/providers`": rclone#10651 (opened 2026-12-17) reports that `config/create` deletes an existing remote when creation fails, on v1.77.0-DEV. rclone 1.76.1 keeps a token passed to `config create`/`config update`, and rclone master refuses Exec options over `config/create` and `config/update` (commit 1170dcf969).
- P2 "Show what a finished sync, copy or move changed": rclone's v1.76.1 rc docs say that when an operation fails, its reports are only available if it ran with `_async`, as part of the job output.

## Research-Driven Additions (2026-12-25)

Added 2026-12-25 from a read of every open issue and pull request on the classic tracker (kapitainsky/RcloneBrowser, 129 issues and 10 pull requests) against this code. Items above this section are unchanged. "Verified" means the cited code was read at the lines named. "Code reading" means the behaviour follows from the code and wasn't reproduced in a running build. Line numbers are from 864b125.

### P1

### P2

- [ ] P2 — Delete only the selected Google Drive duplicate
  Why: two files can share a name on Google Drive, and deleting one row removes both while the other row stays on screen.
  Evidence (Code reading): kapitainsky#238 ("Duplicates on Google Drive are silently both deleted"). The app warns first, then deletes by path, and the object ID rclone lists isn't kept.
  Touches: `src/lsjson_parser.{h,cpp}`, `src/item_model.{h,cpp}`, `src/remote_widget.cpp`, `tests/remote_path_test.cpp`
  Acceptance: with two files of the same name in one folder, deleting one leaves the other in place, and the view matches a fresh listing. `rclone backend moveid` to a unique name followed by `deletefile` is a candidate route that hasn't been tried on an account.
  Complexity: M

### P3

- [ ] P3 — Send bisync's own flags as sync/bisync parameters
  Why: any bisync flag (`--resync`, `--recover`, `--resilient`, `--workdir` and the rest) sends the run to core/command, which shows no live progress. rclone 1.76.1's sync/bisync takes them as top-level parameters (cmd/bisync/rc.go: resync, recover, resilient, workdir, checkAccess, maxLock and more). Taking `--recover` natively would also let a stopped bisync roll back to its `-old` listings when an earlier normal run saved them.
  Evidence: `src/rc_sync_request.cpp` (bisync branch, "No bisync flag maps onto rc today"); rclone v1.76.1 cmd/bisync/rc.go.
  Touches: `src/rc_sync_request.cpp`, `tests/rc_sync_request_test.cpp`, `tests/rc_route_test.cpp`
  Acceptance: `bisync --resync a b` and `bisync --recover a b` start on sync/bisync with those parameters in a real-rcd row, and a flag sync/bisync doesn't take still goes to core/command.
  Complexity: M

