#!/usr/bin/env python3
"""Build Odyssey.app from your own Super Mario Odyssey 1.3.0 dump in one command.

    .venv/bin/python scripts/build_odyssey.py --game GAME.xci --keys prod.keys [--work Odyssey_build]

Steps (each is skipped when its verified output already exists, so a failed run can simply be started again):
 1. check the input (title, version, integrity; prints no keys or game data)
 2. extract the program modules (main, sdk, subsdk0) and merge the base + update RomFS; the game's graphics table scaled
    for key 3's bigger render size (--render-res, default 2560x1440) into the RomFS overlay folder
 3. extract the system fonts from the game card's system-update partition (NSP: pass --firmware)
 4. rewrite the ARM64 modules ahead of time (third_party/d2r/patch_nso.py, native ruleset)
 5. loader tables: verifies ExeFS, rewrite and RomFS against assets/expected-local-update.json
 6. shader tools (pinned SPIRV-Cross) and the runtime
 7. the whole-game shader seed (the longest step; --skip-seed leaves it out), then its Metal libraries, compiled ahead
    of time so the game does not compile them on the spot when a scene first shows them (needs Xcode's Metal Toolchain)
 8. extract the game's icon and package <work>/Odyssey.app, with saves, shader cache and logs in "<work>/Odyssey Data"

Everything written stays in the work folder, which Git ignores; it holds game data, so never share or commit it.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

GAME_DIR = Path(__file__).resolve().parents[1]
GAMES = GAME_DIR.parent
if str(GAME_DIR.parents[1]) not in sys.path:   # the repository root, after this folder's own modules
    sys.path.append(str(GAME_DIR.parents[1]))
from tools.port_app.make_path import make_path  # noqa: E402  every port's make WORK= (issue #2284)
from tools.port_app.adapter import developer_dir  # noqa: E402  Xcode's, else the command line tools' (reports 68-75)
SPIRV_CROSS = ("https://github.com/KhronosGroup/SPIRV-Cross.git", "aa217aeb6c9f0ace7a0ab233b28807edf45eb165")
MODULES = ("main", "sdk", "subsdk0")
LIST = GAME_DIR / "assets/shader_list.tsv"   # the shader list the seed tool translates (prepare_odyssey_shader_seed.py)


def runtime_chain():
    """The translation chain this runtime reads (third_party/d2r_gfx/gfx/nvn/dmsh_chain.h): the seed must be made for it."""
    text = (GAME_DIR / "third_party/d2r_gfx/gfx/nvn/dmsh_chain.h").read_text()
    return re.search(r'#define DMSH_CHAIN "([^"]+)"', text).group(1)


def seed_ready(seed):
    """A finished seed for this runtime's chain: its manifest names the chain and its files, every file there (Mario Kart
    8 Deluxe's build_mk8dx.py seed_ready). The runtime refuses a seed of another chain on import."""
    try:
        manifest = json.loads((seed / "seed-manifest.json").read_text())
        return bool(manifest.get("chain") == runtime_chain() and manifest.get("files")
                    and all((seed / name).is_file() for name in manifest["files"]))
    except (OSError, ValueError, TypeError, AttributeError):
        return False


def list_sha256():
    """The SHA-256 of the game's shader list (assets/shader_list.tsv), None without one."""
    return hashlib.sha256(LIST.read_bytes()).hexdigest() if LIST.is_file() else None


def seed_list_current(seed):
    """Whether the seed was made with the game's shader list as it is now: its manifest's shader_list_sha256, part of the
    shared seed tool's identity (third_party/totk-scripts/prepare_shader_seed.py prepare), as Mario Kart 8 Deluxe's
    build_mk8dx.py seed_list_current. A list the shader inbox grew names bind states the seed has not translated."""
    try:
        made = json.loads((seed / "seed-manifest.json").read_text()).get("shader_list_sha256")
    except (OSError, ValueError, AttributeError):
        return False
    return made == list_sha256()


def shader_seed(py, work, jobs, developer_dir, skip=False, update=False):
    """Step 7, of the full build and of the update (games/odyssey/build.py): the whole-game seed made, or brought up to
    a grown shader list (its new bind states translated, the rest reused through the tool's translation cache beside the
    seed, as Tears of the Kingdom's express update translates a grown list's new shaders: update_runtime.py
    list_adds_shaders), then its Metal libraries. An update leaves a work folder built with --skip-seed without one.
    Before 2026-12-09 a seed was kept whatever the list said, and the update had no seed step."""
    seed = work / "build/shader-seed"
    env = {"ODYSSEY_WORK": str(work)}
    if skip:
        print("   skipped (--skip-seed)")
        return
    ready = seed_ready(seed)
    if ready and seed_list_current(seed):
        print("   seed already prepared")
    elif ready:
        print("   the game's shader list changed since the seed was made: its new bind states are translated, the rest "
              "of the seed is reused")
        run([py, "scripts/prepare_odyssey_shader_seed.py", "--output", seed], env=env)
        run([py, "scripts/prepare_odyssey_shader_seed.py", "--output", seed, "--rules"], env=env)
    elif update and not (seed / "seed-manifest.json").is_file():
        print("   no seed in this work folder (built with --skip-seed): the update leaves it without one")
        return
    else:
        if (seed / "seed-manifest.json").is_file():
            print(f"   the seed is of another translation chain or incomplete: every shader is translated again for "
                  f"{runtime_chain()}")
        shutil.rmtree(seed, ignore_errors=True)   # a stopped run's, or another chain's
        try:
            run([py, "scripts/prepare_odyssey_shader_seed.py", "--output", seed], env=env)
        except subprocess.CalledProcessError:
            # The shared tool can fail in its last step after translating everything (seen 22 October); publish the
            # translated partial seed and finish it, as prepare_odyssey_shader_seed.py --salvage does.
            print("   the seed's last step failed; salvaging the translated shaders")
            run([py, "scripts/prepare_odyssey_shader_seed.py", "--output", seed, "--salvage"], env=env)
        run([py, "scripts/prepare_odyssey_shader_seed.py", "--output", seed, "--rules"], env=env)
    # Without these the runtime compiles every Metal library from source the first time a scene shows it: about 11 s
    # for the ~70 new shaders at the end of the Sand Kingdom arrival cutscene (24 October, an app built by this
    # script before this step existed). package_native_app.py puts them in the app. Already compiled ones are kept.
    try:
        run([py, "scripts/precompile_cached_shaders.py", "--cache", seed, "--jobs", min(max(jobs, 1), 8)],
            env={"ODYSSEY_WORK": str(work), "DEVELOPER_DIR": developer_dir})
    except subprocess.CalledProcessError:
        print("   some Metal libraries were not precompiled (see build/shader-libs/compile-failures.log, or install "
              "Xcode's Metal Toolchain); the game compiles those on first use")


def step(n, title):
    print(f"\n== {n}. {title}", flush=True)
    return time.monotonic()


def done(t0, note=""):
    print(f"   done in {time.monotonic() - t0:.0f} s{(' — ' + note) if note else ''}", flush=True)


def run(cmd, env=None, cwd=GAME_DIR):
    print("   $ " + " ".join(str(c) for c in cmd), flush=True)
    subprocess.run([str(c) for c in cmd], check=True, cwd=cwd, env={**os.environ, **(env or {})})


def spirv_cross(work):
    """Step 6's spirv-cross: the release's (tools/prebuilt.py: build_app.build_spirv_cross, the same commit, sources and
    flags as the Makefile's rules; user 2026-11-22: a player compiles nothing), True, and make gets
    PREBUILT_SPIRV_CROSS=1; else SPIRV-Cross's pinned sources in work/src, False. The Launcher's update (build.py) takes
    it too: it ran make alone, and a work folder whose full build placed the release's program has no sources (2026-12-14,
    a player's update: "No rule to make target .../spirv-cross/obj/main.cpp.o")."""
    if sys.path[:1] != [str(GAME_DIR.parents[1])]:   # the repository's tools package before any other "tools", once
        sys.path.insert(0, str(GAME_DIR.parents[1]))
    import tools.prebuilt as prebuilt
    if prebuilt.keep_placed(GAME_DIR.parents[1], "spirv-cross", work / "build/spirv-cross/spirv-cross"):
        return True
    prebuilt.compiler_needed("SPIRV-Cross")
    src = work / "src/SPIRV-Cross"
    if not (src / ".git").is_dir():
        run(["git", "clone", "--quiet", SPIRV_CROSS[0], src])
    run(["git", "-C", src, "checkout", "--quiet", SPIRV_CROSS[1]])
    return False


def link(path: Path, target: str):
    if path.is_symlink() or path.exists():
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    os.symlink(target, path)


def preflight(args, py, card):
    problems = []
    if sys.platform != "darwin" or os.uname().machine != "arm64":
        problems.append("an Apple silicon Mac is required")
    for name in ("capstone", "cryptography", "lz4"):
        if subprocess.run([py, "-c", f"import {name}"], capture_output=True).returncode:
            problems.append(f"Python module {name} is missing ({py} -m pip install capstone cryptography lz4)")
    # opus and libvpx: the repository's tools/deps makes them once per Mac from pinned sources (no Homebrew)
    sys.path.insert(0, str(GAME_DIR.parents[1]))
    from tools.deps import DepsError, env
    try:
        os.environ.update(env("opus", "libvpx"))
    except DepsError as e:
        problems.append(str(e))
    if not Path(args.developer_dir, "usr/bin/xcodebuild").exists():
        # The one-command build itself only needs clang and the SDK, and the command line
        # tools have both. Without Xcode's metal compiler precompile_cached_shaders.py fails
        # and the game compiles those libraries on first use (step 7 already allows that).
        if not Path(args.developer_dir, "usr/bin/clang").exists():   # the developer dir's own clang, as make uses it
            problems.append(f"Xcode or the command line tools not found at {args.developer_dir} (--developer-dir): "
                            "install the command line tools (xcode-select --install) or Xcode")
    for path in (args.game, args.keys):
        if not path.is_file():
            problems.append(f"{path} not found")
    fonts = args.work / "extracted/firmware/shared-fonts"
    has_shared_fonts = len(list(fonts.glob("*.bfttf"))) >= 6
    if card.suffix.lower() == ".nsp" and not args.firmware and not has_shared_fonts:
        problems.append("an NSP carries no system fonts: provide six shared-font BFTTF files or pass --firmware")
    # About 12 GB in all; the merged RomFS (5.6 GB) is most of it, so a resumed build needs less.
    need = 5 if (args.work / "extracted/local/romfs/index.json").is_file() else 12
    free = shutil.disk_usage(args.work.parent if not args.work.exists() else args.work).free / 2**30
    if free < need:
        problems.append(f"only {free:.0f} GB free; about {need} GB more are needed")
    if problems:
        raise SystemExit("cannot build:\n - " + "\n - ".join(problems))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--game", type=Path, required=True, help="your Odyssey XCI or NSP holding the base game and update 1.3.0 or 1.4.1")
    p.add_argument("--update", type=Path, help="the update NSP, when --game is the base NSP alone: both are joined into "
                   "<work>/input/joined.nsp first (scripts/merge_nsp.py)")
    p.add_argument("--keys", type=Path, required=True, help="prod.keys dumped from your own Switch")
    p.add_argument("--work", type=Path, default=GAME_DIR / "Odyssey_build", help="build folder (default Odyssey_build)")
    p.add_argument("--firmware", type=Path, help="unpacked firmware NCA directory, for the system fonts of an NSP build")
    p.add_argument("--developer-dir", default=developer_dir(),
                   help="the developer folder make and the compilers use (default: DEVELOPER_DIR, else Xcode's when it is "
                        "installed, else what xcode-select names, as the command line tools)")
    p.add_argument("--skip-seed", action="store_true", help="leave out the whole-game shader seed (more first-play stutter)")
    p.add_argument("--render-res", default="2560x1440",
                   help="the largest docked 3D scene key 3 goes up to (default 2560x1440; the game starts at the shipped "
                        "1600x900; 1600x900 here leaves the render size as shipped)")
    p.add_argument("--jobs", type=int, default=os.cpu_count() or 8)
    args = p.parse_args()
    args.game, args.keys, args.work = args.game.resolve(), args.keys.resolve(), args.work.resolve()
    py = sys.executable
    card = args.game   # its system-update partition holds the system fonts (step 3); the joined NSP has none
    if args.update:
        if not args.update.is_file():
            raise SystemExit(f"cannot build:\n - {args.update} not found")
        # joined.nsp: odyssey.nsp, its name until 2026-12-25, may hold two updates (merge_nsp.py), and a retry took it as it was
        merged = args.work / "input/joined.nsp"
        merged.with_name("odyssey.nsp").unlink(missing_ok=True)
        if not merged.is_file() or merged.stat().st_mtime < max(args.game.stat().st_mtime, args.update.stat().st_mtime):
            t = step(0, "Join the base and update NSPs")
            run([py, "scripts/merge_nsp.py", args.game, args.update.resolve(), "--output", merged, "--keys", args.keys])
            done(t)
        args.game = merged
    preflight(args, py, card)
    work, ext = args.work, args.work / "extracted"
    work.mkdir(parents=True, exist_ok=True)
    keyargs = ["--keys", args.keys]
    started = time.monotonic()

    t = step(1, "Check the input")
    run([py, "scripts/inspect_input.py", args.game, *keyargs])
    done(t)

    t = step(2, "Program modules and the merged RomFS")
    if (ext / "extraction-manifest.json").is_file():
        print("   modules already extracted")
    else:
        run([py, "scripts/extract_code.py", args.game, *keyargs, "--output", ext])
    link(ext / "local/exefs", "..")
    if (ext / "local/romfs/index.json").is_file():
        print("   RomFS already merged")
    else:
        run([py, "scripts/merge_romfs.py", args.game, *keyargs, "--output", ext / "local/romfs"])
    # Key 3's bigger render size: the game's graphics table scaled into the RomFS overlay folder, with render-res.txt for
    # the window and HUD size (runtime/game_patches.c), so code sizes and table cannot disagree.
    patches = ext / "local/romfs-patches"
    want = args.render_res.lower()
    have = (patches / "render-res.txt").read_text().strip() if (patches / "render-res.txt").is_file() else "1600x900"
    if want != have:
        shutil.rmtree(patches, ignore_errors=True)
        if want != "1600x900":
            run([py, "scripts/make_render_res_overlay.py", want, "--romfs", ext / "local/romfs", "--out", patches, "--flat"])
    print(f"   key 3 render size up to {want}")
    done(t)

    t = step(3, "System fonts")
    fonts = ext / "firmware/shared-fonts"
    if len(list(fonts.glob("*.bfttf"))) >= 6:
        print("   fonts already extracted")
    else:
        source = ["--firmware", args.firmware] if args.firmware else ["--xci", card]
        try:
            run([py, GAME_DIR / "third_party/totk-scripts/extract_shared_fonts.py", *keyargs, *source, "--output", fonts,
                 "--inventory", work / "analysis/firmware-inventory.json"])
        except subprocess.CalledProcessError:
            if args.firmware:
                raise
            # Not every card's system-update partition carries the font data (seen 23 October on a 1.3.0 card).
            raise SystemExit("this game card's system-update partition has no shared-font data: dump your Switch's "
                             "firmware (its NCA files) and pass the folder with --firmware, then run this again")
    done(t)

    t = step(4, "Rewrite the ARM64 modules")
    rewritten = work / "rewritten"
    rewritten.mkdir(exist_ok=True)
    link(rewritten / "local", "../rewritten")
    for name in MODULES:
        if (rewritten / f"{name}.patched.bin").is_file():
            print(f"   {name} already rewritten")
            continue
        run([py, GAME_DIR / "third_party/d2r/patch_nso.py", ext / name, rewritten, name],
            env={"DM_RULESET": "native", "DM_PRIVATE_GATES": "0"})
    done(t)

    t = step(5, "Loader tables (verifies every input against the pinned 1.3.0 hashes)")
    run([py, "scripts/prepare_runtime.py", "--work", work])
    done(t)

    t = step(6, "Shader tools and the runtime")
    placed = spirv_cross(work)
    # make cannot handle spaces in target paths: the work folder goes in relative to games/odyssey (the checkout itself
    # may sit in a folder with a space), and a work folder with a space through make_path's link without one.
    make_work = os.path.relpath(make_path(work, "odyssey"), GAME_DIR)
    run(["make", f"-j{args.jobs}", "runtime", f"WORK={make_work}", f"PY={py}", *(["PREBUILT_SPIRV_CROSS=1"] if placed else [])],
        env={"DEVELOPER_DIR": args.developer_dir})
    done(t)

    t = step(7, "Whole-game shader seed")
    shader_seed(py, work, args.jobs, args.developer_dir, skip=args.skip_seed)
    done(t)

    t = step(8, "Package the app")
    icon = work / "app-assets/OdysseyIcon.jpg"
    if not icon.is_file() or not icon.with_name("game-version.txt").is_file():   # the game's own icon and version, from its Control data
        run([py, "scripts/extract_app_icon.py", args.game, *keyargs, "--output", icon])
    run([py, "scripts/package_native_app.py"], env={"ODYSSEY_WORK": str(work)})
    done(t)
    print(f"\nBuilt {os.environ.get('ODYSSEY_APP') or work / 'Odyssey.app'} in {(time.monotonic() - started) / 60:.0f} min. It contains game data from your "
          "own dump: do not share it.")


if __name__ == "__main__":
    main()
