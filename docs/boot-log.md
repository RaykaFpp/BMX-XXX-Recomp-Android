# Boot log - BMX XXX (USA), XDK 5028

Every attempt is recorded with the numbers that justify it. Runs are numbered; a run that
never starts (build failure, missing prerequisite) is recorded as such and is not called a boot.

Tree: `bmxxxx` at commit `c29d6e0` (scaffold), sdk submodule `sdk/` on branch `bmxxx-port`
at `9660140` (seed 5028 signatures for BMX XXX). Host: CachyOS, Linux 7.2.11-1-cachyos,
KDE Plasma on Wayland (`WAYLAND_DISPLAY=wayland-1`, `DISPLAY=:0`,
`XDG_RUNTIME_DIR=/run/user/1000`, `XAUTHORITY=/run/user/1000/xauth_sAwloj` read from
`/proc/1066/environ`, plasmashell). GPU: `AMD BC-250 (RADV GFX1013)`, Mesa 26.2.4-arch3.1,
Vulkan 1.4.354. Toolchain: clang 23.1.3, cmake 4.4.4, ninja 1.13.2.

Capture path on this box: `spectacle -b -n -f -o <png>` (an X11 client under KWin's
XWayland) works - it produced a 3440x1440 desktop shot at 05:47; `grim` does not. The host's
own frame capture needs no key injection: `XBE_VK_CAPTURE_EVERY=N` with `XBE_CAPTURE_DIR`
writes `front_NNNNN.bmp` (guest size) plus `front_NNNNN_host.bmp` every N presents
(`sdk/runtime/gpu/vulkan.cpp:2199-2228`); F3 additionally dumps thread stacks
(`sdk/runtime/app/main_sdl.cpp:99-101,246-248`). No `xdotool`/`ydotool` is installed.

## Run 0 - build attempt, blocked before code generation

Command: `./build.sh` (preset `linux-release`, `out/build/linux-release`).

What the build did reach: configure, `xbe_symbols` (config already present), all of SDL3
(`[410/498] Linking C static library _deps/sdl3-build/libSDL3.a`), `xbe_recomp` itself
(`[412/498] Linking CXX executable xbe_recomp`).

What it failed on, verbatim:

```
[413/498] Recompiling default.xbe
FAILED: [code=1] .../generated/game/codegen.stamp ...
cd /home/work/Desktop/Projects/bmxxxx && .../out/build/linux-release/xbe_recomp config/game.toml --xdk .../sdk/xdk && ...
config/game.toml: [xbe] xdk = 5028: /home/work/Desktop/Projects/bmxxxx/sdk/xdk/5028/layout.toml does not exist
ninja: build stopped: subcommand failed.
Wall time: 16.54 seconds
```

Cause: `sdk/tools/recomp/main.cpp:64-72` requires `<xdk>/<build>/layout.toml` whenever
`[xbe] xdk` is set. `sdk/xdk/5028/` holds only `signatures.toml`; `5558/` and `5849/` both
ship a `layout.toml`. The file is owned by the layout lane (Layout5028), which confirmed it
is still deriving offsets, so this is a wait, not a defect.

The layout file is not optional for a run either: `sdk/runtime/xdk/layout.h:33-37`
(`XDK_REQUIRE`) aborts with `d3d: <key> is unknown for this image, add it to the config`
at `Direct3D_CreateDevice` (`sdk/runtime/xdk/d3d8.cpp:516-523`) if any of the 20 device
keys is missing, and 27 `XDK_KEY` names are required across `sdk/runtime/xdk/*.cpp`.

### Second blocker found while isolating the first

With `[xbe] xdk` removed from a scratch copy of the config (so the loader reaches the `[abi]`
table), `xbe_recomp` refuses the config's placeholder ABI rows:

```
/tmp/game_nolayout.toml: [abi] D3DDevice_DrawVertices: "?" is not stack, eax, ebx, ecx, edx, esi, edi or ebp
```

Source rows (`config/game.toml:276-280`):

```
[abi]
D3DDevice_DrawVertices = ["?", "?", "?"]  # reads eax, pops 8
D3DDevice_SetPixelShader = ["?"]  # reads eax, pops 0
D3DDevice_SetShaderConstantMode = ["?"]  # reads eax, pops 0
D3D_InternalRelease = ["?"]  # reads esi, pops 0
```

`sdk/tools/recomp/main.cpp:110-124` accepts only `stack`/`eax`/`ebx`/`ecx`/`edx`/`esi`/`edi`/`ebp`.
Both sibling ports (`simsbustinout` XDK 5558, `urbz-recomp` XDK 5849) carry an empty `[abi]`.
Raised with Main and the D3D lane. Decision: delete the four rows - the evidence is that the
four functions take no register argument in this image. The signed record set
(`config/ref/5028-signed.toml`, written by `xbe_symbols --sign`) and 5558 give byte-identical
records: DrawVertices len 0x94 hash `0x363A474339B60B7B` ret 12 regs `[]`; SetPixelShader len
0x1F3 hash `0xEC2686CAE1D84FB7` ret 4 regs `[]`; SetShaderConstantMode len 0x118 hash
`0xA49A324D207B337` ret 4 regs `[]`; D3D_InternalRelease len 0x62 hash `0x39DF67CEF83C99D2`
ret 4 regs `[]`. `regs = []` = no register read before a write, `ret = 12/4/4/4` = 3/1/1/1
four-byte stack arguments, which is the recompiler's declared-convention default when a name
has no map (`sdk/runtime/xdk/hle.h:34-47`). Both siblings ship an empty `[abi]` with the same
bytes.

Applied (`git diff config/game.toml` = `1 file changed, 4 deletions(-)`); `[abi]` is now an
empty table. A re-run of the same scratch codegen accepts the config and reproduces the same
7077 functions.

### Code generator itself is healthy

Same scratch config (no `[xbe] xdk` key) after the `[abi]` deletion: `xbe_recomp`
exits 0 and writes `generated/game/` (14 partitions). Its own report, verbatim:

```
default.xbe: title 4143000E entry 0011C8A4 kernel thunk 001D7340
direct: 207 functions, 13542 instructions
pointer seeds: 984 accepted, 1175 rejected
gap fill: 2323 functions
c++ eh: 4 catch blocks, 3 continuations
late pointer seeds: 1
overlapping decodes: 4705
total: 7077 functions, 502171 instructions, 1601309 code bytes of 1860388, 327 jump tables, 2 callback entries
```

So the 2.2 MB image decodes; nothing in it trips a recompiler assertion. Remaining
136679 bytes of code sections are data or unreached code.

## Runs

(none yet - nothing has been launched: no executable exists until the two blockers above clear)

## Correction to the [abi] decision above (2026-10-21, orchestrator)

The deletion rationale recorded above was WRONG and has been reverted. What actually happened:
`config/ref/5028-signed.toml` was produced by `xbe_symbols --sign` fed **simsbustinout's config**
(AlignRun created it as its reference-side decoder input), so its records are 5558 bytes — the
"byte-identical vs 5558" comparison was 5558-vs-5558, one signer, not two. Direct disassembly of
our image settles the convention: `D3DDevice_DrawVertices` @0x199E60 reads eax (`mov edi,eax`
@0x199E71) and ends `retn 8`; the recorded len 0x94 would end mid-instruction at 0x199EF3;
`D3DDevice_SetPixelShader` @0x19BB00 opens `test eax,eax` and ends plain `ret` @0x19BCEA;
`SetShaderConstantMode` @0x198C70 opens `test al,0x10`, `ret` @0x198D88; `D3D_InternalRelease`
@0x197310 opens `mov eax,[esi]`, `ret` @0x197368. Signer semantics (sdk/tools/symbols/main.cpp:879):
`ret` = stack bytes its rets pop, so the reference's ret 12 means `retn 0Ch` — impossible for our
`retn 8` bytes. The seed's k-list matches our function's immediates (0x100×3, 0x417FC×2, 0x40001810),
so the names are placed correctly and only the convention is custom. Rows restored as
["eax","stack","stack"] / ["eax"] / ["eax"] / ["esi"] (grammar: per-argument register or "stack",
sdk/tools/recomp/main.cpp:110-124; all four are HLE-replaced — sdk/runtime/xdk/d3d8.cpp:1125,1149,1207
plus GUEST_CALL InternalRelease at :156).

## Run 1 - first launch, guest trap in XPP (fixed)

Build: `./build.sh` OK — 36 named symbols (merged found-crt-xapi/found-d3dx/found-align), 9 proven
[data] rows, proven sdk/xdk/5028/layout.toml, 4 restored [abi] rows. Result: **exit 134 at t=0.076 s**.

```
[    0.076] [error] [tb77c] guest trap at 001D0276: indirect call to unknown code
```

Boot itself got through: kernel imports resolved 0 missing, 7077 functions dispatched, window opened
(3440x1440 borderless), SDL 3.4.16 input up. The trap: `sub_1D0235` (XPP) iterates the 4-slot handler
table at 0x1CFB54 and does `call [eax+4]` (0x1D0273) per object; the handler functions were never
decoded. Objects and targets (read from the flat PE):

| slot | object | handler (vtable slot 1) |
|---|---|---|
| 0x1CFB54 | 0x1CFB80 | 0x1CFCF8 |
| 0x1CFB58 | 0x1CFC9C | 0x1D033C |
| 0x1CFB5C | 0x1CFCB4 | 0x1D033C |
| 0x1CFB60 | 0x1CFCE0 | 0x1D0545 |

Fix: the three addresses added to `[functions]` as extra entry points; rebuild.

## Run 2 - guest USB driver init, SEGV at the host-controller page (fixed)

Result: **exit 139 (SIGSEGV) at t=0.070 s**, thread 14 (XAPI init, entry 0x11E1B0).

```
[    0.069] NtDeviceIoControlFile: code 0004D014   (×5)
[    0.069] [warn] xapi: launch of  refused, it is not recompiled
[    0.070] [error] signal 11 on guest thread 14    eax FED00000 ...
```

The decoded handlers now ran — straight into the XDK USB host-controller driver: `sub_1D0669` builds
{type 3, physical 0xFED00000, len 0x1000} and the HC init at 0x1D06AB programs OHCI registers
([ebx+0x48]=0x1200, [ebx+0x50]=0x80000000, KeDisconnectInterrupt/IoConnectInterrupt imports) through
the returned mapping. Root cause: **XInitDevices was unnamed**, so its guest body ran the whole USB
stack instead of the host HLE (sdk/runtime/xdk/xapi.cpp:46). Two fixes, both from our own image:

- `XInitDevices = 0x1D0235` — shape match against the sibling's proven 5558 body at 0x2DA1B3
  (same struct-init helper call, same 4-slot handler-table walk calling [obj+4], same teardown trio,
  retn 8 = the reference `ret`).
- `XPP_GamepadType = 0x1CFBF0` — every `XInputOpen` call site (0x11082B/0x110994/0x110A2D) pushes
  `offset dword_1CFBF0`; the surrounding manager handles "Controller found/lost". The second type
  record 0x1CFB70 is only capability-queried (sub_1D0D19 at 0x11089E/0x1108B2) and stays unnamed.

## Run 3 - in flight

(rebuilt with XInitDevices named + XPP_GamepadType data; results appended on completion)

## Runs 3-17 - the D3D bring-up ladder (all one name per crash, evidence in config comments)

| run | state reached | defect | fix landed |
|---|---|---|---|
| 3 | XAPI init up, input live ("controller ports now 1") | SEGV in Direct3D_CreateDevice's guest driver-init subtree (sub_19F25E called with the miniport object 0x1A7D00 = device+0x17C0; caller 0x19F100 does `out 80C0h` VGA port writes) | `Direct3D_CreateDevice = 0x199A00` (already proven by layout.toml) |
| 4 | CreateDevice HLE entered | SEGV inside the HLE reading a[4] as present-params — 5028 LTCG passes args in registers | `[abi] Direct3D_CreateDevice = ["stack","stack","stack","eax","stack","ecx"]` (proven from body 0x199A00: ecx=out-device, eax=BehaviorFlags&0x10, [ebp+0x14]=params, retn 10h) |
| 5 | `d3d: CreateDevice 640x480 format 1E buffers 1 depth format 2A` — correct params! | SEGV at R32([device+0x30]) inside sub_19BFE0 | `D3D_BlockOnTime = 0x19BFE0` (prologue identical to sibling 0x24D300) |
| 6 | Vulkan adapter up | same place, one frame deeper: R32([device+0x37C]+4) in the state-apply helper | `D3DDevice_SetRenderTarget = 0x19B3F0` (proven in layout.toml) |
| 7 | — | fault inside sub_197890: [device+0x37C] is 0 after the host memset (gdb watchpoint: written once, by memset, never seeded) | `D3D_InitDefaultState = 0x198490` + `[data] D3D_FvfShader = 0x1A5E28` — the SDK's own seeding path (d3d8.cpp:494) installs the guest's static default FVF shader object (guest device-init 0x19DC13 proves the value) |
| 8/9 | push-buffer walker processing real GPU command streams | `Walk` recursed without bound (Walk→EndPrimitive→DrawUp→Walk; gdb: unbounded bt; crash in operator new) | SDK fork fix: advance `g_walk` past the end marker before the EndPrimitive flush — committed 10c9d76 |
| 10 | vertex shaders compiling (9 shaders, decl tokens) | SEGV at [miniport+0x3214] in the unreplaced mode-set chain | `D3DDevice_Reset = 0x196190` (skeleton == sibling 0x245F90; host HLE d3d8.cpp:546 replicates its exact tail) |
| 11 | Reset HLE entered | `d3d: Reset 1952960x1952952` — garbage params, host renderer died on the bogus target | `[abi] D3DDevice_Reset = ["edi"]` (decompile: `a1@<edi>`, retn 0) |
| 12/13 | full render path alive, `open D:\media\implicit.xpr` | guest trap: indirect call to 0x134BA6 has no recompiled function | `"0x134BA6"` added to `[functions]` |
| 14-17 | asset load begins, deterministic E_FAIL in the game's resource VM | `sub_134BA6(type 0x3D, size 0x1A8)` returns 0x80004005 (traced); the error path then dereferences the E_FAIL as a vtable pointer → SEGV | UNRESOLVED — see below |

## Open defect: implicit.xpr resource creation returns E_FAIL

The trace (`[xbe] trace` in config) shows the pack/registry init succeeding (sub_13B13C→0x2FC3C0,
sub_137ACA→0x301920, sub_13A786→0x301980) and then the create-resource virtual chain
13620F→1360CE→13A6AB→137746→1376AF→134B03→134BA6 failing with 0x80004005. sub_134B1F (the direct
return path) is itself one more virtual dispatch, so the concrete rejecting method is 2-3 virtual
frames deep and needs live inspection (gdb on the recompiled frames with guest memory reads).
Everything before this point is host-proven: file opens resolve, the D3D pipeline draws, shaders
compile. Config currently carries the trace list for the xpr chain — keep it while this is open.

## Update: the E_FAIL mechanism is decoded (runs 18-19)

gdb on the recompiled frames + guest-memory reads closed the dispatch chain:

- `sub_1237E0` is `_setjmp3` (saves ebx/ebp/edi/esi/esp + retaddr at jmp_buf+0x14, magic 0x56433230
  at +0x20); the E_FAIL at `0x134BA6` is its CONTINUATION: `add esp,0xC; test eax,eax; je happy;
  mov esi,0x80004005`.
- `sub_134B03` is the game's ABORT THUNK: `call [obj_vt+8]` (the vt+8 slot holds 0x141EC6, a
  one-byte `retn` no-op) then `longjmp(vt+0x84, 1)` — guest longjmp is `0x123764`
  (`mov ebx,[esp+4]; mov ebp,[ebx]; ... jmp [edx+0x14]`), invisible to host logging.
- So the traced `134BA6 returned 80004005` is by design: the resource operation ran the abort
  thunk and longjmp'd with 1; the continuation maps nonzero → E_FAIL; the game's error path then
  dereferences a not-fully-built object (eax=0 vtable) → the SEGV we kept landing on.
- No `RtlRaiseException` fires at all (new first-chance logging, sdk 706553c, stayed silent);
  no unimplemented-export trap fired either (those abort loudly — dispatch.cpp:108-116), ruling
  out the "silent stub raise" theory.

**The remaining root question is one level deeper**: why does the resource processing
(`sub_13639F` and its dispatch, reached from `sub_134B62` after the successful
`sub_135E96(61, 424)` reader init) choose to invoke the abort thunk for the implicit.xpr entry
(type 0x3D, size 0x1A8). Next step: trace 0x13639F and the scheduler frames above it
(`sub_13620F(…,1)`), or breakpoint `__imp__sub_0013403`'s vt+8 at the live object to see which
condition selects the abort path.

## Root cause and fix (runs 20-23) — supersedes the GPU-starvation theory

The previous version of this section blamed "BMX:disk$0 producer threads blocked in the GPU path".
That was **wrong**: `<process>:disk$N` is the name Mesa gives its own shader disk-cache queue threads
(they appear between `CreateDevice` and the swapchain, their stacks are libc→libvulkan_radeon only
with no kernel::Spawn frame). No game thread was starved.

What actually happened:

- `sub_133C16` is D3DX8's `CreateTextureFromFileInMemory`-style loader. Its source here is a buffer
  at `0x1EF688`, size 0x10012 = 18 + 128·128·4: an embedded **TGA** (header `00 00 02 …`, width and
  height 0x80, 32 bpp, descriptor 0x28).
- D3DX tries JPEG first via its embedded libjpeg (`jpeg_CreateDecompress(cinfo, 61, 424)`, states
  200/201). `sub_1376AF` is `first_marker`; non-JPEG bytes raise JERR_NO_SOI (0x34, bytes 00/00 is
  the TGA's first two bytes, not an empty buffer). `error_exit` (`sub_134B03`) calls a no-op
  output_message and `longjmp(err+0x84, 1)`. **The JPEG probe failing is normal** — D3DX should
  catch it at its `_setjmp3` (`0x1237E0`) and try the next format.
- The longjmp's target `0x134BA6` (the instruction after the `_setjmp3` call) was declared in
  `[functions]` in run 13. That turned the continuation into a function: `x86_icall` *called* it
  as a nested function instead of unwinding, it "returned" into garbage, longjmp returned into
  `error_exit`, which fell through into the next function's bytes (`0x134B1F`, no `ret` after a
  noreturn call) and crashed.

Fix (sdk `9790801`): new recompiler key `[xbe] setjmp = [...]`. The return site of every call to a
listed setjmp function becomes a continuation (X86Resume, the mechanism C++ catch blocks already
use) and every caller gets the resume catch frame. Config: `setjmp = [0x1237E0]`, the bogus
`[functions]` entry and the diagnostic `trace` list removed.

**Run 23 result**: the TGA loads, boot continues for 2.2 s, frames present at **57.5 fps**, 12
files open (uilib.zal, string.zal, create/category.txt, create/default.txt, motgame.zal, …).
Next crash: inside the guest push-buffer `D3D_MakeRequestedSpace` (0x19C110) → named in run 24.

Walk fix note: the fork carries two Walk corrections (10c9d76 end-marker advance, 69ec4fa
monotonic tail).

## Runs 24-30 - DirectSound names (one crash per unnamed export)

Every crash in this stretch was guest DSOUND code running against an object the host HLE created
(a host `IDirectSoundBuffer`/stream has no inner voice object, so the guest method dereferences
null). Each fix is a name in `config/game.toml`; evidence per name is in `config/found-dsound.toml`.

- Run 24: `DirectSoundCreate` 0x14B73D, from game audio init `0xC81E0`.
- Run 25: streams came up with garbage sizes. The `CDirectSoundStream` vtable in config (0x1D7D20)
  was wrong; the constructor 0x14B18E (identical to sibling 0x29048D) stores **0x1D7C18 / 0x1D7C0C**.
  The seven method names taken from the wrong vtable were all wrong too and were replaced from the
  real one (AddRef 0x14A2F8 ... Flush 0x14A441).
- Run 26: `DirectSoundCreateStream` was placed by offset at 0x14B7DB (a pool allocator). The
  sibling's CreateBuffer and CreateStream have identical bodies; only 0x14B784's inner callee
  matches CreateStream's (full body). CreateBuffer is not linked in this image.
- Runs 27-29: `IDirectSound_CreateSoundBuffer` 0x14B573, `IDirectSoundBuffer_SetBufferData`
  0x14B25D, `IDirectSoundBuffer_SetMixBins` 0x14A929, `IDirectSound_SynchPlayback` 0x14A8D9 (core
  identical to the sibling's but every field offset +0x238: XDK 5028 vs 5558 struct drift).
- `tools/shape_match.py` now separates same-shaped thunks by their callees (exact to the deepest
  level that agrees, an address claimed by one name excluded from the rest, and a DRIFT tier for
  struct-offset drift). It re-derives every earlier DSOUND name with no collisions.
- Every direct game call into the DSOUND section was then enumerated; all targets are named or
  are format helpers. Run 30: 48 buffers and 8 streams created, no DSOUND crash.

## Run 30-31 - contiguous memory exhausted: push-buffer write callbacks

Run 30 died at 14.6 s with `contiguous allocation of E000 bytes failed ... 64468 KB in use`
right after the intro movie opened. Tracing `MmAllocateContiguousMemoryEx` by caller: 53.8 MB came
from one function, `0x10AD00`, which makes an 0xE000 + 0x1000 vertex/index pair per frame
(840 of each) for the game's dynamic-buffer pool, and nothing ever came back.

The pool returns a buffer through the GPU: `0x10AC40` pushes `0x1D8C = 0x10A9E0` (the cdecl
return-to-free-list function), `0x1D90 = buffer`, then `NOP 0x100 = 6`. That is the inlined form
of `D3DDevice_InsertCallback(D3DCALLBACK_WRITE, fn, ctx)` (same packet as sibling 0x24D030): the
console's interrupt handler calls `fn(ctx)` when the GPU reaches it. The SDK's push-buffer `Walk`
dropped all three methods, so no buffer was ever recycled.

Fix (sdk `d3d8.cpp`): `Walk` records 0x1D8C/0x1D90 and queues the call on NOP 6; `RunCallbacks`
makes the queued calls outside the lock from `Swap` (after walking the frame), `MakeSpace` and
`MakeRequestedSpace`.

**Run 31 result**: alive after 90 s, no errors, no allocation failures, 60 fps, 13 real draws per
frame, 26 files opened including `CREATE\TEXTUREA-D.ZAL`.

## Runs 32-34 - black frames: shader selection and pushed render state

From run 31 on, the game played through to the title, but every presented frame was pure black.
An F3 capture (`XBE_CAPTURE_DIR`, flag set from gdb) showed 22 draws per menu frame into a target
that stayed 0 after every one of them. `XBE_VK_DEBUG_DRAW` explained the first half:

- The menu's 28-byte vertices (XYZRHW, colour, one UV pair) were drawn as FVF `0x44` (no UV), so
  every quad sampled texel (0,0). The UI never calls `SetVertexShader` after its one-time init
  (0xEF477, `0x44`). It manages transform program memory itself:
  `D3DDevice_LoadVertexShader` (0x198B50, at 0xEEF9E, address from its own allocator) and
  `D3DDevice_SelectVertexShader` (0x198BE0, at 0xEEECD/0xEF038). Both were unnamed, so the guest
  code wrote device fields the host never reads. 5028 passes the handle in `eax` (`[abi]` rows).
- Fix (sdk): `LoadVertexShader` records which shader's program sits at an address,
  `SelectVertexShader` uses the handle's declaration with the program loaded there (a mixed
  object, cached, when the two differ; dropped when either shader is deleted). `SetVertexShader`
  shares the selection code.
- Run 32 then crashed at the first menu frame inside the guest `DrawVerticesUP` (0x199B40), which
  reads the shader state from `device+0x37C`. Named; the host HLE already existed (run 33).

With correct vertices the target was still black. Pipeline keys showed **colour write mask 0** on
every draw since boot. `D3D_InitDefaultState` (run guest-side by the host) and the library's
inlined render-state setters push NV2A methods (`0x358` colour mask, blend, alpha test, ...), and
`Walk` dropped every method it did not model. `EndPush` and the `SetRenderState_Simple` HLE already
store such a method as `g_state.simple[method / 4]`; `Walk` now does the same.

**Run 34 result**: picture. The AKA/Acclaim loading screen, the Z-Axis splash, the intro FMV, and the
**"Press START to begin" title screen**, then the attract-mode video. Audio plays (title music,
mixer peak 0.50). 150 s smoke run: alive, 0 errors, 59.8 fps.

## Runs 35-40 - past the title: clears, save drive, a WMA vtable slot, Walk reentrancy

Driven with `BMX_STEP` (START at 95 s, then A presses), frames dumped every few seconds.

- Run 35: `D3DDevice_Clear` 0x1995F0 named (stdcall, 6 args, `ret 18h`). The guest version pushed
  clear methods `Walk` cannot execute, so per-frame clears never happened (perf: 0 clears).
  Write callbacks now also wait for a render-thread fence: the render thread reads guest vertex
  memory when it executes a draw, so a pool buffer must not be handed back before then.
- Run 35: START reached "Your Xbox doesn't have enough free blocks to save games". The cause was
  not free space: no `T:`/`U:`/`Z:` links existed at all. XAPI process init (0x11DD35) sends
  `IOCTL_SCSI_PASS_THROUGH_DIRECT` MODE SENSE(10) for DVD page 0x3E (0x11DC46). The host answered with
  zeros, so the disc read as unauthenticated: init asked for the dashboard (0x11DBE1) and skipped
  the drive setup (0x11DB8C). The host now answers as an authenticated retail disc (run 36):
  "Checking hard disk", "Save game not found", main menu.
- Run 37: Hardcore Tour → level select → trap `indirect call to 001554C4`, the WMADEC
  XMediaObject vtable 0x1D7C58 slot 4, when the level started `BasketCase.WMA`. Added to
  `[functions]`; an image-wide scan finds no other code pointer in data without a function.
- Run 38: the level loads but runs at 0.1 fps with up to 1M draws a frame. Stack samples showed
  `Walk → EndPrimitive → DrawUp → Walk` nested many levels deep: the nested walk read the
  commands after an end marker ahead of the outer loop, which read them again, so every later
  primitive drew once per level. `Walk` is now not reentrant.
- **Run 39-40**: the Bronx level (`CHL_MULY`) at 60 fps, about 600 draws a frame, challenge briefing,
  then riding: rider, bike, traffic, a crash into a car, HUD. No errors over 230 s.

## Run 41 - see-through world textures: the depth test was never on

The world and the player looked see-through (the bike drawn through the rider's clothes, decals
through walls). The per-draw state log showed `z enable 0` on **every** draw in the level.

`kRsZEnable` (a complex render state, index 143) is only read by the pipeline keys, but in an LTCG
build nothing sets it: the ZEnable setter (dispatch table 0x1A56B0 slot 143 → 0x19A410) does not
call the host, it pushes NV2A method `0x30C` (`NV097_SET_DEPTH_TEST_ENABLE`) with the value. Walk
stored that into `g_state.simple[]`, which nothing translates to `rs[kRsZEnable]` - so the host
depth-tested nothing and every draw painted in submission order.

Fix (sdk): `StoreSimple(method, value)` centralizes the four simple-state store sites
(`SetRenderState_Simple`, `SetRenderStateNotInline`, `Walk`, `EndPush`) and mirrors method `0x30C`
into `rs[kRsZEnable]`. The level now draws with `z enable 1` everywhere; confirmed in play - the
world, the rider and the bike occlude each other correctly.
