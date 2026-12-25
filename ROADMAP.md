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

- [ ] P3 — Run `rclone authorize` from the setup window
  Why: with an rclone on another computer, a sign-in asks you to run `rclone authorize` on a computer with a browser and paste what it prints. The window could run it on this PC and fill in the token.
  Evidence: `src/provider_form.cpp` shows the `rclone authorize` line for the `config_token` question; measured on rclone 1.76.1 (2026-12-25) that a pasted JSON token or the printed block is taken with no network call.
  Touches: `src/provider_form.{h,cpp}`, `tests/provider_form_test.cpp`
  Acceptance: the window offers to run the shown command with this PC's rclone, fills the token in from its output when it finishes, and never logs the token; a test drives it with a stub rclone that prints a token block.
  Complexity: S

- [ ] P3 — Set up Jottacloud and Mail.ru in the form
  Why: Jottacloud's login choices and Mail.ru's setup still open the terminal.
  Evidence: measured on rclone 1.76.1 (2026-12-25): Jottacloud starts with its own login choices, and Mail.ru finishes at once with no sign-in step.
  Touches: `src/provider_form.cpp`, `tests/provider_form_test.cpp`
  Acceptance: each one's steps are measured on the current rclone and handled in the form, with a provider_form_test row for each.
  Complexity: S

