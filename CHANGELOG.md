# Change Log
## [Unreleased]
### Features
-   ADDED: Screen readers hear when a job starts, finishes or fails, by name ("Copy to backup: Completed"), and how far it's got at 25, 50 and 75 percent. The job cards used to change without saying anything. Built with Qt older than 6.8, the same text goes into the status button's description instead
-   ADDED: The output pane lists each file as it finishes on a transfer the daemon runs natively, the way a run in its own rclone always did: `photo.jpg: Copied (2.1MiB)`, `old.txt: Deleted (5B)`, or the error for a file that failed. Those runs used to show the start line and nothing else until the end. The same lines go into the job's history entry (#23)
-   ADDED: macOS follows the system's light and dark appearance, live. App-owned surfaces, the output panes, the status bar and the remote icons switch with it, and the native controls stay native. Thanks to @Gamnn for the pull request (#24)
-   ADDED: Duplicate in a saved task's right-click menu. The copy lands right after the original as "<name> (copy)" with every option the same, and it has no schedule or folder watch until you give it one. Asked for on the original Rclone Browser (kapitainsky/RcloneBrowser#143 and #139)
-   ADDED: A saved task's source and destination can be changed when you edit it, the remote name included, and the folder button on the local side picks a new folder. The task stays the same task, so its schedule, folder watch and history carry on with the new paths. Asked for on the original Rclone Browser (kapitainsky/RcloneBrowser#87, #143 and #139)
-   ADDED: A job's time left also gives the clock time it ends, like `3h12m0s (5:12 PM)` in your system's time format, with the weekday when it ends on another day. Jobs run on the rclone daemon show a time left now too. Theirs stayed blank. Asked for on the original Rclone Browser (kapitainsky/RcloneBrowser#112)
-   ADDED: Remotes can sit under named headings in the Remotes list. Right-click a remote and pick Move to Group, then click a heading to fold or unfold it. Groups are kept per config file and survive a restart and a refresh, rclone.conf isn't touched, and the filter box still finds remotes in a folded group. Asked for on the original Rclone Browser (kapitainsky/RcloneBrowser#19)
-   ADDED: Drag files and folders onto another folder in the same tab to move them there. Both folders refresh, and an Undo button under the list moves them back for the next 20 seconds. A folder dropped into itself, or onto a folder that already has something by that name, stays put and the tab says why. From kapitainsky/RcloneBrowser#28
-   ADDED: The computer stays awake while transfers run, so a laptop doesn't fall asleep halfway through a sync. It's on by default and lets go when the last transfer ends. Mounts alone don't hold it, and the screen can still turn off. Turn it off in Preferences with "Keep the computer awake while transfers run"
-   ADDED: Preview works with a remote rclone too, when it's rclone 1.76.0 or newer. Images and text up to 2 MB come over the API, and a bigger file says it's over the limit
-   ADDED: Start at login, under Preferences > Interface. It starts the app in the tray when you log in (the Run key on Windows, a LaunchAgent on macOS, an autostart entry on Linux), so auto-mounts come back after a restart. A copy that was moved fixes its own entry the next time it opens, and a portable copy or an AppImage registers itself. An auto-mount that fails while the app sits in the tray now shows a tray message naming the remote and rclone's last line instead of a dialog nobody sees. Asked for on the original Rclone Browser (kapitainsky/RcloneBrowser#250)
-   ADDED: Several files and folders dropped together from one folder, or picked together in the upload file chooser, open one upload dialog and go up as one transfer. The dialog lists what was picked. Items from different folders still get a dialog each. Asked for on the original Rclone Browser (kapitainsky/RcloneBrowser#42 and #121)
-   ADDED: A "When everything finishes" menu on the Jobs tab: Nothing, Quit, Sleep, Shut down or Run command. It fires once, when the last transfer ends and none are waiting for a slot, then goes back to Nothing. Sleep and Shut down count down for a minute first, with a Cancel button. Mounts and streams don't count as running. Asked for on the original Rclone Browser (kapitainsky/RcloneBrowser#80)
-   ADDED: Export and Import on the Tasks tab. Export saves the selected tasks, or all of them, to a JSON file without saved secrets (webhook and heartbeat URLs, pre and post commands). Import adds the tasks beside the ones you have, and when a task uses a remote that isn't configured here you pick which of your remotes it should use. Asked for on the original Rclone Browser (kapitainsky/RcloneBrowser#176 and #157)
-   ADDED: A "Shared date" box next to Shared on Google Drive tabs. With both ticked, the date column shows when each item was shared with you, so new shares sort to the top. Only the tab's listing uses it, transfers don't. Asked for on the original Rclone Browser (kapitainsky/RcloneBrowser#122)
-   ADDED: The status bar splits transfer totals into uploaded and downloaded for this session. Hover it for the all-time pair and the day counting began, or right-click it to reset the totals. A remote to remote job counts on both sides. Asked for on the original Rclone Browser (kapitainsky/RcloneBrowser#111)
-   CHANGED: An open output box on a job card now fills the free height of the Jobs tab, so `-vv` output isn't squeezed into a third of the window. With several open, each keeps room for about ten lines and the tab scrolls. Asked for on the original Rclone Browser (kapitainsky/RcloneBrowser#108)
-   ADDED: Retry failed and Clear finished at the top of the Jobs tab. Retry failed starts every failed transfer again, within the concurrent transfer limit, and closes its old card. Clear finished closes the cards of transfers that went through without errors. Cancelled runs, running ones, mounts and streams are left alone, and each button stays greyed out until it has something to do. Asked for on the original Rclone Browser (kapitainsky/RcloneBrowser#118 and #139)
-   ADDED: Hide from List in a remote's right-click menu, for remotes that only feed a union, combine, alias or crypt remote. They stay hidden after a restart, each config file keeps its own list, and they still work inside the remotes that use them. The note above the list counts them and has a Show hidden link. Asked for on the original Rclone Browser (kapitainsky/RcloneBrowser#178)
-   ADDED: Saved tasks can be dragged into any order on the Tasks tab, and the order is kept after a restart. Sort by Name puts them in name order once. Dragging is off while the filter box has text. Asked for on the original Rclone Browser (kapitainsky/RcloneBrowser#21)
-   ADDED: "Quit without asking about running jobs" in Preferences, on the Transfers tab. It's off by default. With it on, Quit stops running transfers, mounts and streams without the question, and a mount with uploads still waiting keeps its warning. Asked for on the original Rclone Browser (kapitainsky/RcloneBrowser#218)
-   ADDED: Help > Check for Updates looks for a newer release right away, even with the daily check turned off or already done today, and says whether you're up to date, offers the download, or names the network error. Asked for on the original Rclone Browser (kapitainsky/RcloneBrowser#195)
-   ADDED: An Efficiency section on the transfer dialog's Transfer tab. It can check every file before the first one starts, move renamed files on the destination instead of sending them again (Sync), pick the order files go in, stop after a set time or amount of data (and say whether running files finish first), change the partial file suffix, or write files in place. Saved tasks keep these, and Copy Command includes them. The dialog won't start a run with a time or data limit rclone would refuse.
-   ADDED: A "Preserve metadata" option on the transfer dialog's Transfer tab sends `--metadata`, so permissions, owner and extra timestamps come across on backends that keep them. It's only enabled once rclone says the source can read metadata and the destination can write it, and saved tasks remember it.
-   ADDED: A saved Copy or Sync task can go to more than one destination. List the others under "Also to" in the transfer dialog and each one runs as its own job with the same source and options, with its own card and history row. Scheduled runs go through them in order, and Copy Command and Export as script include every destination. A task file that uses this is saved in a newer format, which older versions won't open.
-   ADDED: On Windows the mount dialog can mount a remote as a network drive, offers the drive letters nothing is using yet, and sets the label Explorer shows for the drive. Some programs only treat a drive as a share when it's a network drive. A network drive needs a drive letter, so the dialog won't mount one on a folder. Asked for on the original Rclone Browser (kapitainsky/RcloneBrowser#210).
-   ADDED: A Windows mount card's details show what's still waiting to upload and how big the VFS cache is, read again every 10 seconds while the details are open, and a Refresh listing button re-reads every folder of the remote so a big folder opens fast the first time. The warning before unmounting with uploads waiting gives the same numbers (mmozeiko#132).
-   ADDED: The Remotes page names any Google Drive remote that still uses rclone's shared client ID, which Google is retiring during 2026, and links rclone's guide to making your own. A remote with its own client ID, a service account or env_auth isn't listed.
-   ADDED: Download rclone in Preferences, next to the rclone path. It runs the same checked download as the startup offer and fills in the path, so after "Not now" you no longer have to restart the app to get it.
-   ADDED: The Job History window can remove the selected run or clear them all, right away. Remove keeps any run that another copy of the app or a scheduled task added while the window was open.
-   ADDED: `--help` lists the app's command line options. An unknown option prints that list and exits with an error instead of opening the window, so a scheduled task with a typo no longer fails without a word.
-   ADDED: Stop All Jobs and Unmount All in the tray menu. Both act right away and a tray message says how it went. A mount that's still uploading stays up, and the message names it.
-   ADDED: Mounting on Windows without WinFsp offers to install it. The app downloads the current release from WinFsp's GitHub, checks who signed it, runs the installer and then mounts.

-   ADDED: After you stop a bisync running on the daemon, or rclone aborts one and asks for `--resync`, its card now explains why and offers a Resync button.
-   ADDED: New Remote sets up local, alias, crypt, S3, B2, Azure Blob, SFTP, FTP, SMB, WebDAV and HTTP remotes in a form built from rclone's own option list, with the advanced options on a second tab. So do the types that sign in through rclone (Google Drive, OneDrive, Dropbox, Box, pCloud, Google Photos, Google Cloud Storage, HiDrive, Huawei Drive, kDrive, premiumize.me, Put.io, ShareFile, Yandex Disk and Zoho): the window asks rclone's own setup questions, browser sign-in included, and cancelling partway leaves no half-made remote in your config. Other types still open rclone's setup in a terminal, and the form has a button for that. A name that's already taken is refused instead of replacing that remote. Under the form is the matching `rclone config create` command with a Copy button, with passwords and other private values shown as placeholders like `<pass>`.
-   ADDED: After a bisync that hit conflicts, the job card offers Review conflicts. It shows both versions with size, date and hash, and lets you keep one side's version or both.
-   ADDED: A finished sync, copy or move offers Changes, a list of the files it added, replaced, deleted or couldn't transfer, with filters. The list stays with the job history and goes when its row does.
-   ADDED: A Preferences switch runs a remote rclone's transfers as separate processes, so `global.` options set in that machine's environment apply too.
-   CHANGED: Bisync's own options, such as `--resync`, `--recover`, `--workdir` and `--conflict-resolve`, go straight to rclone's bisync call, so those runs stay on the app's daemon with live progress. Options that call doesn't take, like `--localtime`, still run as a command.
-   ADDED: Mount cards on Linux and macOS show what's still waiting to upload and how big the VFS cache is, have the Refresh listing button, and warn before unmounting with uploads waiting, like Windows.
-   ADDED: A sync, copy or move that runs as a separate rclone on this PC offers Changes too, with the same list of added, replaced, deleted and failed files as any other run.
-   ADDED: Help > Check for Updates can download the new version for you. It checks the file against the release's SHA256SUMS, then opens the installer, shows the portable zip, opens the Mac disk image or replaces the AppImage. A file that fails the check is thrown away.
-   ADDED: New Remote works with an rclone on another computer too. The form uses that rclone's own list of types and saves the remote in its config, and a sign-in asks you to paste a token from `rclone authorize`.
-   CHANGED: Starting the app's own rclone is about half a second quicker. It's reached at 127.0.0.1 now, without asking Windows for a proxy first, so a slow "Automatically detect settings" search can't hold it up.
### Security
-   SECURITY: Serving a folder now stays on this computer, asks for a generated login and is read-only unless you change it. DLNA has no login and still reaches your network, and its card says so.
-   SECURITY: The remote control login no longer shows up on rclone's command line or in a copied mount command.
-   SECURITY: The app no longer uses HTTP/2, which keeps a Qt memory bug (CVE-2026-134946) out of reach.
-   SECURITY: rclone 1.76.0 now gets the security warning. rclone 1.76.1 fixed 13 advisories that all affect 1.76.0, and the warning names the three that touch what this app does: serving a local folder over WebDAV or FTP, serve s3, and Seafile or Gofile remotes.
-   SECURITY: The WinFsp warning asks for the stable WinFsp 2026 (2.2.26323), which has one more security fix than 2026 Beta5.

### Bug Fixes
-   FIXED: A running serve now has a card in the Jobs tab with its address, its login and a Stop button.
-   FIXED: Transfers no longer fail when rclone needs more than five seconds to start.
-   FIXED: Using rclone 1.77 on another computer works for transfers, previews and the deletion check. A run that needs `--rc-enable-command` there now tells you so.
-   FIXED: Exit code 11 now reads "Error limit reached".
-   FIXED: On macOS 26 every fuse-t mount asked for fuse-t's FSKit backend, which only works after you turn its extension on by hand. The app now asks for it only when the extension is on. Otherwise the mount uses fuse-t's usual backend and its card says how to turn FSKit on
-   FIXED: Saving a file opened with Open/Edit while its version check was still on screen could start a second check and ask the overwrite question twice. A save that lands during a check now waits for it
-   FIXED: The Copy Command icon on the Tasks bar was a pale page that nearly vanished on a light button. It's now a two-page copy icon in the accent color, readable in both themes
-   FIXED: The remote browser's buttons used a mix of the system's icons, and Size, Tree, Export and Filter showed file-dialog view icons that said nothing about what they do. Every button now has its own icon in one style and the accent color, and each stands out against the button in light and dark themes
-   FIXED: An FTP remote on some NAS servers (Synology, TerraMaster) opened empty because the server answers "500 MLSD command not understood" for the login folder. The tab now lists the server from `/` when that happens, and transfers and mounts from it use the same paths. First reported on the original Rclone Browser (kapitainsky/RcloneBrowser#119 and #128)
-   FIXED: On macOS the app set its own Dock icon while running, over one you gave it in Get Info. The Dock now shows the app bundle's icon. First reported on the original Rclone Browser (kapitainsky/RcloneBrowser#186)
-   FIXED: Transfers stopped by quitting the app were missing from the job history. They're recorded now as "Stopped when the app quit"
-   FIXED: The daily update check never offered a new version. GitHub names releases like `v2.2.1`, and the `v` made every release read as older than the app
-   FIXED: Copied and exported rclone commands are quoted for the shell they go to. Only arguments with a space or a double quote used to get quotes, so a path or filter holding `&`, `%`, `$` or `'` went out bare, `remote:R&D` reached `sh` as `remote:R`, and a Windows path ending in a backslash swallowed its closing quote. On Windows the Copy buttons write for the Command Prompt and their tooltip says so. An exported `.bat` writes `%` as `%%`, a `.ps1` runs rclone with `& '...' --%` so PowerShell passes the arguments along untouched, and a `.sh` uses single quotes. Each form was checked by running it through the real shell. First reported on the original Rclone Browser (kapitainsky/RcloneBrowser#226 and #176)
-   FIXED: Each mount keeps its own mount point, preset, extra flags and read-only setting. There used to be one set for every mount, so all the remotes set to auto-mount tried to come back at whichever mount point was used last, and a remount could pick up the flags chosen for a different remote. Two folders of one remote keep their own settings too. A remote that was never mounted from the Mount dialog starts from the values in Preferences and the last mount, as before. When two auto-mount remotes are saved to the same mount point, the first one mounts and a message names both. First reported on the original Rclone Browser (kapitainsky/RcloneBrowser#215 and #185)
-   FIXED: A bookmark opens its tab at the bookmarked folder. It used to open the top of the remote under the bookmark's name, and files dropped on that tab went to a path that didn't exist. A drop on any remote's tab now goes to the folder open in it. The path field opens any folder you type, listing each folder on the way that hasn't been opened yet, where it used to say "Path not loaded". A name that doesn't exist leaves your text in the field with the reason, and a name ending in a space opens when it's typed that way. On SFTP and FTP remotes a path starting with `/` is read from the server's root, as rclone reads it, so you can get above the login folder. The login folder shows as `~` there. First reported on the original Rclone Browser (kapitainsky/RcloneBrowser#153, #157, #16 and #148)
-   FIXED: The progress window for New Folder, Rename, Move and the other one-off commands had a greyed out Close button while rclone ran, so a stalled command held the app until it gave up. The button reads Cancel now. It stops rclone at once, the window says "Cancelled", and the folder listing is read again in case part of it happened. First reported on the original Rclone Browser (kapitainsky/RcloneBrowser#220)
-   FIXED: A `--password-command` in the default rclone options is used when the app lists your remotes, so an encrypted rclone.conf no longer asks for its password at every start. With "Use OS credential manager" on, the credential manager's command is the only one passed. First reported on the original Rclone Browser (kapitainsky/RcloneBrowser#79)
-   FIXED: Files sent with Explorer's "Send to" while the app was already open were dropped. The window came up and nothing else happened. The running copy now gets the files and opens the same upload dialog a fresh start does
-   FIXED: Google Docs, which rclone lists with no size, showed as about 16 EB and sorted as the biggest files. Their size is blank now in the file list, search and an exported list, Properties says "Unknown", and they sort below empty files. Search also sorts its Size column by bytes. It used to sort the text, which put `10.0 M` above `9.0 K`. First reported on the original Rclone Browser (kapitainsky/RcloneBrowser#140)
-   FIXED: A running job's card held still only until a file finished. Each file's progress row was removed when it was done and added when the next one started, so with many small files the card grew and shrank several times a second and the cards below it jumped around. A finished file's row now stays, full, until the next file takes it, and the rows go away when the job ends. First reported on the original Rclone Browser (kapitainsky/RcloneBrowser#169)
-   FIXED: An exclude pattern copied from rclone's docs with its quotes, like `"._*"`, matched nothing, because no shell takes the quotes off and rclone treats them as part of the name. The transfer dialog now says so under the pattern and shows a Remove quotes button, and the default excludes in Preferences get the same check. First reported on the original Rclone Browser (kapitainsky/RcloneBrowser#179)
-   FIXED: A task or default options holding `--log-file` left the job card empty for the whole run, with no size, speed, time left, errors or output, because rclone sent its whole log to the file. The card now writes the log file itself, appending as rclone does, and shows the run as usual. If the file can't be opened, the card says so and the transfer still runs. First reported on the original Rclone Browser (kapitainsky/RcloneBrowser#142)
-   FIXED: Config, Create remote and Reconnect could do nothing you could see. When rclone stopped with an error, say on an rclone.conf it couldn't read, its window closed with it. The window now stays open showing the error until you press a key. A missing or unrunnable rclone gets a message naming the path and the reason, and so does a terminal that won't start. On Linux a terminal named in `$TERMINAL` gets the right flag for it (it always got `-e`), and xfce4-terminal and mate-terminal get `-x`, since their `-e` takes the whole command as one string. First reported on the original Rclone Browser (kapitainsky/RcloneBrowser#239, #104, #163 and #172)
-   FIXED: The Limit in the status bar is one limit for every running transfer. Each job used to get the whole Limit, so three uploads at 5M moved 15M. A new Limit now reaches transfers that are already running too, and a task with a bandwidth limit of its own keeps it. Copied and exported task commands still carry the Limit as their own flag. Asked for on the original Rclone Browser (kapitainsky/RcloneBrowser#116)
-   FIXED: Downloading rclone from inside the app goes through the proxy saved in Preferences now, and tries rclone's GitHub releases when downloads.rclone.org doesn't answer. Both get the same signature and hash checks.
-   FIXED: Copy and Move with Delete excluded on no longer stop for a deletion preview. rclone deletes nothing at the destination for them.
-   FIXED: A Copy or Move with a delete limit gets the deletion preview now, and it says when the limit would stop the run partway.
-   FIXED: The preview of a Move says its deletes happen at the source.
-   FIXED: The deletion preview reads options and delete limits saved in a remote's own section of rclone.conf, or set for it in the environment.
-   FIXED: The deletion preview reads flag values the way rclone does, so an option right after another flag's value isn't missed.
-   FIXED: A Move is still checked file by file when a filter file holds a `!` line.
-   FIXED: No more delete limit warning for a Move that rclone does as one folder move into a new folder on the same drive.
-   FIXED: The bisync preview counts the files it renames because both sides changed.
-   FIXED: A folder name that spells out an rclone option, like `global.dry_run=false` behind an alias or a union, can't turn a dry run into a real one anymore.
-   FIXED: The preview picks the right delete limit when a union, a combine, a backup folder or a compare folder sets its own.
-   FIXED: Cancelling a job or a stream on Windows took five seconds. rclone stops right away now.
-   FIXED: Dropping files on a remote told the program they came from that the drop was refused, after taking them. A file name the loading indicator didn't expect and a progress value out of range could also read past what they should have.
-   FIXED: The daemon card's retry loop now matches the command line in six more cases, among them a sync whose delete step was skipped after an error and a retry-after time seen during an earlier progress check. A cancel in the pause after a `--max-transfer` stop now keeps the stop as the result.
-   FIXED: On the daemon card, a soft `--max-transfer` stop that comes with a new error worth retrying now gets all its tries, and a backend's retry-after wait on the last try is waited out as the command line does. A `--max-delete-size` run that has to stay in one stats group no longer refuses a 0-byte delete.
-   FIXED: A daemon job that runs as its own rclone now shows its log and records the right exit code when the task sends rclone's log to its own `--log-file`. On a remote daemon the card says the code came from a run with no log.
-   FIXED: Opening an empty folder showed a "Listing failed" box that said "Failed to parse listing". An empty folder now just lists as empty.
-   FIXED: Deleting one of two Google Drive files that share a name in a folder deleted both. Only the one you picked goes now, and refreshing a folder like that no longer adds an extra row each time.
-   FIXED: The deletion preview checks a copy or move against a delete cap set in the remote's rclone.conf section, on a remote rclone too, and a move between aliases of one local drive no longer warns about deletes it won't make.
-   FIXED: Multi-file deletes and pane moves honor `global.` options in rclone.conf, such as a delete cap or a backup folder, by running on the command line when a section sets one.
-   FIXED: A retry reads rclone.conf again, so a `global.` option added between tries still applies.
-   FIXED: A folder listing no longer stops partway when a name with an escaped quote lands at a split in rclone's output, and huge sizes or durations from rclone no longer show as negative numbers.
### Build & Compatibility
-   ADDED: `-DRCLONE_BROWSER_WARNINGS_AS_ERRORS=OFF` builds without stopping on compiler warnings. It's on by default. Packagers building an older tag with a newer compiler or Qt no longer need to patch the flag out
-   CHANGED: On Qt older than 6.5, where Qt can't report the system color scheme, the app reads the system palette to decide between light and dark at startup
-   FIXED: clang stopped on a timeout constant in `rclone_installer.cpp` that only the Windows code uses, which broke the macOS build. Also from @Gamnn's pull request (#24)
-   FIXED: A packager can set `CMAKE_OSX_DEPLOYMENT_TARGET` again (it was always forced to 11.0), and the tests pass on macOS and Linux and from any working folder: the source scan finds `src/` on its own, the VSS path helper turns backslashes into slashes on every platform, two message-box checks no longer depend on a title macOS doesn't show, and the local disk check looks for the system drive instead of the temp folder's, which can be tmpfs. Found by ovlerfork's patch set for this project (patches 0001 and 0003)
-   FIXED: Running the tests left a folder per test in your real app data folder (`%LOCALAPPDATA%` on Windows) every time. They now write to Qt's test location and clean it up when they finish
-   FIXED: The app builds from source without Qt Test when the tests are turned off. With them on, a missing Qt Test stops the configure step and says so
-   ADDED: `-DENABLE_SANITIZERS=ON` builds the app and tests with AddressSanitizer (plus UndefinedBehaviorSanitizer on GCC and Clang), and `-DENABLE_FUZZING=ON` adds libFuzzer targets for the listing, log and saved-task parsers. Use a separate build folder for either.

## [2.2.1] - 2026-12-07
### Bug Fixes
-   FIXED: The remotes list stayed in one column, so with a dozen or more remotes the last few sat below the bottom of the window. It wraps into columns now, the way the Alkl58 version does. Tile view, which drew every remote zero pixels wide and showed nothing, works again (#16)
-   FIXED: Tasks from the Alkl58 version's `tasks.bin` never came over. That version saves a few more fields than classic did, NG misread them, and the import gave up. NG reads them now and keeps each task's include and filter rules, `--no-traverse`, the empty folder options and its Google Drive mode (shared with me or trash) by adding them to the task's extra options. Mount and check tasks stay behind, since NG has no task of that kind, and the import summary says how many. If NG 2.1.0 or 2.2.0 already moved your settings over, the next start imports that file once more and skips any task you've made again with the same name, source and destination (#17)
-   FIXED: A dry run showed totals but not the files. It ran on the daemon, which doesn't pass on rclone's line for each file, so the card couldn't say what would be copied or deleted. Dry runs now run as their own rclone and the card lists every file. Each line on a card like that starts with the file it's about, the way rclone prints it, where it used to give the message alone. When rclone.conf or an `RCLONE_` variable turns `global.dry_run` off, which a separate rclone would obey, the dry run stays on the daemon as before (#21)
-   FIXED: Building from source on Ubuntu 24.04 failed, because one call needed Qt 6.5 and 24.04 ships Qt 6.4 (#22)
-   FIXED: Copying a folder could run with no live progress, with "the source is a single file" on its card. Before a transfer starts NG asks rclone whether the source is a folder, and the way it asked made rclone list the whole folder above it. When that listing failed or took more than ten seconds, NG took the folder for a file. It asks now in a way that needs no listing, and a check that fails is no longer read as "a file" (#23)
-   FIXED: A transfer the daemon can't run natively (a single file, or a run with an option the daemon doesn't have or a `global.` setting in rclone.conf) showed nothing on its card until it finished. It now runs as its own rclone, with live progress and output. Only a remote rclone still runs these the old way (#23)

### Build & Compatibility
-   CHANGED: Windows builds ship Qt 6.12.1. It has the two Qt security fixes (CVE-2026-116337 and CVE-2026-105943) that 2.1.0 and 2.2.0 got from a Qt 6.12.0 rebuilt with Qt's published patches, plus the rest of Qt's 6.12.1 fixes. The release script and the CodeQL scan default to it, and the Qt check passes it as downloaded

## [2.2.0] - 2026-11-16
### Features
-   NEW: When the app starts and can't find rclone, it offers to download it. It fetches the current release from rclone.org, checks the zip against rclone's published SHA-256 list and saves `rclone.exe` next to the app, then starts using it right away. If the app is installed under Program Files, Windows asks for permission once and a small administrator step copies the file in after checking it again. If that's declined, rclone goes to your own app data folder and the app tells you where. On macOS, Linux and BSD it always goes in the app data folder. "Choose rclone..." opens Preferences instead, and "Not now" leaves a hint in the status bar. The Windows uninstaller removes a downloaded `rclone.exe` along with the app
-   CHANGED: When rclone sits in a folder you can't write to, such as one it downloaded under Program Files, the rclone update prompt offers "Update rclone" in place of "Run selfupdate". `rclone selfupdate` can't replace a file there, so the app downloads and checks the new version itself and asks Windows for permission to swap it in. It's safe on any rclone version, because the old selfupdate weakness isn't involved
-   SECURITY: The rclone download, on first start and from the update prompt, now checks rclone's PGP signature on the SHA-256 list against rclone's release key built into the app, as `rclone selfupdate` does. The list comes from the same server as the zip, so its hashes alone only caught a damaged download, not a tampered one. If the signature is missing or doesn't check out, the download stops and nothing is installed. It also won't install an rclone older than the version the app warns about, since an old release's list carries a real signature too
-   NEW: Sync can cap how many files it deletes. "Delete at most N files, then stop" adds `--max-delete N`, and new syncs start with it on at 100, so a scheduled sync whose source comes back empty (an unplugged drive, an expired login) can't wipe the destination while nobody's looking. A run the cap stops says "Stopped by delete cap" on its card and in job history, and a scheduled one sends its failure webhook. The deletion preview and a sync's dry run still list each file the sync would remove, even when the extra or default options carry a cap of their own (`--max-delete-size` too) or one of the task's paths sets one with a `global.` option, and the preview warns when any of those caps could stop the real run. A bisync's dry run keeps its caps. Bisync reads `--max-delete` as a percentage and checks it before changing anything, and its dry run stops at `--max-delete-size` where the real run would. The preview reads each cap the way rclone does. A file count of `010` means 8 and `1_000` means 1000, a size of `010` is 10 KiB, and a size written out to 20 digits rounds the same way rclone rounds it. It also picks up a cap, a backup folder, `--fix-case` or `--track-renames` set through an `RCLONE_` environment variable or a `global.` option in a connection string. That includes a remote written inside another remote's options and the upstreams of a union or combine, read from the first line of the list as rclone reads them. When two paths set the same option, the preview takes the destination's over the source's, and a backup or `--compare-dest` folder's over both, which is the order rclone opens them in. rclone opens a backup or `--compare-dest` folder after it has set up the run, so the preview takes the caps and `--fix-case` from that folder, plus a backup folder's `global.compare_dest` or `global.copy_dest`. A bisync's backup folders don't count at all. A filter pattern that only looks like a connection string isn't read as one. An `RCLONE_MAX_DELETE` variable set on this PC no longer stops a Sync, Copy or Move check partway. With a backup folder set, the preview says how many files will move into the backup, since rclone counts each of those moves against the cap, and a sync that both deletes and moves files says how many of each. It also warns when the run could stop at a cap it seems to clear. On a remote that can move files, rclone deletes an older copy the backup already holds before moving a file onto its name, and counts that. On one that can't (S3, for one) it copies each file and then deletes it, which counts as well. A sync that only replaces files gets the same warning, because the old copy of each replaced file goes into the backup. So does a rename from `--track-renames` or `--fix-case` on a remote that can't move files. The preview pairs a replaced file with its old copy when the two names differ only in case or Unicode form, comparing them the way rclone does, so `İ.txt` pairs with `i.txt`. Without `--track-renames` or `--fix-case` nothing gets renamed, so every move the dry run lists is an old copy going into the backup, whatever `--name-transform` did to its name. When `--fix-case` renames a file it also replaces, the preview adds the move of its old copy into the backup, which the dry run doesn't list. With a backup set, a file whose time needs updating can count as well, because a remote that can't change a file's time (rclone's own WebDAV server, for one) uploads it again and moves the old copy into the backup. When it runs for a Copy or a Move, its title and Run button name that mode, and under Move it counts each moved file too, since replacing a file or moving between two remotes counts against the cap. A Move's check lists every file even where rclone could move the whole folder in one step, because when the destination folder already exists the real run moves the files one at a time. The file list's heading and explanation say what that run does with the files, and a sync's explanation mentions `--delete-excluded` when it's on, since then a file the source still has can go too. A bisync gets the check when "Delete excluded files from destination" is ticked. Its title and button say Bisync then, and with a backup folder set it warns that `--max-delete-size` could still stop the real run, because moving a file into the backup first deletes an older copy there, and the dry run doesn't count that. If the check ends early with an error, the summary says so and quotes it. The transfer options stay locked while the check runs, so the summary always describes the run its button starts. Tasks saved before this run as they always did until you turn the cap on
-   NEW: Tasks started by the system scheduler (`--run-task`) now add a row to job history and call the task's heartbeat and webhook URLs, the same as a run started in the app. Before, they did neither. A run that never gets going, because rclone is missing or the snapshot failed, is recorded and reported as a failure too
-   CHANGED: The light and dark themes come from one set of colors now, so focus rings, selected rows, disabled buttons, scrollbars and tabs look and act alike in both. Focus rings and control outlines stand out at least 3:1 from what's behind them, and checkbox outlines show in the dark theme
-   CHANGED: The transfer dialog keeps the basics on its first tab and moves the rest to Advanced and Automation tabs. A tall tab scrolls rather than pushing the dialog past the screen, and when a field on another tab needs fixing, that tab opens first (#13)
-   CHANGED: Size, age and bandwidth fields in the transfer and export dialogs have short labels like "Minimum size" and "Bandwidth limit". The units are in the tooltip, and the empty field shows an example such as `100M or 512k`
-   CHANGED: Compare and Search show one card until there are results, where they used to show an empty table under it
-   CHANGED: Plainer wording in the quit prompt, the status bar, Preferences and the note about saved-task secrets. The status bar keeps the rclone path and any security warning in its tooltip
-   CHANGED: The file picker icon is drawn in the accent color, because the old pale one nearly disappeared on a light button. File pickers in Preferences use it, and folder pickers keep the folder icon
-   CHANGED: New README screenshots
-   NEW: The app fills in its rclone config path for you. Once it has rclone, downloaded or already installed, it asks rclone which rclone.conf it uses and puts that path in Preferences, making an empty file there if you don't have one yet. With the field blank, Backup Config looked where Linux keeps the file, which on Windows usually isn't there, and the app couldn't tell when rclone saved a change to it. A config you pick in Preferences or Switch Config stays as it is. A portable copy fills it in only when rclone.conf sits next to the app

### Bug Fixes
-   FIXED: Copying one file from the top of a drive (`:local:C:/notes.txt`), or a `:local:` file written with backslashes, failed with "is a file not a directory". The app asked rclone what the path was from the wrong folder, took the file for a folder and sent it down the folder-only route. It now looks from the file's own folder, keeps a drive root as `C:/` rather than `C:`, which rclone reads as the current folder on that drive, and sends a file down the route that copes with one. A remote whose name is a single character other than a letter, like `1:`, is read as a remote now, the way rclone reads it, so its runs get live progress
-   FIXED: The filter explainer still described `[!abc]` and `[^abc]` the way older rclone read them. Since rclone 1.76.0 both match one character that isn't listed, and never a `/`. The explainer's examples follow that now and say so, except for a class like `[!-a]` or `[!-a0-9]`, which Go reads as a range starting at the `/` rclone adds. An empty class like `[!]` is flagged, since rclone refuses the whole filter over it. rclone turns each pattern into a Go regular expression, and the explainer now reads it the way Go does. `\d` and `[[:alpha:]]` mean what they mean to Go, and so do Unicode names in any case (`\pl`, `[\p{Letter}]`). For a pattern rclone will refuse, like `\x`, `***`, `[!z-a]` or an unclosed `{{`, it says so and quotes rclone's reason instead of an example. A pattern ending in `/` now covers everything inside it the way rclone treats it, so `/` excludes every file and `/*/` reaches `sub/name/file` too. Each example is checked against the pattern before it's shown. A pattern it can't model, like a `{{regexp}}` section or `\b`, gets no line rather than a guess. So does one that only matches a path no folder can hold, like `x{/}`, and one over 1000 characters that rclone would accept. A pattern up to 20,000 characters long that rclone refuses still gets its refusal line, unless it nests deeply enough that Go would stop on that first. An anchored pattern that can reach a file inside a folder, like `/*/x`, `/build/**` or `/a**`, now says it works from the top level of the transfer. One that can't, like `/[^/]` or `/{a,b/}`, says it works at the top level. Pasting a very long pattern no longer freezes or crashes the transfer dialog. Example file names pass over a character such as `[` or `*` that reads as part of a pattern, unless the class holds nothing else
-   FIXED: rclone 1.76.0 refuses a bandwidth timetable time written without a colon (`0800`) or with a sign (`+08:00`), and the job stops before it starts. The timetable editor marks each cell rclone would refuse and says what to fix. OK stays off until it's fixed, and its preview leaves bad rows out. The bandwidth field is checked before Run, Preview and Save Task, a saved task holding one is flagged when you open it, and the Limit box in the status bar won't save one. Running a saved task that holds one, from the app or on a schedule, now says which entry to fix instead of starting a job rclone stops at once. A Limit saved by an older build that rclone refuses is left out of runs, and the Limit box says so until it's fixed. The checks also read entries split by `;` the way rclone does, refuse a tab between entries, and catch a rate written as NaN or one too big for rclone to write back out, which starts at about 7.9995E. Day names rclone reads as Friday, like `FRİ`, are accepted. A watched folder that hits one adds it to the error list instead of opening a box every time, and a Limit left out of a run is noted in the log
-   FIXED: The transfer dialog remembers what you chose last time again. Since 2.0.1, starting a transfer erased the saved choices instead of keeping them (an empty field added in code had no name, and saving it cleared the whole set), so every new dialog opened on the defaults. A saved task with no mode stored opens on Copy, not on whatever mode you used last
-   FIXED: A preview or dry run could change files when a task's extra options turned dry run back off. rclone goes by the last value it's given, so `--dry-run=false`, `-n=false` or a short cluster like `-vn=false` after the app's own `--dry-run` made the preview a real sync that deleted files. Previews now turn each of those into the plain flag (`--dry-run`, `-n`, `-vn`) wherever it sits in the options, so nothing after the app's own `--dry-run` can switch it off. A Dry Run from job history also took a `-n` or `--dry-run` anywhere in the saved arguments as proof it was already a dry run, but `--exclude -n` just excludes a file named `-n`, so that one ran for real. Previews now always put their own `--dry-run` right after the command
-   FIXED: A preview or dry run could also delete files for real when a path carried rclone's `global.dry_run=false` option, like `:local,global.dry_run=false:D:/backup`. rclone reads that option from every path it opens, and it wins over `--dry-run` for the whole run. That includes a `--backup-dir` or `--compare-dest` folder and a remote written inside another remote's options. Dry runs now rename the option so rclone ignores it, and the task's real run keeps it as typed. A folder named straight in a path whose name only looks like the option, such as `dst,global.dry_run=1`, keeps its name, and so does a filter pattern like it, so the dry run still lists the files that would go from it. The Dry Run button in the transfer dialog let a `--dry-run=false` in the extra options turn it into a real run too. It drops the false value now, the same as a preview does
-   FIXED: A transfer whose path set a `global.` option could delete files the deletion check said would go into the backup. With a destination like `:local,global.backup_dir=':local:D:/old':D:/backup`, a job the daemon runs itself ignores that option, so the files the check listed as moving into `D:/old` were deleted outright, and a `global.max_delete` in a path didn't cap anything either. A transfer with a `global.` option in any path now runs as a separate rclone, which applies it the way the check reads it. Its card has no live progress then. Options set outside the command count too. That covers a line like `global.backup_dir = bk:old` under any remote in rclone.conf, even one the transfer never opens, a remote whose `remote =` path carries the option, and an `RCLONE_` variable on this PC that sets one. If the daemon can't hand over its config, the transfer runs as a separate rclone as well. A dry run is the one that stays on the daemon. rclone ignores a `global.dry_run = false` line in rclone.conf there, and a separate rclone would obey it and run the sync for real. A dry run that can't stay on the daemon, like one with a speed limit or a single file as its source, first checks rclone.conf and this PC's `RCLONE_` variables. When one of them turns `global.dry_run` off, the dry run doesn't start, and the error says which remote or variable did it. It doesn't fall back to a local rclone either, since that one would run it for real too. The check reads the rclone.conf that run would read, so a `--config` in the task's own options counts, and a `global.dry_run` line above the first remote doesn't, since rclone never reads it. Preview Changes and the deletion check in the transfer dialog run the same check now, and so does a dry run that starts as a separate rclone because no daemon is running. Without it, a deletion check (which drops the delete caps for its run) could sync for real with nothing to stop it
-   FIXED: A Sync's card showed no progress. Every Sync the app builds names when to delete (before, during or after copying), and the daemon route couldn't pass that on, so it ran the sync as a separate rclone whose bytes, speed and file counts never reached the card, and the bandwidth control couldn't touch it. Syncs now run as the daemon's own sync with the delete timing applied, so the card fills in live and its bandwidth control reaches them. Options written as `--checksum=0` or `--checksum=F` are read the way rclone reads them, and a value rclone would refuse, like `--checksum=yes`, keeps the job off that route
-   FIXED: A Copy, Move or Sync the daemon ran itself ignored the task's speed limit and the Limit in the status bar, and a failed run was never tried again. The daemon has one bandwidth limit and one transaction limit for every job on it and drops a job's own `--bwlimit`, `--tpslimit` or `--tpslimit-burst`, so a job with one of those now runs as a separate rclone that keeps it, and its card says why there's no live progress. A `--bwlimit-file` limit holds per job on the daemon, so those jobs stay there with live progress. A failed run gets `--retries` tries in all (3 unless the task sets it), with `--retries-sleep` between them, and the card logs each attempt the way rclone does on the command line. When a backend tells rclone to hold off before the next try (Swift and Cloudinary can when they're rate limited), the card logs rclone's "Received retry after error" line and waits from the end of the try until the time the backend named, ahead of the `--retries-sleep`, when that hold-off is the last error of the try. Its elapsed time adds up each try's own time and the waits between tries. When the last try fails with errors a retry could fix, rclone waits once more before it exits, for a backend's hold-off as well as the `--retries-sleep`, so its time there is longer than the card's. Only rclone logs the hold-off line for that last try. Like rclone, it doesn't try again after a fatal error, after a try whose errors a retry can't fix, or when the run failed before it got to any files (a remote that can't be opened, for one). The history then records 7 after a fatal error and 6 when the errors left couldn't be retried. A try that stops at a soft or cautious `--max-transfer` limit is tried again too when it also counted an error a retry could fix, like a destination file it couldn't read to compare, as rclone does. A sync that stops at one of its own checks before it starts, like `--no-check-dest` with sync or an `--order-by` rclone can't read, is tried again or not the way rclone decides. An `--order-by pattern` with a bad or missing glob ends with rclone's fatal error line too. Bisync runs once whatever `--retries` says and logs no attempts, as it does in rclone. Cancel stops the next try even when it's clicked just as a try ends. When a transfer limit ended the try it stops, the run still records "Transfer limit reached". Deletes still count toward `--max-delete` and `--max-delete-size` across tries, and the bytes moved toward `--max-transfer`, as they do in rclone. That holds for a cap the daemon itself has too. The app asks the daemon for its caps again before each try, so one that another client set after the app connected counts as well. For `--max-delete-size` the card adds up the size of each file a try deleted, from the list the daemon keeps of the last 100 or so files a job finished or checked, which the card reads about once a second. rclone can count a file moved into a `--backup-dir` twice, always on a remote that can copy files but not move them (the memory backend, for one) and elsewhere when the backup dir already holds a file of the same name. The card counts both. When more files than the list holds go by between two reads (a `--delete-before` sync over a few hundred unchanged files can do it), the next try keeps counting where the last one left off, and the card can only go by the error the try returned. A try that hit an error a retry could fix next to one it can't (a locked file beside an `--immutable` mismatch, say) then isn't tried again, where rclone would try it. A run with no size cap gets its next try either way, and if the daemon gets one later, that try deletes nothing with a size rather than risk going past it. A number like `010` in a count option now reaches the daemon as the 8 rclone reads, not 10, and the card's command shows the call that was actually sent
-   FIXED: A task with `--low-level-retries`, `--checkers` or `--transfers` set to 0 or a negative number broke a Copy, Move or Sync the daemon ran itself. rclone raises each of those to 1 on the command line but not for a daemon job, and there a 0 or a negative number for the first one crashed the daemon. The other two hung or failed the run, and a copy with `--transfers 0` could finish without copying anything. The app now sends 1 for any of them below 1, which is what the command line uses
-   FIXED: A Copy, Move or Sync with both `--compare-dest` and `--copy-dest` ran on the daemon, which used the first and ignored the second. rclone refuses that pair before it starts, so the app now runs such a task as a separate rclone and the card shows rclone's own error. That includes a pair where one half comes from the daemon, like an `RCLONE_COMPARE_DEST` variable it started with and the task's `--copy-dest`. A `--partial-suffix` longer than 16 bytes goes the same way. The daemon failed every file over it, where rclone stops at once. So does `--dump`, because the daemon wrote no dump for a job it ran
-   FIXED: On a remote daemon, a job could stop at `--max-delete` early, or show an older job's errors and file counts on its card. The daemon keeps each job's stats for as long as it runs, and every session of the app named them the same way, so the next session, or a second copy of the app on the same daemon, counted its deletes on top of an old job's. Each session's jobs get stats of their own now
-   FIXED: Changing the remote rclone setting while the app was still connecting could leave it half on the old daemon. A late answer from the old one counted for the new one, so the app could report it was connected before it had reached the new daemon, and a transfer run through `core/command` could be handed the old machine's config file. The connection now starts over against the new daemon, and the app waits for that one to answer
-   FIXED: A job the daemon ran through `core/command` could fail and still show as finished. rclone reports those jobs as a success and puts the real result in their output, so the card now reads that output, shows rclone's notices and errors from it and marks the job failed when it did. A daemon run that stops at a limit you set (`--max-transfer`, `--max-duration` or `--error-on-no-transfer`) now reads as finished at that limit, the way it does when the app runs rclone itself, instead of as a failure
-   FIXED: A task the daemon ran as a separate rclone used the app's rclone.conf even when the task named its own with `--config=<file>`, if it opened with filter rules the way a download of several selected items does. A `--` in the task's options made rclone take the app's config path for two more paths and refuse the task. The app now puts its config ahead of the task's arguments, as it does when it starts rclone itself
-   FIXED: A failed run on the daemon now gets the same exit code in job history and notifications that rclone's own command would give it. A Copy, Move or Sync whose source folder isn't there shows "Directory not found" (exit 3) instead of a plain failure, and a missing file shows "File not found" (exit 4). A dropped connection or a server that didn't answer shows "Temporary error" (exit 5), even when it stopped the run early. A `--backup-dir` on a server that refused the connection is one of those. An aborted bisync shows "Stopped to avoid damage" (exit 7). A file that changed while rclone was reading it shows "Finished with errors" (exit 6). So does a WebDAV chunk upload that ran out of retries, whether the connection dropped or the server kept answering with an error like 500 or 503, and a `--backup-dir`, `--compare-dest` or `--copy-dest` on an SFTP server whose host key doesn't match the one you pinned. A bisync whose first path is a file shows "Bad command" (exit 2), and so does a task rclone refuses before it starts, like one with a flag rclone doesn't know or too many paths. A bisync whose second path is a file records exit 1, as rclone does. A run that reached `--max-transfer` or `--max-duration` but ended on a different error records that error's code, as rclone does. A remote that couldn't be opened at all still records exit 1, because that's what rclone exits with there
-   FIXED: Restart and Dry Run in job history failed for a transfer the daemon ran. Its row kept the daemon call the job card shows instead of the transfer's own rclone arguments, so there was nothing real to run again. New rows keep the arguments, and older daemon rows no longer offer the two buttons
-   FIXED: Restart and Dry Run in job history also failed for a run that read a snapshot of locked files. The row kept the snapshot's path, which is gone once the run ends, and now keeps the real source
-   FIXED: Dry Run in job history failed for a download of several selected items. The row saves the selection's filter rules ahead of the command, and the dry run put its `--dry-run` between the first rule and its flag, so rclone refused to start. The command now goes first and the rules keep their order
-   FIXED: A download of several selected items failed on the daemon when Preferences named an rclone.conf or a password command, and so did its Restart from job history. The app slipped that setting in between the first filter rule and its flag, rclone read the config path as the command, and nothing was copied. The setting now goes after the rest of the arguments when they start with a rule
-   FIXED: A daemon job that failed could leave its card waiting forever. rclone answers a failed job's status with the job's error inside an ordinary reply, and the app took that for a failed call and kept asking
-   FIXED: A first start that found rclone on PATH showed no remotes until the app was restarted. It loads them right away now. A saved rclone path whose file has been deleted or moved also counts as no rclone, so the app looks for one again instead of failing every call
-   FIXED: A Copy, Move or Sync the daemon ran itself could show "Completed" after rclone counted an error it didn't stop on, like a file whose modified time couldn't be set at the destination. rclone's own command fails that run, after trying it again when a retry could help. The card now tries it again the same way and records a failure in job history when the last try still hits the error
-   FIXED: A Copy, Move or Sync of a folder from the dual pane's "(Local filesystem)" side ran as a separate rclone, so its card showed no live progress. The app took that side's paths for single files. It checks them like any remote's now, and a folder from there runs as the daemon's own job
-   FIXED: Dialogs could open, or be dragged, smaller than their own rows, which drew the controls on top of each other on Qt 6. Each window now stops at a size that fits what's in it (#13)
-   FIXED: On a Google Drive remote, the Trash button was drawn on top of Filter and Path. It sits in the same row as them now (#13)
-   FIXED: The arrows on drop-down lists, number boxes and the path bar were missing, and the text in number boxes touched the border
-   FIXED: The timetable button next to the bandwidth field showed a dot and sat far from the field, and the verify and snapshot checkboxes had no space between them
-   FIXED: The light theme never used its own colors. A check meant to spot Windows high contrast took any black-on-white window for it, so the app fell back to plain system colors. It asks Windows now
-   FIXED: The command output under a progress dialog opened one line tall, so a failed command showed about one line of its error. It opens at full height and the dialog grows to fit
-   FIXED: The Tasks bar floated in the middle of an empty tab with its buttons stretched across it. It keeps its own height now, with the buttons together on the left
-   FIXED: Remote Health cut a remote's error off mid-word. The cell says Error, pointing at it shows rclone's own message, and Copy Report includes the whole thing
-   FIXED: Remote Health's Local Disks table was always empty. It reads the disks from the system now, so it fills in with any rclone version
-   FIXED: Compare stayed on "Comparing folders" when rclone failed to start
-   FIXED: Search's hint said it searched every remote, but it only searches the ones ticked. A search with no matches suggests turning off Case-sensitive only when it's on

## [2.1.0] - 2026-11-15
### Distribution
-   NEW: 2.0.0, 2.0.1 and 2.0.2 are tagged, and 2.0.2 is published on the releases page with a Windows installer, a portable zip, a source archive and a `SHA256SUMS` file. Until now the only way to get the app was to build it
-   NEW: `scripts/release_check.py` writes `release/SHA256SUMS` over whatever artifacts are present, so an unsigned download can still be verified
-   NEW: The AppStream metadata lists four screenshots, light and dark, so Linux software centers can show what the app looks like before you install it. The README has one as well
-   CHANGED: Every file in the repository now carries license information, so `reuse lint` passes. The tests and a few root files had none, and the new third-party icons are marked with their own licenses rather than the project's MIT
-   NEW: `scripts/release_AppImage.sh` embeds a GPG signature when `RCLONE_BROWSER_APPIMAGE_SIGN_KEY` names a key. It checks the key exists before building, and it fails if the finished AppImage doesn't carry the signature
-   NEW: A hand-started GitHub workflow builds the macOS DMG on a hosted Mac and keeps it as a workflow artifact for 14 days. It never publishes anything
-   CHANGED: `scripts/generate_package_manifests.py` stops writing winget manifests. The project isn't published on winget, so they were never used. Chocolatey, Homebrew and Flatpak output is unchanged, and `--require windows` now checks for the Chocolatey package
-   CHANGED: `git archive` no longer puts the internal planning notes (`ROADMAP.md`, `RESEARCH.md`, `Roadmap_Blocked.md`) into source tarballs
-   NEW: A `Dockerfile` runs the app on a server with no desktop and shows it in a web browser on port 6080. The app gets a virtual display with a window manager, so dialogs and the `rclone config` terminal open in their own windows, the same as on a desktop. Settings and `rclone.conf` live in a `/config` volume, and the README has the build and run commands
-   NEW: The app builds for ppc64le (IBM POWER). A cross build with Ubuntu 24.04's ppc64el Qt packages went through without a single source change, so it builds there like on any other Linux

### Security
-   SECURITY: The rclone version the app warns about was raised from 1.74.3 to 1.76.0. The old floor was itself an affected version (GHSA-fqj9-69pf-6pjg, patched in 1.74.4), and rclone 1.75.1, 1.75.2 and 1.76.0 closed close to thirty more advisories between them. The warning names the ones that reach what this app runs. On 1.75.2 that's only the remote-control daemon reading requests of any size before checking the login. Older versions add serve WebDAV writing outside the shared folder and skipping the login for OPTIONS requests, serve S3 letting an upload link read any bucket, and selfupdate trusting an unsigned download hash. A dev or beta build of 1.76.0 counts as below the floor, since it may predate the fixes, and a version the app can't read no longer does. It's still a warning, so nobody is locked out. It shows once per rclone version, and once more whenever the floor goes up, since the app now remembers the floor it warned about as well as the version. Before, anyone who had closed the warning once never saw it again for that rclone, whatever was fixed later. The Docker image installs 1.76.0 to match
-   SECURITY: The rclone update prompt no longer offers "Run selfupdate" to rclone 1.75.1 and older. The updater in those versions can be tricked into installing a tampered download (GHSA-w33h-3qgq-8mv8), so the prompt says that in one line and offers "Open download page" instead. rclone 1.75.2 and later keep the one-click update. A dev or beta build counts only when it leads up to a release after 1.76.0, since its number doesn't say whether it has the fix. When `rclone version` fails at startup, the prompt waits for a start where it works instead of trusting the last version it saw
-   SECURITY: The floor lives in one place with the date it was last checked, and the local release harness refuses to publish once that review is more than 180 days old
-   SECURITY: The WinFsp warning now covers every build before 2026 Beta5 (2.2.26286). It used to stop at WinFsp 2025 and point people at 2026 Beta1, which still lacks the CVE-2026-7162 fix and six later ones. The warning names CVE-2026-3006 and CVE-2026-7162, counts the six later fixes and recommends Beta5. It's a prerelease, and the warning says so, but no stable WinFsp has any of the 2026 fixes yet. It gives Beta5's GitHub page and has a button that opens it, because the winfsp.dev download page only has WinFsp 2025. Anyone who already closed the old warning sees the new one once
-   SECURITY: When WinFsp isn't installed at all, the mount prompt no longer suggests `winget install WinFsp.WinFsp`. That installs WinFsp 2025, which the app then warns about. It recommends 2026 Beta5 and opens its GitHub page instead. WinFsp installed in a custom folder is now found through the folder its installer records, where it used to count as not installed
-   SECURITY: The Qt version check now runs in the AppImage and DMG release lanes as well as the Windows one, so neither can ship a Qt nobody validated. It refuses a build on two grounds rather than one. Either the Qt is missing a fix the app needs (CVE-2026-6210 and CVE-2026-9499 in QtSvg and QTextCodec, CVE-2026-95620 and CVE-2026-96432 in HTTP/2 networking), or its branch has stopped receiving open-source patches
-   CHANGED: Release builds are pinned to Qt 6.12.0, the current LTS, and the reasoning is written down in SECURITY.md. 6.11's support ended on 2026-09-30, and 6.11.2 has the two HTTP/2 networking CVEs. Qt 6.8 LTS was never usable either. Its open-source window closed in April 2025 and the public archive stops at 6.8.5, while the fixes are in 6.8.8, which is commercial-only. Two known Qt CVEs (CVE-2026-116337, memory exhaustion from an HTTP reply, and CVE-2026-105943, NTLM sign-in on Windows) have no fixed 6.12 binary until 6.12.1, so releases use a qtbase 6.12.0 built with Qt's published fixes (next entry). The policy is dated and the validator warns for the last 30 days of a branch's support window
-   SECURITY: Release builds no longer wait on Qt 6.12.1 for the CVE-2026-116337 and CVE-2026-105943 fixes. `scripts/build_patched_qt.py` builds qtbase 6.12.0 from Qt's release sources with the three source diffs Qt published for them, after checking every download against a SHA-256 pinned in the script, and leaves a record of what went in. It builds Qt SVG 6.12.0 on top, unchanged, so `.svg` files still preview in the remote browser. The Qt version check now refuses a stock 6.12.0 and passes one with that record, and the Windows release script and CodeQL scan default to the patched build
-   SECURITY: Preferences warns right under the remote rclone address when it's plain `http://` to another computer. The user name and password go with every request, and rclone's remote control login is as good as a shell on that machine. An `https://` daemon with a self-signed certificate works now too. Test Connection shows the certificate's SHA-256 fingerprint with a Trust Certificate button, and after that the app only talks to that certificate, for browsing and transfers as well as the test. If the computer presents a different one, the app won't connect and the status shows both fingerprints. The README's setup uses `--rc-cert` and `--rc-key` with `--rc-min-tls-version tls1.2`, and shows an SSH tunnel as the other way to do it
-   NEW: `scripts/codeql_scan.ps1` runs CodeQL's security-extended checks over the app's C++ and the Python release scripts on Windows. The C++ is traced from a clean build, because CodeQL only sees the files a build compiles. The first full scan found nothing to fix
-   NEW: CMake states an explicit Qt 6.4 minimum for source builds, matching the README badge, and fails at configure time with a readable message instead of somewhere deep in the build

### Reliability
-   NEW: A running transfer can be slowed down or let loose without being restarted. The job card now has a bandwidth field that posts to the daemon's `core/bwlimit`, in the same form as `--bwlimit`, and it shows what the daemon reports back rather than what was typed, because rclone rewrites the value: type `1M` and the field settles on `1Mi`. The limit is shared by every transfer running through the daemon and the card says so. Concurrency is deliberately not offered here. Setting it mid-job on rclone v1.75.0 left the running transfer at one file in flight while the next job started used all eight, so a control on a running job would do nothing
-   NEW: Copy, move, sync and bisync now run as native remote-control calls instead of the command line being run inside the daemon. Each job gets `sync/copy` and friends with its own stats group, which is what live bandwidth tuning and a graceful stop need to attach to. The job card reads its progress from that group. Anything that can't be expressed as an API call still runs the old way. The app doesn't guess which flags qualify. It reads the flag-to-option table from the daemon's own `options/info`, so a flag this rclone does not know refuses the whole request rather than being dropped. That matters because rclone accepts an unknown option key with a 200 and ignores it, which would otherwise let a mistyped `--dry-run` disappear in silence. A single file as the source, a delete or a purge, and an rclone too old for the endpoint all keep the old route too
-   NEW: Copying between two remotes on the same provider can now let the provider do it. When both paths name remotes of the same backend type, the transfer dialog offers "Copy on the server where possible", which adds `--server-side-across-configs` so the bytes never travel through your machine. The option stays hidden when the ends differ, and the job output says how many files were copied server-side and how much that saved
-   NEW: Sync says what it is about to delete before it deletes it. Choosing Sync, or ticking "delete excluded", now runs the same command with `--dry-run` first and shows how many files will be transferred, timestamped and removed, with the first twenty deletions listed and how much space they free. It offers Run and Cancel, never a yes/no prompt, and the summary is skipped entirely when the destination has nothing to remove. An upstream reporter lost already-uploaded data to a misread exclude combined with delete-excluded (kapitainsky#252)
-   NEW: The exclude editor now says what each pattern will actually hit. rclone filters are unanchored, so `*.tmp` typed as if it meant one folder applies everywhere without a word, and a line under the editor now spells that out per pattern with a concrete example of what it matches and, for an anchored pattern, what it leaves alone. Ticking "delete excluded" restyles the whole panel as a warning and says the matches are removed at the destination rather than skipped. That combination is what cost an upstream reporter data (kapitainsky#252)
-   NEW: A rotating diagnostic log is written to disk, so a scheduled transfer that fails overnight leaves evidence behind instead of only an in-memory list that dies with the process. It lives in `logs/rclonebrowser.log` beside the tasks file (next to the app for a portable copy), rotates at 5 MB keeping three older generations, and records job starts, exit codes, background errors and Qt messages. Secrets are redacted with the same rules the support bundle uses. Preferences has a log level and an Open Log Folder button (kapitainsky#134, kapitainsky#233, mmozeiko#148)
-   NEW: Configuring with `-DRCLONE_BROWSER_CLANG_TIDY=ON` runs clang-tidy over the app's own sources as they compile, and a finding fails the build. The sources pass it now, after a few dozen fixes like variables that could be read before they were set

### Features
-   NEW: Nineteen more remote types get their own icon in the remotes list instead of the generic one, in both light and dark themes. That covers alias, WebDAV, SMB, HTTP, union, combine, chunker, compress, hasher, archive and memory remotes, plus Box, iCloud Drive, Proton Drive, pCloud, Filen, Zoho, Cloudinary and Huawei Drive. The glyphs come from Material Design Icons (Apache 2.0) and Simple Icons (CC0), credited in `NOTICE`
-   NEW: Several remotes can be put together as one. Right-click a remote and choose Combine With Other Remotes..., or pick the `combine` type under New Remote, then tick the remotes to include. Each one appears as a folder in the new remote, under its own name or one you choose, and can start at a path inside that remote instead of its top. The app writes the rclone `combine` remote for you and quotes names and paths with spaces the way rclone expects, so the result browses and mounts as a single drive. Folder names that clash or that Windows can't show are refused before anything is written. rclone itself accepts a broken combine remote without a word and only fails once you open it (#18)
-   NEW: Deleting several selected files or folders runs as a single job now instead of one job per item. rclone calls the batch a success even when some of the deletes fail, so the app checks each item's result itself. The job card names every item that couldn't be deleted, with rclone's reason, and the job is marked failed. An rclone without `job/batch`, a delete flag that can't go into a batch, or default options that include a filter (a batch delete doesn't apply filters) keep the old route
-   NEW: A schedule can wait for a good moment. The schedule dialog has "Only run while plugged in" and "Only run on a network that isn't metered". A run that starts on battery or on a metered connection is skipped, the app log says which condition stopped it, and the system scheduler doesn't count the skip as a failure. Where the system can't say whether a network is metered, that box is greyed out
-   NEW: Transfers can make room for other apps. Tick "Slow down while other apps use the network" on a job card and give it a lower rate. The app compares the traffic on your network card with what rclone moved itself. When something else has been using the network for a few seconds, every transfer on the daemon drops to that rate, and the normal limit comes back once the network has been quiet for about ten seconds. Small background traffic like update checks doesn't count, and a VPN's traffic isn't counted twice
-   NEW: On Windows a job can copy files another program keeps open, like an Outlook data file or a database. Tick "Read locked files from a snapshot" in the transfer dialog and the job reads its source from a Volume Shadow Copy of the drive instead of the live files. Windows asks for administrator approval each time the job starts, so a scheduled task with this ticked waits for someone to approve it. The snapshot is deleted when the job ends or the app closes. It works for Copy and Sync from a local drive. Move and Bisync change the source, which a snapshot can't take, so the box is greyed out for them and its tooltip says why. Windows sometimes calls a snapshot off when the drive is busy, so the app waits ten seconds and tries once more before the job reports it
-   NEW: The app can work through an rclone running on another computer, a NAS or a home server for example. Start `rclone rcd` there with a user name and password, then turn on Remote rclone in Preferences and enter its address. The remotes list, browsing, transfers, new folders, renames and moves then use that computer's remotes, config and disks. Test Connection checks the address and the login before you save, and the password is stored the way saved task passwords are. Mounts, streams, remote setup and the check after a transfer need rclone on this computer, so they're greyed out with a tooltip saying why (mmozeiko#38)

### Bug Fixes
-   FIX: Building from source on a Mac with Apple Silicon or on ARM Linux works again. The build turned on `-fcf-protection`, which only Intel and AMD compilers accept, and on macOS it also passed linker options that only Linux's linker has. Both are now used only where they work
-   FIX: Deleting from a OneDrive remote works again when the delete starts before the app has finished asking rclone about the remote, or when that question fails. The app added `--onedrive-no-trash=false`, a flag rclone has never had, so rclone refused the whole delete. It now sends `--onedrive-hard-delete=false`, which keeps deleted files in the OneDrive recycle bin. The Drive and OneDrive trash settings also stay put once that answer comes back, where before they were dropped and the Trash button turned into Clean Up
-   FIX: The back and forward buttons and the breadcrumb bar no longer take a full-width row each above the file list, which pushed the files about a hundred pixels down in every remote tab since 2.0.1. They share one row with the path field again, and the path field takes the breadcrumb's place while you type a path
-   FIX: The Dual Pane button sits beside Open instead of stretching across the top of the Remotes tab. Both this and the navigation rows came from code that treated the column around a control as if it were the row it sits in, the same mistake as #13
-   FIX: Building from source on Linux works again. The build treats compiler warnings as errors on gcc and clang, and four warnings that the Windows compiler never reports stopped it: a member initialised out of order and three things only used on Windows. Thanks to @giflw for the fix (#19)
-   FIX: The tests build against Qt 6.4 again, the version Ubuntu 24.04 ships. One settings key was declared in a form Qt 6.4 can't take as a string
-   FIX: The macOS build no longer stops on two lambdas that captured something they never used, or on the dark theme code that only Windows and Linux call. Apple's compiler counts both as errors once warnings are errors
-   FIX: The Windows build now really uses the strict warning level it asks for. A pragma in the shared header was missing its parentheses, and the compiler skips such a line without a word, so every source file built with warnings switched off. Turning them back on turned up about fifty places that squeezed a 64-bit Qt size into an `int`, and those are fixed
-   FIX: The dual pane's "(Local filesystem)" side can browse your disks again. It opened a pane whose remote was named `/`, so opening any drive asked rclone for `/:C:/` and failed with "rclone could not list". The pane now uses rclone's built-in `:local` backend and its tab reads "Local filesystem". Bookmarks saved from that pane open again too, including ones saved before this fix (#20)
-   FIX: Manage Bookmarks said to press Delete to remove a bookmark, but the key was never hooked up, so Clear All Bookmarks was the only way to get rid of one. Select a bookmark and click Remove now
-   FIX: When the diagnostic log file can't be opened, Qt's message output now says why, once, instead of the log just staying empty
-   FIX: Scheduled tasks actually transfer now. A scheduled run never read the rclone path from your settings, so it started nothing and still told the system scheduler it had worked. When rclone can't start, the run now fails with the reason in the app log, and every run logs rclone's exit code
-   FIX: A saved task that leaves out the transfer and checker counts, timeouts or retries, like one written by hand, runs with rclone's defaults for them. It used to hand rclone empty values, and rclone refused to start
-   FIX: A scheduled task runs even when the app is open. The run went through the check that stops a second copy of the app from starting, so it brought the open window to the front and quit without transferring anything. The app also refused to open while a scheduled run was going
-   FIX: A task with `%` or a double quote in its name can be scheduled. systemd and cron read `%` as their own placeholder or a line break, and on Windows a quote, or a backslash at the end of the name, cut the name short. An app path with spaces works in a systemd timer now too
-   FIX: The schedule list shows a cron schedule's timing instead of the whole crontab line
-   FIX: "Verify integrity after transfer" runs now. Uploads and downloads started from the transfer dialog, and saved tasks with no heartbeat, webhook or pre or post command, went through the daemon, which never ran the check. Those jobs finished green whether or not the copy matched. They now run the same way hooked tasks always did, with the check as its own job card once the transfer is done
-   FIX: Transfers work again when Preferences points at an `rclone.conf` somewhere other than rclone's default spot. A transfer with options the daemon can't take directly runs as a second rclone that the daemon starts, and that one was never told about the chosen config, so it couldn't find the remote and the job failed. It now gets the same config and password command the daemon uses
-   FIX: `rclone-browser --version` answers on a computer with no display, like a server you reach over SSH. It needed the windowing system to start before it printed anything, so there it aborted without showing the version
-   FIX: NG no longer shares its settings and saved tasks with classic Rclone Browser. Both used the same `rclone-browser` registry key and AppData folder, so the RcloneBrowser Portable launcher reset NG's rclone and `rclone.conf` paths every time it started, and NG renamed classic's `tasks.bin` to `tasks.bin.corrupt` when it couldn't read it. NG now has its own `rclone-browser-ng` locations. On its first start it copies your preferences, its own task and history files, and classic's saved tasks from the old place, and changes nothing there. A `tasks.bin.corrupt` left by 2.0.2 gets its old name back. NG also stops renaming task files it can't read. `tasks.bin` stays where it is, and an unreadable `tasks.json` is copied to `tasks.json.unreadable` before NG saves over it. A portable copy copies nothing, since it keeps everything in its own folder (#17)
-   FIX: A portable copy with "Use password command" turned on can open its encrypted `rclone.conf`. rclone gets the password by starting `RcloneBrowserPassword.exe` from the app's folder, and that helper looked for `RcloneBrowserPassword.ini` to decide whether it was portable. It never found one, so it read the installed app's settings and asked Credential Manager for the password saved for a different `rclone.conf`. The helper now reads `RcloneBrowser.ini`, the same file the app does
-   FIX: A transfer that stopped at a limit you set is no longer reported as a failure. Every non-zero rclone exit code rendered as a red "Needs attention" card and a history row reading "Failed", so hitting `--max-transfer`, `--max-duration` or `--error-on-no-transfer` looked like something broke. Each documented code now has its own name and a line saying what happened. The three limit codes read as completed, and a missing path or temporary fault says retrying is worth a try
-   FIX: "Copy on the server where possible" now actually adds the flag. The option was read back with `isVisible()`, which is false for a child of a hidden window and false for a control on a tab that is not the current one. `QDialog::exec()` hides the dialog before it returns, so every interactive transfer read the tick as unticked and `--server-side-across-configs` never reached the command line. A saved task also came out different depending on which tab was open when it was saved. Ticking it and then retargeting the transfer still drops it, which is the behaviour that was intended all along
-   FIX: The exclude panel no longer promises that an anchored `**` pattern stays at the top level. `/**` matches every file in the transfer and `/**.tmp` matches at every depth, but the panel answered both with "only at the top level ... but not sub/...", printed in the warning box beside "delete excluded". A pattern rclone will reject outright, like `a{b`, now says so instead of describing a transfer that cannot start
-   FIX: A cancelled transfer no longer appears in the job history as an rclone exit code. Cancelling ends in a kill, and the number that comes back is the kill's: 62097 on Windows, signal 9 on Linux, which the exit-code table reads as "Nothing to transfer" and counts as a success. The card and the history now take their wording from one place, so they cannot disagree about the same run
-   FIX: Pruning old backup directories and post-transfer verification now require a complete copy. An acceptable one isn't enough anymore. Both were gated on the same flag that treats `--max-transfer` and `--max-duration` as success, so a run cut short at a limit could `rclone purge` its own backups and then check a copy it knew was partial
-   FIX: The transfer dialog no longer freezes for up to five seconds on the first keystroke in a path field, and no longer hides the server-side option for the rest of the session when the first remote-type lookup fails. The lookup ran `rclone listremotes` synchronously on the window thread and marked itself done before the process had run, so one slow or password-locked config poisoned the cache permanently
-   FIX: A remote with a description is no longer mangled or dropped from the remotes list. The list was built by splitting each `rclone listremotes --long` line on `:` and demanding exactly two parts, so a description containing a colon removed the remote entirely and any description at all left a type no icon matched. Remotes are now read from `listremotes --json` where rclone supports it (v1.68.0 and newer), the description appears in the tooltip, and the `--long` fallback parses the columns properly instead of guessing
-   FIX: A failed unmount no longer force-kills the mount ten seconds later. The fallback that stops rclone when the unmount helper does not take effect now stands down once the helper has reported a failure, and a second Unmount click works instead of doing nothing
-   FIX: A post-transfer command that fails is no longer silent. Hooks ran detached, so a command that could not start or exited non-zero looked exactly like one that worked. The exit code and the last line of output now reach the background error list and the job history
-   FIX: A failed unmount no longer leaves the mount card stuck on "Unmounting" with the remote still mounted. `umount` and `fusermount` ran detached with nothing reading their result. The card now says "Unmount failed" with the reason, gives the controls back, and raises a background error
-   FIX: Starting a transfer no longer freezes the window while the rclone remote-control daemon comes up. The startup ran on the window thread and could hold it for up to fifteen seconds with no progress and nothing to cancel. It now polls on the event loop, and two transfers started together share one daemon instead of racing two
-   FIX: Transfer progress no longer reads above 100%. rclone can briefly report more bytes transferred than the total while a file is retried, and the percentage was passed through unclamped
-   FIX: Remotes no longer disappear from the list a moment after it loads. When a crypt remote was configured, the remote holding its encrypted data was hidden unconditionally by a background `rclone config dump`, with no setting and no way to bring it back. A user with seven crypt backends saw eight of their fifteen remotes. Hiding is now opt-in through "Hide remotes used as crypt backends" in Preferences, off by default, and when it is on the remotes list says how many remotes it hid and where to turn it off (#16)
-   FIX: Downloading a multi-file selection transferred the wrong files. Each selected name was passed as `--include <name>`, and rclone filter patterns are unanchored globs, so selecting `a.txt` also pulled `sub/a.txt`, selecting `b[1].txt` fetched `b1.txt` instead, and selecting a folder fetched nothing from inside it. The selection is now turned into anchored, escaped `--filter` rules that match exactly what was picked, with folders recursed. A selection too large for one command line is refused with an explanation rather than silently truncated
-   FIX: Four features were built but unreachable because the code that placed their controls cast the parent's layout to a class the `.ui` does not use, so the cast returned null and the widget was never added to any layout. The Bisync transfer mode, the bandwidth timetable editor button, the performance preset picker and the Google Drive Trash button are now declared in their `.ui` files and appear where they belong. Same defect as #13, which had only been repaired inside the Preferences dialog
-   FIX: The performance preset picker no longer overwrites restored transfer, checker and bandwidth values when the transfer dialog opens. The preset is an action rather than a remembered setting, so the dialog always opens on Custom
-   NEW: A layout regression suite sweeps the main window, transfer dialog and remote browser for controls that exist outside every layout, so a future `.ui` change cannot silently orphan a feature again
-   CHANGED: The `lsjson` listing parser and the `--use-json-log` progress parser moved out of the widgets that use them into `src/lsjson_parser.cpp` and `src/job_stats.cpp`, and the regression suite now links those instead of carrying its own copies. Both are covered against chunk boundaries at every byte offset, nested metadata, escaped quotes, trailing spaces, 8 TiB sizes and non-ASCII names

## [2.0.2] - 2026-08-24
### Bug Fixes
-   FIX: Starting minimized can no longer leave the app unreachable. The tray icon is now shown before the window hides at startup, even when launched with `--minimized` or `--tray`, and stored settings from older builds that combine start minimized with a hidden tray icon are repaired on launch (#14, thanks Dwgthomson)
-   FIX: The Preferences dialog now reports "Always show in tray" as on whenever "Start minimized" is checked, so the two settings cannot be saved in a contradictory state

## [2.0.1] - 2026-08-03
### Bug Fixes
-   FIX: Preferences dialog layout on Qt 6 (#13) — dynamically created controls (max concurrent transfers, exclude patterns, SOCKS proxy, Backup/Restore Config, Start minimized) were inserted via layout casts that fail against the .ui's QGridLayouts, leaving them floating over the tab bar and the SOCKS field effectively missing; they are now regular .ui widgets in managed layouts, covered by a layout regression test
-   FIX: Transfer defaults moved from the overcrowded General page to a new Transfers tab, so the exclude-pattern editor and Backup/Restore buttons no longer clip on shorter screens
-   FIX: Preferences minimum size now tracks the layout's computed minimum, so dark-theme/large-font metrics can no longer compress the Interface page until checkboxes and help labels overlap
-   NEW: Start minimized to system tray now implies Always show in system tray (and unchecking the latter clears it), since starting hidden without a tray icon left no way to bring the window back

### Security
-   SECURITY: Saved-task webhook tokens, heartbeat URLs, and shell hook commands are now protected at rest using Windows DPAPI encryption (base64 obfuscation on other platforms); no representative secret appears in plaintext in the JSON task store
-   SECURITY: Transfer dialogs now disclose the reversible non-encrypted fallback used for saved-task sensitive fields when platform encryption is unavailable, and diagnostics redaction covers named API/client/access key forms
-   SECURITY: Saved-task shell hooks (preCommand/postCommand) are now trust-gated — imported or migrated tasks with hooks prompt for user review before execution; hooks set directly in the transfer dialog are trusted implicitly
-   SECURITY: OpenSSF-recommended binary hardening flags added — MSVC `/guard:cf` (Control Flow Guard), `/CETCOMPAT` (Intel CET), `/DYNAMICBASE`; GCC/Clang `-fcf-protection=full`, `-Wl,-z,relro,-z,now` (full RELRO), `_FORTIFY_SOURCE` raised from 2 to 3
-   SECURITY: RC auth regression test gate — automated test scans all source files for RC command construction and fails if any path lacks `--rc-user`/`--rc-pass` or introduces `--rc-no-auth`

### Reliability & Data Safety
-   NEW: Staged transfers now persist across restart — enqueued transfers are saved atomically to `staged.json` and restored on launch
-   NEW: Staged transfer persistence now uses schema v2 and retains execution metadata, including protected hook and notification fields, across restart with automatic v1 migration
-   NEW: Headless accessibility smoke coverage now exercises the main window, transfer, preferences, scheduling, search, and folder-compare surfaces for keyboard focus chains, accessible control names, focus styling, and non-zero layouts
-   NEW: Mount configuration now offers Balanced, Streaming, Offline-friendly, and Custom presets with exact rclone flags, preserved expert options, incompatible-option validation, and periodic stale-mount probes with an explicit remount action
-   NEW: Post-transfer verification — a "Verify integrity after transfer" checkbox in the transfer dialog runs `rclone check` (or `cryptcheck` for crypt remotes) after successful copy/sync operations
-   NEW: Restartable job history — completed transfers now store their command arguments in history; failed or interrupted jobs can be restarted or dry-run previewed from the Job History dialog
-   NEW: Operation option profiles — save, load, and delete named rclone flag profiles in the transfer dialog for repeatable per-remote configurations
-   NEW: Config backup and restore — Preferences dialog now has Backup Config and Restore Config buttons; restore automatically backs up the current config before overwriting
-   NEW: First-run rclone repair assistant — missing or broken rclone shows a guided dialog with Browse, Open Download Page, and Open Preferences options instead of a bare warning
-   NEW: `--version` command-line flag for headless version checks and release smoke tests
-   NEW: Qt Linguist i18n scaffolding — QTranslator loading from bundled and external translation files; Qt LinguistTools CMake integration

### Build & Compatibility
-   CHANGED: Release documentation now describes the repository's local build and release scripts; GitHub Actions, CI-only checks, artifact attestations, and automated publication are not provided here
-   NEW: `scripts/release_check.py` now provides one local release-readiness command for metadata, script, Release build, offscreen tests, and executable version checks
-   NEW: Auxiliary release scripts now have Bash syntax coverage, and `release_windows.cmd --dry-run` validates its artifact/build plan without touching the toolchain or release directory
-   NEW: Local Windows deployment and platform release scripts now run the packaged executable's non-GUI `--version` smoke before release handoff
-   NEW: AppImage releases now embed `gh-releases-zsync` metadata, emit a matching `.zsync` delta file, and verify the update section before handoff
-   FIXED: Mount backend probes, VFS unmount safety checks, and native schedule/status operations now use asynchronous or worker-backed helpers instead of blocking the GUI thread
-   NEW: AppStream metainfo now records release history with dated descriptions and local release-history validation
-   NEW: Remote Health panel shows local disk free/total/usage via rclone `core/disks` (rclone >= 1.74)
-   CHANGED: All 17 C++ test targets now use the Qt QTest framework with QVERIFY/QCOMPARE assertions and proper test reporting
-   FIXED: Cross-remote search cancel now uses async process termination instead of blocking `waitForFinished()`

### Security
-   SECURITY: Local release packaging uses pinned, SHA256-verified linuxdeploy AppImages instead of mutable `continuous` downloads, and the local Windows release path validates the Qt CVE floor.
-   SECURITY: Preview download errors now render remote `rclone` output as plain text, preventing backend error text from being interpreted as rich text.
-   SECURITY: File Properties now escapes remote-provided filenames, hashes, and metadata before rendering rich-text details.
-   SECURITY: Transfer, mount, stream, and notice summaries now force plain-text rendering for path and remote-derived labels.
-   SECURITY: Heartbeat, webhook, and copyurl inputs now reject malformed or non-http(s) URLs before creating network requests
-   SECURITY: The local Windows release Qt baseline was raised from 6.7.* to 6.8.* to avoid CVE-2026-6210 (Qt SVG); the release script validates the Qt version and fails on vulnerable ranges
-   SECURITY: Preview temp files now use sanitized filenames (`QFileInfo::fileName()`) preventing path-traversal via malicious remote filenames
-   SECURITY: Schedule XML temp files now use `QTemporaryFile` with random names instead of predictable paths, preventing symlink/replacement attacks
-   FIXED: Use-after-free in backend feature query — `QPointer` guard prevents callback from accessing destroyed RemoteWidget
-   FIXED: Use-after-free in Remote Health dialog — nested async process callbacks now use `QPointer` guards for dialog widgets
-   FIXED: Preview temp files are now cleaned up on download error (previously leaked)
-   FIXED: Preview of 0-byte files shows "File is empty" message instead of a blank dialog
-   FIXED: Cron expression validation now rejects out-of-range values (e.g., minute 60, hour 25, day 32)
-   FIXED: Cross-remote search button is disabled when no remotes are checked (previously silently searched all)
-   FIXED: Progress dialog now flushes remaining process output before reporting completion (prevents last-line data loss)
-   FIXED: Mount unmount process is cleaned up on start failure via `errorOccurred` signal (prevents memory leak)
-   FIXED: Drag-and-drop of multiple files between remote tabs now creates individual transfers instead of silently dropping all but the first
-   FIXED: Free-form rclone option fields now preserve quoted values with spaces instead of splitting them into broken arguments
-   FIXED: Task store migration now preserves backup-dir retention and bisync conflict-resolution fields in the legacy binary serializer
-   FIXED: Task store JSON loading now fails closed on malformed roots or non-object task entries instead of silently dropping bad data
-   FIXED: Cross-remote search now drains final stdout, handles failed-to-start rclone processes, clears stale error tooltips, and accepts compact lsjson arrays
-   FIXED: Saved task dry-runs no longer leave the in-memory task marked dry-run after launching, and pre-job commands report failed starts without leaving the transfer flow stuck
-   FIXED: Remote listing now consumes the final process output chunk before deciding whether a directory load failed
-   FIXED: Backup retention is now enforced for `{date}` backup-dir snapshots after successful transfers instead of only saving the retain count
-   FIXED: Drag-and-drop uploads now honor the dialog's Enqueue action instead of always starting immediately
-   CHANGED: Remote browser back/forward toolbar buttons no longer advertise removed keyboard shortcuts and remain keyboard-focusable
-   FIXED: Transfer detail capture no longer requires colon in message — any rclone log entry with an `object` field is captured

-   FIXED: High-contrast status badge colors now choose palette-contrasting success/warning/error tones instead of fixed colors
-   FIXED: Cron next-run previews now iterate by local civil minutes so repeated DST hours are not duplicated
-   FIXED: Backup-dir `{date}` placeholders now include milliseconds, process id, and a per-command sequence to avoid same-second collisions

### Reliability & Data Safety
-   FIXED: Serve stream cards now close without blocking the UI or touching a stale rclone process after it has already exited.
-   CHANGED: File previews now download into isolated per-preview temporary folders with cancel/timeout feedback instead of a shared filename-based temp path.
-   CHANGED: Create Remote provider loading, Open/Edit version checks, and file Properties metadata reads now run asynchronously with cancelable loading states instead of blocking the GUI thread.
-   NEW: Dry-run and preview non-mutation contract tests — 6 tests verify `--dry-run` is never lost, never persisted, and always produced exactly once for all operation types
-   NEW: Backend capability registry — opening a remote asynchronously queries `rclone backend features` to cache per-remote capabilities (PublicLink, Move, About, etc.) and gates UI actions accordingly
-   NEW: Windows schedules now use XML-based task creation with `StartWhenAvailable=true` so missed runs are caught up when the machine comes back online
-   NEW: Scheduler golden tests — 20+ tests cover Windows XML, systemd timers, and macOS plists for every interval type
-   NEW: Per-file job audit detail — completed jobs record per-file transfer events (transferred, deleted, skipped, error) with timestamps; viewable and exportable (secrets redacted) from Job History
-   NEW: Remote Health diagnostics panel (Help > Remote Health) — shows rclone version, mount backend, per-remote connectivity and quota status with Copy Report
-   NEW: High-contrast palette support — UI colors derive from system palette when contrast ratio exceeds 12:1 (Windows High Contrast, GNOME High Contrast)
-   NEW: Parsing/serialization regression tests — 10 golden-file tests covering lsjson streaming parser (chunked, Unicode, >4GB, nested metadata) and JSON stats parser
-   NEW: Generalized cloud trash — delete operations use backend-specific trash flags for all supporting providers (Drive, OneDrive, Dropbox); non-Google backends get a Clean Up button for `rclone cleanup`
-   NEW: Cron-expression scheduling — Schedule dialog now supports freeform 5-field cron expressions with a next-5-runs preview alongside the existing simple intervals
-   NEW: Non-blocking background error queue — errors from running transfers accumulate in a status bar badge instead of blocking modal dialogs; click to review all queued errors
-   NEW: Drag between remote tabs — drag files from one remote browser to another tab header to initiate a cross-remote copy
-   NEW: Cross-remote search filters and history — search dialog gains per-remote selection, file type presets, min/max size filters, and persistent search history
-   NEW: Safe inline preview — right-click a file > Preview to view images, text, and code inline; media files open in the system player; 50 MB limit; temp files auto-cleaned
-   NEW: Versioning/snapshot browser — right-click a file > Versions to browse S3/B2/versioned backend versions with timestamps, sizes, and one-click restore to current path
-   SECURITY: Build hardening — added `-fstack-protector-strong`, `-D_FORTIFY_SOURCE=2`, and position-independent code on Linux/macOS; replaced MSVC `/GS-` (stack protection disabled) with `/GS` (enabled)
-   FIXED: Windows schedule listing now uses proper CSV parsing that respects quoted fields with commas; status column is read by index instead of string-searching for "Disabled"
-   FIXED: JSON task store now checks the schema version on read and rejects newer schemas with an informative error instead of silently losing fields
-   FIXED: JSON enum casts from untrusted integers are now clamped to valid ranges instead of producing undefined behavior
-   FIXED: cryptcheck mode in folder compare now labels Source as "Plaintext" and Destination as "Crypt remote" to clarify the required argument order
-   FIXED: rclone selfupdate no longer blocks the UI thread for up to 60 seconds — runs asynchronously with status bar feedback
-   FIXED: Pre-job commands now run asynchronously instead of blocking the UI thread for up to 30 seconds
-   FIXED: File filter (Ctrl+F) now re-applies after directory navigation — newly loaded children are filtered automatically
-   FIXED: Send-To now prompts for a subfolder path within the selected remote instead of always uploading to the root
-   NEW: Back/forward navigation in the remote browser — toolbar buttons and Alt+Left/Right keyboard shortcuts navigate browsing history
-   NEW: Staging queue now supports drag-and-drop reorder
-   NEW: Bookmark manager dialog — Bookmarks > Manage Bookmarks lets you reorder bookmarks via drag-and-drop and delete with the Delete key
-   NEW: Bisync resync recovery — failed bisync jobs show a Resync button that re-runs with `--resync` to reset bisync state
-   NEW: Transfer performance presets — a Preset dropdown in the transfer dialog offers Default, Large Files, Many Small Files, and Low Bandwidth configurations that auto-fill transfers/checkers/bandwidth
-   NEW: macOS scheduler uses `StartCalendarInterval` for daily/weekly schedules so users can set a specific hour; uses `launchctl bootstrap`/`bootout` with fallback to deprecated `load`/`unload`
-   NEW: Linux scheduler now generates systemd user timers with `Persistent=true` on systems with systemd, falling back to crontab when systemd is unavailable

### Build & Compatibility
-   NEW: SECURITY.md vulnerability disclosure policy
-   CHANGED: Top-level CMakeLists.txt cleaned up — removed dead Qt5/Qt5WinExtras/Qt5MacExtras fallback code
-   SECURITY: Schedule manager task name sanitizer now allowlists alphanumeric, dash, underscore, dot, and space only — blocks crontab newline injection, XML injection in macOS plists, and shell metachar injection across all platforms
-   SECURITY: Linux crontab entries now use single-quote shell escaping for task names, preventing command injection through task names containing `$(...)` or backticks
-   SECURITY: macOS launchd plist generation now XML-escapes `&`, `<`, `>` in task names and paths
-   SECURITY: Remote URL upload (copyurl) now validates URL scheme — only http:// and https:// are allowed, blocking `file://` local-file-read attacks
-   FIXED: Google Drive trash listing was broken — `readAllStandardOutput()` returned empty data because `MergedChannels` mixed stderr into the output buffer; switched to `SeparateChannels` and made the call async to stop blocking the GUI for up to 30 seconds
-   FIXED: File properties dialog switched from `MergedChannels` to `SeparateChannels` so hash/metadata output is parsed correctly
-   FIXED: Transfer dialog grid row collision — backup-dir, bisync conflict-resolve, watch-folder, validation, and preview widgets were all fighting for rows 13-14; reassigned to distinct rows 14-19 so all fields are visible
-   FIXED: Cross-remote search results table corruption — sorting was enabled during row insertion, causing Qt to reorder rows before all columns were populated; now disables sorting during each insertion
-   FIXED: Cross-remote search cancel now shows a proper "Search cancelled" status instead of a stale "Searching..." message
-   FIXED: Cross-remote search uses `SeparateChannels` so rclone error messages don't interfere with JSON parsing
-   FIXED: Pause button now hides when a transfer finishes — previously remained visible and clickable (no-op but confusing)
-   FIXED: Auto-mount on launch now validates that each remote still exists before attempting to mount, and requires a non-empty mount point — previously attempted mounts on deleted remotes with empty paths, entering a futile retry loop
-   FIXED: Staging queue "Run All" on an empty queue now shows "Staging queue is empty" instead of the misleading "All staged transfers started"
-   FIXED: Storage usage dialog now shows "N/A" for negative quota values (returned by some backends for unknown quotas) instead of displaying "16 EiB"
-   FIXED: Send To handler now includes default exclude patterns and uploads to the remote root correctly
-   NEW: Staleness detection and overdue-job alerting — a background timer checks job history against scheduled tasks every 5 minutes; if a scheduled task hasn't run successfully within its expected interval + margin, a tray notification warns about the overdue task(s)
-   NEW: Auto-update capability — rclone update dialog now offers a "Run selfupdate" button that upgrades rclone in place; browser update dialog offers an "Open Downloads" button that launches the GitHub releases page directly
-   NEW: Windows Explorer "Send to remote" integration — Help > Install Explorer Send To creates a shortcut in the Windows SendTo folder; right-click files in Explorer > Send to > Upload to Remote starts an upload to a chosen remote
-   NEW: Bisync conflict-resolution options — when Bisync is selected in the transfer dialog, a conflict-resolution dropdown appears with strategies (newer/older/larger/smaller/path1/path2); the chosen strategy is passed via `--conflict-resolve`
-   NEW: Backup-dir retention policy — the transfer dialog now has a "Backup dir" field supporting `{date}` placeholders for auto-dated snapshot folders, plus a "Retain backups" count to limit how many snapshots are kept
-   NEW: Bandwidth timetable editor — a "..." button next to the bandwidth field opens a table editor for rclone's time-of-day bandwidth syntax; add/remove rows, see a live preview of the generated `--bwlimit` flag
-   CHANGED: Tasks now stored as human-readable JSON (`tasks.json`) instead of binary `tasks.bin`. Existing binary task files are automatically migrated on first load. The JSON format is indented and includes all task fields for easy hand-editing and version control.
-   NEW: Cross-remote search — File > Search Remotes fans out `rclone lsjson -R --include` across all configured remotes, streaming matches into a sortable results table with remote, path, size, and modification time; cancellable; double-click a result to open its location
-   NEW: Quick bandwidth snail toggle — a "Slow/Full" button in the status bar instantly drops all new transfers to 128K or restores full speed with one click
-   NEW: cryptcheck mode in folder compare — the Compare Folders dialog now has a "Use cryptcheck" checkbox for verifying crypt remotes against their plaintext source
-   NEW: Support bundle now includes `--dump curl` usage tip for capturing HTTP requests as curl commands in bug reports
-   NEW: Path bookmarks — right-click any item in the remote browser to "Bookmark this path"; bookmarks appear in the File > Bookmarks menu for one-click access to deep remote paths
-   NEW: File properties dialog — right-click a file and choose Properties to see size, modification time, MIME type, all available hashes (including BLAKE3/XXH3/XXH128), and backend metadata via `rclone lsjson --stat --hash -M`
-   NEW: Transfer staging queue — an "Enqueue" button in the transfer dialog adds operations to a staging list on the Tasks tab for batch review; "Run All" executes all staged transfers at once, "Clear" discards them
-   NEW: Dual-pane interface — a "Dual Pane" button opens a side-by-side split view with two remote browsers in a QSplitter; pick the left and right remotes (or local filesystem) for Commander-style browsing
-   NEW: Native OS task scheduling — the #1 most requested feature. Select a saved task and click Schedule to install a native OS scheduled task (Windows Task Scheduler, crontab on Linux, launchd on macOS) that runs the task via `--run-task` without the app being open. Supports 15m/30m/hourly/daily/weekly intervals with configurable start time. Unschedule removes the OS entry.
-   NEW: Serve management — right-click a folder to start `rclone serve` with protocol selection (HTTP, WebDAV, FTP, DLNA, S3, NFS) and configurable listen address
-   NEW: SOCKS proxy support — the proxy settings now include a SOCKS proxy field (socks5://host:port) that sets `ALL_PROXY` for rclone, completing the HTTP/HTTPS/SOCKS proxy configuration
-   NEW: Visual exclude filter builder — the transfer dialog's exclude area now has quick-add buttons for common patterns (temp files, OS junk, Git, Node modules, hidden files) that append to the exclude list
-   NEW: Extended mount dialog — the mount action now shows a proper dialog with mount point input, VFS cache mode picker (off/minimal/writes/full), and a read-only toggle; settings persist across sessions
-   NEW: Remote-to-remote transfers — right-click any file or folder and choose "Copy to Remote..." to copy directly between two remotes without downloading locally
-   NEW: Job queue manager — a configurable "Max concurrent transfers" setting in Preferences (default: unlimited) queues excess transfers and starts them as slots free up
-   NEW: Pause and resume running transfers — a Pause button on each job suspends the rclone process (NtSuspendProcess on Windows, SIGSTOP on Unix) and shows a "Paused" status; click again to resume
-   NEW: Live throughput sparkline per job — each running transfer shows a 60-sample speed-over-time graph in the details pane, drawn with the accent color and gradient fill
-   NEW: Bisync (bidirectional sync) GUI — a Bisync radio button in the transfer dialog runs `rclone bisync` between source and destination; disabled when rclone < 1.58
-   NEW: CLI interface to run saved tasks — `--run-task "My Task"` runs a saved task headlessly without opening the GUI and exits with rclone's exit code; `--list-tasks` prints all saved task names
-   NEW: Tiles/icon view for remotes list — a toggle button switches between list and tile/icon grid layout; the preference persists across sessions
-   NEW: Browse Google Drive trash — a Trash button on Google Drive tabs lists trashed files with sizes via `--drive-trashed-only`
-   NEW: Multi-file download auto-generates `--include` filters — selecting multiple files and clicking Download copies the parent folder with `--include` flags for each selected file
-   NEW: Auto-mount remotes on launch — right-click a remote and enable "Auto-mount on launch"; the remote mounts automatically on startup after the remote list loads
-   NEW: Start minimized to system tray — a preference and `--minimized`/`--tray` command-line flags let the app launch hidden in the tray; useful with auto-start at login
-   NEW: Multiple config file support — File > Switch Config menu lets you add rclone.conf files and switch between them; the active config is checkmarked, and switching reloads the remote list immediately
-   NEW: File filter in remote browser — Ctrl+F opens a filter bar above the tree view that hides non-matching files by name within the current directory listing
-   NEW: Dedupe GUI — right-click a folder in the remote browser to run `rclone dedupe` with a mode picker (skip, first, newest, oldest, largest, smallest, rename)
-   NEW: Google Drive deletes now use trash — delete operations on Google Drive remotes automatically include `--drive-use-trash` so files go to Google Drive's trash instead of being permanently deleted
-   NEW: Retry failed jobs — failed transfers show a Retry button that re-runs the same transfer with the original arguments
-   NEW: Storage usage per remote — right-click a remote in the list to see total/used/free/trash space via `rclone about --json`
-   NEW: Remote URL upload (`copyurl`) — right-click a folder in the remote browser to download a file from any URL directly to that remote path via `rclone copyurl`
-   NEW: Global bandwidth limit control — an editable field in the status bar sets a persistent `--bwlimit` that applies to all new transfers when the per-job bandwidth is empty
-   NEW: Real-time error log panel — a collapsible "Error Log" pane on the Jobs tab streams errors and warnings from all running transfers, mounts, and streams as they happen
-   NEW: Default exclude patterns — a multi-line field in Preferences lets you set global exclude patterns (e.g. `*.tmp`, `.DS_Store`) that apply to all transfers automatically
-   NEW: Global transfer statistics — a persistent counter in the status bar shows cumulative bytes, files, and jobs across all sessions
-   NEW: Auto-hide encrypted remote backends — when a crypt remote exists, the underlying unencrypted remote is automatically hidden from the remotes list via `rclone config dump` parsing
-   NEW: Multi-select and batch run for saved tasks — Shift/Ctrl-click to select multiple tasks, then Run or Dry Run all at once; batch delete also supported
-   NEW: Saved tasks list now has a search/filter field that matches task name, source, and destination paths
-   NEW: Streaming now passes the filename to the player window title — mpv gets `--force-media-title` and VLC gets `--meta-title` so the player shows the actual file name instead of `fd://0` or `stdin`
-   NEW: Saved upload tasks can watch a local source folder and rerun after debounced filesystem changes, with active watches rebuilt on restart and pause/resume controls in the tray menu
-   NEW: Remote files can be opened for edit from the browser context menu; the app downloads to a temporary session file, watches saves, prompts on remote conflicts, and re-uploads changes
-   NEW: Remote browser paths now render as clickable breadcrumbs with sibling-folder dropdowns, plus an editable path mode via Ctrl+L, empty-bar click, Enter, and Escape
-   NEW: Folder comparison view runs `rclone check --combined`, filters matched/different/missing/error rows, and queues selected copy/delete repair jobs from the results
-   NEW: Job history now records completed transfer runs with timing, bytes, files, errors, and exit status; File and tray menus expose the history, and the tray icon distinguishes idle, active, and failed states
-   CHANGED: Dropped Qt 5 dual support — Qt 6.4 is now the minimum; all Qt5 ifdefs, QtWinExtras/QtMacExtras imports, High-DPI scaling workarounds, and the former Qt5 build-matrix leg are removed
-   NEW: Notification webhooks — saved tasks can POST a JSON status payload (task name, status, error) to Discord, Gotify, or any webhook URL on job completion; includes a Discord-compatible `content` field
-   NEW: Remote context menu with "Test Connection" (bounded lsjson probe) and "Duplicate Remote" (rclone config copy); right-click a remote in the list to access both
-   NEW: OAuth token-expiry detection — when a remote listing fails with a token-expired or unauthorized error, the app offers a one-click "Reconnect" button that runs `rclone config reconnect` in a terminal to re-authenticate
-   NEW: Dry-run diff preview in the transfer dialog — a "Preview Changes" button runs the transfer with --dry-run and shows which files would be added, changed, or deleted inline before committing; JSON log output is parsed into readable messages
-   NEW: Redacted diagnostics and support bundle — Help > Copy Diagnostics copies environment/capability info to the clipboard; Help > Save Support Bundle writes a full report including recent job/mount output with secrets (passwords, tokens, rc credentials) automatically redacted
-   NEW: Runtime capability and dependency gates — a `RcloneCapabilities` helper detects rclone version, config path, Qt version, mount backend, and feature support (--name-transform, --list-cutoff, bisync, job/batch); the About dialog shows environment info; Help > Copy Diagnostics copies a full summary to the clipboard for bug reports; the transfer dialog disables --name-transform when rclone < 1.74
-   NEW: Pre/post job hooks — saved tasks can run a shell command before and/or after the transfer; a failing pre-command prompts to continue or abort; post-commands run detached after job completion
-   NEW: Multi-file selection in the remote file browser — Shift-click and Ctrl-click select multiple files and folders; batch delete works on all selected items; single-item actions (rename, move, mount, stream, link) are disabled when multiple items are selected
-   NEW: Transfer dialog exposes rclone's `--name-transform` flag (rclone >= 1.74) for file name transformations such as lowercase conversion or regex replacements
-   NEW: Heartbeat monitoring integration — saved tasks can have an optional URL (Healthchecks.io, ntfy.sh, or any HTTP endpoint) that is pinged on job completion; success sends GET to the URL, failure sends GET to URL/fail
-   CHANGED: Directory listings now use streaming JSON parsing — each `lsjson` object is parsed incrementally as data arrives instead of accumulating the entire response and parsing it as one block; this eliminates peak memory duplication on directories with hundreds of thousands of entries
-   CHANGED: RcloneRcEngine runtime requests (job status, stats, stop) now use async `QNetworkReply` signal/slot completion instead of blocking nested `QEventLoop` — eliminates GUI freezes and reentrancy risks during concurrent RC-based transfers; synchronous event loop retained only for the one-time rcd startup ping
-   CHANGED: Saved tasks now use a versioned task-store header with task count; legacy headerless `tasks.bin` files are loaded, migrated forward, and rewritten automatically while corrupt/newer schemas still fail safely
-   NEW: Added an optional Windows Credential Manager mode for encrypted `rclone.conf` passwords; rclone now receives the password through `--password-command` and a console helper instead of inherited `RCLONE_CONFIG_PASS`
-   NEW: Added a generated New Remote picker backed by `rclone rc --loopback config/providers`, so the creation flow lists the backend types supported by the installed rclone instead of relying on a stale hardcoded list
-   NEW: Added a lazy `RcloneRcEngine` that runs transfer jobs through a long-lived authenticated `rclone rcd` with `core/command`, `core/stats`, and `job/stop`; legacy process spawning remains the fallback
-   FIXED: Remote New Folder and Rename destination paths now use rclone-style path joining instead of `QDir::filePath`, avoiding macOS/remote path edge cases
-   FIXED: Google Photos album folders now use recursive `lsjson --files-only` listing so album contents appear instead of empty folders
-   FIXED: Linux/AppImage portable startup no longer builds config and lock paths from an empty `XDG_CONFIG_HOME`; AppImage portable mode now matches `$APPIMAGE.config` explicitly
-   FIXED: Startup now removes stale single-instance lock files left by crashed or force-killed sessions and reports the owning pid for real live locks
-   FIXED: Remote browser path state now preserves `lsjson` paths and special punctuation/trailing spaces instead of rebuilding every child path with `QDir::filePath`
-   FIXED: Mount widgets now keep mounts alive by default and automatically remount after unexpected rclone exits with capped backoff
-   FIXED: Windows unmount now checks the mount's rc `vfs/queue`/`vfs/stats` state and warns before unmounting with pending VFS uploads
-   FIXED: Move now uses `rclone moveto` with an explicit destination path so moving a folder preserves the folder wrapper instead of moving only its contents
-   FIXED: Destructive actions now warn when the selected row has duplicate sibling names, preventing silent multi-delete/move/rename surprises on remotes such as Google Drive
-   FIXED: Config editing now warns when jobs, mounts, or streams are active and can defer the change or continue explicitly; modified custom rclone configs note that remotes were reloaded
-   CHANGED: Export file lists now use `rclone lsjson --recursive --files-only` instead of regex-parsing `rclone lsl`; CSV output quotes fields safely and malformed JSON produces a visible error instead of silently dropping entries
-   CHANGED: Transfer progress now uses `--use-json-log` instead of regex-parsing `--stats` text output — eliminates the recurring "new rclone broke progress display" failure mode; per-file progress bars work reliably across all rclone versions
-   CHANGED: File listing now uses `rclone lsjson` instead of regex-parsing `lsd`/`lsl` text output — filenames with special characters (`[](){}`, colons, slashes, trailing spaces, Unicode) no longer silently disappear from the browser; one process per listing instead of two
-   FIXED: Drag and drop of multiple files now works — previously only single-file drops were accepted; all URLs are validated as local files
-   FIXED: Corrupt or incompatible `tasks.bin` no longer silently discards every saved task — the bad file is renamed aside (`tasks.bin.corrupt`) and a warning dialog explains what happened
-   FIXED: Streaming player and rclone cat processes are now parented to the main window — no orphaned processes on app close; player error path also cleans up the rclone pipe; stream cancel kills a hung player after 2 s
-   FIXED: Icon caches are bounded (defensive 1024-extension cap) to prevent unbounded memory growth in edge-case sessions
-   FIXED: Saved tasks could be lost — task file is now written atomically (QSaveFile), so a crash mid-write no longer wipes every saved task
-   FIXED: App silently closed at startup when `rclone version` failed for any reason other than a missing password (Win10/11 "auto-close on startup") — it now reports the actual rclone error and opens Preferences; cancelling the encrypted-config password prompt also keeps the app open
-   FIXED: Use-after-free crash when deleting a folder while file icons were still loading (Item destructor checked the parent's state instead of the child's)
-   FIXED: First directory listing sorted with uninitialized sort state (undefined behavior on first load)
-   FIXED: Crash when an action (refresh/rename/move/delete/mount/etc.) fired with nothing selected in the file tree or remotes list
-   FIXED: rclone listing failures now surface a warning with rclone's stderr instead of showing a silently empty folder
-   FIXED: Closing the app with multiple running jobs could skip cancelling some of them (layout mutated during iteration)
-   FIXED: "Dry run" followed by a validation error then "Run" silently ran the job as a dry run (sticky flag)
-   FIXED: A player command that fails to start now stops the rclone stream and reports it (previously undetectable — rclone kept piping into a dead process)
-   FIXED: Stray empty arguments passed to rclone when extra options contained multiple spaces; blank `--exclude` patterns from empty lines in the Export dialog
-   FIXED: "Drive shared with me" checkbox is now per-tab — two open Google Drive tabs with different Shared states no longer race each other through a global setting
-   FIXED: Transfer mode (Copy/Move/Sync) was never remembered between transfers (radio buttons missing from the settings writer)
-   FIXED: Clearing a multi-line option (e.g. exclude list) did not remove the previously saved value
-   FIXED: Long-running transfers, streams and mounts no longer grow the in-memory log unbounded (capped at 10k lines, old lines scroll away instead of the whole log being wiped)
-   FIXED: Transfer dialog leaked a JobOptions object on every plain (non-saved) run

### Security
-   SECURITY: Mount startup now warns once per detected version for vulnerable WinFsp (CVE-2026-3006, WinFsp <= 2.1.25156) and for old macFUSE versions before 5.2
-   SECURITY: `SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32)` called early in main on Windows to prevent DLL planting from the application directory
-   SECURITY: rclone executable paths ending in `.bat` or `.cmd` are now rejected (BatBadBut, CVE-2024-24576)
-   SECURITY: Windows mounts now authenticate the rclone remote-control endpoint with a random per-mount credential — prevents CVE-2026-41176 (CVSS 9.2) and CVE-2026-49980 (CVSS 9.8) exploitation via unauthenticated loopback rc
-   SECURITY: Startup warns (once per version) when the detected rclone is older than 1.74.3, with a link to the affected advisories
-   SECURITY: macOS `rclone config` no longer writes a world-readable script with a fixed predictable name in shared `/tmp` (symlink/pre-creation hazard) — it now uses a unique, user-only file in the per-user temp dir
-   SECURITY: Deleting a saved task now asks for confirmation

### Build & Compatibility
-   NEW: REUSE 3.3 compliance via `REUSE.toml` with glob-pattern annotations and `LICENSES/MIT.txt` — machine-verifiable SPDX licensing for distro packaging and license checks
-   CHANGED: Manual release scripts modernized — Windows targets VS 2022+/Qt 6/x64-only with fail-fast dependency checks; Linux drops CentOS 7/OpenSSL 1.1/i686/armhf assumptions and supports x86_64 and aarch64 with distro Qt 6; macOS supports Apple Silicon Homebrew paths and uses `macdeployqt -dmg`
-   CHANGED: Desktop file, metainfo, and installed icons now use the reverse-DNS app ID (`io.github.sysadmindoc.rclonebrowserng`) required by Flatpak/Flathub; `setDesktopFileName` updated for Wayland focus-stealing compliance
-   CHANGED: Consolidated duplicate `getNiceSize()` helper from item_model.cpp, job_widget.cpp, and rc_job_widget.cpp into a single `GetNiceSize()` in utils
-   CHANGED: Removed dead macOS 10.9-10.13 code paths (dark mode and icon sizing) — deployment target has been macOS 11.0 since the Qt 6 port
-   NEW: macOS mount startup now detects FSKit-capable macFUSE, fuse-t, and rclone `nfsmount`; it prefers userspace-capable backends and only warns when no modern backend is available
-   FIXED: Installed identity now consistently uses Rclone Browser NG across the app display name, main window, Linux desktop entry, macOS bundle display name, Windows installer metadata, and local metadata validation
-   NEW: WinFsp detection — mounting on Windows now checks for WinFsp and offers a download link if missing, instead of failing with a cryptic rclone error
-   FIXED: AppStream metainfo rewritten for NG identity (`io.github.sysadmindoc.rclonebrowserng`), installed to `share/metainfo/`, and embedded in AppImage — unblocks Flathub and distro packaging
-   FIXED: Qt 6 Windows/macOS builds did not compile — QtWinExtras `QtWin::fromHICON` replaced with `QImage::fromHICON`, missing Windows shell/COM headers included, `QFileInfo` explicit-constructor errors fixed, COM initialized on the icon worker thread
-   FIXED: Robust rclone version parsing — beta/suffixed versions (e.g. `1.67.0-beta…`) can no longer throw
-   FIXED: Version string read from VERSION file is trimmed (stray newline no longer corrupts the About box / update check)

### UX
-   CHANGED: Main remotes, saved tasks, and staging queue panels now use consistent framed empty, loading, and no-match states instead of blank panes or disabled placeholder rows; the remotes filter and view toggle share a compact tools row.
-   CHANGED: Refined remote-browser and job-card interactions: disabled toolbar actions now explain what selection/state is required, stop/cancel/unmount controls show immediate "Stopping" feedback without routine confirmation dialogs, and long-running stop paths no longer block the UI thread
-   CHANGED: Extended the native polish system to data tables and dialog button bars; cross-remote search, folder compare, job history, bandwidth schedules, and saved-task filtering now have clearer empty states, disabled states, row selection, focus styling, and calmer inline feedback
-   CHANGED: The New Remote flow now uses a guided dialog with explanatory helper text, inline validation, focus/error styling, clearer provider descriptions, clearable fields, and provider matching by exact rclone prefix as well as display name
-   CHANGED: Transfer and export dialogs now keep required-field feedback inline with highlighted fields instead of interrupting users with modal warning boxes
-   CHANGED: Progress dialogs now show explicit Running/Finished/Failed states and recover cleanly when rclone cannot start
-   CHANGED: The remotes filter now shows a calm no-results row instead of leaving the list blank
-   CHANGED: Remote browser right-click actions now open from one coherent context menu, including folder Archive and Speed Test tools, instead of showing separate menus
-   CHANGED: Removed shortcut-only command bindings and mnemonic markers from the main and remote browser surfaces; actions are now exposed through visible buttons, menus, tabs, and context menus
-   CHANGED: Deepened the native Qt polish system with refined menu/tab/list/tree/scrollbar/dialog styling, stronger focus and disabled states, clearer status badges, consistent action bars, smoother read-only telemetry fields, and better accessible names across the main shell, remote browser, jobs, mounts, streams, transfers, export, progress, and preferences surfaces
-   CHANGED: Added a shared Qt polish layer for cohesive light/dark styling, stronger focus/hover/disabled states, clearer empty states, refined action hierarchy, bounded remote icon sizing, and more accessible labels across remotes, tasks, jobs, mounts, streams, transfers, export, progress, and preferences dialogs
-   FIXED: Job widgets now cap per-file progress rows and show an overflow count so many small active transfers cannot balloon or glitch the layout
-   FIXED: Long rclone version/path status text no longer forces the main window layout wider or overlaps nearby content; the full text remains available as a tooltip
-   NEW: Launching a second instance now focuses the already-running window instead of showing an error dialog (QLocalServer IPC replaces the QLockFile-only approach)
-   NEW: Open remote tabs are saved on app close and restored on next launch; tabs whose remote no longer exists are silently skipped
-   NEW: Typeahead filter field above the remotes list for users with many configured remotes; its clear button resets the filter
-   NEW: Large directory listings pass `--list-cutoff` to rclone (>= 1.74) for on-disk sorting, reducing rclone memory usage on backends with very large directories
-   NEW: Right-click a saved task to export it as a standalone .sh, .bat, or .ps1 script for OS schedulers
-   NEW: Confirmation dialog before deleting a saved task
-   NEW: Failed jobs auto-expand their details and output so the cause is immediately visible
-   NEW: Inverted (light) remote icons are picked from the effective palette, so OS-level dark themes (Windows 10/11, macOS Mojave+) get readable icons — not just the app's own dark mode
-   CHANGED: File-browser action buttons wrap to two rows — the window now fits laptop screens and tiling WMs (was forced to ~1230px minimum width)
-   CHANGED: Dark mode now follows the OS dark theme on Windows/Linux (Qt 6.5+) without needing the manual checkbox; the checkbox still works as an override
-   CHANGED: Dark mode covers disabled controls, placeholder text and tooltips; "Finished" status no longer renders black-on-dark; status colors are theme-safe in both modes
-   CHANGED: Rebranded About box, update check, and release links to RcloneBrowserNG
-   CHANGED: Clearer empty-jobs message; preferences icon-size and proxy options are proper radio groups; file sizes show one decimal (e.g. "1.5 G")
-   FIXED: GitHub update checks are now fully async — no GUI freeze at startup (was up to 20 s with two blocking QEventLoop calls); check-date is only recorded after a successful response so an offline launch retries next time
-   FIXED: Preferences showed "alternating row colours" and "dark mode" defaults that didn't match actual behavior
-   FIXED: Stream job mislabeled the player command as "Folder:"; assorted label typos ("transfering", "locaction")

## [2.0.0] - 2026-06-10
### Critical Fixes
-   FIXED: rclone v1.56+ output parsing — Size, Bandwidth, ETA, and transfer progress fields work again with modern rclone (broken since 2021)
-   FIXED: Qt 6 port — builds with both Qt 5.15+ and Qt 6, required for Wayland and modern Linux distros
-   FIXED: Qt 5.15 deprecated API compile errors (QProcess::start, QString::split, QRegExp removal)

### Bug Fixes
-   FIXED: Config button broken on modern Linux — added support for gnome-terminal 3.38+ (-- flag), kitty, alacritty, wezterm, foot, tilix, and other modern terminals
-   FIXED: DELETE command blocks entire GUI — now runs as async background job in the Jobs tab
-   FIXED: rclone keeps running after job cancellation — graceful SIGTERM with 5s timeout before SIGKILL
-   FIXED: Clipboard "copy command" broken with spaces in path — arguments now properly quoted
-   FIXED: Global lockfile blocks multi-user environments — per-user lock file names
-   FIXED: Mount multiple remotes fails — RC port derived from full path hash instead of first character
-   FIXED: UI freezes on failed fusermount unmount — 10s timeout with forced termination fallback
-   FIXED: Crash after closing stream then stream job — prevented double-close segfault
-   FIXED: Exclude filter empty lines passed as blank --exclude arguments
-   FIXED: Export output UTF-8 encoding on non-English Windows (Qt 6 default)
-   FIXED: Notification title shows proper "Rclone Browser" instead of "rclone-browser"

### Build System
-   CMake modernized: AUTOMOC/AUTOUIC/AUTORCC, dual Qt5/Qt6 discovery
-   C++17 standard on non-MSVC platforms
-   macOS deployment target raised to 11.0 (Apple Silicon / Qt 6 requirement)
-   Replaced QRegExp with QRegularExpression throughout
-   macOS: modernized dock icon API, replaced QtMac::fromCGImageRef

## [1.8.0][1.8.0] - 2020-02-17
-   NEW: http(s) proxy configuration for rclone
-   NEW: remotes icons size option selector
-   NEW: directories tree display for remotes
-   NEW: rclone extra default options for all operations (e.g. --fast-list)
-   NEW: added "Public Link" button to remote view
-   FIXED: option to show hidden files and folders was not always working as expected
-   FIXED: for sftp server default to home user directory (as normal sftp would do)
-   FIXED: an issue when on Windows local remote only allowed to browse drive C:
-   FIXED: problem using rclone and rclone.conf when path contained spaces
-   FIXED: bandwidth box on jobs tab is too small for fast connections
-   bunch of usual small tweaks and fixes

## [1.7.0][1.7.0] - 2019-11-27
-   NEW: built all releases with the latest Qt 5.13.2
-   NEW: changed Linux releases format to AppImage only
-   NEW: changed macOS release format to dmg image file
-   NEW: added installer for Windows releases - implemented using [Inno Setup](https://github.com/jrsoftware/issrc)
-   NEW: added Linux i386 release
-   NEW: changed macOS release compilation options to make it work on all macOS versions starting with 10.9
-   NEW: added portable mode for macOS and Linux
-   NEW: on Linux multiple terminals are tried for rclone config ($TERMINAL then gnome-terminal followed by xfce4-terminal, xterm, x-terminal-emulator and konsole)
-   NEW: enabled Qt HighDpiScaling - should help people with high DPI monitors
-   NEW: added dark mode - configurable via preferences or system setting (newer macOS) - thank you @noaione for initial PR
-   changed preferences window - added tabs to create more space for new options
-   fixed Windows portable mode
-   fixed mount/unmount on FreeBSD
-   disabled mount on OpenBSD and NetBSD (as not supported by rclone)
-   updated build and install for Linux - now all files will be installed in /usr/local root
-   fixed possible crashes when old rclone is used (with different version information output)
-   fixed an issue with long file names leading sometimes to inaccurate transfer progress bar display
-   added additional info to file progress bar tooltip - individual file stats
-   changed program icon
-   bunch of usual small tweaks and fixes

## [1.6.0][1.6.0] - 2019-10-27
-   fixed Windows mount/unmount (requires rclone v1.50+)
-   Rclone Browser checks now for used rclone version (mount is disabled in Windows if rclone <v1.50)
-   added default download/upload folders - configurable in settings
-   add default download/upload extra options - configurable in settings
-   added available updates' notifications for both Rclone Browser and rclone - can be turned on/off in settings
-   all mount options are configurable via settings - generic "rclone mount remote local" is used without any options specified
-   default mount option (in settings) is "--vfs-cache-mode writes"
-   Google Drive with "shared with me" option on is always mounted as read-only
-   Windows deployment includes now all required runtime files for users without MSVCR installed
-   added ftp, MS Azureblob and Google Photos remote icons
-   modified main application window status bar to save space
-   released binary for Windows 32 bits
-   released binary for armhf 32 bits - for Raspberry Pi running raspbian
-   bunch of usual small tweaks and fixes

## [1.5.3][1.5.3] - 2019-10-24
-   Windows only update - include all required runtime dll files

## [1.5.2][1.5.2] - 2019-09-27
-   code cleanup - clean compilation with -Werror enabled, GCC8 compilation fixed
-   add tooltips showing rclone options used to all transfer window options
-   Google "drive shared with me" caused multiple of issues - now all should work
-   as always small cosmetic UI improvements - still plenty to do but core functionality was first

## [1.5.1][1.5.1] - 2019-09-25
-   after task edit initiated by double click main window does not get proper focus back and subsequent Run click might lead to wrong task execution. For time being I disable double click edit - until proper fix is produced.

## [1.5][1.5] - 2019-09-25
-   tasks - jobs can be saved/edited/run/deleted. No need creating the same job again and again.
-   on Google drive DriveSharedWithMe can be mounted to local filesystem
-   DriveSharedWithMe checkbox is now disabled for non Google destinations - it is Google only feature and turning it on for other destinations does not make sense - could even crash the browser.
-   verbose option is now always on and has been removed from UI - which means that stats will be always displayed. No more wondering how long it is going to take for some long job to finish.
-   fixed an issue with local remote on Windows when local drive content was not properly displayed
-   replaced remote Amazon icon with generic S3 one. S3 became name on its own and almost de-facto standard in cloud access used by many rclone supported destinations
-   new application logo

## [1.4.1][1.4.1] - 2019-09-18
-   small GUI tweaks to make all progress fields always visible (they were too small for large transfers) and adjust some screen sizes to make all GUI elements visible
-   update all builds with latest Qt (5.13.1)

## [1.4][1.4] - 2019-08-23
-   Fix compliation errors and update all builds with latest Qt (5.13)
-   Fix Config button command
-   Further fix and tweak progress display. Add ETA and Total Size fields
-   Fix remotes icons display
-   Add sftp icon
-   Fix progress display for rclone > 1.37 (by DinCahill)
-   Add a Public Link option to the right-click menu (by DinCahill)
-   Add preference: Show hidden files and folders (by DinCahill)
-   Add Mega icon (by DinCahill)
-   Refresh when Shared is toggled (by DinCahill)
-   Disable Upload button for Shared (by DinCahill)
-   Support for shared Google Drive files. Enable the checkbox when you open a remote, and all rclone commands will be passed --drive-shared-with-me (by DinCahill)
-   Set cache mode for mounts (by DinCahill)
-   Fixed missing leading / in path (required for some SFTP servers) (by DinCahill)

## [1.2][1.2] - 2017-03-11
-   Calculate size of folders, issue #4
-   Copy transfer command to clipboard, issue #20
-   Support custom .rclone.conf location, #21
-   Export list of files, issue #27
-   Bugfix for folder refresh not working after rename, issue #30
-   Remember empty text fields in transfer dialog, issue #32
-   Error message when too old rclone version is selected
-   Support portable mode, issue #28
-   Create .deb packages, issue #26

## [1.1][1.1] - 2017-01-31
-   Added `--transfer` option in UI, issue #1
-   Supports encrypted `.rclone.conf` configuration file, issue #2
-   Fixed crash when canceling active stream
-   Added ETA tooltip for transfer progress bars
-   Allow to specify extra arguments for rclone, issue #7
-   Fix for browsing Hubic remotes, issue #10
-   Support high-dpi mode for macOS

## [1.0.0][1.0.0] - 2017-01-29
-   Allows to browse and modify any rclone remote, including encrypted ones
-   Uses same configuration file as rclone, no extra configuration required
-   Simultaneously navigate multiple repositories in separate tabs
-   Lists files hierarchically with file name, size and modify date
-   All rclone commands are executed asynchronously, no freezing GUI
-   File hierarchy is lazily cached in memory, for faster traversal of folders
-   Allows to upload, download, create new folders, rename or delete files and folders
-   Can process multiple upload or download jobs in background
-   Drag & drop support for dragging files from local file explorer for uploading
-   Streaming media files for playback in player like mpv or similar
-   Mount and unmount folders on macOS and GNU/Linux
-   Optionally minimizes to tray, with notifications when upload/download finishes

[1.8.0]: https://github.com/kapitainsky/RcloneBrowser/releases/tag/1.8.0
[1.7.0]: https://github.com/kapitainsky/RcloneBrowser/releases/tag/1.7.0
[1.6.0]: https://github.com/kapitainsky/RcloneBrowser/releases/tag/1.6.0
[1.5.3]: https://github.com/kapitainsky/RcloneBrowser/releases/tag/1.5.3
[1.5.2]: https://github.com/kapitainsky/RcloneBrowser/releases/tag/1.5.2
[1.5.1]: https://github.com/kapitainsky/RcloneBrowser/releases/tag/1.5.1
[1.5]: https://github.com/kapitainsky/RcloneBrowser/releases/tag/1.5
[1.4.1]: https://github.com/kapitainsky/RcloneBrowser/releases/tag/1.4.1
[1.4]: https://github.com/kapitainsky/RcloneBrowser/releases/tag/1.4
[1.2]: https://github.com/mmozeiko/RcloneBrowser/releases/tag/1.2
[1.1]: https://github.com/mmozeiko/RcloneBrowser/releases/tag/1.1
[1.0.0]: https://github.com/mmozeiko/RcloneBrowser/releases/tag/1.0.0

## Roadmap archive — 2026-08-10 — ROADMAP.md

<details>
<summary>Original roadmap snapshot</summary>

```markdown
# ROADMAP — RcloneBrowserNG

> Community continuation of [kapitainsky/RcloneBrowser](https://github.com/kapitainsky/RcloneBrowser) (itself a fork of [mmozeiko/RcloneBrowser](https://github.com/mmozeiko/RcloneBrowser)).  
> Both upstream repos are abandoned (last activity: Dec 2020 / 2018 respectively).  
> This roadmap consolidates **every** open issue, unmerged PR, and community request from the entire upstream/fork ecosystem.
>
> Items blocked on credentials, external submissions, unimplemented dependencies, or hardware → `Roadmap_Blocked.md`.

## Competitive Landscape

For context — active alternatives as of June 2026:

| Project | Stars | Stack | Status | Key Differentiator |
|---------|-------|-------|--------|--------------------|
| [rclone-ui](https://github.com/rclone-ui/rclone-ui) | 2,100 | TypeScript/Tauri | Active (v3.6.0) | Cron scheduling, dual-panel Commander, 7 langs, WinGet/Homebrew/Flathub. **Caution: #218 dry-run may execute real sync** |
| [RClone Manager](https://github.com/Zarestia-Dev/rclone-manager) | 933 | Angular/Tauri | Active (v0.2.7) | Fastest-growing. FS watchers, alert actions (toast/webhook/email/Telegram/script), Docker headless, Crowdin i18n, performance presets |
| [Celeste](https://github.com/hwittenborn/celeste) | 1,616 | Rust/GTK4 | **Archived Nov 2025** | Was Linux-only bisync — lane now open |
| [rclone-webui-react](https://github.com/rclone/rclone-webui-react) | 1,562 | JavaScript | Stale (5yr no release) | Superseded by `rclone gui` (v1.74.0) |
| [rem](https://github.com/liriliri/rem) | 603 | Electron | Active (v1.4.0, Dec 2025) | "Open source RcloneView" — file preview, multi-window, media preview |
| [rclone-webui-angular](https://github.com/yuudi/rclone-webui-angular) | 359 | Angular | Slowing (10mo no release) | Web alternative, GPG-signed releases |
| [H4R1B0/rclone-gui](https://github.com/H4R1B0/rclone-gui) | Low | Swift | Active (v1.6.0, 521 tests) | macOS-native. Cloud trash (10 providers), bookmarks, bulk rename, back/forward nav. Zero visibility |
| [yet-another-rclone-dashboard](https://github.com/outlook84/yet-another-rclone-dashboard) | 125 | TypeScript | Active (v0.4.4) | New entrant. Lightweight web RC GUI, multiple themes, mobile-responsive, PWA |
| [RcloneShuttle](https://github.com/pieterdd/RcloneShuttle) | 150 | Rust/GTK4 | Active (v0.1.9) | Linux-only via Flathub, upload-only, anti-AI policy |
| [rclone-rc-web-gui](https://github.com/retifrav/rclone-rc-web-gui) | 125 | TypeScript | Active (v2026.1.2) | Lightweight RC web GUI, no sync by design |

RcloneBrowserNG's niche: **lightweight native Qt desktop app** — faster startup, lower memory, no Electron/Tauri runtime, no browser tab. The value proposition is a well-maintained, modern C++/Qt6 app that "just works" with current rclone on all desktop platforms. Community signal: strong anti-paywall and anti-AI-vibe-coded sentiment favors a free, well-engineered native GUI.

---

## Source Cross-Reference

All items trace back to public GitHub issues/PRs:

- `kapitainsky #NNN` = [kapitainsky/RcloneBrowser](https://github.com/kapitainsky/RcloneBrowser/issues)
- `mmozeiko #NNN` = [mmozeiko/RcloneBrowser](https://github.com/mmozeiko/RcloneBrowser/issues)
- `docker #NNN` = [romancin/rclonebrowser-docker](https://github.com/romancin/rclonebrowser-docker/issues)
- `PR#NNN` = pull request (repo indicated in context)
- `rclone forum` = [forum.rclone.org](https://forum.rclone.org) discussion threads

## Research-Driven Additions

### P1

## Research-Driven Additions (2026-06-20)

## Research-Driven Additions
```

</details>
