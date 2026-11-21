# XDK 5028 render state / texture stage state numbering

**Verdict: the 5028 build numbers render states and texture-stage states exactly as 5849/5558 do.**
`sdk/runtime/gpu/state.h`'s `kRs*` and `kTss*` enums (and the `COMPLEX_STATE(name, rs)` table in
`sdk/runtime/xdk/d3d8.cpp`) apply to this image unchanged. No per-build override table is needed in
`sdk/runtime/xdk/layout.h` — that header holds data offsets (`XDK_CDevice_*`, `XDK_TextureState_Stage`),
not enum values; the numbers the runtime bakes live in `gpu/state.h` and none of them move for 5028.

Evidence below is from `out/bmx5028.exe` (flat PE, guest addresses 1:1), read in the shared IDB.

## What the runtime assumes

| runtime value | where | 5028 image |
| --- | --- | --- |
| `kRsDeferredFirst = 92`, `kRsComplexFirst = 136`, `kRsMax = 166` | `sdk/runtime/gpu/state.h:15,41,72` | 92 / 136 / 166, see §2 |
| `kRsPsTextureModes 136 … kRsDoNotCullUncompressed 165` | `gpu/state.h:42-71` | same order, see §3 |
| `kTssAddressU 0 … kTssTexCoordIndex 28, kTssBorderColor 29, kTssColorKeyColor 30, kTssCount 32` | `gpu/state.h:119-124` | same, see §5 |
| `TextureState_Stage = 32` | `sdk/xdk/5558/layout.toml:43`, `layout.h` key | 32, see §5 |
| deferred/complex array at `kRenderState + rs*4`, texture table at `kTextureState + (stage*32+type)*4`, simple key table at `kSimpleEncode + rs*4` | `sdk/runtime/xdk/d3d8.cpp:80,214,384,832,876,895` | 0x1A8588, 0x1A6338, 0x1E8AD0, see §6 |

## 1. The render state array is one 166-dword array at 0x1A8588

Every library setter stores its value into `0x1A8588 + rs*4`. Base proven by the five setters that are
already named in `config/game.toml`:

| rs | name | setter | store instruction (bytes) |
| --- | --- | --- | --- |
| 138 | FogColor | 0x19A290 | `0x19A2DC  mov dword_1A87B0, ecx` = 0x1A8588+0x228 (`89 0D B0 87 1A 00`) |
| 144 | StencilEnable | 0x19A4B0 | `0x19A533  mov dword_1A87C8, edx` = +0x240 (`89 15 C8 87 1A 00`) |
| 145 | StencilFail | 0x19A540 | `0x19A5AC  mov dword_1A87CC, ecx` = +0x244 (`89 0D CC 87 1A 00`) |
| 147 | CullMode | 0x19A2F0 | `0x19A322  mov dword_1A87D4, ecx` = +0x24C (`89 0D D4 87 1A 00`) |
| 157 | LineWidth | 0x19A620 | `0x19A684  mov dword_1A87FC, ebx` = +0x274 (`89 1D FC 87 1A 00`) |

`from_pseudocode`: `dword_1A87B0 - 138*4 = 0x1A8588`, and every other slot lands on its 5849 index.
The array's last slot is 0x1A8820 (165), the variable after it is 0x1A8824.

The same base is the title's own `D3D_RenderState`: `D3DDevice_SetPixelShader` (0x19BB00) loads
`mov edi, offset dword_1A8588` at 0x19BBF9, and the state-snapshot function `sub_197750` reads
`dword_1A8588[...]` directly.

## 2. The band boundaries are 92 (= 0x5C) and 136 (= 0x88)

Three independent copies of the dispatcher use them:

* `sub_1975C0` @ **0x1975C0** (D3D, state-block applier): `0x1975D6  cmp esi, 5Ch` (`83 FE 5C`),
  `0x197612  cmp esi, 88h` (`81 FE 88 00 00 00`); below 92 it pushes via the simple encode table
  (`mov ecx, off_1E8AD0[esi*4]`, call `sub_19ABE0`), 92..135 it only sets dirty flags
  (`or dword_1A8580, dword_1E88B0[esi*4]`) and writes the slot, ≥136 it calls
  `dword_1A56B0[esi*4]` (`0x197637  ff 14 B5 B0 56 1A 00`).
* `sub_197890` @ **0x197890** (D3D, per-frame state sync): identical three-band structure at
  0x1978F6 / 0x19791B (92) and 0x197933 (136).
* `sub_F24E0` @ **0xF24E0** (.text, the game's own copy of the XDK inline `D3DDevice_SetRenderState`,
  241 call sites): `0xF255F cmp esi, 5Ch`, `0xF2583 cmp esi, 88h`, then a switch over
  0x88..0xA5. It has no case for 166: **kRsMax = 166** (also: `dword_1A56B0[166] == 0`, the only zero
  entry, immediately after the 30-entry 136..165 table).

## 3. The library's own dispatch table 0x1A56B0[136..165]

`dword_1A56B0` (D3D section) is indexed by the render state itself; each entry is the setter called by
`sub_1975C0`/`sub_197890` for that state. The order is exactly `gpu/state.h:42-71`:

| rs | runtime name | image function | slot written | 0x10000+ constants (vs the 5558 reference `k`) |
| --- | --- | --- | --- | --- |
| 136 | PsTextureModes | 0x19ABB0 | 0x1A87A8 | – (writes `[device+0x378]`, dirty 0x4000) |
| 137 | VertexBlend | 0x19AB60 | 0x1A87AC | 0x40328 in 5849; this body builds it via `lea` |
| 138 | FogColor | **0x19A290** | 0x1A87B0 | 0x402A8 ✓ |
| 139 | FillMode | 0x19AAC0 | 0x1A87B4 | 0x8038C ✓ |
| 140 | BackFillMode | 0x19AB10 | 0x1A87B8 | 0x8038C ✓ (via 0x1A87B4 state) |
| 141 | TwoSidedLighting | 0x19AB30 | 0x1A87BC | 0x417C4, 0x8038C ✓ |
| 142 | NormalizeNormals | 0x19A3C0 | 0x1A87C0 | 0x403A4 ✓ |
| 143 | ZEnable | 0x19A410 | 0x1A87C4 | 0x4030C, 0x41D78 ✓; the game's inline path passes `(value == 1)` (0xF2547) |
| 144 | StencilEnable | **0x19A4B0** | 0x1A87C8 | 0x4032C ✓, 0x41D84 ✓ |
| 145 | StencilFail | **0x19A540** | 0x1A87CC | 0x41D84 ✓, 0x40370 ✓ |
| 146 | FrontFace | 0x19A370 | 0x1A87D0 | 0x403A0 |
| 147 | CullMode | **0x19A2F0** | 0x1A87D4 | 0x40308, 0x4039C ✓ (reads FrontFace at 0x1A87D0) |
| 148 | TextureFactor | 0x19A5C0 | 0x1A87D8 | 0x400A60 |
| 149 | ZBias | 0x19A890 | 0x1A87DC | 0x40384, 0x40388 |
| 150 | LogicOp | 0x19AA60 | 0x1A87E0 | 0x417BC, 0x817BC ✓ |
| 151 | EdgeAntiAlias | 0x19A210 | 0x1A87E4 | 0x80320 ✓ |
| 152 | MultiSampleAntiAlias | 0x19A9E0 | 0x1A87E8 | 0x41D7C (built) |
| 153 | MultiSampleMask | 0x19AA20 | 0x1A87EC | 0x41D7C (built) |
| 154 | MultiSampleMode | 0x19A960 | 0x1A87F0 | – |
| 155 | MultiSampleRenderTargetMode | 0x19A9A0 | 0x1A87F4 | – |
| 156 | ShadowFunc | 0x19A250 | 0x1A87F8 | 0x41E6C ✓, 0xFFFFFE00 (built) |
| 157 | LineWidth | **0x19A620** | 0x1A87FC | 0x40380 (as `off_40380`), 0x1FF clamp, 0x964 |
| 158 | SampleAlpha | 0x19AA40 | 0x1A8800 | 0x41D7C (built) |
| 159 | Dxt1NoiseEnable | 0x19A690 | 0x1A8804 | 0x40100, 0x40110 ✓ |
| 160 | YuvEnable | 0x19A710 | 0x1A8808 | – |
| 161 | OcclusionCullEnable | 0x19A750 | 0x1A880C | 0x41D84 ✓ (reads 0x1A87C8/0x1A87CC, the stencil states) |
| 162 | StencilCullEnable | 0x19A7C0 | 0x1A8810 | 0x41D84 ✓ |
| 163 | RopZCmpAlwaysRead | 0x19A830 | 0x1A8814 | – |
| 164 | RopZRead | 0x19A850 | 0x1A8818 | – |
| 165 | DoNotCullUncompressed | 0x19A870 | 0x1A881C | – |

Every "slot written" is `0x1A8588 + rs*4` to the byte. The five entries in **bold** are the names
already in `config/game.toml`; they agree with the table, which is an independent check that those
names were placed correctly. The other 25 setters are unnamed in `config/game.toml` today.

## 4. What the game code actually pushes

`sub_F24E0` (the game's copy of the XDK inline `D3DDevice_SetRenderState`) is called 241 times from
.text. Explicit state immediates at call sites (backwards scan for `mov esi, imm`):

| rs | name | sites |
| --- | --- | --- |
| 0x8F = 143 | ZEnable | 15 (e.g. 0xD5E45, 0xD7D8E, 0xD8F9B) |
| 0x90 = 144 | StencilEnable | 0x0xD8C44 |
| 0x91 = 145 | StencilFail | 0xD8C5D |
| 0x93 = 147 | CullMode | 4 (0xD7351, 0xD7D54, 0x100660, 0x1023A0) |
| 0x95 = 149 | ZBias | 0x1034AB |
| 0x9D = 157 | LineWidth | 0x10BB7C |

Every one of them is a 5849 number. `sub_F24E0` also keeps a shadow cache of the last value per state
(`dword_282320[rs]`, and a per-state "pending" byte `byte_1A61FF[rs]`), so the state index is the key
of title-side data too.

## 5. Texture stage state: base 0x1A6338, 32 dwords per stage, kTss order

`sub_19AE30` @ **0x19AE30** (D3D, deferred texture-stage applier; called from both state syncs with
`type` in eax, `value` in edx, `stage` in ecx) and `sub_F23D0` @ **0xF23D0** (the game's copy of the
inline `D3DDevice_SetTextureStageState`) produce identical arithmetic:

* `0x19AE4F shl ecx, 5` / `0x19AE52 mov dword_1A6338[ecx*4], edx` → **(stage*32 + type)*4**, so
  `TextureState_Stage = 32`. In game code: `0xF2426 shl eax, 5` / `add eax, esi` / `shl eax, 2` /
  `mov dword_2825C8[eax], edi` and the same store to 0x1A6338.
* Type split in both copies is `type < 12` (0xF243A `cmp esi, 0Ch`; 0x19AE30 `cmp eax, 0Ch`), then
  type 12 special-cased, 13..21 through a dirty-flag table, 22..27 through the bump-env helper,
  28/29/30 through dedicated setters.
* Type 12 (ColorOp) writes `0x19AE74 shl ecx, 7` / `0x19AE7E mov dword_1A6368[ecx], edx` — and
  0x1A6368 = 0x1A6338 + 12*4, i.e. the same table at index 12. (The 5558 title has the identical
  type==12 branch at base+12*4: `config/found-data.toml` in the simsbustinout sibling.)
* Type 28 = TexCoordIndex: `0x19AC22 shl eax, 7` / `0x19AC27 mov dword_1A63A8[eax], ebx`;
  0x1A63A8 = base + 28*4.
* Type 29 = BorderColor: `0x19ADC9 shl ecx, 7` / `0x19ADCC mov dword_1A63AC[ecx], edx`;
  0x1A63AC = base + 29*4.
* Type 30 = ColorKeyColor: `0x19AE15 shl ecx, 7` / `0x19AE18 mov dword_1A63B0[ecx], edx`;
  0x1A63B0 = base + 30*4.

So `kTssAddressU 0 … kTssColorKeyColor 30, kTssCount 32` and the runtime's
`W32(kTextureState + (stage*kStageStates + type)*4, v)` are exact for this image; so are the fixed
indices the runtime's special HLEs write (`kTssTexCoordIndex 28`, `kTssBorderColor 29`,
`kTssColorKeyColor 30`, d3d8.cpp:876-895).

## 6. Simple states (< 92) are token-encoded, not index-encoded

For `rs < 92` the title pushes a `(method, value)` pair into the push buffer; the method comes from the
title's own encoder table `off_1E8AD0` (D3D section, 92 dwords, dumped):

```
[0..] 0x40260 0x40264 0x40268 0x4026C 0x40270 0x40274 0x40278 0x4027C 0x40288 0x4028C
      0x40A60 … 0x40ADC  0x417F8 0x41E20 … 0x41E60 0x41D90 0x41E74 0x41E78
      0x40354 0x4033C 0x40304 0x40300 0x40340 … 0x40388 0x40330 0x40334 0x40338 0x41D78 0x4147C
```

The runtime reads that same table at run time (`d3d8.cpp:832`, `kSimpleEncode + rs*4`), so the
index→method mapping is build-independent by construction; the method space is the one `state.h`'s
`kM*` enum describes (0x260 PS combiner keys, 0x300-0x390 D3D8 keys). Method tokens in the table match
the 5558 reference constants exactly where the 5558 signature sets list a 0x40000-series key.

## 7. Data addresses this lane depends on (for `config/game.toml` / `[data]` — see the warning)

| symbol | value in this image | proof |
| --- | --- | --- |
| `D3D_RenderState` | **0x1A8588** | §1; `D3DDevice_SetPixelShader` 0x19BBF9 `mov edi, offset dword_1A8588` |
| `D3D_DeferredTextureState` | **0x1A6338** | §5 |
| `D3D_SimpleRenderStateEncode` | **0x1E8AD0** | `mov ecx, off_1E8AD0[rs*4]` at 0x1975FB / 0x197920 / 0xF256B |
| `D3D_DirtyFlags` | **0x1A8580** | `or dword_1A8580, imm` after every deferred-state change (e.g. 0x197626, 0xF2592) |
| `D3D_Device` (static CDevice) | **0x1A6540** | `0x199A43 mov dword_1A8578, offset dword_1A6540` |
| `D3D_pDevice` (pointer slot) | **0x1A8578** | same instruction; every access is `mov esi, dword_1A8578` then `[esi]`/`[esi+4]` |
| `D3D_Streams`, `D3D_IndexData` | not this doc's scope | D3DCore lane |

**Warning (boot-relevant).** `config/game.toml` still has every `[data]` row at 0, and
`D3DDevice_SetRenderStateNotInline`, `D3DDevice_SetRenderState_Simple` and
`D3DDevice_SetTextureStageStateNotInline` at 0, because this build inlines the first and third into the
game code (`sub_F24E0`, `sub_F23D0`) and the 5028 `signatures.toml` data anchors resolve `in =` one of
those functions. `d3d8.cpp:514` `XDK_REQUIRE`s `D3D_DeferredTextureState`, `D3D_RenderState`,
`D3D_Streams` and `D3D_SimpleRenderStateEncode`, so with those rows at 0 the host aborts at the first
D3D call ("… is unknown for this image"); `SYM(D3D_Device)` at 0 also mis-points the viewport/push
mirrors. The `[data]` rows above must be filled (0x1A8588, 0x1A6338, 0x1E8AD0, 0x1A8580, 0x1A6540,
0x1A8578) by the config owner. Note that `D3D_Device` here is the *static device*, 0x1A6540, not the
pointer slot the 5849-style `in=D3DDevice_SetRenderState_Simple, insn=0 disp` anchor would take
(0x19ABE0's first instruction references `dword_1A6540`, which is the right value — but that function
is not currently named, so the anchor cannot resolve).

## 8. Consequences

* No `layout.h` override table, no `sdk/xdk/5028/layout.toml` render-state entry beyond
  `TextureState_Stage = 32` (which is already 32 in `state.h`).
* `gpu::State::rs`, `gpu::kRs*`, `kTss*`, `SPIR-V`/D3D12 state translation all carry over unchanged.
* `COMPLEX_STATE(name, rs)` in `sdk/runtime/xdk/d3d8.cpp` needs no change.
* The 25 unnamed setters listed in §3 can be added to `config/game.toml` verbatim from the table.

## Appendix — D3DX section survey (0x12CC80..0x149A00)

Relevant because `config/found-d3dx.toml` lands empty: **the host replaces nothing in D3DX**
(`grep -rin d3dx sdk/runtime sdk/xdk src cmake tools` → 0 hits; no D3DX row in `config/game.toml`).
All D3DX code is recompiled from the section (`[xbe] code_sections` includes `"D3DX"`) and runs as guest
code, so it needs no name for HLE or for `XDK_REQUIRE`.

Inventory from the shared IDB:

* 418 functions, section 118,144 bytes (0x1CD80); IDA code 105,950 bytes (0x19DDE), the remaining
  12,194 bytes are the error/message string tables at 0x146BC1..0x1499FF (240 strings).
* clusters: libjpeg 6a (`"6a  7-Feb-96"`, `"Copyright (C) 1996, Thomas G. Lane"` at 0x1474BC/0x1474CC),
  libpng, zlib, the D3DX texture-creation glue, and x87 matrix/vector math (10 float-heavy functions
  > 0x200 bytes: 0x12ED30, 0x12F3E6, 0x13153F, 0x131A17, 0x132A32, 0x143A89, …; largest function
  0x1458F0, 3539 bytes).
* only 3 functions are reached from game `.text`, 15 call sites total:
  * 0x146983 (0x23E) — HRESULT→`"D3DERR_*/D3DXERR_*"` string, 12 callers (0x95DCA … 0x10909A);
    D3DXGetErrorString8-shaped.
  * 0x133C16 (0x39C, 0x434-byte frame) — texture create/load path, callers 0x109084 (`sub_108F90`)
    and 0x117A2B (`sub_117A00`); calls D3D library bodies 0x1970A0 / 0x197190 / 0x1973B0.
  * 0x13437D (0x28, 4 stack args) — default-argument wrapper that pushes 14 constants and calls
    0x133FB2; caller 0x108FF3 (`sub_108F90`).
* 53 more xrefs come from `.rdata` tables at 0x1D.... (error-manager / callback records), not calls.
