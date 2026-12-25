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

### P3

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

## Research-Driven Additions (2026-12-25)

Added 2026-12-25 from a read of every open issue and pull request on the classic tracker (kapitainsky/RcloneBrowser, 129 issues and 10 pull requests) against this code. Items above this section are unchanged. "Verified" means the cited code was read at the lines named. "Code reading" means the behaviour follows from the code and wasn't reproduced in a running build. Line numbers are from 864b125.

### P1

### P2

### P3

- [ ] P2 — Answer rclone's follow-up questions in the remote form
  Why: when config/create comes back with a State and an Option (Drive's `client_id_warning`, any sign-in step), the form deletes the half-made section and sends you to the terminal, so Drive, OneDrive and Dropbox still need one.
  Evidence: measured on rclone 1.76.1 (2026-12-25): a Drive create answers State `client_id_warning` and leaves a half-made section behind. `src/provider_form.cpp` handles that answer by cleaning up and offering the terminal.
  Touches: `src/provider_form.{h,cpp}`, `src/main_window.cpp`, `tests/provider_form_test.cpp`
  Acceptance: the form drives the State/result exchange with `continue`, the browser sign-in included, and a Drive remote can be made from the form with nothing left half-made if it's cancelled.
  Complexity: L

- [ ] P3 — Widen the remote form past six types
  Why: `ProviderFormSupported` only allows alias, crypt, local, s3, sftp and webdav, so every other type still opens a terminal.
  Evidence: `src/provider_form.cpp` ProviderFormSupported.
  Touches: `src/provider_form.cpp`, `tests/provider_form_test.cpp`
  Acceptance: B2, Azure Blob, FTP, SMB and HTTP open the form, and on rclone 1.77 options marked Exec are left out and creates still go through.
  Complexity: S

- [ ] P3 — Show the matching `rclone config create` command in the form, secrets left out
  Why: lets you copy a remote's setup into a script without a password ever landing on a command line or in a log.
  Touches: `src/provider_form.{h,cpp}`, `tests/provider_form_test.cpp`
  Acceptance: the form shows the command for what's filled in, with every password and secret field replaced by a placeholder, and a test checks that no secret value appears in it.
  Complexity: S

- [ ] P3 — List the changes of a run sent to a separate rclone
  Why: a run that goes to core/command (a flag the native call doesn't take) sends no combined report back, so its card only explains why there's no Changes list.
  Evidence: `src/rc_job_widget.cpp` offerChanges; core/command returns the child's output only.
  Touches: `src/rclone_rc_engine.cpp`, `src/rc_job_widget.cpp`, `tests/rc_route_test.cpp`
  Acceptance: on a local daemon the child gets `--combined=<path>` in the reports folder and its card offers Changes like a native run. A remote daemon keeps the note, since that file would need reading back over rc.
  Complexity: S

