# Animal Crossing: Let's Go to the City (RUUP01): CrossingWASM project notes

Status: **translation works, runtime does not run the game yet.**

## What works

- `recomp.yml` describes RUUP01 rev 1 (`main.dol` SHA-256 pinned, SDA bases read from
  `__init_registers` at `0x800041A8`, entry `0x8000403C`).
- `make_function_map.py` builds the function map the game does not ship with (vtable/callback
  pointers in data, `lis`+`addi`/`ori` address pairs in code). The map is derived from your disc,
  so it goes in `build/acwii/` and is never committed.
- **RELs linked statically.** `link_rels.py` gives every section of all 187 RELs a fixed home in
  the overlay above MEM1 (code `0x81800000`–`0x81A424A0`, data+BSS up to `0x81B53740`), resolves
  every relocation including the 304 cross-module imports, checks every branch lands in code, and
  appends the modules to a build copy of main.dol (`main_rels.dol`) as one text and one data
  section. The OSLink/OSLinkFixed/OSUnlink HLE (`runtime-overlay/hle/os/os_link_acwii.cpp`) copies
  each section of the game's loaded buffer to its home, relocates it the same way and leaves the
  header as the SDK's OSLink does. `test_os_link.py` mirrors that algorithm and checks it against
  `link_rels.py` byte for byte for all 187 modules.
- The translator turns 40,853 functions (main.dol plus all RELs) into C++ with
  `allow_unsupported_instructions: false` (zero unsupported instructions).
- **OS library mapped.** `sdk_addresses.tsv` gives the City Folk address of every OS hook
  (94 mapped, 2 not linked into City Folk) plus the OS functions the HLE calls directly;
  `sdk_data.tsv` gives the City Folk addresses of the OS globals and r13 offsets it reads. Each row
  names its evidence: an identical-size run against MKW's function order, plus instruction checks
  (SPR numbers, `mftb` loops, MMIO registers, strings, r13 slots). City Folk's OS small data sits
  exactly 0x4200 closer to r13 than MKW's, which every r13 row agrees with.
- **GX library mapped.** City Folk's GX sits at MKW + about 0x226400 (`0x80391300`–`0x8039A200`).
  145 GX hooks point at City Folk functions. Another 192 are dropped: 183 are switch-case labels
  MKW's map lists as functions, and the rest are functions City Folk doesn't link
  (`GXEnableBreakPt`, `GXSetDrawSync`, `GXInitTexObjFilter`...). The 19 GX globals were read from
  City Folk's `GXInit`, `__GXFifoInit`, `__GXPEInit`, `GXBeginDisplayList` and `GXDrawDone`
  (GX small data = MKW offset − 0x4518 from r13; `__GXData` at 0x806CEF00). City Folk has three
  out-of-line `GXEnd` copies, found as empty functions whose every caller calls `GXBegin` first.
- `retarget_runtime.py` writes `build/acwii/runtime-src`, a copy of `runtime/src` with the OS hooks
  moved to City Folk addresses and every unmapped hook (GX, audio, input, storage, VI...) removed,
  so no MKW hook can land on an unrelated City Folk function. `test_retarget_runtime.py` checks it.

- **MKW-specific runtime code ported** (all as `sdk_data.tsv` patches on the City Folk copy;
  `retarget_runtime.py` now writes both `build/acwii/runtime-src` and `build/acwii/runtime-include`):
  entry `__start` 0x8000403C; DOL constructors 0x80465880-0x80465BB0 (City Folk `__init_cpp`), no
  StaticR pass (module constructors run from each REL prolog); MEM1 arena lo 0x807667C0 (City
  Folk `__ArenaLo` from `OSInit` 0x8037AA50; MKW's value would put the heap on City Folk code);
  disc ID `RUUP` `01`, disc 0, revision 1 from `boot.bin`; title ID 00010000-52555550 for ES and
  NAND saves; the fiber scheduler's second copy of the OS globals; `EGG::Thread::start`
  0x80440FC4 for the fiber start deferral. 16:9: City Folk draws native widescreen when
  `SCGetAspectRatio` reports 16:9, and the presenter letterboxes it to 16:9 on any surface; MKW's
  EGG screen-record writes, gfx-node sweeps, `ScnRenderer` option, `DrawQuad` direct-call
  entries and music-volume tick are disabled because they read or write MKW objects.
  Not changed: the IOS36 low-memory version values (City Folk's TMD asks for IOS38; Dolphin's
  IOS38 values are not known here), the 0x81700000 constructor scratch stack and MEM1 arena hi.
- `generate-data-init` runs: 8.74 MB of main.dol + module sections to embed.

- **Site branding and assembly.** `make_dist.py` assembles `build/acwii/dist` the way `web/build.sh`
  does (page, disc hard links, manifest, products.json, hashing); `make_dist.py --site-only` only
  re-copies the page. `site_patches.tsv` rebrands `web/site` for City Folk (title, heading, tagline,
  controls descriptions, touch buttons; key bindings unchanged), and runtime messages and the
  settings overlay title are rebranded through `sdk_data.tsv` (next build).
- **Scheduler fix (not built yet).** City Folk's `main()` starts the game thread and suspends itself;
  the fiber manager runs the main thread on the scheduler fiber, so upstream `SelectThread` returned
  into the suspended `main()` and the game exited. `runtime-overlay/hle/os/os_scheduler_acwii.cpp`
  wraps `SelectThread` to keep scheduling while `main()` is not the running thread.
  `os_debug_acwii.cpp` dumps the scheduler when the game calls `exit()`.

```sh
export ACWII_DISC=/path/to/extracted/RUUP01        # nodtool extract <disc> <dir>
python3 projects/acwii/link_rels.py "$ACWII_DISC" build/acwii
python3 projects/acwii/make_function_map.py build/acwii/main_rels.dol build/acwii/MAP.txt build/acwii/rel_layout.json
python3 projects/acwii/retarget_runtime.py runtime/src build/acwii/runtime-src --rel-layout build/acwii/rel_layout.inc
python3 projects/acwii/test_retarget_runtime.py
python3 projects/acwii/test_os_link.py "$ACWII_DISC" build/acwii
dotnet translator/src/Translator.Cli/bin/Release/net8.0/Translator.Cli.dll \
  translate-recursive 0x8000403C --project projects/acwii/recomp.yml \
  --outdir build/acwii/generated/functions \
  --output-metadata build/acwii/generated/base_translation_metadata.json \
  --production-source-bundle build/acwii/generated/base_translation_sources.bin \
  --no-function-files --prune-stale
```

## What blocks a playable build

Every hook is now decided (`sdk_addresses.tsv`: 957 mapped rows, 215 not in City Folk, 10 not
found). 364 hooked addresses (with the 3 OSLink hooks), each on a translated function entry (except the IOS_Open body, as in
MKW), no collisions, plus their globals. Each SDK library's small data sits a fixed distance from
MKW's (OS 0x4200, GX 0x4518, AI 0x4498, VI 0x4098, DSP 0x4818, dvd.c 0x46BC, DVD low 0x46C0,
NAND 0x4600), and every predicted slot was confirmed in City Folk's code. Engine hooks: RFL
`RFLiIsWorking` and Bluetooth `GKI_delay`/`BTM_IsDeviceUp` are mapped; the EGG hooks are MKW
translation workarounds and are dropped; `decodeSZS` is dropped (City Folk has no Yaz0). Not found,
so their code stays translated: NW4R LYT `DrawQuad` x2, MSL `__write_console`, a TRK stub,
`KPADGetUnifiedWpadStatus`, the AXFX reverb callback and the CNT library.

1. **Single HTML file:** WebCompiled ships a folder and streams the disc over HTTP. One file needs
   the wasm and JS inlined and `library_mkw_dvd.js` reading a folder picked by the user. This is
   the small part, but it is only worth doing once the build runs.
2. **Nothing is compiled yet.** Emscripten is not installed; the runtime copy (with the new
   OSLink HLE) has never been built. Known risk: `CanonicalizeGxMainRamAddress` treats only
   MEM1/MEM2 as main RAM, so if GX ever reads vertex or texture data straight out of a module's data
   section (now at `0x81A4xxxx`+), that path will need the overlay added.
- **One translator change:** `translator/src/Translator.Core/Translation/FunctionTranslator.cs` raises the per-function disassembly budget (8192 -> 32768 instructions, 64 -> 256 KiB). City Folk's 136-case switch at `0x801ECBA8` exceeded it and was skipped with only a log warning; the runtime then stopped when the game called it through a vtable.
