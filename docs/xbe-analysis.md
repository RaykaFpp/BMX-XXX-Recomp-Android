# BMX XXX (USA) — disc and XBE identity

Everything below is read out of the disc image and `assets/default.xbe` by
`python3 tools/xbe_info.py assets/default.xbe` plus the section/import tables the same module
parses; guest addresses are the XBE's own virtual addresses (the flat PE opened in IDA,
`out/bmx5028.exe`, has ImageBase `0x10000` and the sections at exactly these addresses).

## Image

| Field | Value |
| --- | --- |
| Disc image | `BMX XXX (USA).xiso.iso`, 792,788,992 bytes (XDVDFS, see `docs/iso-extract.md`) |
| Executable | `assets/default.xbe`, 2,207,744 bytes |
| SHA-1 | `666619b4b103b41c33f66d07ed4ee9245e2df934` |
| SHA-256 | `956742821c4dcfe2661d0e7a8784bf9b6c34de913b02ab54bc0b064d89d933fe` |
| Title | `BMX XXX`, title id `0x4143000E`, publisher `AC`, serial 14 (`AC-014`) |
| Region / media | north_america (`0x1`) / `dvd_x2` (`0x2`) |
| Build type | retail (`init_flags` 1, certificate present, `debug_build` false) |
| XBE image size | 2,836,512 bytes, headers 2,656, PE image size 2,922,688 |
| Base / entry | `0x00010000` / `0x0011C8A4` |
| PE timestamp | `1035395297` = 2002-10-23T17:48:31Z |
| Certificate timestamp | `1035840471` = 2002-10-28T21:27:51Z |
| Debug name | `c:\bmx3\src\XBox\Bmx3XBox\Final\Bmx3XBox.exe` |
| XDK | 5028 (`sdk/xdk/5028/signatures.toml`; the SDK also carries 5558 and 5849) |
| TLS | directory `0x001D7808`, index `0x002217A0`, zero-fill 12 dwords, no callbacks |
| PE stack / heap | commit 65,536, reserve 1,048,576, checksum `0x2D7ACF` |

The internal project name is **Bmx3** (debug path); the media tree says **BMX2** — `assets/media/Scene.txt`
is Z-Axis' "Z-Axis Gaming Environment" scene script for the "BMX2 game", created by Mathieu Mazerolle
on Dec 07 2000 and still carrying its Visual SourceSafe header
(`$Header: /bmx2/assets/com/Scene.txt 1 7/12/00 9:02a Mat $`). The shipped disc also carries
`assets/media/vssver.scc`, a leftover VSS version stamp — the asset tree was shipped from the
artist's working copy.

## Libraries

Ten library records, all `1.0.5028`. Every one claims `qfe=1 approved` except **CalcSig**, which
claims `qfe=2049 unapproved`. The certificate itself is a normal retail certificate (timestamp,
title id, allowed media, region, rating all present), so the odd `CalcSig` stamp is a signing-tool
version artifact, not a debug build: `init_flags` says retail and no library is flagged
`debug_build`. It is worth remembering when a boot failure is blamed on "the unapproved library":
the only record with a non-standard stamp is the signing helper, which contributes no code.

| Library | Version | QFE | Approval | Code it contributes (inferred from the section names and content) |
| --- | --- | --- | --- | --- |
| XAPILIB | 1.0.5028 | 1 | approved | XAPI bodies in `.text` (launch/file I/O, e.g. `XLaunchNewImageA`) and the `XPP` section (XInput) |
| D3DX8 | 1.0.5028 | 1 | approved | `D3DX` |
| XBOXKRNL | 1.0.5028 | 1 | approved | imports only (kernel thunk table) |
| CalcSig | 1.0.5028 | **2049** | **unapproved** | nothing |
| DSOUND | 1.0.5028 | 1 | approved | `DSOUND` |
| XMV | 1.0.5028 | 1 | approved | `XMV` (and the `WMADEC` decoder section) |
| LIBCMT | 1.0.5028 | 1 | approved | the x87 CRT bodies in `.text` (`crt_acos`, `crt_asin`, `crt_pow`, `_CI*` shims, …) |
| LIBCPMT | 1.0.5028 | 1 | approved | the C++ CRT bodies in `.text` |
| D3D8LTCG | 1.0.5028 | 1 | approved | `D3D` (link-time-codegen D3D8) |
| XGRAPHCL | 1.0.5028 | 1 | approved | `XGRPH` |

The library-bearing sections are laid out in a different order than the library records, so the
mapping above is by name and content, not by record order. `DOLBY` has no library record at all
(see the anomaly list).

## Sections

| # | Name | Virtual address | Virtual size | Raw address | Raw size | Flags |
| --- | --- | --- | --- | --- | --- | --- |
| 0 | `.text` | `0x0011000` | 1,162,368 | `0x0001000` | 1,162,368 | preload, executable, head_page_read_only |
| 1 | `D3DX` | `0x012CC80` | 118,136 | `0x011D000` | 118,136 | writable, preload, executable |
| 2 | `DSOUND` | `0x0149A00` | 46,212 | `0x013A000` | 45,628 | writable, preload, executable |
| 3 | `WMADEC` | `0x0154EA0` | 102,656 | `0x0146000` | 102,656 | writable, preload, executable |
| 4 | `XMV` | `0x016DFA0` | 163,508 | `0x0160000` | 163,492 | writable, preload, executable |
| 5 | `D3D` | `0x0195E60` | 79,392 | `0x0188000` | 65,456 | writable, preload, executable |
| 6 | `XGRPH` | `0x01A9480` | 157,352 | `0x0198000` | 139,336 | writable, preload, executable |
| 7 | `XPP` | `0x01CFB40` | 30,692 | `0x01BB000` | 30,692 | writable, preload, executable |
| 8 | `.rdata` | `0x01D7340` | 76,916 | `0x01C3000` | 76,900 | preload, executable |
| 9 | `.data` | `0x01E9FC0` | 851,660 | `0x01D6000` | 227,288 | writable, preload, executable |
| 10 | `DOLBY` | `0x02B9EA0` | 29,056 | `0x020E000` | 29,036 | preload, executable, tail_page_read_only |
| 11 | `$$XTIMAGE` | `0x02C1020` | 10,240 | `0x0216000` | 10,240 | inserted_file, head/tail_page_read_only |
| 12 | `$$XSIMAGE` | `0x02C3820` | 4,096 | `0x0219000` | 4,096 | inserted_file, head/tail_page_read_only |

`config/game.toml` recompiles `[".text", "D3DX", "DSOUND", "WMADEC", "XMV", "D3D", "XGRPH", "XPP"]`.
Two properties of this layout matter for that list:

- `.data` is mostly zero fill: 851,660 virtual vs 227,288 raw bytes, i.e. ~624 KB must be allocated
  but never loaded. `D3D` (+13,936), `XGRPH` (+18,016), `XMV` (+16), `DSOUND` (+584) and `DOLBY`
  (+20) have the same, smaller, tail.
- `DOLBY` is flagged executable and is 29 KB, but it is **not** in `code_sections`. Its bytes are a
  data blob (`0x00050C08, 0, 1, 1`, then zero padding and `0xCC` filler; no `push ebp / mov ebp,esp`
  prologue anywhere in the section), so leaving it out of the recompiler is consistent — but the
  section still has to be mapped, because the game or the Dolby decoder reads it.

## Kernel imports and the thunk table

`default.xbe` imports **114** ordinals from XBOXKRNL only. There is no `.XTLID` section, so the image
carries no export-name table for the statically linked libraries; every XDK function name in
`config/game.toml` therefore comes from signature or neighbour evidence, never from the image.

The import table lives at `0x001D7340`, the first bytes of `.rdata`: 114 entries × 4 bytes =
`0x1C8` bytes, ending at `0x001D7507`. Entries are stored as `ordinal | 0x80000000` (the first byte
sequence is `e2 00 00 80 80 00 00 80 2d 01 00 80 …` = ordinals 226, 128, 301, …), i.e. the XBE
loader patches each slot with the kernel function pointer at boot. The order is the linker's import
order, not ordinal order — the first entries are 226, 128, 301, 190, 289, 233, … — so a call site
must be named by resolving the slot, not by assuming ordinal order.

Coverage is complete: `docs/kernel-coverage.md` (generated by `tools/kernel_coverage.py`) shows
114 of 114 imports implemented by the SDK runtime's 275 registered exports, 0 uncovered. The
imports that shape the port:

- video: `AvGetSavedDataAddress`, `AvSendTVEncoderOption`, `AvSetDisplayMode`, `AvSetSavedDataAddress`
- memory/pool: `ExAllocatePool*`, `ExFreePool`, `MmAllocateContiguousMemory*`,
  `MmClaimGpuInstanceMemory`, `MmPersistContiguousMemory`, `NtAllocateVirtualMemory`
- file I/O: `NtCreateFile`, `NtOpenFile`, `NtReadFile`, `NtWriteFile`, `NtQueryInformationFile`,
  `NtQueryDirectoryFile`, `IoCreateDevice`, …
- signing/saves: `XcSHAInit/Update/Final`, `XboxHDKey`, `XboxSignatureKey`,
  `XboxAlternateSignatureKeys`
- relaunch: `LaunchDataPage`, `HalReturnToFirmware`
- timing/threads: `KeQuerySystemTime`, `KeTickCount`, `PsCreateSystemThreadEx`,
  `KeDelayExecutionThread`, `NtWaitForSingleObject`

`.rdata` continues right after the thunk table with launch/utility-drive metadata: three zero
dwords, a copy of the PE timestamp (`0x3DB6E0E1` = 1035395297 at `0x1D7514`), the values 2 and 0x45,
two pointers to `0x1D8600`, then five `{name, length}` memory-unit file names — `\SaveMeta.xbx` (13),
`\TitleMeta.xbx` (14), `\TitleImage.xbx` (15), `\SaveImage.xbx` (14), `\ContentMeta.xbx` (16) — and
UTF-16 field names starting `Name`, `TitleName` at `0x1D7590`. These are the files the XAPI save
path writes when a memory unit is mounted; no guest code path in this title is known to reach it,
but the strings are the first thing a false-positive `XMountUtilityDrive` match has to explain
(ours is `0x121465`, proven by constants).

## Entry point

`0x0011C8A4`, 0x72 bytes, `retn` at `0x0011C915`. It is the CRT/XAPI process entry, not the game's
`main`:

1. Reads the stack top from `0x10118` and `0x10108`, computes the stack/heap limit and stores it at
   `0x28D138`; sets the TLS/heap word through `0x1D7818 / 0x1D7808 / 0x1D780C / 0x1D7810`.
2. Calls `sub_11E248(0, 0, 0, off_11C830, 0, 0)`, which invokes the kernel thunk at `0x1D73C8`
   (`PsCreateSystemThreadEx`, ordinal 255) with ten arguments and the start routine `sub_11E1B0`.
3. If the returned handle is null, it calls `sub_11DBE1(1, 1, 0)` — and `sub_11DBE1` is the
   "reboot into the default image" path: it checks the boot flag at `[0x10118+8]`; if that is
   `0xFFFE0000` (already booted from the hard disk's default image) it goes straight to
   `HalReturnToFirmware(4)`, otherwise it builds a launch-data block and calls
   `XLaunchNewImageA(NULL, &block)` (`0x120EA2`, see below), i.e. a cold boot.
4. On success it calls `sub_11CE61(handle)` → `NtClose` (ordinal 187) and returns.

So a failed process/thread init on this title does not just exit: it reboots the console into
`D:\default.xbe` (the default image). A host that traps the kernel import without emulating this
path will hang at the entry instead of seeing a clean failure.

## Code named so far

`config/game.toml` carries 19 constant-proven names (D3D8/D3D device entry points, `XInputGetState`
`0x1D1028`, `XInputSetState` `0x1D1094`, `XMountUtilityDrive` `0x121465`, `crt_pow` `0x123934`).
`config/found-crt-xapi.toml` adds seven proven here:

| Name | Address | Section | Identifying evidence |
| --- | --- | --- | --- |
| `_CIacos` | `0x123550` | `.text` | 0x14-byte `sub esp,0Ch / fst / call checker / call body` wrapper, 70 game call sites |
| `crt_acos` | `0x12356D` | `.text` | 0xAE body, `k=[0x3FF00000,0x80000000]`, `fxch`+`fpatan`, `"acos"` string |
| `_CIasin` | `0x12C234` | `.text` | 0x14-byte wrapper, 9 game call sites |
| `crt_asin` | `0x12C251` | `.text` | 0xAE body, same `k`, `fpatan` without `fxch`, `"asin"` string |
| `XInputOpen` | `0x1D0DE8` | `XPP` | 0x56 body ending `retn 10h`, reference call cluster 3/4 exact |
| `XInputClose` | `0x1D0E3E` | `XPP` | 0xC `retn 4` wrapper at exactly `XInputOpen+0x56` |
| `XLaunchNewImageA` | `0x120EA2` | `.text` | `retn 8`, `D:\` check, LaunchDataPage + `HalReturnToFirmware(2)` |

The CRT cluster is laid out `_CIacos 0x123550`, 9-byte C-entry stub, `crt_acos 0x12356D`, … ,
`crt_pow 0x123934` (len 0x1C5, exactly the reference length), and the same 0x1D interval repeats
for `_CIasin 0x12C234` → `crt_asin 0x12C251`. In `XPP` the XInput block keeps the sibling ordering:
`XInputOpen` ends exactly where `XInputClose` starts, then the named `XInputGetState` `0x1D1028`
(len 0x6C) and `XInputSetState` `0x1D1094` (len 0x33). `XLaunchNewImageA` is the only guest path
that reaches `HalReturnToFirmware`; the title calls it with `"D:\default.xbe"` (`0x1DD6B0`) right
after logging `"REBOOT : Performing cold boot...\n"` (`0x1DD680`) at `0x96433`.

## Anomalies and port notes

- **CalcSig `qfe=2049 unapproved`** is the only non-standard library stamp (everything else is
  `qfe=1 approved`); the certificate is retail and no library is a debug build.
- **No `.XTLID`**: library export names cannot be recovered from the image; naming is
  signature/neighbour work only (`docs/align-symbols.md` records the method).
- **`DOLBY` is data with an executable flag** and has no library record; it is not recompiled.
- **`.data` is ~73% zero fill** (851,660 vs 227,288 bytes); the runtime must allocate the virtual
  size, not the file size.
- **Entry failure reboots** (`HalReturnToFirmware(4)`, or `XLaunchNewImageA(NULL, …)` when not
  already on `D:\default.xbe`), so entry-time kernel traps look like a re-launch loop from outside.
- **Disc timestamps**: the XBE was built 2002-10-23 and the certificate signed 2002-10-28 (five
  days of submission/signing lag); the media tree still carries 2000-2001-era VSS artifacts.
