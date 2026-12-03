# Ready-made build tooling

The programs here are compiled once by a maintainer and committed, so that the build never compiles them on the
player's Mac. `SHA256SUMS` records the SHA-256 of each of them. The shader translator still needs a .NET runtime
through `DOTNET_ROOT`; the extractor needs none at all.

## `dmsh_xlate/` — locked binary-only shader compiler tooling

`dmsh_xlate/` contains only the 12 required files from nxnative's `dm/gfx/tools/dmsh_xlate_bin` at commit `7861e7c1a9913e020600b1cc7f65132427e9cc50`: the apphost, runtime/dependency metadata and required DLLs. Retained files are byte-identical; `.pdb` files and Humanizer satellite resource DLLs are removed. `SHA256SUMS` covers the exact retained file set, verified before staging. Existing workspaces have obsolete translator sources/binaries pruned before staging.

This is a framework-dependent .NET 10 **shader translator**, not translated game shaders. It is build tooling and is never bundled in the generated game app. Its source is deliberately **not duplicated in this target**. The source and dependency provenance is the pinned [nxnative tree](https://github.com/seedds/nxnative/tree/7861e7c1a9913e020600b1cc7f65132427e9cc50/dm/gfx/tools/dmsh_xlate), including its shader-only Ryujinx subset. Required license texts and the upstream modification record are in [third-party notices](../../THIRD_PARTY_NOTICES.md).

`runtime/gfx/tools/dmsh_chain.lock` pins the translator DLL fingerprints and its embedded source hash (`--source-sha`). The chain uses that pinned source hash rather than requiring a duplicate source checkout. Updating the binary requires new full SHA-256 sums, its source provenance and lock, a regenerated chain header, and a full private shader/host rebuild. No tool is downloaded or rebuilt implicitly.

**Checked 2026-10-28 (after PR #1226).** The maintainers rebuilt `dmsh_xlate` from nxnative's source at `7861e7c` (`dotnet build -c Release`, .NET SDK 10.0.401): `--source-sha` gives the lock's value, the NuGet DLLs are byte-identical, and on the same 4,683 jobs (Tears of the Kingdom shaders) both builds write byte-identical SPIR-V and `.res.json` files. The files here stay upstream's bytes, so the lock and the chain version stay upstream's. The rebuilt DLLs have the same sizes and differ only in build-specific bytes: module IDs, PDB paths, the names the regex source generator derives from file paths, and version stamps (upstream's were built with a newer SDK and stamped with nxnative commit `aea97ec`, ours with the pinned commit); the `dmsh_xlate` launcher is .NET's apphost (upstream's is universal, ours arm64).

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
