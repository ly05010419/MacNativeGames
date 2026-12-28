# Optional arrow material repeat, NS2 1.4.3

Track C, PR #1632: adapted from @baromas's MIT implementation
`7bb0b03c18747458d3788b9f96554d9a8d0d6406` (fetched PR head
`9efd39a6`). Based on main `fe84ade7`. This implementation enables the feature
only for `GAME_TOTK2`; the other games and iOS retain inert interfaces.

In Settings → Input, turn on **Auto-attach last item to arrow**, then manually
select an arrow material once. Subsequent new arrows request that material once,
using the game's own stock check, request, attachment and refund paths. A failed
request is not retried on the same arrow. While drawing an attached arrow, logical
A removes its material and stops repetition until another manual selection. The
whole A press is consumed so it cannot also interact. Focus loss, settings/text
capture, a paused player and a released bow prevent automatic actions.

The initial choice is off. Only `on` in `auto-attach.txt` beside the game's
`controls.txt` enables it; whitespace around the saved word is accepted. The
settings switch saves `on` or `off`. `TOTK_AUTO_ATTACH=1/on` or `0/off` overrides the
file and locks the row; invalid nonempty values fail startup. An empty variable
has no effect. `TOTK_AUTO_ATTACH_LOG=1` logs actions. Enabling or disabling clears
the remembered material; disabling immediately restores unfiltered A input, even
if it was held during removal. Nothing is written into inventory or actor links
by host code. Disabled veneers tail-call the original functions without invoking
host decisions.

## Offline verification, 2026-12-29

Read-only original main build ID:
`6fc84352f8ff29908d3e708f11be183a9593c8e6000000000000000000000000`.
All addresses below are ELF VAs relative to main (the text segment's VA is zero,
its file offset is `0x1000`). No game file is included in the repository.

| Role | PR #1632 NS1 VA | Verified NS2 VA / behavior |
|---|---:|---|
| Poll call | `0x1d1f9c8` | `0x1da18e0`: calls `0x1bdcc64` |
| Manual request call | `0xe261b0` | `0xe53284`: calls `0x1bdcd88` |
| Poll entry | `0x1b64a9c` | `0x1bdcc64`: signs the return address (PACIBSP) |
| Request entry | `0x1b64bb0` | `0x1bdcd88`: signs the return address, then saves the frame |
| Stock query | `0xd62b58` | `0xdc36d8`: signs the return address, then allocates the stack frame |
| Detach/refund entry | `0x1d1fe48` | `0x1da1d68`: signs the return address, then allocates the stack frame |
| Stock-manager indirection | `0x39601e8` | `0x3aa53b0` |

The poll caller at `0x1da16d0` preserves the bullet state in x19, equipment in
x20 (at `0x1da171c`) and its link in x21. At `0x1da18a8` it loads the bow
actor's component block (+`0x228`), then its bow component at +`0x208`
(at `0x1da18b8`) into x0. x1/x2 are the original result and flags outputs.
This is the PR's register arrangement; no register remapping is needed.

Poll `0x1bdcc64` preserves x0 as x21 (at `0x1bdcc80`) and reads its pending
material at +`0x2b8` (at `0x1bdcc94`). The request entry computes its lock
at +`0x298` (at `0x1bdcdb0`), preserves x0/x1 and computes the same pending
slot +`0x2b8` (at `0x1bdcde4`). The manual caller keeps equipment in x19;
`0xe53270/74` read its material name at +`0x298` and pass its address in x1,
exactly as on NS1. The game performs the actual material request.

The stock-check caller `0x1da1b8c` is the game's own arrow material validation:
`0x1da1cf0/0x1da1cf8` load `0x3aa53b0`, followed by another dereference into x0;
x1 is the material name address, w2=1, w3=0, w4=1, and `0x1da1d18` calls
`0xdc36d8`. The veneer uses those exact arguments before requesting.
The original actor update already calls detach at `0x1da1928` and `0x1da19b8`;
its entry reads bullet+`0x50`, then component+`0x130`, matching the callback's
attached-link lookup. Actor identities are still +`0x380` (read at `0x1da0f1c`).
Actor names remain +`0x218`. Player draw/pause and safe input-side
reads reuse the existing verified NS2 bow reader: scene slot `0x3c28300`, scene
field +`0x2b0`, Player+`0x248` → +`0x760` → byte+9 bit `0x20`, pause +`0x5ac` bit
`0x40`. The NS1 scene field +`0x1e8` is not reused.

The guard header [`runtime/auto_attach_sites.h`](../runtime/auto_attach_sites.h)
records the instruction encodings and lists all **37 exact original words**
checked before either call or any veneer byte is written. Each also matched the existing
rewritten text offline; none is a rewriter-modified instruction. Bounds, nonempty
padding, branch displacement, alignment, export mode and invalid options are
checked before installation. Refusal never writes this feature's calls or veneer.

## Veneer ownership

`tk2_patches.h` reserves `[block+1440, block+1728)` (288 bytes), immediately after
physics steps. On the verified rewritten layout, block is `0x44b81a0`, giving
`[0x44b8740, 0x44b8860)`; the data page starts at `0x44bc000`. The existing VR
veneers retain the top 64 bytes below that page. Compile-time assertions prevent
neighbor overlap; runtime checks require the entire block to fit in the patch
area tail and require every auto-attach byte to be zero before installation.

| Relative to auto-attach stub | Contents |
|---:|---|
| +0..+195 | Poll decision, stock check, request/remove, original poll, disabled tail call |
| +200 | Enabled-word pointer |
| +208 | Wrapped decision callback |
| +216 | Stock-manager indirection address |
| +224..+271 | Manual-selection callback, original request tail call |
| +272 | Enabled-word pointer |
| +280 | Wrapped manual callback |

Original NS2 callees keep their PACIBSP/RETAB pairs: the veneer calls their real
entries and returns on its own unsigned LR. It never skips a signing prologue.
The module's normal loader protects the tail executable and invalidates its
instruction cache. `scripts/tk2_runtime_sites.txt` includes all new guarded words
so code mods cannot replace a dependency silently.

## Validation and remaining work

The macmini run used offline disassembly, compilation and CPU-only tests. No live
game, GPU probe or GPU benchmark was launched. The three native Makefile targets
(tk2, v143, bw2) built. iOS arm64 compile checks cover changed shared C runtime
files; the NS2-only installer is inert on iOS and frontend.m remains macOS-only.

Tests cover synthetic actor identities, pause/focus, manual priority, removal and
resume; 37 individually corrupted guards and truncated text at each guard; layout,
occupied veneer and option refusal; untouched calls on failure; decoded branch
targets; saved-file whitespace/defaults and environment precedence. A native ARM64
CPU probe executes only our veneer with all game callees replaced by C callbacks,
checking off/manual/repeat/no-stock/remove paths, arguments, return value, stack
balance and x19..x28 preservation. The tk2 integration harness links the actual
installer and validates the complete reserved-site table.

Remaining: opt-in gameplay acceptance on an authorized GPU host, especially
stock depletion, save/world changes, repeated draws and material removal. Build
and isolated tests do not establish live gameplay correctness. No push or PR is
part of this track.

Final offline results:

- `make -C games/totk -j4 PY=python3.14 build/totk-native-tk2 build/totk-native-v143 build/totk-native-bw2`: passed (existing graphics compiler warnings only).
- iPhoneOS SDK 27.2, `-target arm64-apple-ios26.0 -Wall -Wextra -Werror`: `auto_attach.c` and `input.c` with `TOTK_GAME_V143`, plus the inert `auto_attach.c` path with `GAME_TOTK2`: passed; compile checks only, no IPA build.
- Latest `test_auto_attach` + `test_tk2_patches`: 20 tests passed, including a headless settings row test (unavailable/interactive/locked).
- `test_auto_attach`, tk2 patches/prompts, bow state, runtime source inclusion, game defines, TotK input tape, settings panel and settings strings: 48 tests passed, 4 skipped for unavailable local test services. This earlier group was followed by the latest core run above.
- Additional auto-attach, bw2 patches, physics steps and tk2 mod regressions: 28 tests passed.
- `make check-c`: passed, including the new portable auto-attach state test with UBSan.
- `games/totk/tests/command_q/test.py`: all 9 close/menu/input/screenshot cases passed after adding the new focus-query dependency to its isolated stub.
- `test_no_game_content.py`: 9 tests passed with all new files staged; `git diff --check`: clean.

The full repository discovery suite was not run: validation was scoped to the
changed runtime and its related offline/CPU tests under this task's GPU guardrail.

Review follow-up: the standalone `python3.14 -m unittest tests.test_auto_attach`
entry now imports its helpers without a `PYTHONPATH` override. Its headless row
probe compiles the tk2 and bw2 settings frontend variants separately from their
synthetic display getters. With optional controller hardware rows excluded, tk2
has 16 input rows while auto-attach is unavailable and 17 while interactive or
locked; bw2 retains 15 and offers no auto-attach row. All other page counts remain
unchanged. The follow-up run of `tests.test_auto_attach` (6),
`tests.test_no_game_content` (9) and `tests.test_tk2_patches` (14) passed all 29
tests, offline, with no GPU work. Original instruction encodings are referenced through the guard metadata
rather than repeated in this document.
