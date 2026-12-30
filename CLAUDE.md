# CLAUDE.md

## Project Overview

QSimpleUpdater is a small Qt 6 library (C++17, MIT) that checks a JSON definitions file for a
newer version of an application, asks the user, downloads the update and opens it. Hosts consume
it as a static library inside their own build (`add_subdirectory`); Serial Studio is one, and
vendors a hand-synced copy. Version 3.0.0.

```
include/QSimpleUpdater.h       the public class: one shared instance, one updater per URL
src/QSimpleUpdater.cpp         the shared instance, compareVersions(), the per-URL forwarding
src/Updater.*                  one definitions URL: fetch, parse, filter, prompt, hand to Downloader
src/Downloader.* (.ui)         the download dialog: .part file, checksum, install prompt
src/AuthenticateDialog.* (.ui) user name and password dialog, for servers and proxies
src/Transport.*                channel selection (http/https/ftp/file/smb) and the trust rules
src/FtpReply.*                 passive-mode FTP client behind the QNetworkReply interface
src/QsuAssert.h                QSU_ASSERT(cond, action): checked in every build, with recovery
tests/tst_versioning.cpp       compareVersions(), one row per rule
tests/tst_updater.cpp          the public API end to end, on loopback HTTP, FTP and files
tests/tst_transport.cpp        internals a host cannot reach, built from the library's sources
tests/LoopbackServers.*        the HTTP server, the FTP server and the dialog robot the suites use
tutorial/                      example application and sample definitions
REUSE.toml, LICENSES/          licensing of every file (REUSE), checked in CI
.claude/settings.json, hooks/  permission rules and hooks that back the rules below
```

Flow of one check: `QSimpleUpdater::checkForUpdates(url)` → `Updater::checkForUpdates()` →
`Transport::get()` → `Updater::onReply()` → `readDefinitions()` (filters `open-url` and
`download-url`) → `setUpdateAvailable()` (prompt) → `Downloader::startDownload()` →
`Downloader::finished()` (checksum, rename) → `downloadFinished` or `downloadFailed`, relayed
Updater → QSimpleUpdater → host. `checkingFinished(url)` is emitted on every path.

## Behavioral Rules

- **Read before writing.** Never edit a file you haven't read this session. The library is
  under 3,000 lines: read the class you are changing in full, and its `connect()` calls before
  adding or changing one.
- **Never build.** Do not invoke `cmake`, `ninja`, `make` or a compiler; the maintainer builds.
  `clang-format` and `reuse lint` are not builds and are yours to run, and so is `ctest`
  against a build directory that already exists. Say plainly when a change has not been
  compiled. Enforced: the deny rules in `.claude/settings.json`.
- **Never touch, revert or restore a file outside your own edits.** A working-tree file you
  did not edit this session is the maintainer's work in progress: no `git checkout`,
  `restore`, `reset`, `stash` or `clean`, and no "cleaning it up". In the way? Quote the path
  in chat and ask. Enforced: hook `protect-dirty-files.py`, which asks before the first edit
  of a file that was already modified when the session began.
- **Plan before a change that spans more than three files**, in a few lines, and wait for a yes.
- **Edit, don't rewrite.** Targeted edits; a full rewrite only when asked.
- **Commit only when asked in that message**, on `master`, no branches and no worktrees.
  One commit per change, code and tests together, `git add` only the paths you changed, never
  `-a`. Never push unasked.
- **Stay in your lane.** Name an adjacent fix in chat instead of slipping it into the diff.
- **Close with the outcome.** When you stop, say what changed, which invariant below the diff
  most risks breaking and the evidence that it holds, and what was not verified. No replay of
  the steps.
- **Plain register.** No praise, no softened findings; mark a claim checked or unchecked.
- **No new documentation files** unless asked. Update this file for an architectural change.

## Invariants — What Breaks Silently

- **The public API is consumed by projects that are not in this repository.** Do not rename or
  remove a public signal, slot or getter of `QSimpleUpdater`. Adding is fine. `getInstance()`
  stays, and so does "the first call that mentions a URL creates its updater".
- **A URL is an updater's name for life.** Every signal carries the URL the host passed in.
  Redirects are followed by the network stack (`NoLessSafeRedirectPolicy`); nothing rewrites
  `Updater::m_url`.
- **`checkingFinished(url)` follows every check that is not replaced by a newer one**: success,
  network error, broken JSON, custom appcast.
- **What the definitions file names is filtered once, in `Updater::readDefinitions()`.**
  `openUrl()` is http/https or empty. `downloadUrl()` passed `Transport::downloadAllowed()` or
  is empty. Nothing downstream re-checks, so nothing upstream may bypass it.
- **The trust rules** (`Transport::downloadAllowed()`, table in `tst_transport`): a local
  download (`file`, `smb`) only from local definitions. A cleartext download (`http`, `ftp`)
  named by secure definitions (`https`, local) is allowed as in 2.x; without a `sha256` it is
  only warned about (`Transport::isDowngrade()`). Maintainer's decision, 2026-12-29: do not
  turn the warning into a refusal.
- **`mandatory` is an alias of `mandatory-update`**; the long spelling wins when both are there.
- **A user who accepts an update that has no usable download gets an explanation**
  (`explainMissingDownload()`), never a prompt that closes into nothing.
- **A `sha256` in the definitions is always enforced.** A malformed one matches nothing: the
  download fails, it is never skipped.
- **A file reaches its final name only when it is whole and verified.** It is written as
  `<name>.part`; every failure path goes through `Downloader::fail()`, which removes the part
  file and emits `downloadFailed`.
- **A file name from outside is reduced to its last component** (`QFileInfo::fileName()`), from
  the URL path and from `Content-Disposition` alike. Nothing is written outside the download
  directory.
- **A reply reports through a connection that names it.** The lambdas compare the reply with
  `m_reply`; `m_reply` is set to `nullptr` before `abort()`, so a dropped reply's `finished()`
  is ignored. `m_reply` is `nullptr` whenever nothing is in flight.
- **FTP**: arguments with CR or LF are refused before connecting; the data connection goes to
  the control connection's peer, never to the address a PASV reply names; passive mode only;
  reply lines and lines per run are capped.
- **The library never speaks SMB.** `smb://` resolves to a file URL (`Transport::resolveShare()`):
  UNC on Windows, an already mounted volume elsewhere.
- **The shared instance outlives `QApplication`.** Its destructor only schedules the updaters
  for deletion; deleting a `Downloader` (a widget) there would crash.
- **`QApplication::quit()` is called only for a mandatory update the user backed out of.**
- **The `Downloader` constructor calls `Q_INIT_RESOURCE(qsimpleupdater)`**, or the icon is
  missing in a static build.
- **One thread.** Everything runs on the GUI thread. No mutexes, no worker threads.

## Code Style

`.clang-format` is the contract (pinned to clang-format 23.1.0, checked in CI); run it on the
files you touch. The hook `format-on-save.py` reports a file it would change right after the
edit; it never rewrites one.

- 100 columns, 2-space indent, LF, pointer and reference bind to the type (`int* p`).
- No braces on single-statement bodies; a blank line after a brace-free body. Guard clauses
  over nesting, three levels at most; functions under 80 lines.
- Headers: `#pragma once`, then `Q_OBJECT` → `signals:` → constructors → `public:` →
  `public slots:` → `private slots:` → `private:` helpers → `private:` members, shortest line
  first within a group. `[[nodiscard]]` on every non-void return. No in-header member
  initialisers in a `QObject` class: the constructor's init list only. Plain structs may
  initialise in place.
- `Q_EMIT`, lowercase `signals:` / `slots:`, pointer-to-member `connect`. Never `SIGNAL()` /
  `SLOT()`. Never `disconnect()` with a null slot.
- Comments: one `/** @brief ... */` per class (in the header) and per function (in the `.cpp`)
  that says why, not what. No comments inside a function body, no end-of-line narration; a
  load-bearing why goes into the `@brief`. `//---` banners go between functions.
- Naming: `CamelCase` types, `camelCase` functions, `m_` members, `k` constants. A file-local
  function or constant is `static`; a file-local type goes in an anonymous namespace.
- CMake: 2-space indent, 100 columns, the closing parenthesis of a multi-line call on its own
  line. Comments live in the `#---` banner above a block, under a short label naming the
  variable or branch they explain; nothing is commented inside an `if` or an argument list.
  Check with `grep -nE '^[[:space:]]+#' CMakeLists.txt`.

### Power of Ten, as it applies here

1. No `goto`, no recursion. A redirect or a retry is a new request, never a re-entry.
2. Every loop has a bound that is visible where it is written: a container, a constant
   (`kMaxLinesPerRun`, `kVersionParts`), never "until the server stops".
3. Sizes from outside are capped before they are used (`kMaxAppcastBytes`, `kMaxLineLength`).
4. Functions under 80 lines, nesting three deep at most.
5. `QSU_ASSERT(cond, action)` for what the library itself guarantees (a pointer it owns, a
   state it set); it is checked in every build and its action leaves the function in a defined
   state. Never `Q_ASSERT`. Data from outside (definitions, servers, the host) is never
   asserted: it gets a guard clause and a neutral result.
6. Smallest scope: declare at first use, `const` unless it changes.
7. Every return value at a boundary is checked: `QFile::open`/`write`/`rename`/`remove`,
   `mkpath`, `QDesktopServices::openUrl`, socket writes.
8. Preprocessor: includes, `#pragma once`, the export macro, platform guards, `QSU_ASSERT`.
9. No `reinterpret_cast`, no raw function pointers; `qobject_cast` where a type is in doubt.
10. Zero warnings at `-Wall -Wextra -Wpedantic` and `/W4`, which a standalone build turns on.

## Licensing

The repository is REUSE-compliant and CI runs `reuse lint`.

- Every C++, CMake and script file starts with the copyright line and the SPDX license tag for
  MIT, as the existing files do.
- A file that cannot carry a header (an image, JSON, a `.ui` form, a dotfile) is listed in
  `REUSE.toml`. A new file of that kind needs a new entry or the lint fails.
- Nothing third-party is vendored. Code copied in from anywhere else needs its own license
  text under `LICENSES/` and an entry in `REUSE.toml`, and is named in chat before it lands.

## Tests

Three suites run under `ctest`. None needs the network, a display or a person.

- A behaviour change comes with a test in the same commit.
- Test what a host can observe (signals, getters, files on disk) in `tst_updater`. Only what
  a host cannot reach goes into `tst_transport`.
- Every `tst_updater` case uses a URL of its own: the shared instance keeps one updater per
  URL for the life of the process, settings included.
- A case that expects a dialog queues its answer on the `DialogRobot` first. `cleanup()` fails
  the case on a dialog nobody expected and on an answer no dialog asked for.
- Nothing is opened on the machine: `QDesktopServices` is replaced by a recorder for `http`,
  `https`, `ftp` and `file`. A case that would reach another scheme registers it too.
- No case may reach `QApplication::quit()` (declining or cancelling a mandatory update): it
  makes every later event loop in the process return at once. That path is untested; say so
  when you change it.
- Servers are on `127.0.0.1` with ports the system picks. Downloads go to a `QTemporaryDir`.
- Behaviour only a real environment can show (a mounted SMB share, a proxy, a real FTP
  server's quirks, TLS errors) is named in chat as unverified, with what it needs.

## Build Options

| Option | Standalone | As a subproject | Meaning |
|--------|-----------|-----------------|---------|
| `QSIMPLE_UPDATER_BUILD_SHARED` | OFF | OFF | Shared or static library |
| `QSIMPLE_UPDATER_BUILD_TESTS` | ON | OFF | Build the three suites |
| `QSIMPLE_UPDATER_BUILD_TUTORIAL` | OFF | OFF | Build the example application |
| `QSIMPLE_UPDATER_INSTALL` | ON | OFF | Install rules and the CMake package |
| `QSIMPLE_UPDATER_COVERAGE` | OFF | OFF | `--coverage` build; CI reports it with gcovr |

`src/` stays on the PUBLIC include path of the build tree: hosts have included `Updater.h`.
CI (`.github/workflows/main.yml`) builds static and shared on Linux, macOS and Windows, runs
`ctest` offscreen, checks formatting with the pinned clang-format, reports coverage and runs
`reuse lint`.
