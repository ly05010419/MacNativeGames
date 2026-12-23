#!/usr/bin/env python3
"""Build Odyssey.app: a self-contained, locally signed Mac app around the native runtime.

The bundle carries the runtime, shader tools, rewritten modules, merged RomFS and shared fonts (large files are APFS
clones, so they take no extra space). Saves, the shader cache and the log go to "Odyssey Data" next to the app
(scripts/odyssey_app_launcher.c). Both stay in the ignored Odyssey_build folder; the app contains game data from the
user's own dump and must not be shared. On first packaging "Odyssey Data" is seeded with the newest local save
(the test app's profile or a baseline) and the warmed shader cache; existing data is never replaced.

The steps every port's packager takes the same way (clones, the launcher, the icon, Info.plist, the signature, staging
beside the app, Launch Services) are tools/port_app/bundle.py; what the app carries and its data are this file's.

As Tears of the Kingdom's app (build_app.data_bundle; user 2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！"), the
merged RomFS image (5.7 GB) is a signed bundle of its own, Contents/Helpers/GameData-<version>.bundle, signed once in the
work folder and kept while the image is the same, opened through the link romfs/romfs.bin (tools/port_app/game_data.py):
the app's seal records the bundle's signature, so a packaging does not hash the image for it.
"""
from pathlib import Path
import json
import os
import re
import shutil
import subprocess
import sys

GAME = Path(__file__).resolve().parents[1]
REPO = GAME.parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools.port_app import bundle, game_data, pipelines, shader_data  # noqa: E402
BUILD = Path(os.environ.get("ODYSSEY_WORK", GAME / "Odyssey_build")).resolve()   # ODYSSEY_WORK: another build folder (scripts/build_odyssey.py)
APP = Path(os.environ.get("ODYSSEY_APP", BUILD / "Odyssey.app")).resolve()   # ODYSSEY_APP: MNG Launcher's output (games/odyssey/build.py)
BUNDLE_ID = "org.macnativegames.odyssey"   # the other ports' form; tools/builder_jobs/installed.py finds the app by it
# The player's data (odyssey_app_launcher.c): Application Support/MacNativeGames/Odyssey, as the other ports keep theirs. An
# "Odyssey Data" folder next to an app packaged before 2026-11-17 is moved there by the launcher at its first start.
DATA = Path.home() / "Library/Application Support/MacNativeGames/Odyssey"
OLD_DATA = APP.parent / "Odyssey Data"
ICON = BUILD / "app-assets/OdysseyIcon.jpg"
CHAIN = "rt-totk-native-v4-unverified"
EXPECTED = GAME / "assets/expected-local-update.json"   # the merged RomFS's pins (scripts/prepare_runtime.py checks them too)


def clone(source: Path, target: Path):
    bundle.clone_file(source, target)


def save_time(profile: Path) -> float:
    files = [f for f in (profile / "save").rglob("File1.bin")] if (profile / "save").is_dir() else []
    return max((f.stat().st_mtime for f in files), default=0)


def seed_data():
    if not DATA.exists() and OLD_DATA.is_dir():
        print(f"{OLD_DATA} is moved to {DATA} when the app starts; nothing seeded.")
        return
    DATA.mkdir(parents=True, exist_ok=True)
    profile = DATA / "profile"
    if save_time(profile):
        print("Odyssey Data already has a save; left as it is.")
    else:
        candidates = [BUILD / "manual-test/profile", BUILD / "profiles/bonneton-cappy", BUILD / "profiles/cap-kingdom-start"]
        best = max(candidates, key=save_time)
        if save_time(best):
            profile.mkdir(mode=0o700, exist_ok=True)
            shutil.copy2(best / "account.uid", profile / "account.uid")
            # The seeded identity is the user "Local" (runtime/account.c): a users.txt left by an earlier run would name
            # another user and hide this save, so it is kept aside.
            if (profile / "users.txt").is_file():
                (profile / "users.txt").replace(profile / "users.txt.before-seed")
            shutil.copytree(best / "save", profile / "save", dirs_exist_ok=True)
            print(f"Seeded the save from {best.relative_to(BUILD)}.")
    cache = DATA / "shader-cache"
    if not cache.exists() and (BUILD / "build/shader-cache").is_dir():
        subprocess.run(["cp", "-cR", str(BUILD / "build/shader-cache"), str(cache)], check=True)
        print("Seeded the shader cache.")
    minutes = DATA / "session-minutes.txt"
    if not minutes.exists():
        minutes.write_text("20\n")


def runtime_chain():
    """The translation chain this runtime reads (its dmsh_chain.h): the seed must be made for it, as the runtime checks on
    import (Mario Kart 8 Deluxe's build_mk8dx.py runtime_chain)."""
    text = (GAME / "third_party/d2r_gfx/gfx/nvn/dmsh_chain.h").read_text()
    return re.search(r'#define DMSH_CHAIN "([^"]+)"', text).group(1)


def game_version():
    """The update's version (extract_app_icon.py writes game-version.txt beside the icon): the ShaderData bundle's name."""
    version = ICON.with_name("game-version.txt")
    return version.read_text().strip() if version.is_file() else "1.3.0"


def romfs_sha256(folder: Path) -> str:
    """The merged RomFS's SHA-256: its index's, which must be the pinned one with the image of the pinned size, as
    scripts/prepare_runtime.py checks before it binds the runtime to it."""
    try:
        return game_data.index_sha256(folder, json.loads(EXPECTED.read_text())["romfs"])
    except ValueError as problem:
        raise ValueError(f"{problem} ({EXPECTED.name}); build_odyssey.py merges it again") from None


def place_game_data(app: Path, game: Path):
    """The merged RomFS image in a GameData bundle of its own, signed once and kept in the work folder while the image is
    the same, placed in Contents/Helpers and opened through romfs/romfs.bin (tools/port_app/game_data.py, as Tears of the
    Kingdom's build_app.data_bundle)."""
    romfs = BUILD / "extracted/local/romfs"
    logs = BUILD / "logs"
    logs.mkdir(parents=True, exist_ok=True)
    helper = game_data.data_bundle(romfs / "romfs.bin", romfs_sha256(romfs), BUILD / "build/data-bundles", game_version(),
                                   BUNDLE_ID, logs)
    game_data.place(helper, app, game / "romfs/romfs.bin")


def place_shader_data(app: Path, game: Path) -> bool:
    """The whole-game shader seed and the precompiled Metal libraries in a ShaderData bundle of their own, signed once and
    kept in the work folder while they are unchanged, placed in Contents/Helpers and read through build/shader-seed and
    build/shader-libs (tools/port_app/shader_data.py, as Tears of the Kingdom's build_app.shader_bundle; user 2026-12-09:
    "统一 以后 不要问我 必须和 塞尔达 统一！！！"). The seed is checked against its manifest first, by the digests its tool
    recorded (only a file changed since is read). Returns whether there are libraries."""
    seed = BUILD / "build/shader-seed"
    seed = seed if (seed / "seed-manifest.json").is_file() else None
    libs = sorted((BUILD / "build/shader-libs").glob("*.metallib"))
    if seed is not None:
        try:
            shader_data.check_seed(seed, runtime_chain())
        except shader_data.SeedProblem as problem:
            raise ValueError(f"the shader seed does not check out: {problem} (build_odyssey.py makes it again)") from None
    if seed is None and not libs:
        return False
    logs = BUILD / "logs"
    logs.mkdir(parents=True, exist_ok=True)
    helper = shader_data.shader_bundle(seed, libs, BUILD / "build/shader-bundles", game_version(), BUNDLE_ID, logs)
    shader_data.place(helper, app, game / "build")
    return bool(libs)


def place_pipelines(app: Path, native: Path, macos: Path, game: Path):
    """The warm-up lists and the Mac's pipeline archive made from them, as Tears of the Kingdom's app carries them
    (tools/port_app/pipelines.py: build_app.resolve_lists, mac_pipelines, pipeline_bundle; user 2026-12-09: "统一 以后 不要问我
    必须和 塞尔达 统一！！！"). The lists are the shared shader list's rows, each variant named as the app's seed serves its
    bind state (shader_list.py resolve, which replaced export plus the seed's alias rename); the archive is made from them
    by the work folder's runtime with its build/shader-libs, the libraries the app carries, on this Mac's GPU (nothing runs
    in the new app). Without them the first scene compiled hundreds of pipelines on the submit thread. The runtime reads
    them beside the path it is started by (nvn_mtl.m exe_rel: Contents/MacOS), so they are linked there."""
    logs = BUILD / "logs"
    logs.mkdir(parents=True, exist_ok=True)
    seed = BUILD / "build/shader-seed"
    seed = seed if (seed / "seed-manifest.json").is_file() else None
    build = game / "build"
    pipelines.warm_lists(GAME / "assets/shader_list.tsv", seed, build, logs)
    helper = pipelines.mac_archive(native, "rewritten/local", build, seed, BUILD, BUNDLE_ID, logs, cwd=BUILD)
    if helper:
        pipelines.place(helper, app, build)
    for name in ("pso_title.tsv", "pso_manifest.tsv", "pipelines"):
        if (build / name).exists():
            os.symlink(f"../Resources/game/build/{name}", macos / name)


def assemble(app: Path, native: Path):
    """The bundle at app (the staging folder beside APP), signed."""
    contents = app / "Contents"; macos = contents / "MacOS"; resources = contents / "Resources"; game = resources / "game"
    macos.mkdir(parents=True)
    clone(native, game / "build/odyssey-native")
    clone(BUILD / "build/shader-service/totk_xlate", game / "build/shader-service/totk_xlate")
    clone(BUILD / "build/spirv-cross/spirv-cross", game / "build/spirv-cross/spirv-cross")
    rewritten = BUILD / "rewritten"
    for item in rewritten.iterdir():
        if item.is_file() and not item.is_symlink():
            clone(item, game / "rewritten" / item.name)
    os.symlink("../rewritten", game / "rewritten/local")   # the module directory the runtime is given, as in Odyssey_build
    clone(BUILD / "extracted/local/romfs/runtime-index.bin", game / "romfs/runtime-index.bin")
    place_game_data(app, game)   # the image (tools/port_app/game_data.py)
    # key 3's bigger render size (build_odyssey.py --render-res): the scaled graphics table and render-res.txt, which the
    # launcher hands the runtime as TOTK_ROMFS_PATCHES
    for item in sorted((BUILD / "extracted/local/romfs-patches").rglob("*")):
        if item.is_file():
            clone(item, game / "romfs-patches" / item.relative_to(BUILD / "extracted/local/romfs-patches"))
    for font in sorted((BUILD / "extracted/firmware/shared-fonts").glob("*.bfttf")):
        clone(font, game / "fonts" / font.name)
    slot = BUILD / "analysis/game-slot"
    if slot.is_dir():
        (game / "slot-dir.txt").write_text(str(slot) + "\n")
    os.symlink("../Resources/game/build/odyssey-native", macos / "odyssey-native")
    # Metal libraries precompiled from the shader cache (scripts/precompile_cached_shaders.py, needs Xcode's Metal
    # Toolchain). The runtime looks for them next to the executable path it was started by (nvn_mtl.m exe_rel, not
    # resolved), which here is Contents/MacOS, so they are linked there too.
    # They and the whole-game shader seed (scripts/prepare_odyssey_shader_seed.py) are in a ShaderData bundle of their own
    # (place_shader_data), which build/shader-seed and build/shader-libs link into; the runtime finds the seed beside its
    # real executable (totk_shader_rt.m root_dir, symlinks resolved) and reads it in place, the app being signed.
    if place_shader_data(app, game):
        os.symlink("../Resources/game/build/shader-libs", macos / "shader-libs")
    # The warm-up lists (the title's first: the first frame waits for it, nvn_mtl.m warm_start) and the pipeline archive.
    place_pipelines(app, native, macos, game)
    # The launcher: no window of its own, every setting is in the game's settings panel (key 1).
    bundle.compile_launcher(GAME / "scripts/odyssey_app_launcher.c", macos / "Odyssey", frameworks=("CoreFoundation",))
    icon = bundle.icon(ICON, resources, "OdysseyIcon")
    version = ICON.with_name("game-version.txt")   # extract_app_icon.py: the update's version, for the window title
    if version.is_file():
        shutil.copyfile(version, resources / "game-version.txt")
    revision = subprocess.run(["git", "-C", str(GAME), "rev-parse", "--short=10", "HEAD"],
                              capture_output=True, text=True)
    if revision.returncode == 0:
        dirty = subprocess.run(["git", "-C", str(GAME), "status", "--porcelain", "--", "."],
                               capture_output=True, text=True)
        (resources / "source-commit.txt").write_text(revision.stdout.strip() + ("+local" if dirty.stdout else "") + "\n")
    info = bundle.bundle_info(executable="Odyssey", bundle_id=BUNDLE_ID, name="Odyssey", display_name="Odyssey",
                              version="0.2", build="2", minimum_system="26.0", icon_file=icon)
    if os.environ.get("ODYSSEY_RECORD_WORK"):   # what made the app, for MNG Launcher's update (build_app.record_update_source)
        info = {**info, **bundle.update_record(os.environ["ODYSSEY_RECORD_WORK"], os.environ.get("ODYSSEY_RECORD_REPO", ""),
                                               os.environ.get("ODYSSEY_RECORD_PYTHON", sys.executable))}
    bundle.write_info(app, info)
    # Not deep: Odyssey's app has always been signed without --deep; the GameData, ShaderData and Pipelines bundles keep
    # their own signatures (build_app.sign_app).
    bundle.sign(app, BUNDLE_ID, deep=False)
    bundle.verify_signature(app)


def package():
    native = BUILD / "build/odyssey-native"
    for need in (native, ICON, BUILD / "build/shader-service/totk_xlate", BUILD / "build/spirv-cross/spirv-cross",
                 BUILD / "extracted/local/romfs/romfs.bin", BUILD / "extracted/firmware/shared-fonts"):
        if not need.exists():
            raise ValueError(f"missing {need}; build the Odyssey Native target and prepare the local data first")
    APP.parent.mkdir(parents=True, exist_ok=True)
    with bundle.staged(APP) as app:   # assembled beside APP, which it replaces only when complete
        assemble(app, native)
    bundle.register(APP)
    seed_data()
    print(APP)


def main():
    try:
        package()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:   # the line MNG Launcher shows the player
        print(f"ERROR: packaging failed: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
