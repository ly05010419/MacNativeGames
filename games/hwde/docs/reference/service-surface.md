# Hyrule Warriors: Definitive Edition — the system service surface (story S2a)

Read from the game's own modules and the host's own sources; the game is never run. Reproduce with:

```
python3 scripts/service_surface.py <extraction>/ExeFS --imports --hooks --structs
```

## Who answers what the game asks for

`main` imports 406 symbols. They are not one population:

| | | why it matters |
| ---: | --- | --- |
| 104 | a written host hook (`HLE` / `HLE_FORCE`) | host code with a shape of its own, so an SDK difference can live here |
| 38 | the libc passthrough (`L(...)` in `host/hle_table.c`) | forwards to the host's libc; there is no `nn::` structure to get wrong |
| 260 | the game's own `sdk` / `subsdk0` / `subsdk1` | the game's code on the host's ARM64: its headers and its code agree by construction |
| 4 | nowhere | `__rel_dyn_start/end`, `__rel_plt_start/end` — the relocation tables' linker symbols, which `rtld` supplies. Not a hole |

So **nothing this game imports is unanswered**, and three quarters of it never reaches host code at all.

**The counts, re-read 2026-12-05**, and why they moved. The table above was written in this epic's first
commit (`c3ca7c74`) with 103 / 36 / 263; the tool read 103 / 38 / 261 that day, so two of those four numbers
were typed rather than measured, and `tests/test_s2a_services` only asserts the hook line, which is why only
that one ever went red. Today the tool reads **104 / 38 / 260 / 4 = 406**, and the hook it gained since that
first commit is exactly one, identified by diffing the two hook sets:

```
_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatE
```

SDK 3's `movie::Decoder(type, format)` constructor, which story S3 took over — before that the game answered
it from its own `subsdk`, which is where the import moved from. Reproduce the numbers with the command at the
top of this document; reproduce the diff by running `scripts/service_surface.py` from a checkout of
`c3ca7c74` and comparing the hook symbols.

## What the epic assumed, and what is actually there

S1 and S2 both say "the host is still the donor's, shaped for SDK 16 service and object layouts". Measured,
that is narrower than it sounds. The host's system-service file is literally `host/hle_sdk16.c`, *System
service interfaces used by games on newer SDKs (16.x)*, and it answers **17** of this game's imports —
**14 of them `nn::nfp`**, the amiibo path the epic already holds for story S2b. The other three are
`nn::time::Finalize`, `nn::settings::LanguageCode::Make`, and **the shared font**.

That font hook is one of only three places in the whole host whose behaviour depends on the game's SDK
version, and they live in two files — `hle_sdk16.c` and `gfx/nvn/hle_nvn.c`. Outside them, `loader.c`
defines `dm_sdk_major()` and `main.c` logs it; nothing else looks at it.

```c
// host/hle_sdk16.c — the shared font. The only one of the three that is a service.
int m = dm_sdk_major(), dec = dm_main_imports("_ZN2nn6fontll24ScalableFontEngineHelper6Decode");
skip = DM_SDK_OLD(m) || !dec ? 8 : 0;

// gfx/nvn/hle_nvn.c — the NVN API version, settled by story S2: this game never reads it.
api[0] = DM_SDK_OLD(m) ? 53 : g_devinfo[0]; api[1] = DM_SDK_OLD(m) ? 313 : g_devinfo[1];

// gfx/nvn/hle_nvn.c — the floor under the GPU code version the host reports. Story S3's, not a service.
sv[2] = {1, m >= 13 ? 16 : m >= 8 ? 15 : 0};
```

`main` does import that `Decode`, and `DM_SDK_OLD(3)` is true, so this game takes the `skip = 8` branch —
the one for SDK 10 and older, where the shared-font address points at the TTF itself. On the third,
SDK 3 gives `sv[1] = 0`, so no floor is applied and the host reports its own table's version; that belongs
to the shaders in story S3 and is noted here only so the count of three is complete.

Everything else the game uses is answered from service-specific files — `hle_fs.c` (25), `hle_audio.c` (14),
`hle_hid.c` (14), `gfx/hle_vi.c` (8), `hle_oe.c` (6), `hle_audren.c` (5), `hle_time.c` (4), `hle_account.c`
(3) — and not one of them looks at the SDK version.

## Where an SDK 3 layout could bite

The ABI gate had one hazard: the host writing its own structure into memory the game allocated. The
services have it too, and in both directions — the host **reading** a structure of the game's at the wrong
offsets is as wrong as writing one, so a `const` pointer is not safe by being `const`.

`service_surface.py --structs` is a **candidate search**, not a verdict. Of the 104 hooks, 82 take at least
one pointer, 127 pointer parameters in all, and per parameter it reports three signals read from the hook's
own body: a write through it, a read through it, and whether it is handed to a helper — which it **names
and does not follow**. Two examples of why the signals are not findings:

- `ShowControllerSupport` only ever **reads** the structure behind its `const int8_t *arg`, at `arg[1]`.
  An earlier version of this tool called a reader a writer, because it matched any access through the
  pointer. `AppendAudioOutBuffer` was this bullet's example until the audio-buffer story below moved the
  buffer's description into the host's own table: it now neither reads nor writes the game's buffer and
  only hands the pointer to `ab_get`, which makes it an example of the third signal instead.
- `OpenDefaultAudioOut` shows **no write** in its own body. It hands the game's `AudioOut` to
  `au_open_at`, which calls `au_info`, which writes four `uint32_t` at offset 0
  (`f[0] = RATE; f[1] = ch; f[2] = FMT_PCM16; f[3] = state`). The chain has to be followed by hand.

### The reviewed table

Followed by hand through the helpers, for every parameter that turns out to be a structure. "Turns out" is
the point: the declared type does not tell you. `ControllerSupportArg` arrives as `const int8_t *`, the
game's `AudioOut` as `void *`, its `AudioOutParameter` as `const uint8_t *` — filtering the candidate list
by declared type is how `ControllerSupportArg` was missed from the first version of this table. A structure
can arrive as `void *`, `uint8_t *` or `int8_t *`, and only the host's code says which.

Nor is a hook's body the whole story: `AudioOutBuffer` **used to be** read on another thread after the hook
returned, which no scan of a body can see. That is the one the story below settled by removing it rather
than measuring it — `Append` now snapshots the description into the host's own queue entry, so nothing
reads the game's buffer on any thread. `service_surface.buffer_access()` is the check that keeps it so.

This table is the host's side only. What the game's own code says about each one — the reading that
actually matters, the same one the ABI gate needed for the NVN objects — is the section after it, so the
two cannot drift into saying different things about the same row.

| structure | host layout | size | hooks | what the host does |
| --- | --- | ---: | --- | --- |
| `nn::hid::Npad*State` | `{s64 sampling; u64 buttons; s32 lx,ly,rx,ry; u32 attributes,_pad}` | `0x28` | the 5 singular `GetNpadState` | writes all of it, via `fill` (`hle_hid.c:242`). The game uses only the singular form, so the host never strides an array of them |
| `nn::fs::DirectoryEntry` | `{char name[0x301]; u8 pad0[3]; s8 type; u8 pad1[3]; s64 size}` | `0x310` | `ReadDirectory` | writes `ents[n++]` after `memset(o, 0, sizeof *o)` (`hle_fs.c:811`) |
| `nn::audio::AudioOut` | the front only: `u32 rate, channels, format, state` | `0x10` written | `OpenAudioOut`, `OpenDefaultAudioOut` ×2, `StopAudioOut`, `CloseAudioOut`, … | writes offsets `0..0xf` through `au_open_at` → `au_info`; the host's own state lives in its side table, keyed by the pointer |
| `nn::audio::AudioOutBuffer` | none: the host keeps `{void *ptr; u64 cap, size}` in **its own** table (`abuf`), keyed by the game's pointer | **nothing written** | `SetAudioOutBufferInfo`, `AppendAudioOutBuffer`, `GetAudioOutBufferDataSize` / `DataPointer` | carries the pointer and compares it; never dereferences it. `SetAudioOutBufferInfo` stores the description in the host's table, the two getters answer out of it (`NULL` / `0` for a buffer never described), and `Append` **snapshots** `{ptr, size}` into the host's own queue entry, so `pull` reads the host's memory on the audio thread and the game's object is not touched there either. The one thing the host still does with the pointer is hand it back as the identity of a released buffer |
| `nn::audio::AudioOutParameter` | read at fixed byte offsets: `rate` as `int32` at `+0`, `channels` as `uint16` at `+4` (`hle_audio.c:276`) | — | `OpenAudioOut`, `OpenDefaultAudioOut` ×2 | **reads** it in `au_open_at`, and acts on both: a channel count of 0 becomes 2, and a rate that is neither 0 nor 48000 calls `die()`. This is the clearest case of the `const` point — wrong offsets here mean the wrong channel count, or a refusal to start at all |
| `nn::time::CalendarTime` | `{s16 year; s8 month,day,hour,minute,second; s8 pad}` | `8` | `ToCalendarTime` (writes), `ToPosixTime` (reads, `const`) | both directions |
| `nn::time::CalendarAdditionalInfo` | `{u32 wday, yday; char tzname[8]; u32 dst; s32 offset}` | `0x18` | `ToCalendarTime` | writes all of it |
| `nn::account::Uid` | `{u64 v[2]}` | `0x10` | `GetUserId` | writes both words |
| `nn::account::UserHandle` | `{u64 v[3]}` | `0x18` | `OpenPreselectedUser` (writes), `GetUserId` (reads, `const`) | both directions |
| `nn::nfp::DeviceHandle` | `{u32 id; u8 reserved[4]}` | `8` | `ListDevices` (writes), 10 more (read, `const`) | writes one entry; the other ten read it |
| `nn::hid::VibrationDeviceHandle` | taken as `uint32_t *` | `4` each | `GetVibrationDeviceHandles` | writes `h[i]`, strided by 4 |
| `nn::hid::ControllerSupportResultInfo` | taken as `int32_t *`; the host's comment gives it as `{int playerCount; uint32_t selectedId}` | `8` written | `ShowControllerSupport` | writes `info[0]` and `info[1]`, two `int32_t` — determinate, not open-ended (`hle_hid.c:314`) |
| `nn::hid::ControllerSupportArg` | taken as `const int8_t *`; the host's comment gives its start as `{int8 playerCountMin, playerCountMax}` | — | `ShowControllerSupport` | **reads `arg[1]`** and caps the player count with it. An input structure read at a fixed index: if `playerCountMax` is not the second byte in SDK 3, the applet reports the wrong number of players |

The host's own sources say each of these "follows the public Horizon ABI", and for most of them that is
version-stable. That is a reasonable expectation and not a measurement of this game, which is what the
next section is for.

### What has been read, and what each reading establishes

Every row has now been looked at. Two findings are kept apart per structure, because merging them is how a
distance became a `sizeof` twice in this story:

- **room** — the nearest other access above the structure. The verdict is `no liveness`, because the
  number is **not a bound in either direction**: it can neither license the host's write nor refute it.
  See *Three limits on every room number* below.
- **fields** — the game itself touches the host's field offsets, and the verdict counts them:
  `matches n/m` means n of the host's m fields were seen at their exact offset **and** exact width;
  `overlaps 0/m` means the accesses overlap the host's fields only at a different granularity. **A
  verdict covers the fields it names, not the structure** — a matched two-byte year says nothing about
  `CalendarTime`'s month — and **a match is not a confirmation**: by limit 3 below, an access at the
  host's offset and width can belong to the previous tenant of that slot. Confirming a field means tying
  its access to the structure's lifetime, and that is **pending for every row here**. The tool prints
  three disjoint groups per structure — matched exactly, seen only at another granularity, never touched
  — plus, of the matches, the ones that fall on the wrong side of the call and therefore cannot be the
  host's bytes at all.

Neither is a proof of `sizeof`, and neither is claimed to be. **Nothing in this section is confirmed.**

#### Three limits on every room number

The room is the nearest other thing the game uses above the structure, and **three assumptions go into
finding it, every one of which can only make it larger**:

1. Every access that lands inside one of the host's own field extents is counted as the structure's own
   (`service_fields.py:177`, and the two known offsets in `read_directory`). That **presupposes the
   host's layout**: if the game's were different, one of those excluded accesses could be a neighbour's
   field, and the real room would be smaller. For `DirectoryEntry` the sum is exact — if the game's entry
   were shorter than `0x304`, the access there would be another local and the room would be `0x304`,
   under the `0x310` the host memsets.
2. Only the functions read are read. For a member the scope is **one function**, and another member
   function of the same class can use the bytes just above the structure without appearing here; for a
   local the frame is the scope, unless the address escapes it.
3. The scan has **no notion of lifetime**, and the compiler reuses stack slots. `NpadState` is the
   instance: its frame writes two bytes at `slot+4` and takes the address of `slot` at `0x3cd020` /
   `0x3cd030`, both **before any `GetNpadState` call** — an earlier tenant of the same stack region, not
   a neighbour of the live structure. Counted as a neighbour it would give a room of `4`; excluded by
   assumption 1 it gives `0x220`. Neither number describes what is live beside the object.

   This third one is the limit that **breaks the bound in both directions**, which is why the room has
   no positive verdict and no negative one. A dead tenant taken for a neighbour makes the number too
   *small*, so a distance **under** what the host writes refutes nothing either: the real space may be
   larger. Refuting would need the neighbour shown to be live while the structure is. `contradicts` is
   kept in both tools and is **unreachable on purpose** — `service_fields.py`'s `liveness()` returns
   `False` for every row and says why, and a test asserts no row reaches that branch. The one exception
   is a check that does not depend on lifetime at all: `ReadDirectory` with `max > 1`, where the host
   strides `ents[n++]` by its own `sizeof`.

So the number is an **observed limit, not a licence**, and not a refutation either. What it is good for
is pointing at where to look; what it cannot do is settle anything.

| structure | room | fields | the reading |
| --- | --- | --- | --- |
| `NpadState` | no liveness | **matches 6/7** | the game reads the buttons at `+0x08` both full width (`ldr x8, [sp, #0x18]`, `0x3cd85c`) and as their low 32 bits at five other sites, the two sticks together with `ldp w9, w8, [sp, #0x20]` and `[#0x28]`, `ly` and `ry` singly at `+0x14` / `+0x1c`, and the attributes at `+0x20` — the host's offsets throughout. The sampling number is the seventh field and is never read as one: all that touches it is the earlier tenant of limit 3 above, so six of seven are matched and none confirmed |
| `DirectoryEntry` | no liveness | **matches 2/2** | `type` as a byte at `+0x304`, `size` as 64 bits at `+0x308` — the only two fields this reading claims, both exact and both after the call; `max = 1` at both call sites, which is the one check here that could refute, since the host would stride `ents[n++]` by its own `sizeof` |
| `VibrationDeviceHandle` | — | **matches** (a stride, not a field table) | the game walks its own array with stride `4` (`0x3cd0b8`) |
| `AudioOutParameter` | no liveness | **matches 1/2** | the game writes the rate as a 32-bit `str w8, [sp, #8]` at `+0` (`0x5cad0c`), the value `48000` — which is the one rate the host accepts instead of calling `die()`. The channel count at `+4` is never touched |
| `ControllerSupportResultInfo` | no liveness | **matches 2/2** | reads the selected id as 32 bits at `+0x04` (`ldr w8, [sp, #0xc]`, `0x3cd050`) and **writes** the player count at `+0` itself before the call (`str w8, [sp, #8]`, `0x3cd178`) — both exact, and those two are the whole structure. Two other sites read the count one byte wide (`ldurb`, `0x3cdc58`), which is the same byte at another granularity |
| `ControllerSupportArg` | the host only reads it | **matches 2/2** | the game writes both bytes: `strb w8, [sp]` and `strb w8, [sp, #1]` (`0x3cdc34`, `0x3cdc50`) — the minimum and the maximum the host reads as `arg[1]` |
| `Uid` | no liveness | **matches 1/2, and the match is unusable** | an exact 8-byte `str xzr, [sp]` at `+0` — but at `0x3ce2ec`, **before** the `GetUserId` call at `0x3ce34c`. It is the game zeroing the slot, so it cannot be a read of the host's bytes: the one match this row has is unusable, and the second word is never touched. Nothing here is matched to the host's writes |
| `PosixTime` | **inconclusive** | **matches 1/1** | an exact 8-byte `ldr x8, [sp, #8]` at `+0`, nearest other access `+8` (`0x207b64`), but a fourth site is a tail call with the structure at `this+0x26c8` (`0x204714`) where nothing above it is touched, so the room is not bounded everywhere |
| `CalendarAdditionalInfo` | no liveness | overlaps 0/4 | three call sites, nearest other access `+0x20`, `+0x28` and `+0x18` (`0x207b38`, `0x459cec`, `0x459d68`); in the functions read the game only takes its address and never reads a field, so nothing was found that the host's words would collide with — by limits 2 and 3 that is not the same as them being free |
| `AudioOut` | no liveness | overlaps 0/4 | a member at `x19+0x208`, nearest other access `+0x168` (`0x5cad00`), scope one function; in that function the game only takes its address and never reads a field, and the host reads its own four words back. Another member function of the same class is not covered |
| `NfpDeviceHandle` | no liveness | overlaps 0/1 | a member at `x19+0x28`, nearest other access `+8` (`0x3cc490`), scope one function; story S2b's anyway |
| `CalendarTime` | no liveness | **matches 1/6** | at `0x207b40` the game reads the year as `ldursh w8, [x29, #-8]`, two signed bytes at `+0`, the host's field. That is one of six: the hour is read at `+0x04` two bytes wide where the host has one (`ldrh w8, [sp, #0x1c]`, `0x459d84`), another granularity and not a confirmation, and the month, day, minute and second are never touched. This row also carries the table's **only live neighbour**: at `0x459cf4` the `CalendarTime` is `x29-0x10` and the `PosixTime` is `x29-8`, and **the same call writes both**, so the two are necessarily alive at the same moment — `8` bytes apart, by an argument the access scan cannot make and limit 3 does not reach |
| `AudioOutBuffer` | **not established, and not needed** | **cannot be read** | the game treats it as fully opaque: at every site it takes the pointer from `GetReleasedAudioOutBuffer` and hands it back to `GetAudioOutBufferDataPointer` / `DataSize` / `SetAudioOutBufferInfo` / `Append` (`0x5cb0d8`–`0x5cb264`), and never reads or writes a byte of it. There are no accesses to read a layout from — and the host no longer needs one, because it keeps nothing inside. See below |
| `UserHandle` | **inconclusive** | overlaps 0/3 | it IS called, as a tail call: `add x0, x19, #0x50` then `b` to the stub (`0x3cebbc`, `0x3cebc4`), and `GetUserId` confirms the slot with `add x1, x8, #0x50` (`0x3ce344`). Nothing above `+0x50` is touched in the functions read, so the room is not bounded at all. The game is not seen reading the handle in those functions — it passes it straight back to `GetUserId` — which is why nothing was found to collide with the host's three words, not a guarantee that nothing does |

So: nine rows with at least one field matched at the host's exact offset and width, four where the
accesses only overlap them, one with nothing to read, and no access at all above the structure in two.

Counted by field rather than by row — the honest unit, since a row's verdict covers only the fields it
names — the twelve rows that have a field table hold **36 host fields: 16 matched exactly, 6 seen only
at another granularity, 14 never touched**. Of those 16 matches, **1 falls on the wrong side of its call**
(`Uid`'s first word) and so cannot be the host's bytes, and **0 are confirmed**, because no access here is
tied to its structure's lifetime. `VibrationDeviceHandle` (a stride) and `AudioOutBuffer` (no accesses at
all) are not in that count. So this section rules nothing in and rules nothing out; what it gives is an
inventory of where the game's own code touches these structures, with every claim's missing evidence
named.

### The audio buffer, and why the cluster heuristic is finished

`AudioOutBuffer` is the one row where the method itself runs out, and the reason is worth keeping.

The game never touches a byte of it. Every site takes the pointer from the SDK and gives it back to the
SDK, so there are no accesses from which to read a layout — unlike the other twelve, this one cannot be
settled by reading the game harder.

The fallback was going to be: *the game never uses those bytes, so the host's writes cannot collide with
anything.* That argument needed "the functions beside the one that creates it are the same class", which
is the scope this whole section has been apologising for. **It is now refuted, in this binary.** Two
adjacent functions in that text cluster use the same offset of their `this` for different types:

| | |
| --- | --- |
| `0x5cad5c` | `+0x3b0`, `+0x3d8`, `+0x400` are three `AudioOutBuffer`s |
| `0x5cb630` | `+0x3b0` and `+0x3f0` are two `nn::os::MultiWaitHolderType`s, `0x40` apart (`0x5cb770`, `0x5cb788`) |

`+0x3d8` falls *inside* the first MultiWaitHolder. The two functions are called from different places with
different objects (`0x5ca3d8` and `0x5c9ea8`), so they are different classes whose code happens to sit
together — and reading a cluster as one class gives the wrong answer here.

That is the same heuristic the two NVN pools' room rested on in `assets/nvn-abi.json`, and they took the
same way out. **For the audio buffer that route is now taken.** The host's three words are its own and the
game never reads them, so they live in a table of the host's keyed by the buffer pointer, and nothing is
written into the game's object at all. What makes it more than a claim:

- `runtime/host/tests/t_audio_buf.c` maps a real `AudioOutBuffer` **`PROT_NONE`** and runs the whole life
  of a buffer against it in a child process — describe, read the description back, append, play the PCM
  byte for byte, recover the identity, describe the same address again — where any access to the object
  kills the child. Two deliberate-access controls beside it must die, including one at the exact offset the
  host used to read. **37 checks, 0 failed**; against the code as it was, 7 of them failed — of the 28 of
  that measurement, which is what it says about the nine rows added on 2026-11-29 (below) and nothing more.
- the description is **snapshotted at `Append`**, which is a change of behaviour and is written down as a
  contract: a `SetAudioOutBufferInfo` on a buffer that is already queued no longer alters what plays. The
  test drives exactly that — queue A, describe B, hear A, recover the identity, queue B, hear B — and a
  second row does it on two threads for 1.5 s while the descriptions are rewritten under the appends.
- the table has a stated ceiling and **one** refusal path. `SetAudioOutBufferInfo` returns `void` and so
  cannot refuse: nothing half-built is ever published, a `[RED]` line is logged once, the getters answer
  `NULL` / `0`, and the refusal reaches the game through `AppendAudioOutBuffer` returning false — the
  channel it already has for a full queue. A `_Static_assert` is what rules out the allocation overflowing.
- the **allocation failing** is driven for real, which lowering the ceiling does not reach: it refuses
  before the allocator is ever asked. The test redirects the `calloc` that `hle_audio.c` compiles against
  (the seam is three lines in the test; the host holds no injection point) and fails it twice — once for
  the first table, once while it is being doubled — then shows that nothing was published, that the 32
  buffers described before the failure still answer and still play, and that the next allocation that
  succeeds puts the table back to work.
- every one of those refusals happens **under the table's lock**, the null-key one included. It used to
  answer before taking it, and it reads the table's counters and fills the ceiling's one-time cache, so it
  raced the table's own writers. A race is not a wrong answer, so no result can report it: what reports it
  is ThreadSanitizer on the two threads of the last row (`make tsan`). Measured — 0 warnings as the code
  stands, and 1 (`data race` on `g_ab_n`, the locked write against the unlocked read) on a doctored copy
  that still has the old shape.
- `service_surface.buffer_access()` is the negative control, the services' counterpart of
  `abi_gate.object_access`. It cannot be written the same way, because the buffer now arrives as `void *`
  and there is no type name to search for: the **mangled symbol** is the anchor. It scans the four hooks it
  names, plus `ab_set` / `ab_get` / `ab_probe` / `au_append`, which are the only other host functions that
  hold the pointer. Measured on five access shapes and on one laundered into a carrier: one hit each, zero
  on the tree as it stands, and a hook that goes missing is reported rather than passing.

`scripts/service_fields.py` is the table-driven reader for all of this and `scripts/service_layout.py`
holds the three that needed bespoke handling; both fail closed, and both print what they could not
establish rather than passing over it.

## What this does not establish

- **That the host may write into any of these structures.** No room number here bounds anything, in
  either direction.
- **The layout of any of these structures.** 16 fields of 36 match the host's offset and width and
  **none of them is confirmed**: that needs each access tied to the structure's lifetime, which no
  reading here does. A matched field would still say nothing about its neighbour.
- **That a matched field is the game's.** `Uid` is the worked example: the one access at the host's
  offset and width happens before the call that fills the structure.
- **That any hook is correct for this game.** "There is a hook" and "the shape it assumes is SDK 3.5.1's"
  are different claims, and only the second one matters for a structure the host writes into.
- **The size of any of those structures in the game's own headers.** That is the same reading the ABI gate
  needed for the NVN objects, one type at a time, out of the game's own code — and the two pools there show
  it does not always come out.
- **Anything about the 260 the game answers itself.** A layout difference cannot arise there, since the
  game's own code and headers agree. A difference between the host's answers and Horizon's still can.

The ABI gate stays shut and the first boot stays held; nothing here changes either.
