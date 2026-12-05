# Hyrule Warriors: Definitive Edition — epic HWDE, through story S12

**This builds and plays.** The owner lifted both locks on 2026-11-29 (`assets/first-boot.json` records who
and when), the ABI gate is **open**, and since then the port has been built clean from his own game files,
played and measured. The one defect still open is the **rumble**: story S12 diagnosed it and did not fix it,
and [docs/reference/game-facts.md](docs/reference/game-facts.md) carries what was measured.
Title ID `0100AE00096EA000`, update v65536 (1.0.1), Koei Tecmo's KTGL engine on NVN, **SDK 3.5.1**.

This folder is wired into the repository: MNG Launcher carries the game on its shelf and serves its Storage
and Saves pages, `tools/builder` knows its data folder and that `DM_HWDE_PROFILE` names that folder rather
than the save, `update_runtime.py` makes it an app that is updated by building it again, the shader
translator is recorded in `tools/translator_changes.json`, and `tests/test_hwde_source.py` runs this folder's
tests from the root suite. Its place on the shelf is **last, provisionally**: the order there is the
repository owner's and HWDE's position in it has not been asked of anyone. It carries no GameTDB id, so its
case shows the app's own icon.

## Two locks, not one

They answer different questions, and the first one opening would not open the second.

| lock | question | state |
| --- | --- | --- |
| the ABI gate (`scripts/abi_gate.py`) | can the host overflow this game's NVN objects? | **open**: every size the host writes into is confirmed |
| the first-boot hold (`assets/first-boot.json`) | has the owner authorised a first boot? | **lifted**, build and run, 2026-11-29 |

The host keeps its own structures **in place inside the NVN object memory the game allocates**
(`runtime/gfx/nvn/nvn_obj.h`), and its only guard was `FITS(T, H)` — a `_Static_assert(sizeof(T) <=
sizeof(H))` against the host's own `nvn.h`, a header shaped for **SDK 16**. This game is SDK 3.5.1. If its
NVN reserves less for an object than that header does, the assertion still passes and the host writes past
the end of the game's object, corrupting memory before anything legible reaches a log. So the sizes are
read out of the game before the first boot, not after it.

```
python3 games/hwde/scripts/abi_gate.py --main <extraction>/ExeFS/main   # exit 0, GATE OPEN
```

26 of 30 types carry a size, each recording the instruction it was read from. Two, `NVNevent` and
`NVNeventBuilder`, this game never creates — their names are not even strings in `main`. And two,
`NVNtexturePool` and `NVNsamplerPool`, are still unknown and **no longer needed**: the host keeps nothing
inside them, the whole state lives in its own table (`hle_nvn.c` `dpool_e`), and
`runtime/gfx/tests/t_dpool.c` runs the entry points against a real object mapped `PROT_NONE`. That is why
the gate is open without those two numbers.
[docs/reference/nvn-abi.md](docs/reference/nvn-abi.md) carries every number, what each rests on, and the
four ways those two could be settled.

The NVN API version is `not_queried`: `main` never asks for it (31 calls through the
`nvnDeviceGetInteger` slot, not one of them for item 0 or 1), so `game.tsv` pins no `device_api` and the
gate rejects one that appears. S2's own tool re-reads all of it:

```
python3 runtime/tools/nso.py <extraction>/ExeFS/main /tmp/main.bin
python3 scripts/abi_report.py /tmp/main.bin --api --rooms
```

`scripts/abi_gate.py --emit-header` writes the generated assertions, and they are **part of the build**:
`gfx/nvn/hle_nvn.c` includes them at its end, after every `FITS` pair's structures are in scope, and
`scripts/build_hwde.py` regenerates the header whenever it stages, so it cannot go stale. The gate fails
if that include disappears, and an unsettled type carries no assertion at all — asserting against the
host's own `nvn.h` would look like a check while proving nothing about this game.

Eight types have **no slack at all** — the host's structure is exactly the size the game reserves
(`NVNblendState`, `NVNchannelMaskState`, `NVNcolorState`, `NVNdepthStencilState`, `NVNpolygonState`,
`NVNqueueBuilder`, `NVNvertexAttribState`, `NVNvertexStreamState`) — so one extra field in any of them
stops the build instead of corrupting the game's memory. Most of the sizes read here do equal what the
host's own `nvn.h` reserves, which is worth stating carefully: the two headers agree **on those types**,
as read from this one binary. It is not a finding about SDK 3 and SDK 16 in general, and the two pools do
not fit the pattern — their reserved size is 32 while the container leaves 40.

## Tests

Every command here is written from the **repository root**, so it can be pasted as it stands.

```
# 188 tests, 27 skipped without the game image
cd games/hwde/tests && python3 -m unittest discover -s . -p "test_*.py"
```

```
# with the game image: 188 tests, 1 skipped. Needs capstone and lz4, and HWDE_MAIN must be the
# DECOMPRESSED main -- pointing it at ExeFS/main gives 22 failures and an error that are purely
# the wrong input ("no MOD0").
python3 games/hwde/runtime/tools/nso.py <extraction>/ExeFS/main /tmp/main.bin
cd games/hwde/tests && HWDE_MAIN=/tmp/main.bin HWDE_EXEFS=<extraction>/ExeFS \
    python3 -m unittest discover -s . -p "test_*.py"
```

Both paths are green as of 2026-12-05. They were not always: `test_s2a_services` compares this folder's
documented counts with what `scripts/service_surface.py` reads, it is reachable only through the second
command, and it had been red since the epic's first commit because two of the four import counts in
`docs/reference/service-surface.md` were typed rather than measured. The root suite discovers the first
command only, which is why it went unseen for so long.

`tests/test_hwde_source.py` runs the same folder from the root suite, in a child process, so `make check`
covers it; one of its own tests breaks a copy of these tests on purpose and checks the bridge goes red.

## Why the two locks were separate

Both locks are lifted, and the reason they were two is kept because it is the shape of this epic. An open
gate says the host cannot overflow this game's objects. It does not say the host has been adapted to this
game: when the gate opened the host was still the donor's, shaped for SDK 16 service and object layouts,
while this game is SDK 3.5.1. `assets/first-boot.json` records each lifting, who asked for it and when;
`scripts/build_hwde.py` (any phase but `inspect`) and `scripts/run_hwde.py` still read their own flag and
refuse while it stands, and nothing about the sizes lifts either of them.

**Nothing is ever written into one of the game's own NVN objects to find out its size.** A guard word at
`sizeof(T)` lands outside the object when the two sizes are equal, and where there is slack those bytes may
still be the game's. Sizes are established by static analysis — the allocation the game makes, objects it
keeps on the stack, the fields it accesses directly — and each one records the instruction or call that
justifies it, because an allocator block can carry rounding or hold several objects. Neither does the
distance to the **end of a container**: it bounds the room from above and says nothing about how much of it
is the object, which is exactly why the two pools are pending.

Two things are worth doing and confirm nothing, so neither is a route to opening the gate: the host's
writes exercised against a synthetic stand-in with guards outside it measure how far *our* writes go — which
`sizeof` already says — not how much room the game reserves; and intercepting a real object's
initialisation to stop before the first host write makes watching it safe without measuring it. For a type
whose size will not come out of the code, what does settle it is to stop needing it: keep the whole state
in a host-side table and write nothing into the game's object at all.

S2's measurements, what each rests on, and the three ways the two pools could be settled (with the two that
look like answers and are not) are in [docs/reference/nvn-abi.md](docs/reference/nvn-abi.md).

## Extraction

The owner's dump is a merged "1G+1U" cartridge: base and update in one image, an empty system update
partition (so **no system fonts**). nx_extract takes base and update separately, and a merged card has to
be handed to **both** slots — passing `-` as the update silently extracts 1.0.0.

```
python3 games/hwde/scripts/extract_hwde.py <card.xci> --keys <prod.keys> \
    --out <new folder outside the repo> --libhac <libhac.0.19.0.nupkg>
```

It passes the card twice, then verifies the result against `assets/expected-1.0.1.json` and fails naming
1.0.0 if the update is missing. Prerequisites: Python 3.10+ with `cryptography`, `lz4`, `capstone`,
`numpy`; the .NET SDK (`DOTNET_ROOT`); and LibHac 0.19.0 as a local `.nupkg`, because `nx_extract`'s
`NuGet.Config` clears every online feed on purpose. It writes nothing inside the checkout.

## The two native tools, and where their source is

`prebuilt/macos-arm64` carries two arm64 programs so that no player needs .NET: `nx_extract` (the
cartridge extraction) and `dmsh_xlate/dmsh_xlate` (the shader translator). **Neither one's source is in
this repository, on purpose.**

- the translator's source is **nxnative's**, at the commit `third_party/nxnative/import-manifest.json`
  pins (`seedds/nxnative` `7861e7c1a9913e020600b1cc7f65132427e9cc50`), together with that tree's own
  Ryujinx subset — **363 files** that do the translating, plus the **2** that are `dmsh_xlate` itself and
  whose fingerprint the program prints for `--source-sha`. That subset is **not** pristine Ryujinx 1.3.2:
  12 files differ, and building from `vendor/ryujinx` instead would make a different translator.
- **one declared local change**: `tools/dmsh_xlate/patches/0001-fetch1d-json-without-the-generic-add.patch`,
  one line that NativeAOT needs. It is applied to a **copy**; the checkout stays at the pin, the sources
  are verified against the pin **before** the patch, and a patch that does not apply exactly is refused.
- **the rebuild script is included**: `tools/dmsh_xlate/publish_native.sh`. No build of the game runs it —
  the build runs the binary — so run it only when the pin moves. `tools/dmsh_xlate/publish_native.sh` and
  `tools/nx_extract/publish_native.sh` are declared in `tests/test_offline_store.py` as not fetched and not
  part of a build.

So the translator's provenance is two things, both verified by that script and both printed: **the pinned
commit and the patch**. `tools/translator_changes.json` records the binary's `code_sha256` and its history.

## What is here

| | |
|---|---|
| `runtime/` | the donor's host, copied from `games/aoc` at the pin in [third_party/aoc-import.json](third_party/aoc-import.json). **22 of its files are adapted** (4 more are under `scripts/`, 1 under `third_party/nxnative/` and 1 under `app/`); each one is declared in [third_party/COPIES.md](third_party/COPIES.md) and pinned by our own bytes, so an edit inside an adaptation is caught like any other |
| `runtime/games/0100AE00096EA000/game.tsv` | the profile, from nxnative's pin; its memory block is marked UNVERIFIED |
| `assets/expected-1.0.1.json` | the five modules' whole 32-byte build-ID fields, sizes, SHA-256, NPDM, RomFS identity |
| `assets/nvn-abi.json` | the ABI gate's pins: every NVN type the host writes into, this game's size for it, and the instruction it was read from |
| `assets/first-boot.json` | the two locks, who lifted each one and when, and why they were separate |
| `scripts/extract_hwde.py` | the merged-cartridge extraction |
| `scripts/inspect_inputs.py` | version identity; `main` alone tells 1.0.0 from 1.0.1 |
| `scripts/abi_gate.py` | the gate, and `--emit-header` |
| `scripts/abi_report.py`, `scripts/abi_rooms.py`, `scripts/nvn_slots.py` | S2's reader: the NVN surface, the API question, the room per object |
| `scripts/build_hwde.py`, `scripts/run_hwde.py` | the build and the run, each behind its own flag in `assets/first-boot.json` (both lifted 2026-11-29) |
| `docs/reference/game-facts.md` | every story's measurements, from the cartridge to S12's rumble diagnosis |
| `docs/reference/nvn-abi.md` | what S2 measured from `main`: the sizes, the slack, the API |
| `third_party/COPIES.md` | provenance and the differences against nxnative's pin |

## What is still open

Measured, not guessed. The story-by-story history is in
[docs/reference/game-facts.md](docs/reference/game-facts.md).

| open | what is known |
|---|---|
| **the rumble** | the route mounts and the engine starts; the first `pattern/player` request fails with `NSCocoaErrorDomain 4097` ("Couldn't communicate with a helper application") and every start after it with CoreHaptics `-4810`, 256 of them in half an hour with no recovery. Story S12 diagnosed it and did not fix it, and the cause is not established |
| `runtime/host/tests/t_nro` | does not link: it needs `aoc_scene_start` and `aoc_timing_apply`, which live in `hle_aoc_scene.c` and `loader.c`, and its rule compiles `t_nro.c` alone. Its binary has never existed in this tree |
| the sizes of `NVNtexturePool` and `NVNsamplerPool` | still unknown, and the gate is open without them because the host keeps nothing inside them |
| NFC answered without `nfc:user` | amiibo from the title screen — story S2b, untouched |
| HWDE's place on the Launcher's shelf, and its GameTDB id | the owner's call, and an id to verify before it is written. Today: last on the shelf, no id, the app's own icon |
