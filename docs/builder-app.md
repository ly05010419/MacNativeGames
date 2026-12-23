# The drag-and-drop builder app

`MNG Launcher.app` (the drag-and-drop builder) turns a player's own game files into a game app in one window: drop the files, press
**Build and Play**, watch the progress, and the game starts when the build is done. It runs the same `build_app.py`
and `update_runtime.py` as the command line, with the same folder rule; it adds no build step of its own. Mac apps of every game `build_app.py` builds (Tears of the
Kingdom, Breath of the Wild, Ocarina of Time, Donkey Kong Bananza, Pokémon Pokopia) for now; iPhone and iPad come next.

Its Settings, Mods, Controls, Storage and Saves pages (opened under a game's card) took over the older Tk window's tabs, which is gone; the rules
behind them stay in `tools/builder`, the models the pages call through `tools/builder_jobs/tab_*.py`
([builder.md](builder.md)).

The window's own code is in [`launcher/`](../launcher/README.md); players download the signed Launcher. What it runs is
the rest of this repository: `tools/builder_jobs`, `tools/builder`, `tools/mng.py`, `build_app.py` and the games. A release
carries that as its source and gets newer code by itself ([below](#new-code-without-a-new-launcher)).

## Download builds

The recommended download on GitHub Releases is `MNG-Launcher-<version>-macOS-arm64.dmg`.
Open it, drag `MNG Launcher.app` to Applications, eject the image, then open the installed app.
The ZIP is an alternative. Official downloads are Developer ID signed and Apple notarized.
Players do not re-sign the downloaded Launcher, configure signing certificates or submit it for notarization.

A portable build includes Python and its matching source snapshot; players do not compile the Launcher or
need a checkout. At first use, the source is verified and extracted to
`~/Library/Application Support/MacNativeGames/Builder/sources/<archive-sha256>`. Old source versions remain
available to games that recorded them. Building a game needs the player's own game files and keys.

**No developer tools** (2026-11-17): the source snapshot carries `.prebuilt/`, the programs a Mac build would
otherwise compile (each game version's runtime, SPIRV-Cross, the warm-up tool, the update unpacker), compiled by
the release from the same commit (`tools/prebuilt.py`, with a manifest of the commit and each file's SHA-256). A
build takes a program only when the folder belongs to the source's commit and the file matches; anything else is
compiled as before, so a checkout, or a source with local changes, still needs the command line tools. The
Launcher's first build page then shows "developer tools: not needed" and runs no `xcrun`, `git` or `make`, which
on a Mac without them open Apple's install dialog. Ocarina of Time still needs the full Xcode with its Metal
toolchain: it compiles the shaders translated from the player's own game; the build page says so and links Xcode.
An iPhone / iPad build needs Xcode too.

The Build page is three pages: 1 this Mac (what is missing, with its fix), 2 the game files and keys, 3 where the
app goes and the build. Next opens when the page is done.

### New code without a new Launcher

A fix, a faster game or new shaders reach a player as a **code update**: the newest code published from this repository.
Updating or building a game gets it first and works with it, in the same click. A new Launcher comes out only for what is
in the Launcher itself: a new game (its case and scene), the window, the programs it carries (Python, the offline store,
the shader translators). User 2026-12-22: "以后更新 我们只更新代码 用户极速更新就能下载代码用，除非launcher有更新 才更新launcher".

- **What the player sees.** The Launcher asks at its start and every ten minutes. An installed game that the newest code
  changes has a blue update button (`tools/game_code.py` tells which games a commit changes); 这次更新 at the bottom right
  lists what the update brings. The update itself shows the download, then its usual steps. The Build page gets the
  newest code when it opens, because the code that reads the game files must know the versions the build does.
- **What is downloaded.** Only what differs from code that is on the Mac: 16 MB from 1.2.9's code to 1.3.0's, where the
  whole code packed the same way is 56 MB. A package, `MNG-Code-<number>.mngcode`, holds one part for every Launcher it
  is for and one from the code update before it; the Launcher takes the smallest that fits (`launcher/code_package.py`).
  A download that is cut off goes on where it stopped.
- **Where from.** The release `code` on GitHub, else `https://mac-native-games.com/code/`, which hands the same files on
  for networks that do not reach GitHub (`MNGCodeUpdates` in the app's Info.plist). Nothing about the player is sent.
- **What is trusted.** Only a package signed with the Developer ID of the team that signed the running Launcher. The
  signature covers each part's SHA-256 and the digest of the finished folder; new code must also start with this
  Launcher's Python before anything uses it. The checks are the signed app's own (`launcher/code_updates.py`), never a
  download's. What fails is not used, and the log says why.
- **Without a network** games are built and updated with the code that is here, as before. A player whose network reaches
  neither address downloads the `.mngcode` file elsewhere and drops it on the window (or opens it).
- **Where it is kept.** `Builder/sources/<64 digits>/`, beside the code the Launcher carried. After a build or an update
  the ones that no game, job or Launcher needs any more are removed (`tools/builder_jobs/old_sources.py`).
- **Launchers up to 1.3.0** cannot do this and need one more update of themselves. (1.0.2 to 1.1.1 downloaded signed
  `source-*` releases; that was taken out again on 20 November 2026.)

The log of a build or an update names its code: `Code: <commit> (downloaded since this Launcher)`, or `(the code this
Launcher carries)`. Publishing one is the maintainer's: it is tried with every Launcher it is for, its own Python and
window included, before it goes out.

### The Launcher updates itself (the button at the top right)

A new Launcher once had to be downloaded and dragged into Applications, and the only sign of one was the version label
turning blue (its click downloads the disk image). A Launcher with the update button does it in one click:

- **The button.** At the home page's top right, only while a newer `launcher-v*` release is out (the same read of the
  release list as above, no other request). It is off while a build or a game's update runs: those use the Python
  inside the app.
- **What a click does.** `launcher/launcher_update.py`, shipped inside the signed app beside `launcher_releases.py`,
  downloads the release's `MNG-Launcher-<version>-macOS-arm64.zip` from GitHub, unpacks it and
  takes the app only when all of this holds: the archive is the size the release list names and holds the app alone (no
  name or link that would land outside it); the app says this bundle ID and that version, higher than the running one;
  its code signature is whole and satisfies the designated requirement of the Launcher that is running (the same
  Developer ID team and bundle ID); and macOS accepts it as notarized. The window shows the download, the check, then
  quits.
- **The swap.** A small shell script outside the app waits for the Launcher to quit, moves the old app aside, moves the
  new one in and opens it; when the new one cannot be put in place the old one comes back and says so at its next
  start. The design is Sparkle's (verify before replacing, replace after the app has quit, from outside the bundle).
- **When it cannot.** A refused download, a folder that cannot be written (a disk image, another account's
  Applications), or macOS running the Launcher from a translocated copy: the window says why under the button and
  offers the plain download. Nothing was changed.
- **A first time by hand.** A Launcher from before the button (1.0.6 and older) has no updater: it is replaced once the
  old way.

For tests, `MNG_LAUNCHER_UPDATE_TEST` in the Launcher's environment shows the button without a newer release and lets
the same version be installed again: `1` reads the Launcher's own release list, an address
(`http://127.0.0.1:8000/releases.json`) another one; `MNG_LAUNCHER_UPDATE_CLICK=1` with it presses the button two seconds
after the start. No check of the download changes: a Developer ID Launcher still takes only a notarized app of its own
team. `tests/test_launcher_self_update.py` runs the whole update and every refusal with small apps signed ad hoc, and
with `MNG_TEST_LAUNCHER_RELEASES=<folder of <version>/release/>` with two real signed releases.

## Where the Launcher comes from

Only from its releases: the DMG (or ZIP) on GitHub Releases, signed and notarized, which updates itself from its button.
A release carries the committed source of one MacNativeGames commit (`source.tar.gz`, with that commit's `.prebuilt`
programs) and runs it, or a newer code update. The engine's tests are in `tests/`, the window's in `launcher/tests/`.
Since code updates a window that is out goes on asking newer code: `launcher/tests/test_launcher_questions.py` gives
every answer of the code to the window's own readers, and a code update is tried that way with the window of each
Launcher it is for.

## What the player does

The window opens on **the games**, one card each, with no bar on top. A game built already shows its own app's picture
(made by its build from the player's files; the Launcher ships no game art); a game
not built yet shows a plus that opens the build steps with that game chosen. The built games are every app of these
games macOS knows (LaunchServices) and that is still there, plus those in the apps folder, with the update each needs
(`update_runtime.py --plan`). They are asked for by bundle ID (LaunchServices, about 0.05 s) and planned at the same
time, so a look takes well under a second; the window shows the last look (`Builder/installed.json`) at once and brings
it up to date, and only the very first look has the cards waiting. A card opens its actions:
a big green Start game at the top right (Tears of the Kingdom and Breath of the Wild start through the
start options (tab_settings.play), with the choices only it passes; the others open as apps), one update button named after the
fastest update that fits (**Express update**, **Fast update**, or **Full build**,
which opens the build steps with that game chosen), and for Tears
of the Kingdom and Breath of the Wild their pages (Settings, Mods, Controls, Storage, Saves), which open under those
buttons (pressed again, they close). An
update running, or one another program started, shows its progress there. **Update** needs no
game files or keys: it runs the express update, or the fast one (`--seed`) when the startup shaders must be made again,
in place, with the work folder the app records. When only a full build fits, it says why and asks for the game files.

The build steps (a card's plus; or files given to the app, `open -a` or the Dock) are three numbered steps, top to
bottom; a step is dimmed until the one above it is done.

1. **Choose the game**: drop the game files (or the folder that holds them) on the window, or **Choose Game…**. What
   each file is comes from the file itself: a package's ticket, a Switch 2 dump's `main.npdm`, a `.nup`, or a
   `[title ID]` in the name. Of several updates, the newest one `build_app.py` has verified values for is used; the
   others are listed as left out. Paths are remembered, nothing is copied.
2. **Choose your keys**: your own keys file, chosen once for every game. A game card is
   opened with them right away, which tells its game and proves the keys can read it and are new enough, before a
   30-minute build. A Switch 2 game needs none and says so.
3. **Build and play**: what this Mac still needs (developer tools and disk space), each
   with its fix (a button for the developer tools' installer, otherwise the command to
   copy); then the one button. While it builds: the bar, the stage and what it is doing, the tool running now with its
   own counter (for example 16590 / 25787 shaders), the time used and, from the second build of a game on this Mac, the
   time left. **Cancel** stops the build (SIGINT, SIGKILL 10 s later); building again goes on where it stopped, since
   `build_app.py` reuses its work folder. At the end the game starts. A failure shows its error, the end of the failing
   tool's output and **Open Log**.

Texts are Chinese when the Mac's first language is Chinese (the jobs too: `MNG_LANG`), else English.

**Opened with files** (`open -a "MNG Launcher" "<base>" "<update>" "<keys file>"`, or files dropped on its icon): a
`.keys` file goes to step 2, the rest to step 1. An AI helping a player starts it this way (install-zelda skill).

**Folders, one rule with the command line** (user 2026-11-12: "目录规范要和 launcher 统一"): apps go to `~/Applications`
(**Folders** changes it); a game already installed anywhere is built into that app. The work folder is the one the app
records, else `MacNativeGames-work/<game>` beside the apps folder (`build_app.default_work`, also the default of
`build_app.py` without `--work`); **Folders** can name another root, **Automatic** goes back. With files dropped for an
installed game of the same version (known from the update's `[vNNN]`), the build is the express or fast update when that
fits; another or an unknown version is the full build into the same app and work folder, which reuses what it can.

## Without the window: `tools/mng.py`

The same engine in a terminal, for a player or the AI helping them (user 2026-11-12: "纯用ai打包 也和launcher 能统一使用方法"):
`status`, `check`, `build`, `update`, `page <tab> <action>`, `open` (`python3 tools/mng.py --help`). It runs
`tools/builder_jobs` exactly as the window does and prints the job's events as lines. Any `python3` starts it; it runs
with MNG Launcher's own Python (or a Python 3.14).

**One job at a time on a Mac, whoever starts it** (`tools/builder_jobs/shared.py`): a build or update holds
`Builder/jobs/build.lock` and writes its events to `Builder/jobs/current.ndjson` and its record (pid, game, app, kind,
who started it) to `current.json`. A second one is refused with who holds the slot. A Launcher window that did not start
the running job follows its events and shows it as its own ("Started from …"), and its Cancel sends that job SIGINT.

## How it is made

| Part | Where | Rule |
|---|---|---|
| Window | The Launcher's own repository (SwiftUI, not public) | Shows what the jobs print; holds no rule. Texts in `Strings.swift`, Chinese when the Mac's first language is |
| Jobs | `tools/builder_jobs` (Python) | `classify`, `checks` print one JSON object; `build` prints one event per line (`events.py`) |
| What a file is | `classify.py`, `identify.py` | `build_app.py`'s own readers (`ticket_title_ids`, `npdm_program_id`, `title_kind`, `VERSIONS`), imported, never restated |
| Progress | `history.py` | Each step is a log `build_app.py` starts in `<work>/logs`; the bar is last build's step times on this Mac (no guessed durations); a first build follows the four stages and shows no time left |
| Build | `build_job.py` | `build_app.py` in its own process group; exactly one `done` event; every line also in `~/Library/Logs/MacNativeGames/builder-app-<game>-<time>.log` |

Tests: `python -m unittest tests.test_builder_app_jobs` (file recognition, the plan, the progress record, and a
whole build against a stand-in `build_app.py`: events, a failure and a cancel).

Ideas taken from NX2Apple (MIT) and S2Arm (Apache-2.0), code written here: drop-anything recognition by title ID, the
key check before a build, a JSON event stream with the bar from this Mac's own past builds, one main button.
