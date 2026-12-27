# Trusted exlaunch startup service on Apple silicon

Use `build_app.py --subsdk-runtime` for TotK Switch 1 version 1.4.3 on macOS with `--update` and
`--mod`. Native plugins are disabled by default.
Only use plugins you trust. This runs third-party native code during the build and on every boot.
Callback bodies execute with the game's privileges. The service sandbox does not cover gameplay.

## Lifecycle

* The rewriter prepares a separate NSO image with zero-filled BSS and resolves
  AArch64 RELA entries. The runtime enters DT_INIT or a unique relocated
  DT_INIT_ARRAY entry. The CRT owns constructor dispatch. Calling them a second time would change plugin state.
* A short-lived ARM64 service runs that entry, including the plugin's own version
  selection, constructor loops, registration logic and user code. It supplies
  the main module base, version and logging shims. The framework's platform
  bootstrap and trampoline allocator are substituted. A recorder intercepts
  HookInline at the installer boundary. Unavailable SVC instructions trap.
* Build discovery compares the complete registration list and normalized
  data, BSS and the initialization heap from two fresh processes. The rewrite checks the recipe again,
  validates displaced instructions and callback dependencies and embeds the
  prepared job and reference result in the locally generated main image.
* At boot the native executable launches itself with `--plugin-init` before the
  game constructors. It compares the fresh result with the embedded reference,
  rebases supported pointers and installs the writable state once. There is no
  per-hook timer override.
  All jobs restore the affected plugin's original text before sealing main
  if the child times out, crashes or produces a different result. Invalid
  packet metadata or host setup errors still stop launch. Rebuild on input changes.
* Inspect `subsdk_runtime.plugins[].discovery.service` in `extracted/v143/mod-exefs.json` and
  the `[plugin-init]` boot log. Use `TOTK_TRACE_SUBSDK=1` for callback return
  counters for inline hooks and entry counters for direct calls.

## Layout and registration modes

The initialization packet carries the text size, data offset and full NSO extent.
The service and the game preserve relative addresses by aligning the start of
writable data to a 16 KiB boundary. At boot data pages become RW without
execute permission. The game rebases aligned 64-bit words in the normalized
module, main and import address ranges. Rebuild older service images together
with their host executable.

* Inline mode records the installer calls and emits context wrappers that
  replay the displaced instruction. The Second Quest 1.4.3 produces seven
  sites, including one FloatInline callback.
* Direct mode gives the CRT a private v143 main snapshot covering text, rodata,
  initialized data and BSS. It compares final 32-bit words against the snapshot.
  B and BL into plugin text become tracked redirects. Selected instructions
  such as MOV, NOP and RET can be replayed directly. A complete changed
  ADRP/ADD/BR or ADRP/ADD/BLR sequence can target a verified plugin entry.
  The emitter rebases its page address. Raw edits have no hook counters.
  At startup the snapshot restores the original instructions first. The emitted
  BL uses a tail branch to preserve the caller link and stack arguments.
  Quick Weapon Durability 1.1.1 uses one such site. Open the quick weapon
  menu and switch weapons to check the remaining and maximum values.

## EXLSVC04 and EXLSVC05 groups

The full-snapshot flag is the high bit of the text-size field. Older jobs
retain their original snapshot size. Results hold a count, 16-byte records
padded to a minimum of 16 for compatibility, then normalized plugin state.
Each job has a variable array of original words immediately before its header.
The group directory stores slot, distance from image end, job length and first
counter index. The site table, page-aligned RW counters and RX wrappers grow
with the number of redirects. Single plugins use the same group format.

Direct mode captures final byte differences in main rodata, data and BSS.
Record tag 4 represents a changed word. Tags 5 and 6 pair the halves of an
aligned 64-bit pointer into main or the plugin, including its startup heap.
The loader verifies the services against the pre-relocation snapshot, then
applies changed bytes and rebased pointers after relocation and before sealing
main. Disabled jobs never apply their data changes. Conflict checks use
four-byte granularity even when only one byte changed.

Run `RUN_NATIVE_SUBSDK=1 python -m unittest discover -s tests -p 'test_*subsdk*.py'`
on Apple silicon. The synthetic jobs exercise 48 redirects, raw text edits,
rodata, data, BSS, pointer normalization and fallback.

## Linked data and system imports

The native builder resolves exported, sized, writable ELF data objects from
subsdk0, sdk and previously accepted plugins in resolved order. Imports use
GLOB_DAT or ABS64 without an addend. During discovery each consumer gets
a private copy of its imports with updates from earlier successful jobs.
The reference packet includes the source slot, offset, size and local copy.
The loader checks the same packet in a child process, applies changed bytes
after relocation and binds aligned pointers to the actual mapped objects.
Later callbacks therefore see the same memory. Missing providers and
disabled earlier writers disable dependent jobs. Dependencies must precede
consumers. Use plain data objects. The service does not simulate relocated
C++ objects, nested pointers or circular imports.

Extended packets reserve a 1 MiB arena per initializer instead of the legacy
64 KiB. The service supports malloc, free, calloc, realloc, aligned_alloc,
posix_memalign and common C++ new/delete aliases. Freed blocks can be reused
during initialization. Startup allocations stay inside the mapped image for
its lifetime. Runtime realloc can migrate them to the host heap. Runtime
allocations use the host allocator. Startup alignment is limited to 16 KiB.

The thread register flag reserves executable space after writable state.
Before sealing, the loader redirects TPIDR_EL0 reads and writes and
TPIDRRO_EL0 reads to the game's Darwin TLS and TLR slots. The isolated
initializer uses private zeroed scratch areas. Do not retain their addresses
or depend on their contents surviving startup. nn::os AllocateTlsSlot,
SdkAllocateTlsSlot, GetTlsValue, SetTlsValue and FreeTlsSlot use separate
keys. Initializer-created keys and values transfer to the boot thread.
Other threads start with empty values. Static ELF TLS relocations and
compiler emulated TLS are outside this ABI.

GetSystemTick and its ordered alias use a 19.2 MHz monotonic counter at
runtime. Initialization sees tick zero and skips sleep and yield to keep
discovery repeatable. Runtime SleepThread and YieldThread use the host.
The string imports include strnlen, strcpy, strncpy, strcat, strncat and
strstr. Callback validation recognizes resolved GOT calls and standard
AArch64 PLT entries. The import numbers in subsdk_link.py and the service
array must stay in sync. Rebuild the host executable and plugins together.

The native test in tests/test_subsdk_link.py uses two generated startup
jobs and a simulated SDK object. It checks ordered writes, live aliases,
dependency failure, real ARM64 register access, per-thread values and
startup-to-host reallocation separately from the two game mods.

## Hook chains

Native groups chain compatible Inline and FloatInline registrations at the
same site with the same displaced word by default. Each callback sees the
previous callback's register edits in resolved load order. The wrapper saves
one context, restores it once and executes the displaced instruction once.
Set `"chain": false` in exefs/subsdk.json to use priority resolution instead.
Direct replacements require explicit ABI agreement. Add the aligned decimal
main offsets to `"direct_chain": [64]` to enable a register pipeline at
main+0x40. Use only for returning functions with a compatible single register
argument and result (x0 or v0). The wrapper calls each enabled replacement
in order and returns the last result. BL returns to the next instruction,
B returns through the incoming LR. A disabled group restores the original
word. There is no automatic original call. Stack arguments, non-returning
jumps, mid-function branches and callbacks expecting live scratch registers
are unsafe here. Mixed B/BL, mixed inline/direct, different displaced words
and raw edits still use conflict resolution.

Groups with chains use EXLSVC05. The high site bit marks members and a
per-index disable table precedes the counters. Skipping a member preserves
the rest of the chain. Skipping all members preserves original behavior.
Inspect subsdk_runtime.chains for slot order and trace index for individual hits.
The native chain probe checks both callbacks, each alone and neither.

## Ordering and conflicts

Place one optional `subsdk.json` beside the plugins in the merged ExeFS.
For example, this configuration prefers slot 9 before slot 6 and gives slot
9 a higher priority if they conflict.

```json
{
  "order": ["subsdk9", "subsdk6"],
  "priority": {"subsdk9": 100, "subsdk6": 50},
  "requires": {},
  "writes": {}
}
```

Unlisted slots follow in numeric order. List a dependency as
`"requires": {"subsdk6": ["subsdk9"]}`. A uniquely exported imported
symbol or a configured write to another plugin also orders the provider
first. Mutually dependent slots form a group. External dependencies run
first, then group members in configured order. The linker registers function
and object exports before the first constructor. A forward object initially
exposes its original bytes. Writes before its owner initializes are rejected.
Forward function pointers can be stored for later calls. Calling a function
before its image is mapped fails discovery. A later constructor can call
an earlier provider that calls back into the current plugin. After startup,
references in both directions point to live code and data. If a required
member fails, the loader disables the dependent group before gameplay.
For duplicate exports, the first provider
wins. Verify the selected order, priorities and rejected plugins in
`mod-exefs.json`. The launcher hashes the configuration with the other
ExeFS inputs. Editing it may request approval for a new build.

The priority default is zero. A higher value wins a conflicting four-byte
site, including a main hook overlapping a checked helper or an explicit
module edit. The builder removes the entire lower-priority plugin and
repeats discovery, so no stale imports survive. A tie stops the build.
Deliberate reads and updates of shared exported objects follow load
order. Independent IPS patches, reserved engine modifications and RomFS
overlays stay outside this policy.

## Module offsets and function imports

A plugin can declare raw edits in its configuration. Each entry under
`writes` maps a slot to a list of objects with fields `module` (main,
sdk, subsdk0 or a loaded plugin name), `offset` (integer or hex string
relative to the module image) and `hex` (bytes in memory order).
An initializer may instead import the following C symbol.

```c
int exl_write_module(unsigned owner, unsigned offset, const void *bytes, size_t length);
```

Use 1–9 for plugin slots, 10 for subsdk0, 11 for sdk and 12 for main.
Return zero means the request was recorded or the live write succeeded.
Initialization writes are checked against the target module at build and
boot. Instructions must be complete, aligned and recognized by the text
decoder. An incompatible original word in read-only memory disables the
writer. After sealing, only writable data can be modified through this API.
It does not accept absolute host addresses. The runtime does not arbitrate
concurrent writes made during gameplay. Use explicit dependencies for
computed target IDs.

Sized, visible STT_FUNC exports resolve through ABS64, GLOB_DAT and
JUMP_SLOT imports. Calls from gameplay callbacks use the active provider's
actual code and state. During initialization, jobs with dependencies carry an
environment extension (bit 28) with snapshots of earlier providers and their
transitive dependencies. The service maps provider code RX and data RW,
rebinds imports and restores globals, BSS, startup heap and TLS state.
Provider constructors run only once per initialization pass. Normalized
eight-byte changes (tag 8) feed later jobs and are applied at boot after
verification. An unavailable provider disables dependent jobs. This remains
an isolated snapshot with bounded heap and supported system imports only.
Use trusted plugins only.

## Limits

Use distinct unused subsdk slots in the same exefs directory. The group
format supports up to nine plugins with one registration mode per plugin.
The former 16-record and 16-redirect caps do not apply to EXLSVC04 or EXLSVC05.
Image size, unique word addresses, available memory, branch reach and
service timeouts still bound large builds.
Each service sees the original game snapshot without other plugins' edits.
Check subsdk_runtime.plugins and subsdk_runtime.rejected for discovery
results. A rejected plugin does not remove separate IPS or RomFS changes.
Set TOTK_DISABLE_SUBSDK6=1 to skip slot 6 at boot,
or substitute another slot number. This does not disable IPS or RomFS.

Same-value stores and intermediate writes are invisible. Capture covers the
direct-write CRT's private main mapping only. Other modules use explicit bindings or the module write interface.
Unaligned pointer relocation is unsupported.
Unknown instructions, x18 use and incomplete indirect jumps are rejected.

The bootstrap recognizer follows NOP/BTI, B and ADR or ADRP veneers through x16/x17 and accepts
up to three constructor loops or matching direct constructor calls.
Array-only entry points must be unambiguous and nonrecursive. User entry can be a tail branch or a
call followed by a return. The module lookup and installer patterns still
need to match. Supported imports include memmove, memchr, strcmp, strncmp,
strchr, strrchr, strpbrk, strspn, strcspn, memccpy, strcasecmp and strncasecmp. The service sandbox requires macOS.
The [PC implementation](https://github.com/valentderah/totk-pc-recomp/blob/main/docs/mods.md#code-plugins-exefs-subsdk)
supports additional plugin layouts and combinations.

## Startup verification and recovery

The discovery passes and boot verifier allow a direct tag 4 scalar write to
change value when its aligned data address, original word and changed byte
mask match. The loader commits the fresh records and state after validating
the entire job. Relocations, instruction edits, targets, order, peer updates
and normalized private state outside the scalar exception below must still match. Same-value stores remain
invisible. A changed byte mask needs a rebuild.

## Runtime SDK imports

The append-only list in runtime/subsdk_sdk.def defines shared import IDs.
The loader binds these entries to runtime overrides or mapped game symbols.
Missing entries disable only jobs importing them and their dependents.
The startup service uses distinct non-callable tokens. These APIs require
an active game runtime. Resolution alone does not test each API's behavior.

## Native function edits and patch priorities

On v143, the data-relative MOD0 exception index groups edits by predecessor
function start. The index can omit leaf functions. Without a usable index
the builder stages individual words. It merges edits in place, preserving
unmodified instructions and their addresses. It does not lift an entire
function into a separate executable. The inline replay path relocates ADR,
ADRP, B, BL, B.cond, CBZ/CBNZ and TBZ/TBNZ. Unsupported forms still fail.

An optional `"patch_priority": {"exefs/example.pchtxt": 20}` in subsdk.json
ranks whole patch files against plugin priorities. Exact relative paths
are required for conflicting patch files. A tie or unranked overlap stops
the build. Removing a losing plugin repeats discovery. Losing every plugin
requires a patch-only build. Reserved engine edits remain protected.

## SW1 v143 compatibility boundaries

This service runs only in the macOS TOTK_GAME_V143 build. GAME_TOTK2 has
different executable offsets, module extents and startup code. A common
version string cannot validate a cross-edition callback or helper address.
Build new images and their loader together when updating the packet format.

Bit 27 of the text field adds two aligned private BSS bounds after the
relocation pairs. Unlinked jobs with no exported dependencies can take fresh
nonzero 32-bit values in aligned 64-bit cells within these bounds. No
relocation may overlap this interval. Zero transitions, pointers, heap bytes,
initialized data and shared snapshots remain strict. This is a structural
test and cannot determine the semantic role of a small integer.

Named gameplay bindings use owner 0xaff. The build intersects the retail
main import set with sized, visible SDK functions in supported nn namespaces.
An isolated initializer carries an inert, distinct token for each binding.
The running title resolves overrides through its normal host stack wrappers,
then uses mapped game symbols for remaining functions. A missing target
disables the job. File access follows the game's filesystem implementation.
This does not mount an SD card or forward arbitrary guest SVCs.

Native callback analysis follows statically resolved ADR or ADRP local
thunks and checks their targets. Integer literal loads replay through the
destination register. RELR address and bitmap entries supplement RELA.
Preinit and init arrays follow the recognized CRT's dispatch order.

For native v143 plugins only, the secondary animation, slow-motion bounce,
fade and physics-step patches yield as whole groups to active conflicting
instruction edits. Disabled jobs release those sites before engine patching.
The original instruction checks remain in force otherwise. IPS, PCHTXT,
rewriter cuts and other reserved runtime sites retain the normal guards.
