# Hyrule Warriors: Definitive Edition — the NVN object sizes (story S2)

Measured from **main 815a2c19d176789688ff33ea875c26c5 (1.0.1, v65536)**, by static analysis only: the game is never run and nothing
is ever written into one of its NVN objects. `scripts/abi_report.py` re-reads it from the decompressed
image, and `scripts/abi_gate.py` refuses to open while any type is unsettled.

**The gate is open since 2026-11-28.** 26 of 30 types carry a size, 2 are never created by this game,
and for the last two — `NVNtexturePool` and `NVNsamplerPool` — the size is **still not established and no
longer needed**. What was read for those two is the container, not the object, and a distance to the end of
a container is not a lower bound on what lives inside it, so the dependency was removed instead of proved:
the host keeps **no storage inside those two objects at all**. Their whole state is in the host's own table,
and `runtime/gfx/tests/t_dpool.c` runs the entry points against a real pool object mapped `PROT_NONE`, in a
child process, where any access to it kills the child. The gate re-checks that nothing reaches back in.

### A neighbour has to be alive to count

Story S2a found, in the service structures, that the compiler reuses stack slots: the `NpadState` frame
writes `slot+4` and takes `slot`'s address **before any `GetNpadState` call**, so an access beside an
object can belong to a tenant that is already dead when the object exists. That makes a bare distance to
"the next slot used" worthless in both directions — it can be too large or too small.

It does not weaken the sizes here, and the reason is worth stating rather than assuming. Of the 26
settled types, 8 are stack objects and **every one of them is bounded by the callee-saved register area**
(`str x23, [sp, #0x40]` and the like), which the prologue stores and the epilogue restores: it is live
across the whole function and can never be a dead tenant. The other 18 are members or array elements,
whose offsets are fixed for the object's lifetime. The one pin that also cited a plain "next slot used"
(`NVNtextureView`) now says so and names the member sites that carry its claim instead.

`assets/nvn-abi.json`'s `how_to_confirm` states the rule, so a future pin cannot quietly rest on a
distance with no live neighbour.

## What the numbers mean

The host stores its own structure **inside the memory the game allocated for the NVN object**. So the
question per type is not what the host's `nvn.h` reserves — it is how much room the game left there:

- **host writes** — `sizeof` the host structure, compiled from `runtime/gfx/nvn/nvn_obj.h`.
- **game reserves** — the room read out of `main`, from an array stride (exact: a stride *is* the size
  in the game's own header), from the distance to the next thing the game keeps beside the object, or
  from the allocation that bounds its container.
- **slack** — the difference. Zero is safe but means one extra field in that host structure stops the
  build; the generated `_Static_assert` is what stops it.

Most of the sizes here equal what the host's own `nvn.h` reserves, which is worth saying carefully: it
means the two headers agree **on those types**, as read from this one binary. It is not a finding about
SDK 3 and SDK 16 in general, and the two pools do not fit the pattern at all — their `header_size` is 32
while the container leaves 40, which is exactly why a container distance settles nothing.

| NVN type | host writes | game reserves | slack | read as | from |
| --- | ---: | ---: | ---: | --- | --- |
| `NVNsamplerPool` | 0 | **not established**, and not needed: **no host storage** | — | container only | see below |
| `NVNtexturePool` | 0 | **not established**, and not needed: **no host storage** | — | container only | see below |
| `NVNblendState` | 8 | 8 (`0x8`) | 0 | array element | `0x466158` |
| `NVNchannelMaskState` | 4 | 4 (`0x4`) | 0 | member | `0x466158` |
| `NVNcolorState` | 4 | 4 (`0x4`) | 0 | member | `0x466158` |
| `NVNdepthStencilState` | 8 | 8 (`0x8`) | 0 | member | `0x466398` |
| `NVNpolygonState` | 4 | 4 (`0x4`) | 0 | member | `0x465f50` |
| `NVNqueueBuilder` | 64 | 64 (`0x40`) | 0 | stack local | `0x524f78` |
| `NVNvertexAttribState` | 4 | 4 (`0x4`) | 0 | array element | `0x4666e4` |
| `NVNvertexStreamState` | 8 | 8 (`0x8`) | 0 | array element | `0x466634` |
| `NVNwindowBuilder` | 56 | 64 (`0x40`) | 8 | stack local | `0x5f974c` |
| `NVNmultisampleState` | 10 | 24 (`0x18`) | 14 | member | `0x465f50` |
| `NVNbuffer` | 32 | 48 (`0x30`) | 16 | member | `0x5222c4` |
| `NVNtextureView` | 16 | 40 (`0x28`) | 24 | stack local | `0x461c60` |
| `NVNbufferBuilder` | 32 | 64 (`0x40`) | 32 | stack local | `0x461208` |
| `NVNmemoryPoolBuilder` | 32 | 64 (`0x40`) | 32 | stack local | `0x462524` |
| `NVNtextureBuilder` | 96 | 128 (`0x80`) | 32 | stack local | `0x523364` |
| `NVNsamplerBuilder` | 48 | 96 (`0x60`) | 48 | stack local | `0x5f942c` |
| `NVNsync` | 16 | 64 (`0x40`) | 48 | member | `0x5f9aa8` |
| `NVNdeviceBuilder` | 4 | 64 (`0x40`) | 60 | stack local | `0x5f9b38` |
| `NVNsampler` | 44 | 104 (`0x68`) | 60 | member | `0x5f95cc` |
| `NVNtexture` | 128 | 192 (`0xc0`) | 64 | member | `0x523274` |
| `NVNcommandBuffer` | 80 | 160 (`0xa0`) | 80 | member | `0x461458` |
| `NVNprogram` | 112 | 192 (`0xc0`) | 80 | member | `0x4673f0` |
| `NVNwindow` | 160 | 384 (`0x180`) | 224 | member | `0x5f9898` |
| `NVNmemoryPool` | 24 | 256 (`0x100`) | 232 | member | `0x46254c` |
| `NVNqueue` | 24 | 8192 (`0x2000`) | 8168 | member | `0x524fb4` |
| `NVNdevice` | 32 | 12288 (`0x3000`) | 12256 | member | `0x5f9b98` |
| `NVNevent` | 16 | never created | — | — | no entry point of its own is fetched |
| `NVNeventBuilder` | 16 | never created | — | — | no entry point of its own is fetched |

## The two the host keeps nothing inside

### `NVNtexturePool`

the size is STILL UNKNOWN and is no longer needed. The host keeps nothing inside this object: its whole state — the memory pool, the offset, the entry count, the base its IDs are numbered from, the IDs reserved for it and whether Finalize has been called — lives in the host's own table, keyed by the game's pointer (hle_nvn.c, dpool_e / dpool_get / dpool_init / dpool_final / dpool_slot). The pointer is carried and compared, never dereferenced: the two assignments that used to write 24 bytes into the object are gone, the six getters answer out of the table, and the recorded SetTexturePool / SetSamplerPool op keeps the pointer as an opaque key (p_set_pool.pool is const void *). dpool_t and its two FITS pairs no longer exist, so nothing asserts a size for this type and nothing needs one. What demonstrates it is runtime/gfx/tests/t_dpool.c: it maps a real pool object with mmap PROT_NONE and runs against it, in a child process where any access to the object kills the child: Initialize, the three getters of both kinds, re-Initialize, Finalize, Finalize-then-re-Initialize, the numbering lookup, all four register points (RegisterTexture, RegisterImage, RegisterSampler, RegisterSamplerBuilder) and both binds (SetTexturePool, SetSamplerPool, whose base lands in the command buffer's own state). That this coverage is real was measured by injecting a read of the object into the sampler register point and into the texture-pool bind: each injection turned that row from exit 0 into SIGBUS. 33 checks, 0 failed; against the code as it was, the same row died with SIGBUS.

The size itself, for the record:

NOT ESTABLISHED. What was read is the container, not the object. The pool wrapper class is 0x40 bytes (two instances at parent+0x998 and parent+0x9d8, 0x1e174c / 0x1e17e8; a third wrapper sits at x21+0x10 in 0x5215a0) and the NVN object starts at +0x18, where the game also keeps a pointer to it at +0x10 (`add x8, x19, #0x18` at 0x4622f4, stored at 0x4622f8 and reloaded for the Initialize call at 0x46233c). That leaves 0x28 bytes between the object and the end of the class, but nothing says how many of them are the object: the game treats the pool as opaque and never reads or writes a byte of it, so its size leaves no trace in this binary. Across the six functions of its cluster in the text (0x4622b4, 0x4623d4, 0x462430, 0x462448, 0x462460, 0x46247c) no offset between 0x18 and 0x40 is touched, but that is the cluster's scope, not a complete accessor set, and a distance to the end of a container is not a lower bound on the object. The host used to write 24 bytes here (dpool_t) and read all three of its fields back in six getters and both command-buffer setters. It writes none now, which is why this entry is no_host_storage rather than pending.

What was decided, question by question, for the route that was taken:

- **initialisation** — dpool_init assigns the base and the reserve on the first Initialize and updates the state on every later one; it no longer only appends. The entry is written under g_dpool_mu.
- **queries** — the six getters read the table (dpool_get). A pointer the host never saw comes back as all zeros, which is what reading an object the game had not Initialized used to give, and it is a defined answer rather than a read of memory that is not ours.
- **destruction** — Finalize does NOT remove the entry. It marks it final and keeps both the reserve and the last state: ops already recorded key into that numbering and the Metal descriptors at base + id are this pool's, so freeing the base would hand live descriptors to the next pool. Nothing is freed or recycled in this story. The flag is read: a descriptor registered into a finalized pool still lands on the ID it would have, and the ordering bug is reported once rather than changing the numbering. What makes it once is an atomic_flag: a register reaches that point with the lock already released, so a plain static int could be incremented by two threads at a time.
- **pointer reuse** — a re-Initialize at the same address — a wrapper freed and re-allocated, or finalized and initialized again — refreshes the memory pool, the offset, the entry count and the final flag, so nothing of the previous tenant is inherited except the numbering, which is deliberate: the new pool's descriptors overwrite the old pool's at the same IDs, and the old pool is gone. Its one limit is recorded under exhaustion and ids: if the new pool needs more IDs than the reserve and another pool is numbered above it, the host dies rather than overlapping in silence.
- **concurrency** — every read of the table now takes g_dpool_mu, not just the writes. dpool_base used to be handed the table and the count BY VALUE at seven call sites, so taking the lock inside it protected nothing — the count was read before entering. dpool_get and dpool_slot take the kind instead and read the table, the count and the entry under the lock. The capacity Metal reads (mtl_set_tex_pool_n) is published INSIDE the same lock, so the stores are ordered and the value, which only grows, cannot be put back; the setter is monotonic as well, and tex_by_id reads it once into a local with atomic_load instead of three times from a plain int. Three measurements in t_dpool.c cover this rather than the design being asserted: ten initializers released together, each taking a reserve of its own so that every one of them publishes a new total, with a watcher thread sampling the published capacity throughout — it is never seen to go down, and it ends at the whole numbering instead of at any one initializer's total; two readers against a pool being re-Initialized under them between two legal states, which only ever see one of those two, never a mixture of them and never a half-written entry; and the deliberate reverse-order publication of the setter itself. Reading a base that never moves would have measured none of it.
- **exhaustion** — the seventeenth pool no longer shares the first one's numbering. NDPOOL stays 16 and dpool_init dies with the kind, the limit and the pool's address. t_dpool.c exercises it rather than the limit being raised to avoid it.
- **ids** — a size outside 1..NVN_DPOOL_IDS_MAX and an ID outside the pool's own entry count are both refused by die() BEFORE the addition, where base + id used to land inside the next pool's numbering with perfectly valid arithmetic. NVN_DPOOL_IDS_MAX (nvn_obj.h) bounds every pool of one kind together, so base + id < the ceiling follows from base + reserved <= next <= ceiling and id < n <= reserved. nvn_mtl.m asserts statically that the ceiling plus each descriptor table's growth margin (1024 textures, 256 samplers) and plus the ID a handle carries at replay (20 bits for a texture, 12 for a sampler, ubo_tex_id / ubo_samp_id) still fits in int and does not overflow the allocation size. The replay path keeps its own behaviour and is NOT bounded per pool: its check is against the global capacity, so an ID above its own pool but below the total still reads another pool's descriptor.

The negative control:

re-introducing an access to the object must fail the verification even though dpool_t no longer exists, so a FITS pair cannot be what catches it. Two controls, and the gate carries the first: abi_gate.object_access scans the runtime for a pointer of this type being cast, dereferenced, indexed or bulk-written inside the function it is a parameter of, and a type marked no_host_storage with any such hit is a PROBLEM. Measured on all four shapes (cast and write, dereference, memset, index through a cast): one hit each, and zero on the tree as it stands. That test injects into a COPY of the game in a temporary directory and runs the copy's own gate, so it never writes a tracked source: a test that edits the checkout and restores it afterwards leaves the tree mutated if it is interrupted, and can be read while it is mutated. The second is t_dpool.c's own control, a deliberate read of the PROT_NONE page, which must die by SIGSEGV or SIGBUS. The source check is one function wide and cannot see an access laundered through a local or another function; the PROT_NONE test is what demonstrates the paths, and the source check is what keeps the obvious edit honest.

What would measure the size, if it is ever wanted:

1. An exact reading of the size: an array of pools with a stride, or a clear of the object with a size. Neither exists in this build — nvnTexturePoolInitialize and nvnSamplerPoolInitialize have one call site each, so there is no array — but a later version of the game could carry one.
2. A complete accessor set for the wrapper class, not its text cluster: every function that holds a pointer to one of these wrappers, so that "nothing is touched between +0x18 and +0x40" stops being the cluster's scope and becomes the program's. Two global attempts failed (every `add` with the two parent offsets; every load or store at the offsets the host would cover) because both return thousands of hits on unrelated objects. It would need the parent object identified and its own accessors followed. Story S2a refuted the heuristic this rests on, in this same binary: two adjacent functions in one text cluster use the same offset of their this for different types — main 0x5cad5c treats +0x3b0 / +0x3d8 / +0x400 as three nn::audio::AudioOutBuffers while 0x5cb630 treats +0x3b0 and +0x3f0 as two nn::os::MultiWaitHolderTypes 0x40 apart, and they are called from different places with different objects. So "the cluster is the class" gives wrong answers here, and the second route below needs a real accessor set rather than a cluster.

What would **not**, though it looks like it would:

- Exercising the host's writes against a synthetic object with guards around it does NOT settle this. It measures how far OUR host writes, which we already know from sizeof(dpool_t); it says nothing about how much room the game reserves. It is worth doing as a check on our own implementation, and it is what the pins' how_to_confirm describes for watching a real object safely, but it cannot confirm a size or open the gate.
- Shrinking dpool_t from 24 bytes to 8 (a magic and a serial, with the rest in the side table) does NOT settle it either: those 8 bytes would still have to be shown to be available, and nothing here shows that even one byte past +0x18 belongs to the object. It lowers the bar without clearing it. Writing nothing at all is the version that removes the question — see the third entry above.

### `NVNsamplerPool`

the size is STILL UNKNOWN and is no longer needed. The host keeps nothing inside this object: its whole state — the memory pool, the offset, the entry count, the base its IDs are numbered from, the IDs reserved for it and whether Finalize has been called — lives in the host's own table, keyed by the game's pointer (hle_nvn.c, dpool_e / dpool_get / dpool_init / dpool_final / dpool_slot). The pointer is carried and compared, never dereferenced: the two assignments that used to write 24 bytes into the object are gone, the six getters answer out of the table, and the recorded SetTexturePool / SetSamplerPool op keeps the pointer as an opaque key (p_set_pool.pool is const void *). dpool_t and its two FITS pairs no longer exist, so nothing asserts a size for this type and nothing needs one. What demonstrates it is runtime/gfx/tests/t_dpool.c: it maps a real pool object with mmap PROT_NONE and runs against it, in a child process where any access to the object kills the child: Initialize, the three getters of both kinds, re-Initialize, Finalize, Finalize-then-re-Initialize, the numbering lookup, all four register points (RegisterTexture, RegisterImage, RegisterSampler, RegisterSamplerBuilder) and both binds (SetTexturePool, SetSamplerPool, whose base lands in the command buffer's own state). That this coverage is real was measured by injecting a read of the object into the sampler register point and into the texture-pool bind: each injection turned that row from exit 0 into SIGBUS. 33 checks, 0 failed; against the code as it was, the same row died with SIGBUS.

The size itself, for the record:

NOT ESTABLISHED. What was read is the container, not the object. The pool wrapper class is 0x40 bytes (two instances at parent+0x998 and parent+0x9d8, 0x1e174c / 0x1e17e8; a third wrapper sits at x21+0x10 in 0x5215a0) and the NVN object starts at +0x18, where the game also keeps a pointer to it at +0x10 (`add x8, x19, #0x18` at 0x4622f4, stored at 0x4622f8 and reloaded for the Initialize call at 0x46233c). That leaves 0x28 bytes between the object and the end of the class, but nothing says how many of them are the object: the game treats the pool as opaque and never reads or writes a byte of it, so its size leaves no trace in this binary. Across the six functions of its cluster in the text (0x4622b4, 0x4623d4, 0x462430, 0x462448, 0x462460, 0x46247c) no offset between 0x18 and 0x40 is touched, but that is the cluster's scope, not a complete accessor set, and a distance to the end of a container is not a lower bound on the object. The host used to write 24 bytes here (dpool_t) and read all three of its fields back in six getters and both command-buffer setters. It writes none now, which is why this entry is no_host_storage rather than pending.

What was decided, question by question, for the route that was taken:

- **initialisation** — dpool_init assigns the base and the reserve on the first Initialize and updates the state on every later one; it no longer only appends. The entry is written under g_dpool_mu.
- **queries** — the six getters read the table (dpool_get). A pointer the host never saw comes back as all zeros, which is what reading an object the game had not Initialized used to give, and it is a defined answer rather than a read of memory that is not ours.
- **destruction** — Finalize does NOT remove the entry. It marks it final and keeps both the reserve and the last state: ops already recorded key into that numbering and the Metal descriptors at base + id are this pool's, so freeing the base would hand live descriptors to the next pool. Nothing is freed or recycled in this story. The flag is read: a descriptor registered into a finalized pool still lands on the ID it would have, and the ordering bug is reported once rather than changing the numbering. What makes it once is an atomic_flag: a register reaches that point with the lock already released, so a plain static int could be incremented by two threads at a time.
- **pointer reuse** — a re-Initialize at the same address — a wrapper freed and re-allocated, or finalized and initialized again — refreshes the memory pool, the offset, the entry count and the final flag, so nothing of the previous tenant is inherited except the numbering, which is deliberate: the new pool's descriptors overwrite the old pool's at the same IDs, and the old pool is gone. Its one limit is recorded under exhaustion and ids: if the new pool needs more IDs than the reserve and another pool is numbered above it, the host dies rather than overlapping in silence.
- **concurrency** — every read of the table now takes g_dpool_mu, not just the writes. dpool_base used to be handed the table and the count BY VALUE at seven call sites, so taking the lock inside it protected nothing — the count was read before entering. dpool_get and dpool_slot take the kind instead and read the table, the count and the entry under the lock. The capacity Metal reads (mtl_set_tex_pool_n) is published INSIDE the same lock, so the stores are ordered and the value, which only grows, cannot be put back; the setter is monotonic as well, and tex_by_id reads it once into a local with atomic_load instead of three times from a plain int. Three measurements in t_dpool.c cover this rather than the design being asserted: ten initializers released together, each taking a reserve of its own so that every one of them publishes a new total, with a watcher thread sampling the published capacity throughout — it is never seen to go down, and it ends at the whole numbering instead of at any one initializer's total; two readers against a pool being re-Initialized under them between two legal states, which only ever see one of those two, never a mixture of them and never a half-written entry; and the deliberate reverse-order publication of the setter itself. Reading a base that never moves would have measured none of it.
- **exhaustion** — the seventeenth pool no longer shares the first one's numbering. NDPOOL stays 16 and dpool_init dies with the kind, the limit and the pool's address. t_dpool.c exercises it rather than the limit being raised to avoid it.
- **ids** — a size outside 1..NVN_DPOOL_IDS_MAX and an ID outside the pool's own entry count are both refused by die() BEFORE the addition, where base + id used to land inside the next pool's numbering with perfectly valid arithmetic. NVN_DPOOL_IDS_MAX (nvn_obj.h) bounds every pool of one kind together, so base + id < the ceiling follows from base + reserved <= next <= ceiling and id < n <= reserved. nvn_mtl.m asserts statically that the ceiling plus each descriptor table's growth margin (1024 textures, 256 samplers) and plus the ID a handle carries at replay (20 bits for a texture, 12 for a sampler, ubo_tex_id / ubo_samp_id) still fits in int and does not overflow the allocation size. The replay path keeps its own behaviour and is NOT bounded per pool: its check is against the global capacity, so an ID above its own pool but below the total still reads another pool's descriptor.

The negative control:

re-introducing an access to the object must fail the verification even though dpool_t no longer exists, so a FITS pair cannot be what catches it. Two controls, and the gate carries the first: abi_gate.object_access scans the runtime for a pointer of this type being cast, dereferenced, indexed or bulk-written inside the function it is a parameter of, and a type marked no_host_storage with any such hit is a PROBLEM. Measured on all four shapes (cast and write, dereference, memset, index through a cast): one hit each, and zero on the tree as it stands. That test injects into a COPY of the game in a temporary directory and runs the copy's own gate, so it never writes a tracked source: a test that edits the checkout and restores it afterwards leaves the tree mutated if it is interrupted, and can be read while it is mutated. The second is t_dpool.c's own control, a deliberate read of the PROT_NONE page, which must die by SIGSEGV or SIGBUS. The source check is one function wide and cannot see an access laundered through a local or another function; the PROT_NONE test is what demonstrates the paths, and the source check is what keeps the obvious edit honest.

What would measure the size, if it is ever wanted:

1. An exact reading of the size: an array of pools with a stride, or a clear of the object with a size. Neither exists in this build — nvnTexturePoolInitialize and nvnSamplerPoolInitialize have one call site each, so there is no array — but a later version of the game could carry one.
2. A complete accessor set for the wrapper class, not its text cluster: every function that holds a pointer to one of these wrappers, so that "nothing is touched between +0x18 and +0x40" stops being the cluster's scope and becomes the program's. Two global attempts failed (every `add` with the two parent offsets; every load or store at the offsets the host would cover) because both return thousands of hits on unrelated objects. It would need the parent object identified and its own accessors followed. Story S2a refuted the heuristic this rests on, in this same binary: two adjacent functions in one text cluster use the same offset of their this for different types — main 0x5cad5c treats +0x3b0 / +0x3d8 / +0x400 as three nn::audio::AudioOutBuffers while 0x5cb630 treats +0x3b0 and +0x3f0 as two nn::os::MultiWaitHolderTypes 0x40 apart, and they are called from different places with different objects. So "the cluster is the class" gives wrong answers here, and the second route below needs a real accessor set rather than a cluster.

What would **not**, though it looks like it would:

- Exercising the host's writes against a synthetic object with guards around it does NOT settle this. It measures how far OUR host writes, which we already know from sizeof(dpool_t); it says nothing about how much room the game reserves. It is worth doing as a check on our own implementation, and it is what the pins' how_to_confirm describes for watching a real object safely, but it cannot confirm a size or open the gate.
- Shrinking dpool_t from 24 bytes to 8 (a magic and a serial, with the rest in the side table) does NOT settle it either: those 8 bytes would still have to be shown to be available, and nothing here shows that even one byte past +0x18 belongs to the object. It lowers the bar without clearing it. Writing nothing at all is the version that removes the question — see the third entry above.

Both stay out of the generated header: with `dpool_t` gone there is no host structure to assert a size
against, and asserting against the host's own `nvn.h` there would look like a check while proving nothing
about this game. The first route to an actual size is unchanged. The second got weaker since it was
written: story S2a refuted the cluster heuristic in this same binary (see docs/reference/service-surface.md),
so it needs a real accessor set and not a group of neighbouring functions. The third route is the one that
was taken, and it was a host change of its own: all six things it had to review are decided above, and the
two that were only tolerable while the state lived in the object — the unlocked reads, and `NDPOOL = 16`
degrading to the first pool's numbering instead of failing — are the two that changed most.

**What this does not open.** The first boot is still held (`assets/first-boot.json`): the gate and the hold
are separate locks and neither opens the other. And the replay path keeps its own behaviour, which is worth
stating plainly: its bounds check is against the **global** capacity, not each pool's own size, so an ID
above its pool but below the total still reads another pool's descriptor. That is not changed here.

## The NVN API version

**not_queried.** main 815a2c19d176789688ff33ea875c26c5 (1.0.1, v65536): this game never asks for the NVN API version, so no value can be wrong. nvnDeviceGetInteger is the only entry point that reports it (items 0 and 1); its slot (cf0640, GOT entry 0xc22f20) is read at 20 places and 31 indirect calls go through them, every one of which hands it an item that back-traces to an immediate: 0x4, 0xa-0xd, 0x10-0x14, 0x24, 0x25, 0x28-0x2a, 0x2e-0x32, 0x35, 0x38, 0x39. Items 0 and 1 are never among them, nvnDeviceGetProcAddress is fetched and never used, and the pointer is never copied to memory, so there is no other path to the version. game.tsv therefore sets no device_api and the host's own default for SDK 10 and older (53.313, hle_nvn.c nvn_api) is never observed. Evidence: scripts/abi_report.py --api.

This is why `runtime/games/0100AE00096EA000/game.tsv` pins no `device_api`: the host would report its
own default for SDK 10 and older and nothing would ever look. The gate rejects a `device_api` line while
the pins say the version is unread, so the profile and this measurement cannot drift apart silently.

## What each measurement rests on

One line per type, the instruction named. The full sentence for every type, including the second site
where there is one, is the `justification` field in `assets/nvn-abi.json`.

- **`NVNblendState`** — array element: the loop in 0x466158 walks one blend state per colour target and advances the pointer by 8 bytes (`add x23, x23, #8` at 0x466310) between nvnBlendStateSetDefaults (0x466230) calls. A stride is the type's own size in the game's header, so this is exact, not a bound: 8 bytes, the same 8 the host writes, with no slack.
- **`NVNbuffer`** — member: `add x0, x19, #0x20` at 0x5222c4 for nvnBufferInitialize; the next members are at x19+0x50 (`stp x21, x23, [x19, #0x50]` at 0x522354). A second site (0x52636c, +0x10 with the next member at +0x40) agrees, and so does the wrapper class: instances at x20+0x270 and x20+0x2b8 (0x5fc8e4, 0x5fc974) make it 0x48 bytes with the buffer at +0x10, and all seven of its methods touch only 0, 1, 8 and 0x10. Room 0x30.
- **`NVNbufferBuilder`** — stack object of 0x461208 at sp+0 (`mov x0, sp` at 0x461230), frame 0x80, callee-saved from sp+0x40 (`str x23, [sp, #0x40]` at 0x46120c). The other two sites give 0x40 and 0x48. Room 0x40.
- **`NVNchannelMaskState`** — member at x20+0xc in 0x466158 (`add x22, x20, #0xc` at 0x4661c0); the next member is the int at x20+0x10 (`str w8, [x20, #0x10]` at 0x466190). Room 4.
- **`NVNcolorState`** — member at x20+8 in 0x466158 (`add x19, x20, #8` at 0x4661b8); the channel mask state is at x20+0xc (`add x22, x20, #0xc` at 0x4661c0). Room 4.
- **`NVNcommandBuffer`** — member: `add x0, x20, #0x18` at 0x461458 for nvnCommandBufferInitialize, also stored at x20+0xb8 (`str x0, [x20, #0xb8]` at 0x461460), which is the next member. Room 0xa0.
- **`NVNdepthStencilState`** — the object is the first argument of 0x466398: x0 is never written in that function, and nvnDepthStencilStateSetDefaults is called with it at 0x4663c8. The nearest member above it is the int at +8 (`str w8, [x19, #8]` at 0x466518). Room 8, with no slack.
- **`NVNdevice`** — member of the game object that owns the device: `add x0, x19, #8` at 0x5f9b98 is the pointer handed to nvnDeviceInitialize, and it is also stored at x19+0 (`str x0, [x19]`). The next thing the game keeps in that object is the byte at x19+0x3008 (`mov w9, #0x3008` at 0x5f9bd0, `strb w8, [x19, x9]` at 0x5f9be4), with a flag byte at +0x3009 and an int at +0x300c. Room 0x3000.
- **`NVNdeviceBuilder`** — stack object of 0x5f9b38: `mov x0, sp` at 0x5f9b78 for nvnDeviceBuilderSetDefaults. The frame is 0x60 and the callee-saved registers start at sp+0x40 (`stp x20, x19, [sp, #0x40]` at 0x5f9b3c); no local in [0, 0x40) is touched between the builder calls or live across them. The builder never leaves the frame. Room 0x40.
- **`NVNevent`** — this game never creates one, and it cannot. Its main reaches NVN only by name: one call to nvnBootstrapLoader (0x5f9b58, the only use of that import) for the name resolver, then two calls to the SDK loader at 0x462678, which fetches a fixed list of 461 names; the resolver pointer never reaches memory (x20 in 0x5f9b38 only ever moves to x1 for those two calls) and nvnDeviceGetProcAddress, though fetched, has no use site. main holds 462 nvn* strings in all: those 461 plus nvnBootstrapLoader itself, so the loader's list is every NVN name in the binary. Not one of them is an nvnEvent* or nvnEventBuilder* name — the strings are not in the image at all — while hle_nvn.c implements six. So the game never hands the host storage for one and the host never writes into it.
- **`NVNeventBuilder`** — this game never creates one, and it cannot. Its main reaches NVN only by name: one call to nvnBootstrapLoader (0x5f9b58, the only use of that import) for the name resolver, then two calls to the SDK loader at 0x462678, which fetches a fixed list of 461 names; the resolver pointer never reaches memory (x20 in 0x5f9b38 only ever moves to x1 for those two calls) and nvnDeviceGetProcAddress, though fetched, has no use site. main holds 462 nvn* strings in all: those 461 plus nvnBootstrapLoader itself, so the loader's list is every NVN name in the binary. Not one of them is an nvnEvent* or nvnEventBuilder* name — the strings are not in the image at all — while hle_nvn.c implements six. So the game never hands the host storage for one and the host never writes into it.
- **`NVNmemoryPool`** — member: `add x0, x21, #0x10` at 0x46254c for nvnMemoryPoolInitialize; the next member is the byte at x21+0x110 (`strb w8, [x21, #0x110]` at 0x4625e8). The second site agrees: the pool at +0 of a malloc(0x190) block (`mov w0, #0x190`, `bl malloc` at 0x467674) whose first member above it is at +0x100 (`str x0, [x23, #0x100]` at 0x4678d4). Room 0x100.
- **`NVNmemoryPoolBuilder`** — stack object of 0x462524 at sp+0 (`mov x0, sp` at 0x462584), frame 0x70, callee-saved from sp+0x40 (`stp x22, x21, [sp, #0x40]` at 0x462528). Room 0x40.
- **`NVNmultisampleState`** — member at x19+4 in 0x465f50 (`add x21, x19, #4` at 0x465f74); the next member is the int at x19+0x1c (`str w8, [x19, #0x1c]` at 0x46602c). Room 0x18.
- **`NVNpolygonState`** — the object is the first argument of 0x465f50 (x0 is never written there; nvnPolygonStateSetDefaults at 0x465f78), and the multisample state is taken at +4 (`add x21, x19, #4` at 0x465f74). Room 4, no slack.
- **`NVNprogram`** — member: `add x0, x19, #0x10` at 0x4673f0 for nvnProgramInitialize; the next member is the pointer at x19+0xd0 (`str x8, [x19, #0xd0]` at 0x4678ac). Room 0xc0.
- **`NVNqueue`** — member of one allocation of 0x2038 (`mov w1, #0x2038` at 0x524fb4, through the allocator at [x8+0x30]); the block is cleared from +0x10 for 0x2028 bytes (`mov w2, #0x2028` at 0x5f8ff0, memset). The queue is at +0x20 (`add x9, x20, #0x20` at 0x52500c, kept at +0x18 and reloaded for nvnQueueInitialize at 0x5250d4). The game's next members are the bytes at +0x2020 / +0x2021 (0x5250ec) and the pointer at +0x2028 (0x52510c). Room 0x2000.
- **`NVNqueueBuilder`** — stack object of 0x524f78: `mov x0, sp` for nvnQueueBuilderSetDefaults at 0x52503c, frame 0x90, callee-saved from sp+0x40 (`str x25, [sp, #0x40]` at 0x524f7c). Room 0x40 — exactly the 64 bytes the host writes, so this one has no slack at all.
- **`NVNsampler`** — member at +0x10 of the sampler wrapper (`add x0, x19, #0x10` at 0x5f95cc for nvnSamplerInitialize, kept at +8). Four instances of the class are built in a row at base-0x168, base-0xf0, base-0x78 and base (0x5d2da0, 0x5d2ddc, 0x5d2e20), so it is 0x78 bytes; across all five of its methods (0x5f942c, 0x5f9614, 0x5f964c, 0x5f9694, 0x5f972c) the only offsets touched are 0, 1, 8 and 0x10. Room 0x68.
- **`NVNsamplerBuilder`** — stack object of 0x5f942c at sp+0 (`mov x0, sp` at 0x5f9454), frame 0xa0, callee-saved from sp+0x60 (`str x23, [sp, #0x60]` at 0x5f9430). Room 0x60.
- **`NVNsamplerPool`** — no size: the host keeps nothing inside it; see above.
- **`NVNsync`** — member: `add x0, x19, #0x10` at 0x5f9aa8 for nvnSyncInitialize; the next member is the byte at x19+0x50 (`strb w8, [x19, #0x50]` at 0x5f9ac8). Room 0x40.
- **`NVNtexture`** — member: `add x0, x19, #0x20` at 0x523274 for nvnTextureInitialize; the next member is the pointer at x19+0xe0 (`str x21, [x19, #0xe0]` at 0x5232c0). A second site (0x523364, object at x20+0x20) agrees. Room 0xc0 — note the host writes 0x80 here, the same size at which SMBW's 0x88 tex_t overflowed.
- **`NVNtextureBuilder`** — stack object of 0x523364 at sp+0 (`mov x0, sp` at 0x52341c), frame 0xd0, callee-saved from sp+0x80 (`str x25, [sp, #0x80]` at 0x523368). The other two builder sites take the object from their caller, which is this same pattern. Room 0x80.
- **`NVNtexturePool`** — no size: the host keeps nothing inside it; see above.
- **`NVNtextureView`** — stack object of 0x461c60 at sp+0x28 (`add x0, sp, #0x28` at 0x461d50); the next slot used is sp+0x50 (`str w26, [sp, #0x50]` at 0x461d10) — which is BEFORE the object's address is taken, so that store alone does not carry the claim (it could be a dead tenant). What carries it is the member evidence: Five further sites (0x524c30, 0x524e58 as members at +0x28 with the next member at +0x50; 0x5198e0, 0x533950, 0x533d78 on the stack) all give 0x28 or more. Room 0x28.
- **`NVNvertexAttribState`** — array element: `add x23, x8, w22, sxtw #2` at 0x4666e4 indexes the attribute array by 4, and the second loop does the same (`add x0, x8, x20, asr #30` at 0x466894, an index already shifted left by 32). A stride is the type's size in the game's header, so 4 is exact. No slack.
- **`NVNvertexStreamState`** — array element: the loop at 0x466634 advances the index by 8 per stream (`add x24, x24, #8` at 0x466638) and forms the element address with `add x22, x8, x24` at 0x466640, over the array at [x19+0x10]. Exact: 8, the same 8 the host writes.
- **`NVNwindow`** — member: `add x8, x22, #0x10` at 0x5f9898, stored at x22+8 and reloaded for nvnWindowInitialize at 0x5f9930. The next member is the byte at x22+0x190 (`strb w19, [x22, #0x190]` at 0x5f9944). Room 0x180.
- **`NVNwindowBuilder`** — stack object of 0x5f974c at sp+0x18 (`add x0, sp, #0x18` at 0x5f98d4). The nearest slot live across its lifetime is sp+0x58, the nn::vi native window handle (`str xzr, [sp, #0x58]` at 0x5f98a0, read at 0x5f98e0); nothing in [0x18, 0x58) is touched between SetDevice (0x5f98b8) and nvnWindowInitialize (0x5f9940). Room 0x40.

## Why the rest is enough, and where it is not

The game is one binary built against one `nvn.h`, so `sizeof(NVNxxx)` is a single number per type: one
sound reading settles it and the other sites have exactly that much room by construction. That is why a
type with several creation sites needs one measurement, not one per site — and why no type is ever
inferred from a neighbouring type's number.

The weakest form of evidence here is a **member** reading whose scope is the functions this analysis
read: a member can also be reached from a method it did not look at. Three types needed that scope
widened by hand and came out differently:

- `NVNbuffer` does not depend on the scope at all: at two other sites the next member of the enclosing
  class is touched in the same function that creates the buffer (`0x522354`, `0x5263c4`), giving `0x30`
  twice.
- `NVNsampler` rests on the class being `0x78` bytes (four instances built in a row, `0x5d2da0` /
  `0x5d2ddc` / `0x5d2e20`) with the object at `+0x10`. The host writes 44 bytes, reaching `+0x3c`, with
  `0x3c` of the class still beyond it. The same objection as the pools applies with a much larger margin,
  and it is recorded here rather than waved away.
- the two pools did not survive it, and are above.

What this does **not** establish: that the host is correct for this game. It establishes only that the
host cannot write past the end of one of the game's NVN objects — and for two types not even that. The
service and object shapes the donor host assumes are still SDK 16; that is the rest of story S2, and the
first boot stays held in `assets/first-boot.json` until it is done and the owner says so.
