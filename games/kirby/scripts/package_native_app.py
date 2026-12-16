#!/usr/bin/env python3
"""Package an already prepared, verified Kirby 1.0.0 work directory as the app.

This is not an NSP extraction or rewriting tool. It accepts only the exact prepared inputs listed in
assets/expected-v1.0.0.json. The app is assembled beside the one it replaces and put in its place only when complete,
keeping the installed .app folder and every file it has unchanged (tools/port_app/bundle.staged, as Tears of the
Kingdom's build_app.install_app); the game keeps its saves, shader cache and log in "Kirby Data" next to the app.

What it carries as Tears of the Kingdom's app does (user 2026-12-09: "统一 以后 不要问我 必须和 塞尔达 统一！！！"):
 - the whole-game shader seed and the precompiled Metal libraries in a ShaderData bundle of their own, signed once and
   kept in the work folder while they are unchanged (tools/port_app/shader_data.py); the seed is checked against its
   manifest with the digests recorded for it, and the game reads it in place (totk_shader_seed.h totk_seed_sealed);
 - the warm-up lists resolved from the game's shader list and the Mac's pipeline archive made from them while packaging
   (tools/port_app/pipelines.py), so the first start compiles none of the lists' pipelines;
 - the RomFS image (6.1 GB) in a GameData bundle of its own, signed once in the work folder and kept while the image is
   the same, opened through the link romfs/romfs.bin (tools/port_app/game_data.py): the app's seal records the bundle's
   signature, so a packaging does not hash the image for it.
Nothing runs inside the new app. An input whose file is as it was when it was last verified (device, inode, size, times:
<work>/build/verified-inputs.json) is not read again, so the 6.1 GB RomFS is hashed once, not at every packaging.
"""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys

HERE = Path(__file__).resolve().parent
GAME = HERE.parent
REPO = GAME.parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
from tools.port_app import bundle, game_data, pipelines, shader_data  # noqa: E402
from tools.port_app.digests import Digests  # noqa: E402
EXPECTED = GAME / "assets/expected-v1.0.0.json"
# MNG Launcher finds and pages the app by its bundle ID (user 2026-12-01: "加入 建议第一批"; tools/builder_jobs/installed.py);
# until then it was local.projectidea.kirby
BUNDLE_ID = "org.macnativegames.kirby"
VERIFIED = "build/verified-inputs.json"   # in the work folder: each input's identity with its digest (build_kirby.py's too)
IMAGE = "romfs/romfs.bin"   # in the GameData bundle; the game opens it through a link at this place (assemble)


def runtime_chain():
    """The translation chain this runtime reads (its dmsh_chain.h): the seed must be made for it."""
    text = (GAME / "third_party/d2r_gfx/gfx/nvn/dmsh_chain.h").read_text()
    return re.search(r'#define DMSH_CHAIN "([^"]+)"', text).group(1)


def identity(path, digests):
    return {"size": path.stat().st_size, "sha256": digests.sha256(path)}


def plain_identity(path):
    """Size and SHA-256 of a small file, read now (the receipt's entries for the packager, its launcher, the seed manifest)."""
    return {"size": path.stat().st_size, "sha256": shader_data.file_sha256(path)}


def verify_file(path, expected, digests):
    if not path.is_file():
        raise ValueError(f"Missing required input: {path}")
    if path.stat().st_size != expected["size"]:
        raise ValueError(f"Unsupported or damaged build: size mismatch for {path.name}")
    actual = identity(path, digests)
    if actual["sha256"] != expected["sha256"]:
        raise ValueError(f"Unsupported or damaged build: SHA-256 mismatch for {path.name}")
    if "build_id" in expected:
        with path.open("rb") as f:
            header = f.read(0x60)
        if header[:4] != b"NSO0" or header[0x40:0x60].hex() != expected["build_id"]:
            raise ValueError(f"Unsupported NSO build ID: {path.name}")
    return actual


def font_rows(header):
    text = header.read_text()
    rows = re.findall(r'\{"([^"\n]+)",(\d+)ULL,(\d+)ULL,"([0-9a-f]{64})"\}', text)
    if len(rows) != 6 or "#define SHARED_FONT_COUNT 6" not in text:
        raise ValueError("Expected six generated shared-font rows")
    result = {}
    for filename, size, payload, digest in rows:
        name = Path(filename).name
        if name in result or not name.endswith(".bfttf") or int(payload) + 8 != int(size):
            raise ValueError("Invalid generated shared-font row")
        result[name] = {"size": int(size), "sha256": digest}
    return result


def verify_inputs(work, data_work, fonts, digests):
    expected = json.loads(EXPECTED.read_text())
    verified = {}
    for rel, entry in expected["files"].items():
        source = (work if rel.startswith("build/") else data_work) / rel
        if rel == "extracted/exefs/main.npdm" and source.is_file() and digests.sha256(source) != entry["sha256"]:
            # A dump tool may sign it again; the game does not use it (as games/mvdk/scripts/build_mvdk.py).
            verified[rel] = identity(source, digests)
            continue
        if rel == "build/runtime_tables.h":
            # Generated by scripts/prepare_runtime.py from the rewritten modules pinned above; a different generator
            # revision formats it differently, so bind it to those modules instead of to one file's bytes.
            text = source.read_text()
            for name in ("main", "sdk", "subsdk0"):
                digest = expected["files"][f"rewritten/{name}.patched.bin"]["sha256"]
                if f'.name="{name}",.digest="{digest}"' not in text:
                    raise ValueError(f"runtime_tables.h does not bind the supported {name} rewrite")
            verified[rel] = identity(source, digests)
            continue
        verified[rel] = verify_file(source, entry, digests)
    runtime = work / "build/kirby-native"
    runtime_bytes = runtime.read_bytes()
    # These identities are compiled into runtime_tables.h. The loader also checks
    # each module before making executable pages available.
    for name in ("main", "sdk", "subsdk0"):
        digest = expected["files"][f"rewritten/{name}.patched.bin"]["sha256"]
        if digest.encode() not in runtime_bytes:
            raise ValueError(f"Runtime was not built with the supported {name} identity")
    verified["build/kirby-native"] = identity(runtime, digests)
    rows = font_rows(work / "build/shared_fonts_config.h")
    for name, entry in rows.items():
        verified["fonts/" + name] = verify_file(fonts / name, entry, digests)
        if entry["sha256"].encode() not in runtime_bytes:
            raise ValueError(f"Runtime font metadata does not match: {name}")
    for rel in ("romfs/romfs.bin", "romfs/runtime-index.bin"):
        if expected["files"][rel]["sha256"].encode() not in runtime_bytes:
            raise ValueError(f"Runtime RomFS metadata does not match: {rel}")
    verified["build/shared_fonts_config.h"] = identity(work / "build/shared_fonts_config.h", digests)
    translator = work / "build/shader-service/totk_xlate"
    translator_identity = identity(translator, digests)
    wanted = (GAME / "prebuilt/macos-arm64/totk_xlate.sha256").read_text().split()[0]
    if translator_identity["sha256"] != wanted:
        raise ValueError("Shader translator differs from the pinned Kirby translator")
    verified["build/shader-service/totk_xlate"] = translator_identity
    verified["build/spirv-cross/spirv-cross"] = identity(work / "build/spirv-cross/spirv-cross", digests)
    for rel in ("build/kirby-native", "build/shader-service/totk_xlate", "build/spirv-cross/spirv-cross"):
        if not os.access(work / rel, os.X_OK):
            raise ValueError(f"Input is not executable: {rel}")
    return expected, verified, rows


def check_output(output):
    if output.suffix != ".app":
        raise ValueError("--output must name a .app directory")
    if output.is_symlink():
        raise ValueError(f"{output} is a link: give the path of the app itself")
    if not output.parent.is_dir():
        raise ValueError("The output parent directory must already exist")


def update_record(record_work, record_python):
    """What made the app, for MNG Launcher (build_app.record_update_source's keys): this checkout, the work folder (a
    rebuild without --work reuses it, build_app.default_work) and the Python that ran the build."""
    if not record_work:
        return {}
    return {"MNGSourceRepo": str(GAME.parents[1]), "MNGWorkFolder": str(Path(record_work).resolve()),
            "MNGBuildPython": str(record_python or "")}


def place_shader_data(app, game, work, version, logs):
    """The whole-game shader seed and the precompiled Metal libraries in a ShaderData bundle of their own (tools/port_app/
    shader_data.py, as Tears of the Kingdom's build_app.shader_bundle), placed in Contents/Helpers and read through
    build/shader-seed and build/shader-libs. The seed is checked against its manifest first, by the digests recorded for
    it (only a file changed since is read). Returns whether there are libraries."""
    seed = work / "build/shader-seed"
    seed = seed if (seed / "seed-manifest.json").is_file() else None
    libs = sorted((work / "build/shader-libs").glob("*.metallib"))
    for lib in libs:
        with lib.open("rb") as f:
            if f.read(4) != b"MTLB":
                raise ValueError(f"Invalid Metal library: {lib.name}")
    if seed is not None:
        try:
            shader_data.check_seed(seed, runtime_chain())
        except shader_data.SeedProblem as problem:
            raise ValueError(f"the shader seed does not check out: {problem} (build_kirby.py makes it again)") from None
    if seed is None and not libs:
        return False
    helper = shader_data.shader_bundle(seed, libs, work / "build/shader-bundles", version, BUNDLE_ID, logs)
    shader_data.place(helper, app, game / "build")
    return bool(libs)


def place_pipelines(app, macos, game, work, data_work, logs):
    """The warm-up lists and the Mac's pipeline archive made from them, as Tears of the Kingdom's app carries them
    (tools/port_app/pipelines.py: build_app.resolve_lists, mac_pipelines, pipeline_bundle). The lists are the rows of
    assets/shader_list.tsv (which the shader inbox grows), each variant named as the app's seed serves its bind state; the
    archive is made from them by the work folder's runtime (its pipeline-archive mode) with build/shader-libs beside it,
    the libraries the app carries, on this Mac's GPU. The runtime reads them beside the path it is started by (nvn_mtl.m
    exe_rel: Contents/MacOS), so they are linked there."""
    seed = work / "build/shader-seed"
    seed = seed if (seed / "seed-manifest.json").is_file() else None
    build = game / "build"
    pipelines.warm_lists(GAME / "assets/shader_list.tsv", seed, build, logs)
    helper = pipelines.mac_archive(work / "build/kirby-native", "rewritten", build, seed, work, BUNDLE_ID, logs,
                                   cwd=data_work)
    if helper:
        pipelines.place(helper, app, build)
    for name in ("pso_title.tsv", "pso_manifest.tsv", "pipelines"):
        if (build / name).exists():
            os.symlink(f"../Resources/game/build/{name}", macos / name)


def assemble(app, work, data_work, fonts, icon, expected, verified, record_work, record_python, logs):
    """The bundle at app (the staging folder beside the output), signed."""
    contents = app / "Contents"
    macos = contents / "MacOS"
    resources = contents / "Resources"
    game = resources / "game"
    macos.mkdir(parents=True)
    game.mkdir(parents=True)
    bundle.compile_launcher(HERE / "kirby_app_launcher.c", macos / "Kirby")
    for rel in verified:
        if rel.startswith("extracted/") or rel.endswith(".h") or rel == IMAGE:
            continue
        source = fonts / Path(rel).name if rel.startswith("fonts/") else (
            work if rel.startswith("build/") else data_work) / rel
        bundle.clone_file(source, game / rel)
    # The image, its SHA-256 the pinned one verify_inputs checked, in a signed bundle of its own (tools/port_app/game_data.py)
    helper = game_data.data_bundle(data_work / IMAGE, verified[IMAGE]["sha256"], work / "build/data-bundles",
                                   expected["version"], BUNDLE_ID, logs)
    game_data.place(helper, app, game / IMAGE)
    os.symlink("../Resources/game/build/kirby-native", macos / "kirby-native")
    # The runtime looks for shader-libs beside its unresolved executable path (Contents/MacOS/kirby-native); without
    # this link every precompiled library is skipped and compiled again in play.
    if place_shader_data(app, game, work, expected["version"], logs):
        os.symlink("../Resources/game/build/shader-libs", macos / "shader-libs")
    place_pipelines(app, macos, game, work, data_work, logs)
    notices = resources / "Licenses"
    for path in sorted((GAME / "third_party").rglob("*")):
        if path.is_file() and (path.name.lower().startswith("license") or path.parent.name == "licenses"):
            bundle.clone_file(path, notices / path.relative_to(GAME / "third_party"))
    bundle.clone_file(GAME.parents[1] / "LICENSE", notices / "MacNativeGames-MIT.txt")
    info = {
        "CFBundleDevelopmentRegion": "en", "CFBundleDisplayName": expected["game"],
        "CFBundleLocalizations": ["en", "zh-Hans"],
        "CFBundleExecutable": "Kirby", "CFBundleIdentifier": BUNDLE_ID,
        "CFBundleInfoDictionaryVersion": "6.0", "CFBundleName": "Kirby",
        "CFBundlePackageType": "APPL", "CFBundleShortVersionString": "1.0.0",
        "CFBundleVersion": "1", "LSApplicationCategoryType": "public.app-category.games",
        "LSMinimumSystemVersion": "26.0", "NSHighResolutionCapable": True,
        **update_record(record_work, record_python),
    }
    if icon:
        bundle.clone_file(icon, resources / "KirbyIcon.icns")
        info["CFBundleIconFile"] = "KirbyIcon"
    bundle.write_info(app, info)
    seed_manifest = work / "build/shader-seed/seed-manifest.json"
    inputs = {**verified, **({"build/shader-seed/seed-manifest.json": plain_identity(seed_manifest)}
                             if seed_manifest.is_file() else {})}
    receipt = {"game": expected["game"], "version": expected["version"], "title_id": expected["title_id"],
               "reference_commit": expected["reference_commit"], "inputs": inputs,
               "packager": plain_identity(Path(__file__)), "launcher_source": plain_identity(HERE / "kirby_app_launcher.c")}
    (resources / "build-receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
    if not os.access(macos / "Kirby", os.X_OK) or not os.access(macos / "kirby-native", os.X_OK):
        raise ValueError("the app's launcher or its runtime link is missing")
    # Not deep: the ShaderData and Pipelines bundles keep their own signatures; the bundle ID is the designated
    # requirement (build_app.sign_app), so macOS keeps the player's "removable volume" answer across builds.
    bundle.sign(app, BUNDLE_ID, deep=False)
    bundle.verify_signature(app)


def package(work, data_work, fonts, output, icon=None, record_work=None, record_python=None):
    check_output(output)
    digests = Digests(work / VERIFIED)
    expected, verified, _ = verify_inputs(work, data_work, fonts, digests)
    digests.save()
    print(f"   inputs: {len(verified)} checked against the pins ({digests.read_again()} read, the rest by the digests "
          f"recorded for them in {VERIFIED})", flush=True)
    if icon is not None and not icon.is_file():
        raise ValueError(f"Missing icon: {icon}")
    logs = work / "logs"
    logs.mkdir(parents=True, exist_ok=True)
    with bundle.staged(output) as app:   # assembled beside output, which it replaces only when complete
        assemble(app, work, data_work, fonts, icon, expected, verified, record_work, record_python, logs)
    bundle.register(output)
    print(f"Packaged and signature-checked: {output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work", type=Path, required=True, help="prepared build directory containing build/")
    parser.add_argument("--data-work", type=Path, help="prepared extracted/, rewritten/ and romfs/ directory; default: --work")
    parser.add_argument("--shared-fonts", type=Path, required=True, help="your six BFTTF files matching the generated runtime header")
    parser.add_argument("--output", type=Path, required=True, help="the .app to write; an installed one is replaced in place")
    parser.add_argument("--icon", type=Path, help="optional local .icns file")
    parser.add_argument("--verify-only", action="store_true", help="verify prepared inputs without creating an app")
    parser.add_argument("--record-work", type=Path, help="the work folder to record in Info.plist (MNGWorkFolder)")
    parser.add_argument("--record-python", type=Path, help="the build's Python to record in Info.plist (MNGBuildPython)")
    args = parser.parse_args()
    work = args.work.resolve()
    data_work = (args.data_work or args.work).resolve()
    try:
        if args.verify_only:
            digests = Digests(work / VERIFIED)
            verify_inputs(work, data_work, args.shared_fonts.resolve(), digests)
            digests.save()
            print("Prepared inputs match Kirby and the Forgotten Land 1.0.0.")
        else:
            package(work, data_work, args.shared_fonts.resolve(), args.output.absolute(), args.icon,
                    args.record_work, args.record_python)
    except subprocess.CalledProcessError as error:   # a tool that failed (clang, codesign): its own words too
        parser.exit(1, f"Kirby packaging failed: {error}{': ' + error.stderr.strip() if error.stderr else ''}\n")
    except (OSError, ValueError) as error:
        parser.exit(1, f"Kirby packaging failed: {error}\n")


if __name__ == "__main__":
    main()
