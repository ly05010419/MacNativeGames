# Ready-made build tooling

The programs here are compiled once by a maintainer and committed, so that the build never compiles them on the
player's Mac. `SHA256SUMS` records the SHA-256 of each of them. Since 2026-12-04 neither of them needs a .NET
runtime: both are compiled ahead of time by NativeAOT and link nothing outside `/usr/lib` and `/System/Library`.

## `dmsh_xlate/` — the shader translator, ahead-of-time compiled

`dmsh_xlate/dmsh_xlate` is the program that translates this game's original Switch shaders to SPIR-V. It is build
tooling, never bundled in the generated game app, and it translates no game content by itself: `dmsh_build.py` runs
it once per shader job at build time.

Until 2026-12-04 this folder held **12 framework-dependent .NET 10 files** copied from nxnative's
`dm/gfx/tools/dmsh_xlate_bin` at commit `7861e7c1a9913e020600b1cc7f65132427e9cc50` — an apphost, its runtime and
dependency metadata and the required DLLs — and they only ran on a Mac with .NET installed. The released Launcher
carries no .NET SDK and no .NET runtime (`tools/deps/offline.py` `NOT_CARRIED`), so S11 replaced them with one
arm64 program compiled here.

| | |
|---|---|
| built by | [`../../tools/dmsh_xlate/publish_native.sh`](../../tools/dmsh_xlate/publish_native.sh) (.NET SDK 10.0.401, `-p:PublishAot=true -p:InvariantGlobalization=true`) |
| source | nxnative `7861e7c1a9913e020600b1cc7f65132427e9cc50`, `dm/gfx/tools/dmsh_xlate` + that tree's shader-only Ryujinx subset — 365 files, **not duplicated in this target** |
| plus | this port's declared patch, [`../../tools/dmsh_xlate/patches/`](../../tools/dmsh_xlate/patches/) — one line, `43652913fd819e87` |
| `--source-sha` | `5e6362881fe70ffc` (the SHA-256 of `Program.cs` ‖ `dmsh_xlate.csproj` after the patch, which the csproj embeds) |
| size | 3,491,992 bytes |
| links | nothing outside `/usr/lib` and `/System/Library` (`otool -L`) |

The script is what makes that checkable, and it refuses rather than guess: it compares all 365 pinned sources
against the commit (a local change or a **new** file is refused), applies each patch with `git apply --check`
first, computes `--source-sha` over the patched sources, and requires the program it built to print exactly that.
Provenance is therefore two things, both verified and both printed: the commit and the patch.

**Why the patch.** nxnative's source writes the `fetch1d` reflection with `JsonArray.Add<T>` of an `int`. Under
NativeAOT there is no `JsonTypeInfo` for `System.Int32`, so that throws `NotSupportedException`: measured on the
captured jobs, 20 of 61 wrote no `.res.json` while all 71 SPIR-V came out byte-identical. The patch is one line,
`f1.Add(JsonValue.Create(h))`.

**Why it is the same translator.** Byte equality with the donor cannot hold any more, so a measurement replaces
it. Over the whole corpus, in 250 translator calls with no cached translation, the old framework-dependent
program and this one write **1,254 SPIR-V, 10 geometry `.reader.spv` and 1,254 `.res.json` byte for byte
identical**, with exit code 0 in every call and not one file more or fewer. What is *not* covered: HWDE has no
image binding at all, so the writer's `images` branch is never exercised here. Recorded in
`tools/translator_changes.json` and in `games/hwde/docs/reference/game-facts.md`.

`runtime/gfx/tools/dmsh_chain.lock` pins this program's own SHA-256 and its embedded source hash. It used to pin
three DLL fingerprints instead; those DLLs no longer exist, and measuring them would have measured dead files.
Replacing this binary requires new sums, its source provenance and lock, a regenerated chain header, and a full
private shader and host rebuild, because the chain version moves with the lock. No tool is downloaded or rebuilt
implicitly.

## `nx_extract` — the extractor, ahead-of-time compiled

`nx_extract` is the program that reads the owner's own cartridge dump or NSP, layers the update's patch NCA over the
base NCA and writes the merged ExeFS and RomFS (`games/hwde/scripts/extract_hwde.py` runs it). It is this
repository's `runtime/tools/nx_extract` compiled ahead of time with .NET NativeAOT for arm64 macOS, with LibHac
0.19.0 linked in. It is here because `tools/deps/offline.py` carries neither the .NET SDK, nor a .NET runtime, nor
the LibHac package: a released Launcher has no .NET at all, so the extractor cannot be a framework-dependent build
that needs `DOTNET_ROOT`.

- **Source:** `games/hwde/runtime/tools/nx_extract` in this repository, unmodified, at commit
  `c3ca7c74d116c5d23bb2f49dbbd9aa3789441be5` (`Program.cs` SHA-256 `8012d699da9bccdcda11768def92a2e3078f3492415f4d4802d1b38880676b3d`,
  `nx_extract.csproj` SHA-256 `135b84f2010c437ff341deed9c5883d01f82a3e16b67646b6d32a168afe1ff39`). NativeAOT needed
  no source change: the publish reports no trim or AOT warning.
- **Built 2026-12-03** with `games/hwde/tools/nx_extract/publish_native.sh`, the .NET SDK 10.0.401 (the pinned one,
  `tools/deps`) and the NativeAOT compiler 10.0.12 (the version that SDK bundles). The command it runs is
  `dotnet publish nx_extract.csproj -c Release -r osx-arm64 -p:PublishAot=true -p:InvariantGlobalization=true -o <out>`,
  from a copy of the sources outside the checkout, with LibHac 0.19.0 restored only from a local feed whose package
  was checked against the SHA-256 in `tools/deps/pins.py`.
- **2,137,672 bytes (2.0 MB)**, SHA-256 `c04724d7f7315e58a074cae32e1f75bf848d08290e4be15939cf331f58fe74b8` (the line
  in `SHA256SUMS`). NativeAOT, not a self-contained build: the runtime is compiled in, not copied beside it, so this
  is 2 MB rather than the 70 MB+ a `--self-contained` publish would commit.
- **Needs no .NET:** `otool -L` lists only `/usr/lib` and `/System/Library` (libSystem, libobjc, libswiftCore,
  libswiftFoundation, libicucore, CoreFoundation, CryptoKit, Foundation, Network, Security, GSS). Nothing from a
  .NET installation, and no `libcoreclr`/`libhostfxr`.
- **Checked against the framework-dependent build.** With `DOTNET_ROOT` empty and no `dotnet` on `PATH`, this binary
  extracted the owner's Hyrule Warriors: Definitive Edition card with its update applied (the merged card in both
  slots) and exited 0: 6 ExeFS files and 8,698 RomFS files, 13,055.9 MB, with the earlier framework-dependent build's
  tree as the compare directory. All 8,698 files came out byte-identical (they became APFS clones, 0.0 MB newly
  written), as did the six ExeFS files, `control.nacp` and `icon.jpg`, and `main` carries the 1.0.1 build ID
  `815a2c19d176789688ff33ea875c26c5`. The `--manifest` pass gave a `romfs_manifest.tsv` with the same SHA-256
  (`b7e439b9ffbfc174b58fcd50e78b1dd7cc2cb5e0696dfddd4eea905df63d1004`). That run also exercises the `clonefile(2)`
  `DllImport` 8,698 times, which is the one construct in `Program.cs` that NativeAOT could have broken.
- **Rebuilding.** NativeAOT builds are not byte-for-byte reproducible across folders (paths end up in the binary), so
  a rebuild gets a different SHA-256; what matters is that it extracts the same. Check a rebuild by extracting the
  same card with both programs and comparing every file, as above.
- **Note on the build-time advisory.** The NuGet audit reports CVE-2026-111497 (a .NET Brotli decoder
  out-of-bounds write) against `Microsoft.DotNet.ILCompiler` 10.0.12, fixed in 10.0.14 — a version this SDK cannot be
  asked for (an explicit `PackageReference` is rejected by the SDK's own targets). It does not reach this binary:
  `nx_extract` uses only `DeflateStream`, and the trimmer left no Brotli code in the result (`nm` and `strings` find
  no `brotli` symbol or string, while `DeflateStream` and `InflateInit` are both present). Moving past it needs a
  newer pinned SDK, not a change here.

## Licences of what is compiled into `nx_extract`

Besides this repository's own MIT code:

- LibHac 0.19.0 (MIT): `../../third_party/licenses/libhac.txt`.
- The .NET runtime of the NativeAOT build (MIT): `dotnet-runtime.LICENSE` in this folder.
