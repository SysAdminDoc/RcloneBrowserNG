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

### P3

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

- [ ] P2 — Find why a process's first rcd misses the 30 second start
  Why: the first rclone daemon a test process starts often misses the engine's 30 second start ("rclone rcd did not become ready"), and later ones in the same process are fine. The app starts its own daemon the same way, so a user's first transfer may wait or fail the same way.
  Evidence: seen in rc_route_test, rc_job_widget_test and remote_daemon_test runs on 2026-12-25 whenever a real-rcd function ran first in its process; each passed behind a quick function.
  Touches: `src/rclone_rc_engine.cpp`, `src/remote_daemon.cpp`, `tests/rc_route_test.cpp`
  Acceptance: the first `rc/noopauth` request in a fresh process is timed against a second one, the slow step is named (rclone's start, the first network request's proxy lookup, or something else), and a real-rcd function run first in its process passes.
  Complexity: S

- [ ] P3 — Offer the remote form on a remote daemon
  Why: the form is local-only, because a browser sign-in would open on the daemon's machine. Answering No to `config_is_local` leads to the token question that `rclone authorize` on this PC can answer.
  Evidence: measured on rclone 1.76.1 (2026-12-25): OneDrive and Dropbox start at `config_is_local`, Drive reaches it after the client ID questions, and nothing touches the network before it's answered.
  Touches: `src/provider_form.{h,cpp}`, `src/main_window.cpp`, `tests/rc_route_test.cpp`
  Acceptance: on a remote daemon the form makes an S3 remote, and with a token pasted from `rclone authorize` on this PC, a Drive remote.
  Complexity: M

- [ ] P3 — Open the form for the other sign-in backends
  Why: Box, pCloud, Google Photos and the other backends that use rclone's shared sign-in steps still open a terminal.
  Touches: `src/provider_form.cpp`, `tests/provider_form_test.cpp`
  Acceptance: each one's first question is measured on the current rclone, and a live sign-in passes for at least one.
  Complexity: S

