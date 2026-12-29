#!/usr/bin/env python3
"""Package Animal Crossing: New Horizons into a self-contained macOS application bundle.

The bundle carries the native runtime, shader tools, rewritten modules, RomFS,
shared fonts, precompiled Metal shader libraries, the shader seed (when prepared), and launcher.

As Tears of the Kingdom's app (2026-12-10; user 2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！"): the update's
RomFS image is in Contents/Helpers/GameData-<version>.bundle and the seed and libraries in ShaderData-<version>.bundle,
each signed once in the host work folder and kept while it is the same (tools/port_app/game_data.py, shader_data.py),
read through links at their usual places; the app is signed without --deep, so its seal records those bundles by their
signatures; every input checked against its pin is read once while it stays the same file (tools/port_app/digests.py,
VERIFIED, which build_host.py shares); and no program is run inside the new app. Before, the 10.4 GB image and the
22,357 seed files went loose into an app signed --deep: an express update read the image four times and every seed file.

The steps every port's packager takes the same way (clones, the launcher, Info.plist, the signature, staging beside
the app, Launch Services) are tools/port_app/bundle.py; what the app carries and how it is checked are this file's.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
GAME = HERE.parent
REPO_ROOT = GAME.parents[1]
WORKSPACE_ROOT = GAME.parents[2]
sys.path.insert(0, str(REPO_ROOT))
from tools.port_app import bundle, game_data, pipelines, shader_data  # noqa: E402
from tools.port_app.digests import Digests  # noqa: E402
from games.acnh.prepare import SDK_3_0_UPDATES, prepared_profile
from games.acnh.tools.prepare_dlc import verify_assets as verify_dlc_assets
from games.acnh.tools.prepare_fps import RATES as FPS_RATES, verify_assets
# The shader translator is carried in this folder (prebuilt/macos-arm64/README.md) and pinned by its .sha256.
TRANSLATOR = GAME / "prebuilt/macos-arm64/totk_xlate"
TRANSLATOR_SHA256 = GAME / "prebuilt/macos-arm64/totk_xlate.sha256"
# The game's shader list (games/totk/scripts/shader_list.py writes it): the render pipelines the app warms before the
# title and packs into its pipeline archive (assemble 6b)
SHADER_LIST = GAME / "assets/shader_list.tsv"
# In the host work folder: each input's identity with the digest it was checked with (tools/port_app/digests.py), shared
# with build_host.py, which checks the image first at every update
VERIFIED = "build/verified-inputs.json"


def identity(path: Path, digests=None):
    """The file's size and SHA-256; with digests (a Digests record) the SHA-256 recorded for it while it is still the same
    file (device, inode, size and times), else read."""
    if digests is not None:
        return {"size": path.stat().st_size, "sha256": digests.sha256(path)}
    with path.open("rb") as f:
        return {"size": path.stat().st_size, "sha256": hashlib.file_digest(f, "sha256").hexdigest()}


def clone(source: Path, destination: Path):
    """APFS copy-on-write clone (no extra disk space); fallback to copy."""
    bundle.clone_file(source, destination)


def verify_file(path: Path, expected_size: int, expected_sha256: str, name: str, digests=None):
    if not path.is_file():
        raise ValueError(f"Missing required input: {path} ({name})")
    actual_size = path.stat().st_size
    if actual_size != expected_size:
        raise ValueError(f"Size mismatch for {name}: expected {expected_size}, got {actual_size}")
    actual_sha256 = identity(path, digests)["sha256"]
    if actual_sha256 != expected_sha256:
        raise ValueError(f"SHA-256 mismatch for {name}: expected {expected_sha256}, got {actual_sha256}")
    return {"size": actual_size, "sha256": actual_sha256}


def runtime_chain():
    """The translation chain this runtime reads (its dmsh_chain.h): the seed must be made for it."""
    text = (GAME / "third_party/d2r_gfx/gfx/nvn/dmsh_chain.h").read_text()
    return re.search(r'#define DMSH_CHAIN "([^"]+)"', text).group(1)


def pinned_translator(digests=None):
    """Check the prebuilt shader translator against its pinned SHA-256."""
    # A link to another game's byte-identical copy is fine (2026-12-10: mvdk's): its bytes are checked against the pin
    # below, and clone() copies the file, not the link, into the app.
    if not TRANSLATOR.is_file() or not os.access(TRANSLATOR, os.X_OK):
        raise ValueError(f"Missing or non-executable shader translator: {TRANSLATOR}")
    wanted = TRANSLATOR_SHA256.read_text().split()[0]
    translator = identity(TRANSLATOR, digests)
    if translator["sha256"] != wanted:
        raise ValueError(f"Shader translator differs from the pinned one: {translator['sha256']} != {wanted}")
    return translator


def font_rows(header: Path):
    text = header.read_text()
    rows = re.findall(r'\{"([^"\n]+)",(\d+)ULL,(\d+)ULL,"([0-9a-f]{64})"\}', text)
    if len(rows) != 6 or "#define SHARED_FONT_COUNT 6" not in text:
        raise ValueError("Expected six generated shared-font rows in shared_fonts_config.h")
    result = {}
    for filename, size, payload, digest in rows:
        name = Path(filename).name
        if name in result or not name.endswith(".bfttf") or int(payload) + 8 != int(size):
            raise ValueError(f"Invalid generated shared-font row for {name}")
        result[name] = {"size": int(size), "sha256": digest}
    return result


def find_default_paths():
    work = WORKSPACE_ROOT / "ACNH_build/native-v1.2.1"
    host_info_path = work / "host-info.json"
    prepared = None
    fonts = None
    if host_info_path.is_file():
        try:
            info = json.loads(host_info_path.read_text())
            prepared = Path(info.get("prepared", ""))
            fonts = Path(info.get("shared_fonts", ""))
        except Exception:
            pass
    if not prepared or not prepared.exists():
        prepared = WORKSPACE_ROOT / "ACNH_build/verified-v458752"
    if not fonts or not fonts.exists():
        fonts = WORKSPACE_ROOT / "ACNH_build/shared-fonts"
    return work, prepared, fonts


def verify_inputs(work: Path, prepared: Path, fonts: Path, digests=None):
    """Every input checked against its pin; digests: a Digests record (VERIFIED), so a file still as it was when it was last
    checked is not read again (package() saves it once every check passed)."""
    expected = prepared_profile(prepared)
    host = json.loads((work / "host-info.json").read_text())
    if host.get("display_version") != expected["display_version"] or host.get("prepared") != str(prepared.resolve()):
        raise ValueError("Host and prepared input versions/paths differ")
    verified = {}

    # 1. Native host executable
    runtime = work / "build/acnh-native"
    if not runtime.is_file() or not os.access(runtime, os.X_OK):
        raise ValueError(f"Missing or non-executable host: {runtime}")
    runtime_id = identity(runtime, digests)
    verified["build/acnh-native"] = runtime_id
    runtime_bytes = runtime.read_bytes()
    marker = ("MNG_ACNH_VERSION:" + expected["display_version"]).encode()
    if marker not in runtime_bytes:
        raise ValueError("Runtime was built for another ACNH version")
    dlc_digest = host.get("dlc_manifest_sha256")
    dlc_marker = ("MNG_ACNH_DLC:" + (dlc_digest or "none")).encode() + b"\0"
    if dlc_marker not in runtime_bytes:
        raise ValueError("Runtime DLC configuration differs from host inputs; rebuild the host")
    if dlc_digest:
        if expected["cnmt_version_raw"] not in SDK_3_0_UPDATES:
            raise ValueError("DLC assets require ACNH 3.0.1 or 3.0.3")
        dlc_dir = Path(host["dlc"])
        manifest, _ = verify_dlc_assets(dlc_dir)
        manifest_id = identity(dlc_dir / "manifest.json", digests)
        if manifest_id["sha256"] != dlc_digest:
            raise ValueError("DLC manifest changed since the host build")
        verified["dlc/manifest.json"] = manifest_id
        for row in manifest["entries"]:
            name = f'{row["title_id"]}.romfs'
            verified[f"dlc/{name}"] = {"size": row["romfs_size"], "sha256": row["romfs_sha256"]}
    for rate in FPS_RATES:
        folder = f"fps{rate}"
        marker = ("MNG_ACNH_FPS_ASSETS:" if rate == 60 else f"MNG_ACNH_FPS{rate}_ASSETS:").encode()
        fps_sha = host.get("fps_manifest_sha256" if rate == 60 else f"fps{rate}_manifest_sha256")
        if fps_sha:
            fps_dir = work / "build" / folder
            manifest = verify_assets(fps_dir)
            if (manifest["version"] != expected["display_version"] or manifest["target_fps"] != rate
                    or manifest["original_main_sha256"] != expected["exefs_sha256"]["main"]
                    or manifest["rewritten_main_sha256"] != expected["rewritten_sha256"]["main"]
                    or manifest["original_romfs_sha256"] != expected["romfs_sha256"]):
                raise ValueError("FPS assets belong to another game/version")
            fps_id = identity(fps_dir / "manifest.json", digests)
            if fps_id["sha256"] != fps_sha or marker + fps_sha.encode() not in runtime_bytes:
                raise ValueError("Runtime and FPS asset identities differ")
            verified[f"{folder}/manifest.json"] = fps_id
            for name, row in manifest["files"].items():
                verified[f"{folder}/" + name] = row
        elif marker in runtime_bytes:
            raise ValueError("FPS runtime needs its matching asset bundle")

    # 2. Shader translation tools
    verified["prebuilt/macos-arm64/totk_xlate"] = pinned_translator(digests)

    # Optional: the translator has SPIRV-Cross compiled in and starts this program only with TOTK_XLATE_SPIRV_CROSS=process.
    spirv = work / "build/spirv-cross/spirv-cross"
    if spirv.exists():
        if not spirv.is_file() or not os.access(spirv, os.X_OK):
            raise ValueError(f"Non-executable spirv-cross: {spirv}")
        verified["build/spirv-cross/spirv-cross"] = identity(spirv, digests)

    # 3. Rewritten modules
    rewritten_dir = work / "rewritten"
    module_shas = expected.get("rewritten_sha256")
    if module_shas is None:
        reference = json.loads((GAME / "assets" / f'preparation-v{expected["cnmt_version_raw"]}.json').read_text())
        module_shas = {name: row["patched_sha256"] for name, row in reference["rewrite"]["modules"].items()
                       if name != "rtld"}
    for name, sha in module_shas.items():
        module_path = rewritten_dir / f"{name}.patched.bin"
        if not module_path.is_file():
            raise ValueError(f"Missing rewritten module: {module_path}")
        mod_id = identity(module_path, digests)
        if mod_id["sha256"] != sha:
            raise ValueError(f"Module {name} hash mismatch: {mod_id['sha256']} != {sha}")
        if sha.encode() not in runtime_bytes:
            raise ValueError(f"Runtime was not built with verified {name} identity")
        verified[f"rewritten/{name}.patched.bin"] = mod_id

    # 4. RomFS and index: the 10.4 GB image (3.0.3) read once while it stays the same file (build_host.py records it)
    romfs_bin = prepared / "update/romfs/romfs.bin"
    romfs_idx = prepared / "update/romfs/runtime-index.bin"
    verified["romfs/romfs.bin"] = verify_file(
        romfs_bin, expected["romfs_size"], expected["romfs_sha256"], "romfs.bin", digests
    )
    if not romfs_idx.is_file():
        raise ValueError(f"Missing RomFS index: {romfs_idx}")
    verified["romfs/runtime-index.bin"] = identity(romfs_idx, digests)

    # 5. Shared fonts
    header = work / "build/shared_fonts_config.h"
    if not header.is_file():
        raise ValueError(f"Missing font config header: {header}")
    rows = font_rows(header)
    for font_name, entry in rows.items():
        font_path = fonts / font_name
        verified[f"fonts/{font_name}"] = verify_file(
            font_path, entry["size"], entry["sha256"], font_name, digests
        )

    # 6. Precompiled shader libraries
    shader_libs = work / "build/shader-libs"
    if shader_libs.is_dir():
        count = 0
        for lib in shader_libs.glob("*.metallib"):
            if lib.stat().st_size > 4:
                count += 1
        verified["shader_libs_count"] = count

    # 7. The shader seed (tools/prepare_shader_seed.py), when prepared: the game's own shaders, translated, for the
    # runtime to read in place and warm before play. It must come from this RomFS and this runtime's translation chain,
    # and every file must be the one its manifest names: checked by the digests recorded for them (tools/port_app/
    # shader_data.py check_seed, as Tears of the Kingdom's build_app.check_seed), so only a file changed since is read.
    seed = work / "build/shader-seed"
    if (seed / "seed-manifest.json").is_file():
        try:
            manifest = shader_data.check_seed(seed, runtime_chain())
        except shader_data.SeedProblem as problem:
            raise ValueError(f"Shader seed {seed} does not check out: {problem}; prepare it again") from None
        romfs_sha256 = json.loads((prepared / "update/romfs/index.json").read_text())["romfs_sha256"]
        if manifest.get("source_romfs_sha256") != romfs_sha256:
            raise ValueError(f"Shader seed {seed} was prepared for other inputs; prepare it again")
        verified["shader_seed"] = {"shaders": manifest.get("shaders"), "files": len(manifest["files"]),
                                   "manifest_sha256": identity(seed / "seed-manifest.json", digests)["sha256"]}
    else:
        print(f"No shader seed in {seed}: the game translates shaders while playing (tools/prepare_shader_seed.py)")

    return expected, verified, rows


def seed_data(data_dir: Path, user_data_src: Path = None, cache_src: Path = None):
    data_dir.mkdir(parents=True, exist_ok=True)
    profile = data_dir / "profile"
    profile.mkdir(mode=0o700, exist_ok=True)
    (data_dir / "shader-cache").mkdir(parents=True, exist_ok=True)

    # If existing save data is found, seed it
    if user_data_src and user_data_src.is_dir():
        save_src = user_data_src / "save"
        if save_src.is_dir() and not (profile / "save").is_dir():
            shutil.copytree(save_src, profile / "save", dirs_exist_ok=True)
            print(f"Seeded save data from {user_data_src}")
        for item in user_data_src.glob("account.*"):
            if item.is_file() and not (profile / item.name).is_file():
                shutil.copy2(item, profile / item.name)

    # If existing shader cache is available, seed it
    if cache_src and cache_src.is_dir():
        dst_cache = data_dir / "shader-cache"
        for item in cache_src.glob("*.variants"):
            if not (dst_cache / item.name).exists():
                clone(item, dst_cache / item.name)


BUNDLE_ID = "org.macnativegames.acnh"   # the other ports' form (tools/builder_jobs/installed.py finds the app by it)


def data_folder(display_version):
    """The player's folder under ~/Library/Application Support/MacNativeGames (runtime/game_version.h GAME_FOLDER)."""
    return "ACNH" if display_version == "1.2.1" else f"ACNH-{display_version}"


def mods_version(display_version):
    """The version key of the app's RomFS mods folder (runtime/game_version.h TOTK_GAME_DIR; shared/scripts/mod_folder.py
    ACNH_FOLDERS)."""
    return {"1.2.1": "acnh121", "3.0.1": "acnh301", "3.0.3": "acnh303"}.get(display_version, f"acnh{display_version.replace('.', '')}")


def place_shader_data(app: Path, game: Path, work: Path, version: str, seed, logs: Path):
    """The shader seed verify_inputs checked (None: no seed) and the precompiled Metal libraries in a ShaderData bundle of
    their own (tools/port_app/shader_data.py, as Tears of the Kingdom's build_app.shader_bundle), placed in
    Contents/Helpers and read through build/shader-seed and build/shader-libs, where the runtime always looked; it reads
    the seed where it is, inside the signed app (totk_shader_seed.h totk_seed_sealed). A library without Metal's header
    is left out, as before (the runtime compiles that shader again); compiler.txt stays in the work folder (read by
    nothing the app runs). Returns whether there are libraries."""
    libs = []
    for lib in sorted((work / "build/shader-libs").glob("*.metallib")):
        with lib.open("rb") as f:
            if f.read(4) == b"MTLB":
                libs.append(lib)
    if seed is None and not libs:
        return False
    helper = shader_data.shader_bundle(seed, libs, work / "build/shader-bundles", version, BUNDLE_ID, logs)
    shader_data.place(helper, app, game / "build")
    return bool(libs)


def package(work: Path, prepared: Path, fonts: Path, output: Path, icon: Path = None, record: dict = None):
    """record: Info.plist keys naming what made the app (build.py: the work folder an update reuses)."""
    if output.suffix != ".app":
        raise ValueError("--output must end with .app")
    digests = Digests(work / VERIFIED)
    expected, verified, font_info = verify_inputs(work, prepared, fonts, digests)
    digests.save()
    print(f"   inputs: {len(verified)} checked against their pins ({digests.read_again()} read, the rest by the digests "
          f"recorded for them in {VERIFIED})", flush=True)
    logs = work / "logs"
    logs.mkdir(parents=True, exist_ok=True)
    output.parent.mkdir(parents=True, exist_ok=True)
    with bundle.staged(output) as stage:   # assembled beside the output, which it replaces only when complete
        assemble(stage, work, prepared, fonts, icon, record, expected, verified, font_info, logs)

    # 13. Seed the player's data folder (acnh_app_launcher.c: Application Support/MacNativeGames/<version folder>).
    # A folder still next to the app (before 2026-11-17) is left for the launcher to move there at the first start.
    app_data_dir = Path.home() / "Library/Application Support/MacNativeGames" / data_folder(expected["display_version"])
    if not app_data_dir.exists() and (output.parent / "Animal Crossing Data").is_dir():
        app_data_dir = None
    # Newer versions start with an isolated profile. Save migration requires
    # its own compatibility check; never seed 3.x from an unrelated old save.
    user_data_local = WORKSPACE_ROOT / "user-data" if expected["cnmt_version_raw"] == 458752 else None
    cache_local = work / "build/shader-cache/rt-totk-native-v4-unverified"
    if app_data_dir:
        seed_data(app_data_dir, user_data_local, cache_local)

    bundle.register(output)
    print(f"Successfully packaged and verified: {output}")


def assemble(output: Path, work: Path, prepared: Path, fonts: Path, icon, record, expected, verified, font_info, logs: Path):
    """The bundle at output (the staging folder), signed and verified; no program in it is run. logs: the codesign logs
    of the GameData and ShaderData bundles, signed in the work folder."""
    output.mkdir()
    contents = output / "Contents"
    macos = contents / "MacOS"
    resources = contents / "Resources"
    game = resources / "game"
    macos.mkdir(parents=True)
    game.mkdir(parents=True)

    # 1. Compile native launcher
    launcher_src = HERE / "acnh_app_launcher.c"
    launcher_bin = macos / "Animal Crossing"
    bundle.compile_launcher(launcher_src, launcher_bin,
                            defines=[f'ACNH_DATA_FOLDER="{data_folder(expected["display_version"])}"',
                                     f'ACNH_MODS_VERSION="{mods_version(expected["display_version"])}"'])

    # 2. Bundle game runtime and tools
    clone(work / "build/acnh-native", game / "build/acnh-native")
    for name in verified:
        if name.startswith(tuple(f"fps{rate}/" for rate in FPS_RATES)):
            clone(work / "build" / name, game / name)
    clone(TRANSLATOR, game / "build/shader-service/totk_xlate")   # where totk_shader_rt.m looks for it
    if "build/spirv-cross/spirv-cross" in verified:
        clone(work / "build/spirv-cross/spirv-cross", game / "build/spirv-cross/spirv-cross")

    # Symlink runtime in MacOS
    os.symlink("../Resources/game/build/acnh-native", macos / "acnh-native")

    # 3. Bundle rewritten modules
    for mod_name in ("main", "subsdk0", "sdk"):
        mod_file = work / f"rewritten/{mod_name}.patched.bin"
        clone(mod_file, game / f"rewritten/{mod_name}.patched.bin")

    # 4. Bundle RomFS: the image, its SHA-256 the pinned one verify_inputs checked, in a signed bundle of its own
    # (Contents/Helpers/GameData-<version>.bundle, tools/port_app/game_data.py), kept in the work folder while the image
    # is the same; the runtime opens it through the link romfs/romfs.bin (runtime/romfs.c) and checks it as before
    helper = game_data.data_bundle(prepared / "update/romfs/romfs.bin", verified["romfs/romfs.bin"]["sha256"],
                                   work / "build/data-bundles", expected["display_version"], BUNDLE_ID, logs)
    game_data.place(helper, output, game / "romfs/romfs.bin")
    clone(prepared / "update/romfs/runtime-index.bin", game / "romfs/runtime-index.bin")
    if "dlc/manifest.json" in verified:
        dlc_dir = Path(json.loads((work / "host-info.json").read_text())["dlc"])
        for name in verified:
            if name.startswith("dlc/"):
                clone(dlc_dir / Path(name).name, game / name)

    # 5. Bundle shared fonts
    for font_name in font_info:
        clone(fonts / font_name, game / f"fonts/{font_name}")

    # 6. The precompiled shader libraries and the shader seed, in a ShaderData bundle of their own (place_shader_data),
    # read through Resources/game/build/shader-libs and shader-seed (totk_shader_rt.m root_dir); the runtime also looks
    # for the libraries beside its executable path and reads the seed's warm-up list from Contents/MacOS/shader-seed
    # (nvn_mtl.m warm_start, beside shader-map.tsv), so those links stay.
    seed = work / "build/shader-seed" if "shader_seed" in verified else None
    if place_shader_data(output, game, work, expected["display_version"], seed, logs):
        os.symlink("../Resources/game/build/shader-libs", macos / "shader-libs")
    if seed is not None:
        os.symlink("../Resources/game/build/shader-seed", macos / "shader-seed")
        print(f"Bundled the shader seed: {verified['shader_seed']['shaders']} shaders, {verified['shader_seed']['files']} files")

    # 6b. The warm-up lists and the Mac's pipeline archive made from them, as Tears of the Kingdom's app carries them
    # (2026-12-10; user 2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！"; tools/port_app/pipelines.py):
    # build/pso_title.tsv and build/pso_manifest.tsv from the game's shader list, each variant named as the seed serves
    # it, and the archive made by the work folder's runtime (its pipeline-archive mode, on this Mac's GPU, from the same
    # translations the game compiles: the app carries no precompiled libraries), in a Pipelines bundle of its own read
    # through build/pipelines. Before, the app carried neither: a new data folder's first start warmed no render
    # pipeline and compiled each one the first time it was drawn. The runtime is started as Contents/MacOS/acnh-native
    # (acnh_app_launcher.c), so it reads the lists beside shader-map.tsv there (nvn_mtl.m warm_start) and the archive at
    # exe_rel("pipelines") (totk_pipeline_archive.h par_load_prebuilt): links in Contents/MacOS, as for the seed.
    build = game / "build"
    lists = pipelines.warm_lists(SHADER_LIST, seed, build, logs)
    helper = pipelines.mac_archive(work / "build/acnh-native", "rewritten", build, seed, work, BUNDLE_ID, logs, cwd=work)
    if helper:
        pipelines.place(helper, output, build)
    for name in [path.name for path in lists] + (["pipelines"] if helper else []):
        os.symlink(f"../Resources/game/build/{name}", macos / name)

    # 7. Bundle licenses
    notices = resources / "Licenses"
    notices.mkdir(parents=True, exist_ok=True)
    if "fps60/manifest.json" in verified:
        clone(work / "build/fps60/LICENSE", notices / "ACNH-SpeedFix-CC-BY-NC-4.0.txt")
        clone(work / "build/fps60/NOTICE", notices / "ACNH-SpeedFix-NOTICE.txt")
    for path in sorted((GAME / "third_party").rglob("*")):
        if path.is_file() and (path.name.lower().startswith("license") or "license" in path.name.lower()):
            dest = notices / path.relative_to(GAME / "third_party")
            dest.parent.mkdir(parents=True, exist_ok=True)
            clone(path, dest)
    if (REPO_ROOT / "LICENSE").is_file():
        clone(REPO_ROOT / "LICENSE", notices / "MacNativeGames-MIT.txt")

    # 8. Bundle icon (CFBundleIconFile names it even when no icon was made: the app then has the default one)
    icon_file_name = "AnimalCrossingIcon"
    bundle.icon(icon if icon and icon.is_file() else work / "build/AppIcon.icns", resources, icon_file_name)

    # 9. Write Info.plist
    info = bundle.bundle_info(executable="Animal Crossing", bundle_id=BUNDLE_ID, name="Animal Crossing",
                              display_name="Animal Crossing: New Horizons", version=expected["display_version"],
                              build="1", minimum_system=bundle.deployment_target(), icon_file=icon_file_name)
    # The source revision, when the project is a Git checkout (a downloaded archive packages without it).
    commit = bundle.source_commit(REPO_ROOT)
    if commit:
        dirty = subprocess.run(["git", "-C", str(REPO_ROOT), "status", "--porcelain", "--", "games/acnh"],
                               capture_output=True, text=True, check=False).stdout.strip()
        info = {**info, "MNGSourceCommit": commit, "MNGSourceRevision": commit + ("-dirty" if dirty else "")}
    bundle.write_info(output, {**info, **(record or {})})

    # 10. Write build receipt
    receipt = {
        "game": "Animal Crossing: New Horizons",
        "version": expected["display_version"],
        "support_level": expected.get("support_level", "verified"),
        "title_id": expected.get("title_id", "01006F8002326000"),
        "built_at": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "inputs": verified,
        "packager": identity(Path(__file__)),
        "launcher_source": identity(launcher_src),
    }
    if "dlc/manifest.json" in verified:
        receipt["dlc"] = json.loads((game / "dlc/manifest.json").read_text())["entries"]
    (resources / "build-receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")

    # 11. Codesign the bundle
    # Ad hoc, with the bundle ID as the designated requirement (as build_app.sign_app does): macOS keeps the
    # player's "files on a removable volume" answer by that requirement. The ad hoc default is this build's code
    # hash, so every packaging asked again (reported on 3.0.3, 2026-11-17). Not --deep: the GameData and ShaderData
    # bundles keep their own signatures, which the app's seal records (the image is not read again).
    bundle.sign(output, BUNDLE_ID, deep=False)
    bundle.verify_signature(output)

    # 12. What the launcher's --check asks (the runtime it starts, Contents/MacOS/acnh-native, can be run), checked here:
    # running a program inside the new app has macOS read the whole app first (build_app.run_outside_bundle)
    if not os.access(macos / "acnh-native", os.X_OK):
        raise ValueError(f"The launcher could not start the runtime: {macos / 'acnh-native'} is missing or not executable")


def main():
    default_work, default_prepared, default_fonts = find_default_paths()
    default_output = WORKSPACE_ROOT / "apps/Animal Crossing New Horizons.app"
    default_icon = default_work / "build/AppIcon.icns"

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work", type=Path, default=default_work, help="Path to native work directory")
    parser.add_argument("--prepared", type=Path, default=default_prepared, help="Path to prepared verified directory")
    parser.add_argument("--shared-fonts", type=Path, default=default_fonts, help="Path to shared fonts directory")
    parser.add_argument("--output", type=Path, default=default_output, help="Path for output .app bundle")
    parser.add_argument("--icon", type=Path, default=default_icon if default_icon.is_file() else None, help="Path to .icns file")
    parser.add_argument("--verify-only", action="store_true", help="Verify inputs without packaging")
    parser.add_argument("--record-work", type=Path, help="the build's work folder, recorded in Info.plist (build.py; an update reuses it)")

    args = parser.parse_args()
    work = args.work.resolve()
    prepared = args.prepared.resolve()
    fonts = args.shared_fonts.resolve()
    output = args.output.resolve()
    icon = args.icon.resolve() if args.icon else None

    try:
        if args.verify_only:
            digests = Digests(work / VERIFIED)
            expected, _, _ = verify_inputs(work, prepared, fonts, digests)
            digests.save()
            print(f'All required inputs match Animal Crossing: New Horizons {expected["display_version"]}.')
        else:
            record = None
            if args.record_work:   # the keys build_app.record_update_source writes (update_runtime.py reads them)
                record = bundle.update_record(args.record_work.resolve(), REPO_ROOT)
            package(work, prepared, fonts, output, icon, record)
    except (OSError, ValueError, subprocess.CalledProcessError) as err:
        parser.exit(1, f"Packaging failed: {err}\n")


if __name__ == "__main__":
    main()
