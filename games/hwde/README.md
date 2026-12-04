# Hyrule Warriors: Definitive Edition — INCOMPLETE (epic HWDE, through story S2)

**This does not build a playable game, and on purpose it cannot try.** The ABI gate is **shut**: two of
the thirty NVN object sizes are still not established. The first boot is held separately on top of that.
Title ID `0100AE00096EA000`, update v65536 (1.0.1), Koei Tecmo's KTGL engine on NVN, **SDK 3.5.1**.

Nothing of this repository builds, packages or ships this folder. Three references exist and each is the
repository's own bookkeeping: the active-player registration in `tests/test_active_players.py`,
`tests/test_hwde_source.py` running this folder's tests, and the shader translator recorded in
`tools/translator_changes.json`.

## Two locks, not one

They answer different questions, and the first one opening would not open the second.

| lock | question | state |
| --- | --- | --- |
| the ABI gate (`scripts/abi_gate.py`) | can the host overflow this game's NVN objects? | **shut**: 2 of 30 sizes unknown |
| the first-boot hold (`assets/first-boot.json`) | has the owner authorised a first boot? | **held** |

The host keeps its own structures **in place inside the NVN object memory the game allocates**
(`runtime/gfx/nvn/nvn_obj.h`), and its only guard was `FITS(T, H)` — a `_Static_assert(sizeof(T) <=
sizeof(H))` against the host's own `nvn.h`, a header shaped for **SDK 16**. This game is SDK 3.5.1. If its
NVN reserves less for an object than that header does, the assertion still passes and the host writes past
the end of the game's object, corrupting memory before anything legible reaches a log. So the sizes are
read out of the game before the first boot, not after it.

```
python3 scripts/abi_gate.py --main <extraction>/ExeFS/main      # exit 1, GATE CLOSED
```

26 of 30 types carry a size, each recording the instruction it was read from. Two, `NVNevent` and
`NVNeventBuilder`, this game never creates — their names are not even strings in `main`. And two,
**`NVNtexturePool` and `NVNsamplerPool`, are not established**: what was read there is the container, and
a distance to the end of a container is not a lower bound on the object inside it.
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

```
python3 -m unittest discover -s games/hwde/tests          # 93, 24 skipped without the game image
# all 93, nothing skipped (needs capstone and lz4):
HWDE_MAIN=/tmp/main.bin HWDE_EXEFS=<extraction>/ExeFS python3 -m unittest discover -s games/hwde/tests
```

`tests/test_hwde_source.py` runs the same folder from the root suite, in a child process, so `make check`
covers it; one of its own tests breaks a copy of these tests on purpose and checks the bridge goes red.

## Why the first boot is still held

An open gate says the host cannot overflow this game's objects. It does not say the host has been adapted
to this game: it is still the donor's, shaped for SDK 16 service and object layouts, while this game is
SDK 3.5.1 (story S2's remaining work). `assets/first-boot.json` records that hold and the reason; both
`scripts/build_hwde.py` (any phase but `inspect`) and `scripts/run_hwde.py` refuse while it stands, and
nothing about the sizes lifts it.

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
python3 scripts/extract_hwde.py <card.xci> --keys <prod.keys> --out <new folder outside the repo> \
                                --libhac <libhac.0.19.0.nupkg>
```

It passes the card twice, then verifies the result against `assets/expected-1.0.1.json` and fails naming
1.0.0 if the update is missing. Prerequisites: Python 3.10+ with `cryptography`, `lz4`, `capstone`,
`numpy`; the .NET SDK (`DOTNET_ROOT`); and LibHac 0.19.0 as a local `.nupkg`, because `nx_extract`'s
`NuGet.Config` clears every online feed on purpose. It writes nothing inside the checkout.

## What is here

| | |
|---|---|
| `runtime/` | the donor's host, copied from `games/aoc` at the pin in [third_party/aoc-import.json](third_party/aoc-import.json). **17 of its files are adapted** (4 more are under `scripts/`, 1 under `third_party/nxnative/` and 1 under `app/`); each one is declared in [third_party/COPIES.md](third_party/COPIES.md) and pinned by our own bytes, so an edit inside an adaptation is caught like any other |
| `runtime/games/0100AE00096EA000/game.tsv` | the profile, from nxnative's pin; its memory block is marked UNVERIFIED |
| `assets/expected-1.0.1.json` | the five modules' whole 32-byte build-ID fields, sizes, SHA-256, NPDM, RomFS identity |
| `assets/nvn-abi.json` | the ABI gate's pins: every NVN type the host writes into, this game's size for it, and the instruction it was read from |
| `assets/first-boot.json` | the first-boot hold and its reason |
| `scripts/extract_hwde.py` | the merged-cartridge extraction |
| `scripts/inspect_inputs.py` | version identity; `main` alone tells 1.0.0 from 1.0.1 |
| `scripts/abi_gate.py` | the gate, and `--emit-header` |
| `scripts/abi_report.py`, `scripts/abi_rooms.py`, `scripts/nvn_slots.py` | S2's reader: the NVN surface, the API question, the room per object |
| `scripts/build_hwde.py`, `scripts/run_hwde.py` | held behind the gate and the first-boot hold |
| `docs/reference/game-facts.md` | what E0 measured from the cartridge |
| `docs/reference/nvn-abi.md` | what S2 measured from `main`: the sizes, the slack, the API |
| `third_party/COPIES.md` | provenance and the differences against nxnative's pin |

## Not here yet

| Missing | Comes with |
|---|---|
| the sizes of `NVNtexturePool` and `NVNsamplerPool` | opens the ABI gate |
| the host adapted from SDK 16 to SDK 3 object layouts and service shapes | S2 |
| SDK 3's `movie::Decoder(type, format)` take-over | S2 |
| `patches.py` and the code rewrite | S2 |
| NFC answered without `nfc:user` (amiibo from the title screen) | S2b |
| the shader tables, the split and the boot-time GLSLC capture | S3 |
| the short-timed-wait change | S4 |
| the first battle, and any frame-rate or power figure | S5 |
| a Mac app, the Launcher's entry and its Controls page | S6 |
| the first boot itself | the owner lifting `assets/first-boot.json` |
| the sound, which upstream has never listened to either | S7 |

The upstream files later stories still need are listed, unfetched, under `not_yet_copied` in
[third_party/hwde-profile-import.json](third_party/hwde-profile-import.json).
