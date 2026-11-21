# XDK names by neighbour-order alignment

Written by `tools/align_symbols.py` (run from the repo root, no arguments); rerun it rather than
editing this file. It writes `config/found-align.toml` with the names below that the image proves,
and lists every other library target name here with its ranked candidates and what failed.

## Result

| Section | Target names | Already anchors | Aligned here | Emitted | Not emitted |
| --- | ---: | ---: | ---: | ---: | ---: |
| D3D | 105 | 15 | 90 | 10 | 80 |
| DSOUND | 77 | 0 | 77 | 0 | 77 |
| XPP | 5 | 2 | 3 | 0 | 3 |
| XGRPH | 0 | 0 | 0 | 0 | 0 |
| XMV | 0 | 0 | 0 | 0 | 0 |
| all | 187 | 17 | 170 | 10 | 160 |

- **10 names emitted** to `config/found-align.toml`, out of the 170 library-section
  target names that `config/game.toml` did not already name (19 names were non-zero there at this run, 17 of them in D3D, DSOUND, XPP, XGRPH and XMV).
- **Decoder self-check:** 187 of 187 signed reference target functions re-measured from `out/bmx-ref.exe` come out exactly as `config/ref/5028-signed.toml` records them (len, ret, regs, k, calls).
- **Held-out anchors:** each of the 17 library anchors was removed in turn and placed by the others: 3 re-emitted at their proven address, **0 emitted at a wrong address**, 14 not emitted (details under *Held-out anchors*).
- **Independent cross-check:** other agents' `config/found-*.toml` files (read for this report only, never as input) name 0 of the emitted names; 0 agree, **0 disagree**. 10 emitted names appear in no other file.
- **Larger truth set:** the same hold-out over the union of `config/game.toml` and those files (19 library names): 5 re-emitted correctly, **0 wrongly** (details under *Validation against the other agents' results*).

## Inputs

| Input | Used for |
| --- | --- |
| `config/game.toml` | the anchors (every non-zero `[symbols]` entry), the XBE path, its code sections |
| `assets/default.xbe` | the section table (`out/game.exe` is a flat image and has lost it); the tool checks every section's bytes against `out/game.exe` |
| `out/game.exe` | the target bytes |
| `generated/game/x86_func_mapping.cpp` | the target function inventory: the recompiler's own `X86FuncMappings` table |
| `out/bmx-ref.exe` | the reference bytes and its function starts (its exports) |
| `docs/symbol-targets.json` | the target names and their reference addresses |
| `sdk/xdk/5028/signatures.toml`, `config/ref/5028-signed.toml` | each name's ret, regs, len, calls and k in two independent builds |

**Inventory used.** The recompiler's table lists 7077 starts. In the 5 library sections the tool adds the starts the SDK signer's own start rule finds there that the recompiler did not list (16-aligned code right after a `ret`, `jmp`, `int3` or `nop` that no conditional or short jump targets; these are functions reached only through another function's jump table), and drops starts that are not call targets and lie inside the extent of the start before them (mid-function entries from pointer seeding):

| Section | Range | Recompiler starts | Added | Dropped as interior | Aligned |
| --- | --- | ---: | ---: | ---: | ---: |
| D3D | 0x195E60-0x1A9480 | 262 | 13 | 34 | 241 |
| DSOUND | 0x149A00-0x154E84 | 414 | 1 | 0 | 415 |
| XPP | 0x1CFB40-0x1D7324 | 226 | 1 | 0 | 227 |
| XGRPH | 0x1A9480-0x1CFB28 | 627 | 31 | 46 | 612 |
| XMV | 0x16DFA0-0x195E54 | 182 | 3 | 17 | 168 |

## How the invariants are measured

`ret`, `regs`, `len`, `calls` and `k` are computed for every candidate by the tool itself, with a standard-library x86 decoder that reproduces what `sdk/tools/symbols/main.cpp` reads through Zydis in sign mode:

- **len** is the signer's `ExtentBefore`: code reachable from the start, following conditional and unconditional relative branches but not calls, stopping at `ret`/`int3`/`hlt`, bounded by the next known start. Known starts are the signer's: every rel32 call target of a linear sweep of the code sections, plus the anchors.
- **ret** is the set of stack bytes the reachable `ret`/`retn imm16` instructions pop; an empty set means the function leaves by jump.
- **regs** is the signer's `Trace`: a path-sensitive walk that records a general register (eax ecx edx ebx ebp esi edi) when an instruction reads it, explicitly or as a hidden operand (`cdq`, `rep movs`, `mul`, ...), before every path to that instruction has written it. A call writes eax, ecx and edx; `xor r,r`/`sub r,r`/`sbb r,r` and `push r` read nothing. **regs is measured, not dropped.**
- **calls** is the number of rel32 call and jump targets that leave the function's extent.
- **k** is the signer's constant list. Only its *stable* part is compared: constants ≥ 0x10000 (NV2A push-buffer method headers, flag masks, HRESULTs, floats). Smaller ones are mostly structure offsets, which move between XDK builds, so the target and the reference build cannot be assumed to share them.

Proof that the decoder measures what the signer measures: re-measuring the 187 signed reference target functions from `out/bmx-ref.exe` reproduces 187 of them field for field. The reference side has no XBE in this repository, so its sections are rebuilt from the data (`.text` up to the first library target, code up to the end of the last export); that reproduces the signer's sweep and the check above.

## Link order is preserved within an object, not across a section

The premise of neighbour-order alignment is that both images link the same library in the same order. Across XDK builds that holds for runs of functions but not necessarily for a whole section: whole blocks (object files) can sit in a different order in the target image. Anchors per section, in target order, with their rank in reference order (a break count above zero is that reordering, measured on this image):

- **D3D** (15 anchors; 8 of 14 target-order neighbours are not neighbours in reference): `1 0 10 11 8 9 12 13 2 3 6 7 4 5 14`
- **DSOUND**: no anchor.
- **XPP** (2 anchors; 0 of 1 target-order neighbours are not neighbours in reference): `0 1`
- **XGRPH**: no anchor.
- **XMV**: no anchor.

A single monotone alignment of a whole section is therefore unsafe. The tool aligns each name only inside the bracket its own nearest anchors give it, and classifies that bracket (next section).

## Algorithm

1. **Sequences.** Reference: the reference functions in address order (the target names, plus the unnamed functions between them as spacers, so the alignment knows what separates two names). Target: the inventory above, in address order. Anchors are taken out of both sequences: they are the pins.
2. **Bracket.** For a name, take the anchor nearest below it and nearest above it in reference order (same section). The kinds:
   - *tight*: both exist, they are in the same order in the target, no other anchor lies between them in the target, and the two stretches they enclose differ in byte size by at most 3x;
   - *loose*: same order, but another anchor lies between them in the target (a moved block) or the stretches differ grossly in size, so the target stretch holds code from elsewhere;
   - *inverted*: the two anchors are in opposite order in the target (the name sits between two moved blocks); *forward*/*backward*: an anchor on one side only; *unanchored*: no anchor in the section.
   Inverted, one-sided and unanchored names are still aligned (inverted: the stretch after the lower anchor followed by the stretch before the upper one; one-sided: from the anchor to the next anchor or section edge; unanchored: the whole section) so they get candidates, but they are never emitted.
3. **Alignment.** Needleman-Wunsch over the bracket: maximise the summed pair score of a monotone, one-to-one pairing, where leaving either side unpaired costs nothing, so only positive pairings are made and both missing and extra functions are absorbed. A pair whose `ret` differs cannot be made.
4. **Lead.** Forward and backward score tables give, for each name, the best total with the name paired to each candidate and with it unpaired (max-marginals). The lead is the best of those minus the runner-up: how much worse the best alignment is that does not put the name where it was put.
5. **Emission.** A name is written only when every one of these holds:
   - the bracket is tight or loose (two proven anchors, in agreeing order);
   - `ret` equal (required), `regs` equal (required), `calls` within ±1 (required);
   - when the reference builds agree on stable constants, the candidate shares at least one;
   - length within the band, or a *distinctive* shared stable constant stands in for it (one that at most 2 target functions in the section contain);
   - alignment lead ≥ 2;
   - exclusive in the bracket: every other target function in the bracket that itself passes the required checks scores at least 1.5 lower on the pair score alone (so identical-looking functions are never told apart by position alone);
   - in a loose bracket, additionally: length within the band, and the same exclusivity over the whole section;
   - no other name chose the same address.

## Pair score, bands and why

| Term | Value |
| --- | --- |
| ret differs | pairing not allowed |
| regs equal / differ | +2 / -4 |
| len exact | +3 |
| len within band | +0.5 … +2.5, falling linearly to the band edge |
| len outside band | −0.5 … −3, growing with the excess |
| calls equal / ±1 / further | +1 / 0 / −1 per extra call |
| stable constant: distinctive shared / shared / reference has some, candidate none | +3 / +1.5 / -1.5 |

**Length band: |len − reference| ≤ max(8 bytes, 12% of the reference length)**, the reference length being whichever of len_sdk/len_ref is closer. Measured on the anchors (functions proven by other means, so the measurement is not circular), target against reference:

| Anchor | Section | len target | len 5028/reference | Δ | ret | regs | calls Δ |
| --- | --- | ---: | ---: | ---: | --- | --- | ---: |
| `D3DDevice_SetTexture` | D3D | 436 | 420 | +16 | = | = | 0 |
| `D3D_InternalRelease` | D3D | 89 | 98 | -9 | ≠ | ≠ | 0 |
| `D3DDevice_SetStreamSource` | D3D | 140 | 140 | +0 | = | = | 0 |
| `D3DDevice_SetShaderConstantMode` | D3D | 281 | 280 | +1 | ≠ | ≠ | 0 |
| `D3DDevice_CreateVertexShader` | D3D | 324 | 318 | +6 | = | = | 0 |
| `D3DDevice_SetVertexShaderConstantNotInlineFast` | D3D | 208 | 208 | +0 | = | = | 0 |
| `D3DDevice_DrawVertices` | D3D | 209 | 148 | +61 | ≠ | ≠ | 0 |
| `D3DDevice_DrawIndexedVertices` | D3D | 717 | 599 | +118 | = | = | 0 |
| `D3DDevice_SetRenderState_FogColor` | D3D | 86 | 77 | +9 | = | = | 0 |
| `D3DDevice_SetRenderState_CullMode` | D3D | 113 | 104 | +9 | = | = | 0 |
| `D3DDevice_SetRenderState_StencilEnable` | D3D | 141 | 132 | +9 | = | = | 0 |
| `D3DDevice_SetRenderState_StencilFail` | D3D | 118 | 109 | +9 | = | = | 0 |
| `D3DDevice_SetRenderState_LineWidth` | D3D | 110 | 101 | +9 | = | = | 0 |
| `D3DDevice_SetTextureState_TexCoordIndex` | D3D | 270 | 261 | +9 | = | = | 0 |
| `D3DDevice_SetPixelShader` | D3D | 503 | 499 | +4 | ≠ | ≠ | 0 |
| `XInputGetState` | XPP | 108 | 115 | -7 | = | = | 0 |
| `XInputSetState` | XPP | 51 | 51 | +0 | = | = | 0 |

Over these 17 anchors: ret equal 13/17, regs equal 13/17, calls equal 17/17 and within ±1 17/17, length identical 3/17 and within the band 15/17 (88%).

Between the two reference builds (5028 against reference), over the library target names both sign: ret equal 187/187, regs 187/187, len 0/0, calls 0/0.

- **ret and regs are required.** ret held for 13/17 anchors and 187/187 reference pairs, regs for 13/17 and 187/187. A mismatch means a different calling convention, which is exactly the failure that corrupts the port.
- **calls within ±1 is required**: it held for 17/17 anchors, and the reference builds agree on 0/0 names.
- **Length is corroboration, not proof.** the target's code drifts from the reference build wherever a function was rewritten between the builds (the table above shows how far on this title's anchors), so the band keeps the anchors' usual drift, and a length outside it is not disqualifying when a distinctive hardware constant (the NV2A method the function writes) carries the identity instead. When the reference has no stable constant, the length must be inside the band.
- **Stable constants** (NV2A methods, flags, HRESULTs) are hardware and ABI identities; a candidate that shares none of the constants both reference builds agree on is not emitted.
- **Lead ≥ 2** is the weight of one agreeing required invariant (regs): any alignment that places the name elsewhere, or nowhere, must lose at least that much evidence, not a rounding amount of length closeness.
- **Exclusivity ≥ 1.5** is one shared-constant bonus: the candidate must out-score every credible alternative by real evidence, not by a length difference of a few bytes. Order alone does not prove which of several identical-looking functions is which.
- **Size ratio ≤ 3**: an object's code changes by tens of percent between XDK versions, not by multiples; a bracket whose two stretches differ by more holds code from elsewhere.

## Emitted names

### `D3DDevice_SetPalette` = 0x196A80

- **Bracket (loose):** `D3DDevice_SetTexture` (0x1968C0; reference 0x2471C0) … `D3DDevice_SetRenderState_FogColor` (0x19A290; reference 0x249EA0).
- **Reference:** reference 0x2473A0; ret 8, regs -, len 141, calls 2; stable k 0x41B20 0x80000 0xFFF80000.
- **Target 0x196A80:** ret 8, regs -, len 150, calls 2.
- **Invariants held:** ret, regs, len +9 (band ±17), calls, distinctive k 0x41B20 0x80000 0xFFF80000.
- **Alignment:** score 7.44, lead 7.43; after anchor `D3DDevice_SetTexture` = 0x1968C0, before `D3DDevice_SetIndices` = 0x196B20.
- **Exclusivity:** best credible rival in the bracket none; in the section none.

### `D3DDevice_SetScreenSpaceOffset` = 0x197190

- **Bracket (loose):** `D3DDevice_SetTexture` (0x1968C0; reference 0x2471C0) … `D3DDevice_SetRenderState_FogColor` (0x19A290; reference 0x249EA0).
- **Reference:** reference 0x2480F0; ret 8, regs -, len 73, calls 3.
- **Target 0x197190:** ret 8, regs -, len 72, calls 2.
- **Invariants held:** ret, regs, len -1 (band ±9), calls ±1.
- **Alignment:** score 4.27, lead 2.39; after `sub_00247630` = 0x196C60, before `sub_00248260` = 0x1973B0.
- **Exclusivity:** best credible rival in the bracket none; in the section none.

### `D3DDevice_Swap` = 0x1983B0

- **Bracket (loose):** `D3DDevice_SetTexture` (0x1968C0; reference 0x2471C0) … `D3DDevice_SetRenderState_FogColor` (0x19A290; reference 0x249EA0).
- **Reference:** reference 0x2495F0; ret 4, regs -, len 229, calls 9.
- **Target 0x1983B0:** ret 4, regs -, len 219, calls 9.
- **Invariants held:** ret, regs, len -10 (band ±27), calls.
- **Alignment:** score 4.77, lead 4.77; after `sub_002495B0` = 0x198370, before `sub_002497F0` = 0x198490.
- **Exclusivity:** best credible rival in the bracket none; in the section none.

### `D3DDevice_SetVertexShader` = 0x1992A0

- **Bracket (loose):** `D3DDevice_SetShaderConstantMode` (0x198C70; reference 0x24C180) … `D3DDevice_DrawVertices` (0x199E60; reference 0x24DC90).
- **Reference:** reference 0x24C3F0; ret 4, regs -, len 355, calls 7; stable k 0x4194C 0x41950 0x4195C 0x41960 0x41E94 0x41EA0 0x81E94.
- **Target 0x1992A0:** ret 4, regs -, len 346, calls 7.
- **Invariants held:** ret, regs, len -9 (band ±43), calls, distinctive k 0x4194C 0x41950 0x4195C 0x41960 0x41E94 0x41EA0 0x81E94.
- **Alignment:** score 8.08, lead 7.58; after anchor `D3DDevice_SetShaderConstantMode` = 0x198C70, before `sub_0024D0A0` = 0x1995E0.
- **Exclusivity:** best credible rival in the bracket none; in the section none.

### `D3DDevice_SetVertexShaderConstant1` = 0x199400

- **Bracket (tight):** `D3DDevice_CreateVertexShader` (0x199030; reference 0x24B8B0) … `D3DDevice_SetVertexShaderConstantNotInlineFast` (0x199510; reference 0x24BB70).
- **Reference:** reference 0x24BA10; ret 0, regs ecx,edx, len 95, calls 1; stable k 0x41EA4 0x100B80.
- **Target 0x199400:** ret 0, regs ecx,edx, len 95, calls 1.
- **Invariants held:** ret, regs, len exact, calls, distinctive k 0x41EA4 0x100B80.
- **Alignment:** score 9.00, lead 5.01; after anchor `D3DDevice_CreateVertexShader` = 0x199030, before `D3DDevice_SetVertexShaderConstant4` = 0x199460.
- **Exclusivity:** best credible rival in the bracket none; in the section none.

### `D3DDevice_SetVertexShaderConstant4` = 0x199460

- **Bracket (tight):** `D3DDevice_CreateVertexShader` (0x199030; reference 0x24B8B0) … `D3DDevice_SetVertexShaderConstantNotInlineFast` (0x199510; reference 0x24BB70).
- **Reference:** reference 0x24BAC0; ret 0, regs ecx,edx, len 162, calls 1; stable k 0x41EA4.
- **Target 0x199460:** ret 0, regs ecx,edx, len 162, calls 1.
- **Invariants held:** ret, regs, len exact, calls, k 0x41EA4.
- **Alignment:** score 7.50, lead 6.00; after `D3DDevice_SetVertexShaderConstant1` = 0x199400, before anchor `D3DDevice_SetVertexShaderConstantNotInlineFast` = 0x199510.
- **Exclusivity:** best credible rival in the bracket none; in the section none.

### `D3DDevice_SetRenderState_Dxt1NoiseEnable` = 0x19A690

- **Bracket (tight):** `D3DDevice_SetRenderState_LineWidth` (0x19A620; reference 0x24A040) … `D3DDevice_SetTextureState_TexCoordIndex` (0x19AC10; reference 0x24A390).
- **Reference:** reference 0x24A0B0; ret 4, regs -, len 119, calls 1; stable k 0x40100 0x40110.
- **Target 0x19A690:** ret 4, regs -, len 128, calls 1.
- **Invariants held:** ret, regs, len +9 (band ±14), calls, k 0x40100 0x40110.
- **Alignment:** score 5.74, lead 3.42; after anchor `D3DDevice_SetRenderState_LineWidth` = 0x19A620, before `sub_0024A130` = 0x19A7C0.
- **Exclusivity:** best credible rival in the bracket none; in the section none.

### `D3DDevice_SetRenderState_LogicOp` = 0x19AA60

- **Bracket (tight):** `D3DDevice_SetRenderState_LineWidth` (0x19A620; reference 0x24A040) … `D3DDevice_SetTextureState_TexCoordIndex` (0x19AC10; reference 0x24A390).
- **Reference:** reference 0x24A1B0; ret 4, regs -, len 82, calls 1; stable k 0x417BC 0x817BC.
- **Target 0x19AA60:** ret 4, regs -, len 91, calls 1.
- **Invariants held:** ret, regs, len +9 (band ±10), calls, distinctive k 0x417BC 0x817BC.
- **Alignment:** score 6.67, lead 6.63; after `sub_0024A130` = 0x19A7C0, before `D3DDevice_SetRenderState_BackFillMode` = 0x19AAC0.
- **Exclusivity:** best credible rival in the bracket none; in the section none.

### `D3DDevice_SetRenderState_BackFillMode` = 0x19AAC0

- **Bracket (tight):** `D3DDevice_SetRenderState_LineWidth` (0x19A620; reference 0x24A040) … `D3DDevice_SetTextureState_TexCoordIndex` (0x19AC10; reference 0x24A390).
- **Reference:** reference 0x24A260; ret 4, regs -, len 81, calls 1; stable k 0x8038C.
- **Target 0x19AAC0:** ret 4, regs -, len 77, calls 1.
- **Invariants held:** ret, regs, len -4 (band ±10), calls, distinctive k 0x8038C.
- **Alignment:** score 7.68, lead 2.28; after `D3DDevice_SetRenderState_LogicOp` = 0x19AA60, before `D3DDevice_SetRenderState_VertexBlend` = 0x19AB60.
- **Exclusivity:** best credible rival in the bracket none; in the section none.

### `D3DDevice_SetRenderState_VertexBlend` = 0x19AB60

- **Bracket (tight):** `D3DDevice_SetRenderState_LineWidth` (0x19A620; reference 0x24A040) … `D3DDevice_SetTextureState_TexCoordIndex` (0x19AC10; reference 0x24A390).
- **Reference:** reference 0x24A340; ret 4, regs -, len 65, calls 1; stable k 0x40328.
- **Target 0x19AB60:** ret 4, regs -, len 74, calls 1.
- **Invariants held:** ret, regs, calls, distinctive k 0x40328.
- **Alignment:** score 5.38, lead 5.10; after `D3DDevice_SetRenderState_BackFillMode` = 0x19AAC0, before anchor `D3DDevice_SetTextureState_TexCoordIndex` = 0x19AC10.
- **Exclusivity:** best credible rival in the bracket none; in the section none.

## Rejections

First rule each rejected name fails, in the order the rules are checked:

| Reason | D3D | DSOUND | XPP | XGRPH | XMV | all |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| no anchor in the section | 0 | 77 | 0 | 0 | 0 | 77 |
| nearest anchors inverted in the target | 35 | 0 | 0 | 0 | 0 | 35 |
| alignment leaves it unmatched | 28 | 0 | 0 | 0 | 0 | 28 |
| anchored on one side only | 8 | 0 | 3 | 0 | 0 | 11 |
| loose bracket: length or section exclusivity | 6 | 0 | 0 | 0 | 0 | 6 |
| reference constants missing | 1 | 0 | 0 | 0 | 0 | 1 |
| length outside band, no distinctive constant | 1 | 0 | 0 | 0 | 0 | 1 |
| alignment ambiguous | 1 | 0 | 0 | 0 | 0 | 1 |

Every check the alignment's own candidate fails, counted over the rejected names that have one (a name can fail several):

| Check | Failed |
| --- | ---: |
| (rejected names with a candidate) | 34 |
| regs differ | 0 |
| calls outside ±1 | 0 |
| shares no reference constant | 1 |
| length outside band | 10 |
| length outside band, no distinctive constant | 3 |
| alignment lead too small | 5 |
| not exclusive in bracket | 15 |
| not bracketed by two anchors | 25 |
| ret differs | 0 (a pairing with another ret is never made) |

## Candidates not emitted

### Strongest leads (23)

Names whose pick passes every invariant (ret, regs, calls, constants and the length band) and is held back only by position or ambiguity. They are where static RE pays off first; they are still not proof (the next table shows each one's competitors).

| Name | Pick | Score | Held back because |
| --- | --- | ---: | --- |
| `CDirectSoundStream_AddRef` | 0x14A2F8 | 7.5 | no proven anchor in this section; not exclusive in its bracket: 0x14A006 also passes, scoring 7.50 against 7.50 |
| `CDirectSoundStream_Release` | 0x14A33F | 7.5 | no proven anchor in this section; not exclusive in its bracket: 0x14A0E8 also passes, scoring 6.79 against 7.50 |
| `CDirectSoundStream_GetInfo` | 0x14A38D | 7.5 | no proven anchor in this section |
| `CDirectSoundStream_Discontinuity` | 0x14A3F4 | 7.5 | no proven anchor in this section; not exclusive in its bracket: 0x14A33F also passes, scoring 6.78 against 7.50 |
| `CDirectSoundStream_Flush` | 0x14A441 | 7.5 | no proven anchor in this section; not exclusive in its bracket: 0x14A04D also passes, scoring 6.78 against 7.50 |
| `CDirectSoundStream_GetStatus` | 0x14A48C | 7.5 | no proven anchor in this section; not exclusive in its bracket: 0x14A190 also passes, scoring 7.50 against 7.50 |
| `CDirectSoundStream_Process` | 0x14A4DD | 7.5 | no proven anchor in this section |
| `CDirectSoundStream_FlushEx` | 0x14A5A5 | 7.5 | no proven anchor in this section |
| `D3DDevice_SetTextureState_BumpEnv` | 0x19AD20 | 7.0 | its nearest anchors are in opposite order in the target (a moved block) |
| `D3DDevice_SetRenderState_ZEnable` | 0x19A410 | 7.0 | its nearest anchors are in opposite order in the target (a moved block) |
| `D3DDevice_CopyRects` | 0x196360 | 6.0 | its nearest anchors are in opposite order in the target (a moved block) |
| `IDirectSoundBuffer_Release` | 0x149B96 | 6.0 | no proven anchor in this section; not exclusive in its bracket: 0x149B80 also passes, scoring 6.00 against 6.00 |
| `IDirectSound_SynchPlayback` | 0x14A8D9 | 6.0 | no proven anchor in this section; not exclusive in its bracket: 0x14A985 also passes, scoring 6.00 against 6.00 |
| `IDirectSoundBuffer_Stop` | 0x14A985 | 6.0 | no proven anchor in this section; not exclusive in its bracket: 0x14A8D9 also passes, scoring 6.00 against 6.00 |
| `DirectSoundDoWork` | 0x14AA45 | 6.0 | no proven anchor in this section; not exclusive in its bracket: 0x149BAC also passes, scoring 5.25 against 6.00 |
| `IDirectSoundBuffer_SetBufferData` | 0x14B25D | 6.0 | no proven anchor in this section; not exclusive in its bracket: 0x14A9C1 also passes, scoring 6.00 against 6.00 |
| `DirectSoundCreate` | 0x14B73D | 6.0 | no proven anchor in this section |
| `DirectSoundCreateBuffer` | 0x14B784 | 6.0 | no proven anchor in this section; ambiguous alignment: lead 1.58 < 2.0 |
| `XInputOpen` | 0x1D0DE8 | 6.0 | anchored on one side only: no anchor below it in reference order |
| `XInputClose` | 0x1D0E3E | 6.0 | anchored on one side only: no anchor below it in reference order; not exclusive in its bracket: 0x1D065D also passes, scoring 6.00 against 6.00 |
| `D3DDevice_DeletePixelShader` | 0x19AA20 | 4.5 | ambiguous alignment: lead 1.50 < 2.0; not exclusive in its bracket: 0x19AA40 also passes, scoring 4.50 against 4.50; loose bracket and not exclusive in D3D: 0x19AA40 also passes, scoring 4.50 against 4.50 |
| `D3DDevice_SetRenderState_TextureFactor` | 0x19A5C0 | 3.9 | loose bracket and not exclusive in D3D: 0x196250 also passes, scoring 4.68 against 3.85 |
| `D3DDevice_SetSoftDisplayFilter` | 0x196250 | 3.7 | its nearest anchors are in opposite order in the target (a moved block); ambiguous alignment: lead 0.67 < 2.0; not exclusive in its bracket: 0x1973B0 also passes, scoring 3.68 against 3.68 |

### All, by section

Ranked within each section by the best pair score any candidate reaches, so the most promising names for static RE come first. *Pick* is the alignment's choice in the name's bracket (score, lead, failed checks); *Others* are the best-scoring functions anywhere in the section with the same `ret`. An address already held by an anchor or an emitted name is marked `= Name`. A pick or an alternative is a lead for a human, **not** evidence: no row here passed the emission rule.

#### D3D (80)

| Name | reference | Reference | Bracket | Pick | Others | Why not emitted |
| --- | --- | --- | --- | --- | --- | --- |
| `D3DDevice_Clear` | 0x248570 | ret 24, regs -, len 927, calls 10 | loose D3DDevice_SetTexture … D3DDevice_SetRenderState_FogColor | unmatched | 0x1995F0 7.9 (none) | the alignment leaves it unmatched |
| `D3D_SetFence` | 0x24D240 | ret 4, regs -, len 184, calls 2 | loose D3DDevice_SetShaderConstantMode … D3DDevice_DrawVertices | unmatched | 0x19BDB0 7.5 (none); 0x198560 2.9 (k); 0x19A890 -0.6 (calls ±3, k) | the alignment leaves it unmatched |
| `D3DDevice_SetTextureState_BumpEnv` | 0x24A4A0 | ret 12, regs -, len 99, calls 1 | inverted D3DDevice_SetTextureState_TexCoordIndex … D3DDevice_SetRenderState_StencilEnable | 0x19AD20 score 7.0, lead 7.0; fails: none | 0x1A0360 -0.9 (len +22, k); 0x1971E0 -1.0 (len -24, k); 0x197170 -1.5 (len -74, k) | its nearest anchors are in opposite order in the target (a moved block) |
| `D3DDevice_SetRenderState_ZEnable` | 0x24AEC0 | ret 4, regs -, len 143, calls 6 | inverted D3DDevice_SetTextureState_TexCoordIndex … D3DDevice_SetRenderState_StencilEnable | 0x19A410 score 7.0, lead 7.0; fails: none | 0x19A890 -2.4 (len +59, k); 0x1975C0 -2.5 (len +256, k); 0x1992A0 = `D3DDevice_SetVertexShader` -2.5 (len +203, k) | its nearest anchors are in opposite order in the target (a moved block) |
| `D3DDevice_CopyRects` | 0x2467D0 | ret 20, regs -, len 803, calls 6 | inverted D3D_InternalRelease … D3DDevice_SetTexture | 0x196360 score 6.0, lead 6.0; fails: none | 0x199CE0 -3.5 (len -433, calls ±2, k); 0x19F539 -12.5 (regs, len -709, calls ±5, k); 0x19E9B0 -13.5 (regs, len -464, calls ±6, k) | its nearest anchors are in opposite order in the target (a moved block) |
| `D3DDevice_SetRenderState_PSTextureModes` | 0x2498B0 | ret 4, regs -, len 34, calls 0 | loose D3DDevice_SetTexture … D3DDevice_SetRenderState_FogColor | unmatched | 0x19ABB0 6.0 (none); 0x196070 2.1 (len -11); 0x19AA20 1.4 (len -9) | the alignment leaves it unmatched |
| `D3DDevice_SetRenderState_Simple` | 0x2498E0 | ret 0, regs ecx,edx, len 39, calls 1 | loose D3DDevice_SetTexture … D3DDevice_SetRenderState_FogColor | unmatched | 0x19ABE0 6.0 (none); 0x199400 = `D3DDevice_SetVertexShaderConstant1` 0.0 (len +56); 0x199460 = `D3DDevice_SetVertexShaderConstant4` 0.0 (len +123) | the alignment leaves it unmatched |
| `D3DDevice_SetRenderState_RopZCmpAlwaysRead` | 0x24B160 | ret 4, regs -, len 17, calls 1 | inverted D3DDevice_SetRenderState_StencilFail … D3DDevice_CreateVertexShader | unmatched | 0x19A830 6.0 (none); 0x19A850 6.0 (none); 0x19A870 6.0 (none) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_SetRenderState_RopZRead` | 0x24B180 | ret 4, regs -, len 17, calls 1 | inverted D3DDevice_SetRenderState_StencilFail … D3DDevice_CreateVertexShader | unmatched | 0x19A830 6.0 (none); 0x19A850 6.0 (none); 0x19A870 6.0 (none) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_SetRenderState_DoNotCullUncompressed` | 0x24B1A0 | ret 4, regs -, len 17, calls 1 | inverted D3DDevice_SetRenderState_StencilFail … D3DDevice_CreateVertexShader | unmatched | 0x19A830 6.0 (none); 0x19A850 6.0 (none); 0x19A870 6.0 (none) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_MakeSpace` | 0x24D5B0 | ret 0, regs -, len 15, calls 1 | loose D3DDevice_SetShaderConstantMode … D3DDevice_DrawVertices | unmatched | 0x19C290 6.0 (none); 0x19FBF0 1.0 (len -12); 0x1A083B 0.5 (len +16) | the alignment leaves it unmatched |
| `D3D_InternalAddRef` | 0x2449B0 | ret 4, regs -, len 50, calls 0 | backward edge … D3D_InternalRelease | unmatched | 0x197370 5.8 (none); 0x19A960 2.5 (k); 0x19A9A0 2.5 (k) | anchored on one side only: no anchor below it in reference order; the alignment leaves it unmatched |
| `D3DDevice_SetRenderState_OcclusionCullEnable` | 0x24B080 | ret 4, regs -, len 98, calls 1 | inverted D3DDevice_SetRenderState_StencilFail … D3DDevice_CreateVertexShader | unmatched | 0x19A750 5.5 (none); 0x19A7C0 5.5 (none); 0x19C4F0 2.8 (k) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_SetRenderState_StencilCullEnable` | 0x24B0F0 | ret 4, regs -, len 98, calls 1 | inverted D3DDevice_SetRenderState_StencilFail … D3DDevice_CreateVertexShader | unmatched | 0x19A750 5.5 (none); 0x19A7C0 5.5 (none); 0x19C4F0 2.8 (k) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_SetRenderState_FillMode` | 0x24A210 | ret 4, regs -, len 68, calls 1 | tight D3DDevice_SetRenderState_LineWidth … D3DDevice_SetTextureState_TexCoordIndex | unmatched | 0x19AAC0 = `D3DDevice_SetRenderState_BackFillMode` 5.4 (len +9); 0x197230 3.5 (k); 0x19A3C0 3.5 (k) | the alignment leaves it unmatched |
| `D3DDevice_SetRenderState_EdgeAntiAlias` | 0x249E20 | ret 4, regs -, len 50, calls 1 | loose D3DDevice_SetTexture … D3DDevice_SetRenderState_FogColor | 0x19A210 score 5.4, lead 5.4; fails: len +9 | 0x19A960 3.5 (k); 0x19A9A0 3.5 (k); 0x19A710 2.8 (k) | loose bracket and length outside band |
| `D3DDevice_SetRenderState_ShadowFunc` | 0x249E60 | ret 4, regs -, len 53, calls 1 | loose D3DDevice_SetTexture … D3DDevice_SetRenderState_FogColor | 0x19A250 score 5.4, lead 5.4; fails: len +9 | 0x19A960 3.8 (k); 0x19A9A0 3.8 (k); 0x197370 2.5 (k) | loose bracket and length outside band |
| `D3DDevice_SetRenderState_FrontFace` | 0x249F60 | ret jmp, regs -, len 58, calls 2 | loose D3DDevice_SetRenderState_CullMode … D3DDevice_SetRenderState_LineWidth | 0x19A370 score 5.4, lead 5.4; fails: len +9 | 0x1A06E0 -0.2 (len +10, k); 0x19AB30 -1.0 (len -16, k); 0x19CE20 -1.5 (len +173, k) | loose bracket and length outside band |
| `D3DDevice_SetRenderState_NormalizeNormals` | 0x249FA0 | ret 4, regs -, len 57, calls 1 | loose D3DDevice_SetRenderState_CullMode … D3DDevice_SetRenderState_LineWidth | 0x19A3C0 score 5.4, lead 5.4; fails: len +9 | 0x19A210 3.5 (k); 0x19A250 2.8 (k); 0x19A960 2.8 (k) | loose bracket and length outside band |
| `D3DDevice_SetTextureState_BorderColor` | 0x24A510 | ret 8, regs -, len 61, calls 1 | inverted D3DDevice_SetTextureState_TexCoordIndex … D3DDevice_SetRenderState_StencilEnable | 0x19AD90 score 5.4, lead 5.4; fails: len +9 | 0x19ADE0 2.8 (k); 0x197190 = `D3DDevice_SetScreenSpaceOffset` -0.4 (len +11, k); 0x196B20 -1.5 (len +37, k) | its nearest anchors are in opposite order in the target (a moved block) |
| `D3DDevice_SetTextureState_ColorKeyColor` | 0x24A550 | ret 8, regs -, len 57, calls 1 | inverted D3DDevice_SetTextureState_TexCoordIndex … D3DDevice_SetRenderState_StencilEnable | 0x19ADE0 score 5.4, lead 5.4; fails: len +9 | 0x19AD90 0.4 (len +13, k); 0x197190 = `D3DDevice_SetScreenSpaceOffset` -0.9 (len +15, k); 0x196B20 -1.5 (len +41, k) | its nearest anchors are in opposite order in the target (a moved block) |
| `D3DDevice_SetSoftDisplayFilter` | 0x245670 | ret 4, regs -, len 81, calls 0 | inverted D3D_InternalRelease … D3DDevice_SetTexture | 0x196250 score 3.7, lead 0.7; fails: none | 0x19E6F0 5.3 (none); 0x1973B0 3.7 (none); 0x19AAC0 = `D3DDevice_SetRenderState_BackFillMode` 3.7 (none) | its nearest anchors are in opposite order in the target (a moved block); ambiguous alignment: lead 0.67 < 2.0; not exclusive in its bracket: 0x1973B0 also passes, scoring 3.68 against 3.68 |
| `D3DDevice_EndPush` | 0x24D0C0 | ret 4, regs -, len 15, calls 0 | loose D3DDevice_SetShaderConstantMode … D3DDevice_DrawVertices | unmatched | 0x197160 5.2 (none); 0x196060 5.0 (none); 0x19E750 4.5 (none) | the alignment leaves it unmatched |
| `D3DDevice_DrawVerticesUP` | 0x24D9E0 | ret 16, regs -, len 357, calls 5 | loose D3DDevice_SetShaderConstantMode … D3DDevice_DrawVertices | 0x199B40 score 5.2, lead 5.2; fails: len +57 | 0x1975A0 -5.5 (len -325, calls ±4, k); 0x19C5A0 -6.5 (len -270, calls ±5, k); 0x1A0724 -6.5 (len -353, calls ±5, k) | loose bracket and length outside band |
| `D3DDevice_EnableOverlay` | 0x259700 | ret 4, regs -, len 99, calls 0 | forward D3DDevice_SetPixelShader … edge | unmatched | 0x19C4F0 5.2 (none); 0x1A0670 3.2 (calls ±2); 0x19A750 3.2 (none) | anchored on one side only: no anchor above it in reference order; the alignment leaves it unmatched |
| `D3DDevice_BeginPush` | 0x24D5C0 | ret 4, regs -, len 68, calls 1 | loose D3DDevice_SetShaderConstantMode … D3DDevice_DrawVertices | unmatched | 0x197230 5.0 (none); 0x19A3C0 5.0 (none); 0x19A250 4.0 (none) | the alignment leaves it unmatched |
| `D3DDevice_BlockOnFence` | 0x2453C0 | ret 4, regs -, len 15, calls 1 | inverted D3D_InternalRelease … D3DDevice_SetTexture | unmatched | 0x19A830 5.0 (none); 0x19A850 5.0 (none); 0x19A870 5.0 (none) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_SetFlickerFilter` | 0x245620 | ret 4, regs -, len 66, calls 0 | inverted D3D_InternalRelease … D3DDevice_SetTexture | unmatched | 0x19A3C0 5.0 (none); 0x196C60 4.0 (none); 0x197230 3.5 (none) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_DeleteVertexShader` | 0x24C2E0 | ret 4, regs -, len 27, calls 1 | loose D3DDevice_SetShaderConstantMode … D3DDevice_DrawVertices | unmatched | 0x19AA20 5.0 (none); 0x19AA40 5.0 (none); 0x196070 3.5 (none) | the alignment leaves it unmatched |
| `D3D_KickOffAndWaitForIdle` | 0x24D610 | ret 0, regs -, len 17, calls 1 | loose D3DDevice_SetShaderConstantMode … D3DDevice_DrawVertices | unmatched | 0x19C290 5.0 (none); 0x19FBF0 0.8 (len -14); 0x1A083B 0.8 (len +14) | the alignment leaves it unmatched |
| `D3DDevice_SetRenderState_TextureFactor` | 0x249FE0 | ret 4, regs -, len 81, calls 1 | loose D3DDevice_SetRenderState_CullMode … D3DDevice_SetRenderState_LineWidth | 0x19A5C0 score 3.9, lead 3.9; fails: none | 0x196250 4.7 (none); 0x1973B0 4.7 (none); 0x19AAC0 = `D3DDevice_SetRenderState_BackFillMode` 4.7 (none) | loose bracket and not exclusive in D3D: 0x196250 also passes, scoring 4.68 against 3.85 |
| `D3DDevice_SetRenderStateNotInline` | 0x249910 | ret 8, regs -, len 93, calls 1 | loose D3DDevice_SetTexture … D3DDevice_SetRenderState_FogColor | unmatched | 0x196B20 4.6 (none); 0x19AD90 1.4 (len -23); 0x19ADE0 1.1 (len -27) | the alignment leaves it unmatched |
| `D3DDevice_IsFencePending` | 0x24D010 | ret 4, regs -, len 30, calls 0 | loose D3DDevice_SetShaderConstantMode … D3DDevice_DrawVertices | unmatched | 0x19ABB0 4.5 (none); 0x196070 3.8 (none); 0x19AA20 3.2 (none) | the alignment leaves it unmatched |
| `D3DDevice_DeletePixelShader` | 0x24E2E0 | ret 4, regs -, len 29, calls 1 | loose D3DDevice_DrawIndexedVertices … D3DDevice_SetPixelShader | 0x19AA20 score 4.5, lead 1.5; fails: none | 0x19AA40 4.5 (none); 0x19ABB0 3.2 (none); 0x196070 3.0 (none) | ambiguous alignment: lead 1.50 < 2.0; not exclusive in its bracket: 0x19AA40 also passes, scoring 4.50 against 4.50; loose bracket and not exclusive in D3D: 0x19AA40 also passes, scoring 4.50 against 4.50 |
| `D3DDevice_GetBackBuffer2` | 0x2463E0 | ret 4, regs -, len 67, calls 2 | inverted D3D_InternalRelease … D3DDevice_SetTexture | unmatched | 0x19A3C0 4.3 (none); 0x197230 3.8 (none); 0x19A250 3.3 (none) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_BlockUntilVerticalBlank` | 0x245490 | ret 0, regs -, len 36, calls 0 | inverted D3D_InternalRelease … D3DDevice_SetTexture | unmatched | 0x1A083B 4.2 (none); 0x19C450 2.4 (len +9); 0x195F80 0.0 (len +180) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_GetDepthStencilSurface2` | 0x246B20 | ret 0, regs -, len 30, calls 1 | inverted D3D_InternalRelease … D3DDevice_SetTexture | unmatched | 0x1A083B 4.2 (none); 0x19C290 1.6 (len -15); 0x19C450 0.6 (len +15) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_SetVertexShaderConstant1Fast` | 0x24BA70 | ret 0, regs ecx,edx, len 73, calls 1 | tight D3DDevice_CreateVertexShader … D3DDevice_SetVertexShaderConstantNotInlineFast | unmatched | 0x199400 = `D3DDevice_SetVertexShaderConstant1` 4.0 (len +22); 0x199460 = `D3DDevice_SetVertexShaderConstant4` 1.5 (len +89); 0x19ABE0 -1.5 (len -34, k) | the alignment leaves it unmatched |
| `D3D_MakeRequestedSpace` | 0x24D470 | ret 8, regs -, len 311, calls 5 | loose D3DDevice_SetShaderConstantMode … D3DDevice_DrawVertices | unmatched | 0x19C110 3.9 (len +60); 0x1A3491 2.0 (k); 0x19BFE0 1.1 (calls ±2, k) | the alignment leaves it unmatched |
| `D3DDevice_InsertCallback` | 0x24D030 | ret 12, regs -, len 107, calls 1 | loose D3DDevice_SetShaderConstantMode … D3DDevice_DrawVertices | unmatched | 0x19AD20 3.8 (k); 0x1A0360 -0.1 (len +14, k); 0x1971E0 -1.5 (len -32, k) | the alignment leaves it unmatched |
| `D3DDevice_SetRenderState_SampleAlpha` | 0x24B2F0 | ret 4, regs -, len 78, calls 1 | inverted D3DDevice_SetRenderState_StencilFail … D3DDevice_CreateVertexShader | unmatched | 0x196250 3.8 (k); 0x1973B0 3.8 (k); 0x19AAC0 = `D3DDevice_SetRenderState_BackFillMode` 3.8 (k) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_SetMaterial` | 0x2451D0 | ret 4, regs -, len 48, calls 0 | inverted D3D_InternalRelease … D3DDevice_SetTexture | unmatched | 0x197370 3.8 (none); 0x19A960 3.5 (none); 0x19A9A0 3.5 (none) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_InsertFence` | 0x245790 | ret 0, regs -, len 8, calls 1 | inverted D3D_InternalRelease … D3DDevice_SetTexture | unmatched | 0x19C290 3.8 (none); 0x19FBF0 3.2 (none); 0x196F30 0.0 (len +326) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_CreatePixelShader` | 0x24E290 | ret 8, regs -, len 72, calls 1 | loose D3DDevice_DrawIndexedVertices … D3DDevice_SetPixelShader | unmatched | 0x19AD90 3.5 (k); 0x197190 = `D3DDevice_SetScreenSpaceOffset` 3.5 (k); 0x19ADE0 2.6 (k) | the alignment leaves it unmatched |
| `D3DDevice_Release` | 0x245370 | ret 0, regs -, len 55, calls 1 | inverted D3D_InternalRelease … D3DDevice_SetTexture | unmatched | 0x1A4490 3.5 (none); 0x19C450 1.2 (len -10); 0x196F30 0.0 (len +279) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_SetRenderState_TwoSidedLighting` | 0x24A2C0 | ret 4, regs -, len 128, calls 2 | tight D3DDevice_SetRenderState_LineWidth … D3DDevice_SetTextureState_TexCoordIndex | unmatched | 0x19A690 = `D3DDevice_SetRenderState_Dxt1NoiseEnable` 3.5 (k); 0x19AAC0 = `D3DDevice_SetRenderState_BackFillMode` 2.2 (len -51); 0x1A0670 -0.0 (len -31, k) | the alignment leaves it unmatched |
| `D3DDevice_SetRenderState_YuvEnable` | 0x24B050 | ret 4, regs -, len 43, calls 2 | inverted D3DDevice_SetRenderState_StencilFail … D3DDevice_CreateVertexShader | unmatched | 0x19A710 3.5 (none); 0x19A960 1.4 (len +9); 0x19A9A0 1.4 (len +9) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_Begin` | 0x24E200 | ret 4, regs -, len 53, calls 2 | loose D3DDevice_DrawIndexedVertices … D3DDevice_SetPixelShader | 0x19A710 score 3.5, lead 0.8; fails: k | 0x19A960 2.8 (k); 0x19A9A0 2.8 (k); 0x197370 1.5 (calls ±2, k) | shares none of the reference's stable constants; ambiguous alignment: lead 0.75 < 2.0 |
| `D3DDevice_SetRenderState_MultiSampleMask` | 0x24B2A0 | ret 4, regs -, len 80, calls 1 | inverted D3DDevice_SetRenderState_StencilFail … D3DDevice_CreateVertexShader | unmatched | 0x196250 3.4 (k); 0x1973B0 3.4 (k); 0x19AAC0 = `D3DDevice_SetRenderState_BackFillMode` 3.4 (k) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_GetRenderTarget2` | 0x246B00 | ret 0, regs -, len 26, calls 1 | inverted D3D_InternalRelease … D3DDevice_SetTexture | unmatched | 0x1A083B 3.2 (none); 0x19C290 2.1 (len -11); 0x19C450 0.1 (len +19) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_SetRenderState_MultiSampleMode` | 0x24B1C0 | ret 4, regs -, len 39, calls 1 | inverted D3DDevice_SetRenderState_StencilFail … D3DDevice_CreateVertexShader | unmatched | 0x19ABB0 3.2 (none); 0x19A960 1.9 (len +13); 0x19A9A0 1.9 (len +13) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_SetRenderState_MultiSampleRenderTargetMode` | 0x24B1F0 | ret 4, regs -, len 39, calls 1 | inverted D3DDevice_SetRenderState_StencilFail … D3DDevice_CreateVertexShader | unmatched | 0x19ABB0 3.2 (none); 0x19A960 1.9 (len +13); 0x19A9A0 1.9 (len +13) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_SetTransform` | 0x244FE0 | ret 8, regs -, len 280, calls 2 | inverted D3D_InternalRelease … D3DDevice_SetTexture | unmatched | 0x19FC00 2.9 (k); 0x1A3491 1.2 (calls ±2, k); 0x198F30 0.0 (calls ±2, k) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_SetIndices` | 0x247430 | ret 8, regs -, len 132, calls 1 | loose D3DDevice_SetTexture … D3DDevice_SetRenderState_FogColor | 0x196B20 score 2.9, lead 2.9; fails: len -34 | 0x196A80 = `D3DDevice_SetPalette` 2.9 (len +18); 0x197580 -1.5 (len -110, k); 0x19AD90 -1.5 (len -62, k) | len -34 outside ±16 with no distinctive constant; loose bracket and length outside band |
| `D3DDevice_SetViewport` | 0x246B40 | ret 4, regs -, len 546, calls 8 | inverted D3D_InternalRelease … D3DDevice_SetTexture | unmatched | 0x19DF20 2.5 (len -68); 0x197890 1.3 (len +80); 0x1975C0 0.3 (len -147) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_SelectVertexShader` | 0x24C090 | ret 8, regs -, len 156, calls 3 | tight D3DDevice_SetStreamSource … D3DDevice_SetShaderConstantMode | unmatched | 0x196A80 = `D3DDevice_SetPalette` 2.4 (k); 0x197190 = `D3DDevice_SetScreenSpaceOffset` -2.5 (len -84, k); 0x19C110 -2.5 (len +215, k) | the alignment leaves it unmatched |
| `D3DDevice_LightEnable` | 0x247030 | ret 8, regs -, len 337, calls 1 | inverted D3D_InternalRelease … D3DDevice_SetTexture | unmatched | 0x19FC00 2.1 (len -58); 0x19C110 0.8 (calls ±3); 0x1A2070 0.5 (len +80) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_SetTile` | 0x247A20 | ret jmp, regs -, len 10, calls 2 | loose D3DDevice_SetTexture … D3DDevice_SetRenderState_FogColor | unmatched | 0x1995E0 2.0 (calls ±2); 0x19AB10 0.8 (len +14); 0x19A370 0.0 (len +57) | the alignment leaves it unmatched |
| `D3DDevice_SetScissors` | 0x247C40 | ret 12, regs -, len 768, calls 13 | loose D3DDevice_SetTexture … D3DDevice_SetRenderState_FogColor | unmatched | 0x19B3F0 2.0 (len +714); 0x196D60 -5.0 (len -378, calls ±8); 0x198490 -6.5 (len -575, calls ±5, k) | the alignment leaves it unmatched |
| `D3DResource_IsBusy` | 0x244B10 | ret 4, regs -, len 138, calls 0 | backward edge … D3D_InternalRelease | unmatched | 0x19A690 = `D3DDevice_SetRenderState_Dxt1NoiseEnable` 1.8 (k); 0x197370 1.5 (len -83); 0x196250 0.5 (len -61) | anchored on one side only: no anchor below it in reference order; the alignment leaves it unmatched |
| `D3DDevice_GetVertexShaderFunction` | 0x24C870 | ret 12, regs -, len 188, calls 0 | loose D3DDevice_SetShaderConstantMode … D3DDevice_DrawVertices | unmatched | 0x19F9F8 1.6 (calls ±2, k); 0x199AB0 0.0 (len -44, k); 0x19C600 -0.7 (len +62, k) | the alignment leaves it unmatched |
| `D3D_BlockOnTime` | 0x24D300 | ret 8, regs -, len 358, calls 9 | loose D3DDevice_SetShaderConstantMode … D3DDevice_DrawVertices | unmatched | 0x19BFE0 1.5 (len -64, calls ±2); 0x19C110 1.4 (calls ±5); 0x1A3491 -4.5 (len -65, calls ±5, k) | the alignment leaves it unmatched |
| `D3DDevice_FlushVertexCache` | 0x2476F0 | ret 0, regs -, len 39, calls 1 | loose D3DDevice_SetTexture … D3DDevice_SetRenderState_FogColor | unmatched | 0x19C450 1.5 (k); 0x1A083B 1.0 (k); 0x1A4490 -0.5 (len +12, k) | the alignment leaves it unmatched |
| `D3DDevice_SetGammaRamp` | 0x244EC0 | ret 8, regs -, len 131, calls 1 | inverted D3D_InternalRelease … D3DDevice_SetTexture | unmatched | 0x196B20 1.4 (len -33); 0x196A80 = `D3DDevice_SetPalette` 1.3 (len +19); 0x197580 0.0 (len -109) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `CDevice_KickOff` | 0x24D120 | ret 0, regs ecx, len 176, calls 1 | loose D3DDevice_SetShaderConstantMode … D3DDevice_DrawVertices | unmatched | 0x1A0120 1.3 (calls ±2, k); 0x19C2A0 0.5 (regs); 0x196CA0 -0.4 (regs) | the alignment leaves it unmatched |
| `D3DDevice_Reset` | 0x245F90 | ret 4, regs -, len 168, calls 9 | inverted D3D_InternalRelease … D3DDevice_SetTexture | unmatched | 0x19A410 1.3 (calls ±3); 0x1983B0 = `D3DDevice_Swap` 1.0 (len +51); 0x197890 0.0 (len +458) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DResource_BlockUntilNotBusy` | 0x244BF0 | ret jmp, regs -, len 5, calls 1 | backward edge … D3D_InternalRelease | unmatched | 0x1995E0 1.1 (len +11); 0x19AB10 1.1 (len +19); 0x19AB30 0.0 (len +37) | anchored on one side only: no anchor below it in reference order; the alignment leaves it unmatched |
| `D3DDevice_LoadVertexShader` | 0x24BFC0 | ret 8, regs -, len 84, calls 2 | tight D3DDevice_SetStreamSource … D3DDevice_SetShaderConstantMode | unmatched | 0x197190 = `D3DDevice_SetScreenSpaceOffset` 0.8 (len -12, k); 0x196B20 -0.4 (len +14, k); 0x19AD90 -0.4 (len -14, k) | the alignment leaves it unmatched |
| `D3DDevice_End` | 0x24E240 | ret 0, regs -, len 65, calls 2 | loose D3DDevice_DrawIndexedVertices … D3DDevice_SetPixelShader | unmatched | 0x1A4490 0.2 (len -14, k); 0x198370 -2.2 (regs, k); 0x196C00 -2.4 (len +27, k) | the alignment leaves it unmatched |
| `D3DDevice_SetRenderState_MultiSampleAntiAlias` | 0x24B220 | ret 4, regs -, len 114, calls 4 | inverted D3DDevice_SetRenderState_StencilFail … D3DDevice_CreateVertexShader | unmatched | 0x19A750 -0.0 (calls ±3, k); 0x19A7C0 -0.0 (calls ±3, k); 0x1A0670 -1.2 (len -17, calls ±2, k) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3D_InitDefaultState` | 0x24F940 | ret 0, regs -, len 194, calls 9 | forward D3DDevice_SetPixelShader … edge | unmatched | 0x1A1FF0 -0.5 (len -71); 0x196190 -2.9 (regs); 0x19B310 -4.3 (calls ±8) | anchored on one side only: no anchor above it in reference order; the alignment leaves it unmatched |
| `D3DDevice_SetTextureStageStateNotInline` | 0x24A5A0 | ret 12, regs -, len 236, calls 4 | inverted D3DDevice_SetTextureState_TexCoordIndex … D3DDevice_SetRenderState_StencilEnable | unmatched | 0x19C600 -1.0 (calls ±4, k); 0x19F9F8 -1.5 (len -43, calls ±2, k); 0x196D60 -2.5 (len +154, k) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3D_BlockOnResource` | 0x24D630 | ret 4, regs -, len 120, calls 5 | loose D3DDevice_SetShaderConstantMode … D3DDevice_DrawVertices | unmatched | 0x19A690 = `D3DDevice_SetRenderState_Dxt1NoiseEnable` -1.1 (calls ±4, k); 0x19A410 -1.5 (len +36, k); 0x19A890 -1.5 (len +82, k) | the alignment leaves it unmatched |
| `D3DDevice_SwitchTexture` | 0x245300 | ret 4, regs ecx,edx, len 48, calls 1 | inverted D3D_InternalRelease … D3DDevice_SetTexture | unmatched | 0x19A960 -1.5 (regs); 0x19A9A0 -1.5 (regs); 0x19A710 -2.2 (regs) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_SetLight` | 0x246D70 | ret 8, regs -, len 691, calls 7 | inverted D3D_InternalRelease … D3DDevice_SetTexture | unmatched | 0x19BFE0 -1.5 (len -397, k); 0x19C110 -4.5 (len -320, calls ±3, k); 0x19E100 -4.5 (len +802, calls ±6) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_SetPixelShaderConstant` | 0x24E940 | ret 12, regs -, len 711, calls 1 | forward D3DDevice_SetPixelShader … edge | unmatched | 0x197170 -1.5 (len -686, k); 0x198620 -1.5 (len -311, k); 0x19AD20 -1.5 (len -603, k) | anchored on one side only: no anchor above it in reference order; the alignment leaves it unmatched |
| `D3DDevice_SetRenderTarget` | 0x246040 | ret 8, regs -, len 628, calls 11 | inverted D3D_InternalRelease … D3DDevice_SetTexture | unmatched | 0x19BFE0 -2.5 (len -334, calls ±4); 0x19E100 -3.5 (len +865, calls ±2, k); 0x19C110 -8.4 (len -257, calls ±7, k) | its nearest anchors are in opposite order in the target (a moved block); the alignment leaves it unmatched |
| `D3DDevice_PersistDisplay` | 0x247FC0 | ret 0, regs -, len 302, calls 7 | loose D3DDevice_SetTexture … D3DDevice_SetRenderState_FogColor | unmatched | 0x1A1FF0 -2.5 (len -179, k); 0x19B9C0 -3.0 (calls ±6, k); 0x196F30 -3.8 (calls ±6, k) | the alignment leaves it unmatched |
| `Direct3D_CreateDevice` | 0x2443C0 | ret 24, regs -, len 164, calls 2 | backward edge … D3D_InternalRelease | unmatched | 0x1995F0 -9.5 (len +798, calls ±8, k) | anchored on one side only: no anchor below it in reference order; the alignment leaves it unmatched |
| `Lock2DSurface` | 0x250FC0 | ret 24, regs -, len 155, calls 2 | forward D3DDevice_SetPixelShader … edge | unmatched | 0x1995F0 -9.5 (len +807, calls ±8, k) | anchored on one side only: no anchor above it in reference order; the alignment leaves it unmatched |

#### DSOUND (77)

| Name | reference | Reference | Bracket | Pick | Others | Why not emitted |
| --- | --- | --- | --- | --- | --- | --- |
| `CDirectSoundStream_AddRef` | 0x28CDBC | ret 4, regs -, len 71, calls 1 | unanchored | 0x14A2F8 score 7.5, lead 7.5; fails: none | 0x14A006 7.5 (none); 0x14A04D 5.3 (none); 0x14A441 5.1 (none) | no proven anchor in this section; not exclusive in its bracket: 0x14A006 also passes, scoring 7.50 against 7.50 |
| `CDirectSoundStream_Release` | 0x28CE03 | ret 4, regs -, len 78, calls 2 | unanchored | 0x14A33F score 7.5, lead 7.5; fails: none | 0x14A0E8 6.8 (none); 0x14A3F4 6.8 (none); 0x14A441 6.4 (none) | no proven anchor in this section; not exclusive in its bracket: 0x14A0E8 also passes, scoring 6.79 against 7.50 |
| `CDirectSoundStream_GetInfo` | 0x28CE51 | ret 8, regs -, len 103, calls 2 | unanchored | 0x14A38D score 7.5, lead 7.5; fails: none | 0x14A7A0 3.3 (len -21); 0x14A190 3.2 (len -22); 0x14A266 3.2 (len -22) | no proven anchor in this section |
| `CDirectSoundStream_Discontinuity` | 0x28CEB8 | ret 4, regs -, len 77, calls 2 | unanchored | 0x14A3F4 score 7.5, lead 7.5; fails: none | 0x14A33F 6.8 (none); 0x14A0E8 6.6 (none); 0x14A441 6.6 (none) | no proven anchor in this section; not exclusive in its bracket: 0x14A33F also passes, scoring 6.78 against 7.50 |
| `CDirectSoundStream_Flush` | 0x28CF05 | ret 4, regs -, len 75, calls 2 | unanchored | 0x14A441 score 7.5, lead 7.5; fails: none | 0x14A04D 6.8 (none); 0x14A3F4 6.6 (none); 0x14A33F 6.3 (none) | no proven anchor in this section; not exclusive in its bracket: 0x14A04D also passes, scoring 6.78 against 7.50 |
| `CDirectSoundStream_GetStatus` | 0x28CF50 | ret 8, regs -, len 81, calls 2 | unanchored | 0x14A48C score 7.5, lead 7.5; fails: none | 0x14A190 7.5 (none); 0x14A266 7.5 (none); 0x14A7A0 6.8 (none) | no proven anchor in this section; not exclusive in its bracket: 0x14A190 also passes, scoring 7.50 against 7.50 |
| `CDirectSoundStream_Process` | 0x28CFA1 | ret 12, regs -, len 119, calls 3 | unanchored | 0x14A4DD score 7.5, lead 7.5; fails: none | 0x14A1E1 4.0 (none); 0x150D63 1.6 (k); 0x14B0A7 0.5 (len +55) | no proven anchor in this section |
| `CDirectSoundStream_Pause` | 0x28D018 | ret 8, regs -, len 81, calls 2 | unanchored | unmatched | 0x14A190 7.5 (none); 0x14A266 7.5 (none); 0x14A48C 7.5 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `CDirectSoundStream_FlushEx` | 0x28D0C2 | ret 16, regs -, len 106, calls 3 | unanchored | 0x14A5A5 score 7.5, lead 5.1; fails: none | 0x14A137 2.7 (len -17); 0x14A097 2.0 (len -25); 0x14B27D 0.9 (len +39) | no proven anchor in this section |
| `CDirectSoundStream_SetVolume` | 0x28DA06 | ret 8, regs -, len 82, calls 2 | unanchored | unmatched | 0x14A7A0 7.5 (none); 0x14A190 6.8 (none); 0x14A266 6.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `CDirectSoundStream_SetFilter` | 0x28DAFC | ret 8, regs -, len 82, calls 2 | unanchored | unmatched | 0x14A7A0 7.5 (none); 0x14A190 6.8 (none); 0x14A266 6.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `CDirectSoundStream_SetHeadroom` | 0x28DB4E | ret 8, regs -, len 82, calls 2 | unanchored | unmatched | 0x14A7A0 7.5 (none); 0x14A190 6.8 (none); 0x14A266 6.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `CDirectSoundStream_SetMixBinVolumes` | 0x28DBA0 | ret 8, regs -, len 82, calls 2 | unanchored | unmatched | 0x14A7A0 7.5 (none); 0x14A190 6.8 (none); 0x14A266 6.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `CDirectSoundStream_SetFrequency` | 0x28F791 | ret 8, regs -, len 82, calls 2 | unanchored | unmatched | 0x14A7A0 7.5 (none); 0x14A190 6.8 (none); 0x14A266 6.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `CDirectSoundStream_SetMixBins` | 0x28F835 | ret 8, regs -, len 82, calls 2 | unanchored | unmatched | 0x14A7A0 7.5 (none); 0x14A190 6.8 (none); 0x14A266 6.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `CDirectSoundStream_SetFormat` | 0x290740 | ret 8, regs -, len 82, calls 2 | unanchored | unmatched | 0x14A7A0 7.5 (none); 0x14A190 6.8 (none); 0x14A266 6.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSound_Release` | 0x28BAE1 | ret 4, regs -, len 22, calls 0 | unanchored | 0x149A00 score 2.4, lead 2.2; fails: len +9 | 0x149B80 6.0 (none); 0x149B96 6.0 (none); 0x14A623 5.2 (none) | no proven anchor in this section; len +9 outside ±8 with no distinctive constant; not exclusive in its bracket: 0x149B80 also passes, scoring 6.00 against 2.38 |
| `IDirectSoundBuffer_Release` | 0x28BB17 | ret 4, regs -, len 22, calls 0 | unanchored | 0x149B96 score 6.0, lead 2.2; fails: none | 0x149B80 6.0 (none); 0x14A623 5.2 (none); 0x14A60F 5.0 (none) | no proven anchor in this section; not exclusive in its bracket: 0x149B80 also passes, scoring 6.00 against 6.00 |
| `IDirectSound_GetSpeakerConfig` | 0x28DD30 | ret 8, regs -, len 28, calls 1 | unanchored | unmatched | 0x149E95 6.0 (none); 0x14A8BD 6.0 (none); 0x14A8F1 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSound_DownloadEffectsImage` | 0x28DD4C | ret 20, regs -, len 39, calls 1 | unanchored | unmatched | 0x14A896 6.0 (none); 0x14D2B5 -1.0 (len +29); 0x149CA2 -2.0 (len +61, calls ±2) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSound_GetEffectData` | 0x28DD73 | ret 20, regs -, len 39, calls 1 | unanchored | unmatched | 0x14A896 6.0 (none); 0x14D2B5 -1.0 (len +29); 0x149CA2 -2.0 (len +61, calls ±2) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSound_CommitEffectData` | 0x28DDC4 | ret 4, regs -, len 24, calls 1 | unanchored | unmatched | 0x14A8D9 6.0 (none); 0x14A985 6.0 (none); 0x14F000 5.2 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSound_EnableHeadphones` | 0x28DDDC | ret 8, regs -, len 28, calls 1 | unanchored | unmatched | 0x149E95 6.0 (none); 0x14A8BD 6.0 (none); 0x14A8F1 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSound_SetMixBinHeadroom` | 0x28DDF8 | ret 12, regs -, len 32, calls 1 | unanchored | unmatched | 0x14A9C1 6.0 (none); 0x14B25D 6.0 (none); 0x150B7D 2.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSound_GetOutputLevels` | 0x28DE34 | ret 12, regs -, len 32, calls 1 | unanchored | unmatched | 0x14A9C1 6.0 (none); 0x14B25D 6.0 (none); 0x150B7D 2.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSound_SynchPlayback` | 0x28DE54 | ret 4, regs -, len 24, calls 1 | unanchored | 0x14A8D9 score 6.0, lead 6.0; fails: none | 0x14A985 6.0 (none); 0x14F000 5.2 (none); 0x14CE11 4.5 (none) | no proven anchor in this section; not exclusive in its bracket: 0x14A985 also passes, scoring 6.00 against 6.00 |
| `IDirectSoundBuffer_SetVolume` | 0x28DEDA | ret 8, regs -, len 28, calls 1 | unanchored | unmatched | 0x149E95 6.0 (none); 0x14A8BD 6.0 (none); 0x14A8F1 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_SetFilter` | 0x28DF4A | ret 8, regs -, len 28, calls 1 | unanchored | unmatched | 0x149E95 6.0 (none); 0x14A8BD 6.0 (none); 0x14A8F1 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_SetHeadroom` | 0x28DF66 | ret 8, regs -, len 28, calls 1 | unanchored | unmatched | 0x149E95 6.0 (none); 0x14A8BD 6.0 (none); 0x14A8F1 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_SetMixBinVolumes` | 0x28DF82 | ret 8, regs -, len 28, calls 1 | unanchored | unmatched | 0x149E95 6.0 (none); 0x14A8BD 6.0 (none); 0x14A8F1 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_Play` | 0x28DF9E | ret 16, regs -, len 36, calls 1 | unanchored | unmatched | 0x14A961 6.0 (none); 0x14A99D 6.0 (none); 0x14B573 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_PlayEx` | 0x28DFC2 | ret 16, regs -, len 36, calls 1 | unanchored | unmatched | 0x14A961 6.0 (none); 0x14A99D 6.0 (none); 0x14B573 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_Stop` | 0x28DFE6 | ret 4, regs -, len 24, calls 1 | unanchored | 0x14A985 score 6.0, lead 6.0; fails: none | 0x14A8D9 6.0 (none); 0x14F000 5.2 (none); 0x14CE11 4.5 (none) | no proven anchor in this section; not exclusive in its bracket: 0x14A8D9 also passes, scoring 6.00 against 6.00 |
| `IDirectSoundBuffer_StopEx` | 0x28DFFE | ret 16, regs -, len 36, calls 1 | unanchored | unmatched | 0x14A961 6.0 (none); 0x14A99D 6.0 (none); 0x14B573 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_Pause` | 0x28E022 | ret 8, regs -, len 28, calls 1 | unanchored | unmatched | 0x149E95 6.0 (none); 0x14A8BD 6.0 (none); 0x14A8F1 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_SetLoopRegion` | 0x28E062 | ret 12, regs -, len 32, calls 1 | unanchored | unmatched | 0x14A9C1 6.0 (none); 0x14B25D 6.0 (none); 0x150B7D 2.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_GetStatus` | 0x28E082 | ret 8, regs -, len 28, calls 1 | unanchored | unmatched | 0x149E95 6.0 (none); 0x14A8BD 6.0 (none); 0x14A8F1 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_GetCurrentPosition` | 0x28E09E | ret 12, regs -, len 32, calls 1 | unanchored | unmatched | 0x14A9C1 6.0 (none); 0x14B25D 6.0 (none); 0x150B7D 2.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_SetCurrentPosition` | 0x28E0BE | ret 8, regs -, len 28, calls 1 | unanchored | unmatched | 0x149E95 6.0 (none); 0x14A8BD 6.0 (none); 0x14A8F1 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundStream_SetEG` | 0x28E18D | ret jmp, regs -, len 5, calls 1 | unanchored | unmatched | 0x149C1F 6.0 (none); 0x149C24 6.0 (none); 0x14AA19 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `DirectSoundDoWork` | 0x28E214 | ret 0, regs -, len 41, calls 2 | unanchored | 0x14AA45 score 6.0, lead 6.0; fails: none | 0x149BAC 5.2 (none); 0x149A7A 2.5 (calls ±2); 0x15241B 2.5 (calls ±2) | no proven anchor in this section; not exclusive in its bracket: 0x149BAC also passes, scoring 5.25 against 6.00 |
| `IDirectSoundBuffer_SetFrequency` | 0x28FD96 | ret 8, regs -, len 28, calls 1 | unanchored | unmatched | 0x149E95 6.0 (none); 0x14A8BD 6.0 (none); 0x14A8F1 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_SetOutputBuffer` | 0x28FDB2 | ret 8, regs -, len 28, calls 1 | unanchored | unmatched | 0x149E95 6.0 (none); 0x14A8BD 6.0 (none); 0x14A8F1 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_SetMixBins` | 0x28FDCE | ret 8, regs -, len 28, calls 1 | unanchored | unmatched | 0x149E95 6.0 (none); 0x14A8BD 6.0 (none); 0x14A8F1 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_SetAllParameters` | 0x28FDEA | ret 12, regs -, len 32, calls 1 | unanchored | unmatched | 0x14A9C1 6.0 (none); 0x14B25D 6.0 (none); 0x150B7D 2.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_SetRolloffCurve` | 0x28FFC1 | ret 16, regs -, len 36, calls 1 | unanchored | unmatched | 0x14A961 6.0 (none); 0x14A99D 6.0 (none); 0x14B573 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_SetI3DL2Source` | 0x28FFE5 | ret 12, regs -, len 32, calls 1 | unanchored | unmatched | 0x14A9C1 6.0 (none); 0x14B25D 6.0 (none); 0x150B7D 2.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_SetPlayRegion` | 0x290005 | ret 12, regs -, len 32, calls 1 | unanchored | unmatched | 0x14A9C1 6.0 (none); 0x14B25D 6.0 (none); 0x150B7D 2.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_SetFormat` | 0x290792 | ret 8, regs -, len 28, calls 1 | unanchored | unmatched | 0x149E95 6.0 (none); 0x14A8BD 6.0 (none); 0x14A8F1 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_SetBufferData` | 0x2907AE | ret 12, regs -, len 32, calls 1 | unanchored | 0x14B25D score 6.0, lead 6.0; fails: none | 0x14A9C1 6.0 (none); 0x150B7D 2.8 (none); 0x151E1B 0.0 (len +29) | no proven anchor in this section; not exclusive in its bracket: 0x14A9C1 also passes, scoring 6.00 against 6.00 |
| `IDirectSound_CommitDeferredSettings` | 0x290CAF | ret 4, regs -, len 24, calls 1 | unanchored | unmatched | 0x14A8D9 6.0 (none); 0x14A985 6.0 (none); 0x14F000 5.2 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSound_CreateSoundBuffer` | 0x29128C | ret 16, regs -, len 36, calls 1 | unanchored | unmatched | 0x14A961 6.0 (none); 0x14A99D 6.0 (none); 0x14B573 6.0 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSound_SetI3DL2Listener` | 0x291414 | ret 12, regs -, len 32, calls 1 | unanchored | unmatched | 0x14A9C1 6.0 (none); 0x14B25D 6.0 (none); 0x150B7D 2.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `DirectSoundCreate` | 0x2915DA | ret 12, regs -, len 71, calls 2 | unanchored | 0x14B73D score 6.0, lead 6.0; fails: none | 0x14B7DB 4.0 (calls ±2); 0x14AC11 3.6 (none); 0x151E58 2.6 (none) | no proven anchor in this section |
| `DirectSoundCreateBuffer` | 0x291621 | ret 8, regs -, len 87, calls 3 | unanchored | 0x14B784 score 6.0, lead 1.6; fails: none | 0x14A7A0 3.5 (none); 0x14A190 3.4 (none); 0x14A266 3.4 (none) | no proven anchor in this section; ambiguous alignment: lead 1.58 < 2.0 |
| `DirectSoundCreateStream` | 0x291678 | ret 8, regs -, len 87, calls 3 | unanchored | 0x14BC77 score 1.6, lead 0.4; fails: len -20 | 0x14B784 6.0 (none); 0x14A7A0 3.5 (none); 0x14A190 3.4 (none) | no proven anchor in this section; len -20 outside ±10 with no distinctive constant; ambiguous alignment: lead 0.43 < 2.0; not exclusive in its bracket: 0x14B784 also passes, scoring 6.00 against 1.58 |
| `CDirectSoundStream_SetPosition` | 0x28FB02 | ret 20, regs -, len 107, calls 2 | unanchored | unmatched | 0x149CA2 4.9 (none); 0x14A896 -2.5 (len -68, k); 0x1514FB -2.5 (len +100, k) | no proven anchor in this section; the alignment leaves it unmatched |
| `CDirectSoundStream_SetVelocity` | 0x28FB6D | ret 20, regs -, len 107, calls 2 | unanchored | unmatched | 0x149CA2 4.9 (none); 0x14A896 -2.5 (len -68, k); 0x1514FB -2.5 (len +100, k) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_SetMaxDistance` | 0x28FE83 | ret 12, regs -, len 36, calls 1 | unanchored | unmatched | 0x14A9C1 4.5 (none); 0x14B25D 4.5 (none); 0x150B7D 3.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_SetMinDistance` | 0x28FEA7 | ret 12, regs -, len 36, calls 1 | unanchored | unmatched | 0x14A9C1 4.5 (none); 0x14B25D 4.5 (none); 0x150B7D 3.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSound_SetDistanceFactor` | 0x2912F4 | ret 12, regs -, len 36, calls 1 | unanchored | unmatched | 0x14A9C1 4.5 (none); 0x14B25D 4.5 (none); 0x150B7D 3.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSound_SetDopplerFactor` | 0x291318 | ret 12, regs -, len 36, calls 1 | unanchored | unmatched | 0x14A9C1 4.5 (none); 0x14B25D 4.5 (none); 0x150B7D 3.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSound_SetRolloffFactor` | 0x2913BB | ret 12, regs -, len 36, calls 1 | unanchored | unmatched | 0x14A9C1 4.5 (none); 0x14B25D 4.5 (none); 0x150B7D 3.8 (none) | no proven anchor in this section; the alignment leaves it unmatched |
| `DirectSoundUseFullHRTF` | 0x28BB69 | ret 0, regs -, len 31, calls 2 | unanchored | unmatched | 0x149AF1 4.0 (calls ±2); 0x149A9F 3.2 (calls ±2); 0x149B10 3.2 (calls ±2) | no proven anchor in this section; the alignment leaves it unmatched |
| `DirectSoundUseLightHRTF` | 0x28BB88 | ret 0, regs -, len 31, calls 2 | unanchored | unmatched | 0x149AF1 4.0 (calls ±2); 0x149A9F 3.2 (calls ±2); 0x149B10 3.2 (calls ±2) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_SetPosition` | 0x28FEEB | ret 20, regs -, len 53, calls 1 | unanchored | unmatched | 0x14A896 1.8 (len -14); 0x14D2B5 0.6 (len +15); 0x149CA2 -2.0 (len +47, calls ±2) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_SetVelocity` | 0x28FF20 | ret 20, regs -, len 53, calls 1 | unanchored | unmatched | 0x14A896 1.8 (len -14); 0x14D2B5 0.6 (len +15); 0x149CA2 -2.0 (len +47, calls ±2) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSound_SetPosition` | 0x291386 | ret 20, regs -, len 53, calls 1 | unanchored | unmatched | 0x14A896 1.8 (len -14); 0x14D2B5 0.6 (len +15); 0x149CA2 -2.0 (len +47, calls ±2) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSound_SetVelocity` | 0x2913DF | ret 20, regs -, len 53, calls 1 | unanchored | unmatched | 0x14A896 1.8 (len -14); 0x14D2B5 0.6 (len +15); 0x149CA2 -2.0 (len +47, calls ±2) | no proven anchor in this section; the alignment leaves it unmatched |
| `CDirectSoundStream_SetMaxDistance` | 0x28F9F8 | ret 12, regs -, len 90, calls 2 | unanchored | unmatched | 0x14A1E1 1.5 (len +43); 0x14A4DD 1.3 (len +29); 0x14AA6E 0.9 (calls ±2, k) | no proven anchor in this section; the alignment leaves it unmatched |
| `CDirectSoundStream_SetMinDistance` | 0x28FA52 | ret 12, regs -, len 90, calls 2 | unanchored | unmatched | 0x14A1E1 1.5 (len +43); 0x14A4DD 1.3 (len +29); 0x14AA6E 0.9 (calls ±2, k) | no proven anchor in this section; the alignment leaves it unmatched |
| `CDirectSoundStream_SetI3DL2Source` | 0x28FD40 | ret 12, regs -, len 86, calls 2 | unanchored | unmatched | 0x14A1E1 1.5 (len +47); 0x14A4DD 0.8 (len +33); 0x14B73D 0.5 (len -15, k) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_Unlock` | 0x28BAF7 | ret 20, regs -, len 5, calls 0 | unanchored | unmatched | 0x14D2B5 0.0 (len +63); 0x14A896 -1.0 (len +34); 0x149CA2 -3.0 (len +95, calls ±3) | no proven anchor in this section; the alignment leaves it unmatched |
| `XAudioDownloadEffectsImage` | 0x28E23D | ret 16, regs -, len 514, calls 27 | unanchored | unmatched | 0x14B27D -21.5 (len -369, calls ±23); 0x14B4BC -21.5 (len -358, calls ±23); 0x14A5A5 -25.5 (len -408, calls ±24, k) | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSound_SetEffectData` | 0x28DD9A | ret 24, regs -, len 42, calls 1 | unanchored | unmatched | none with equal ret | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSoundBuffer_Lock` | 0x28E0DA | ret 32, regs -, len 48, calls 1 | unanchored | unmatched | none with equal ret | no proven anchor in this section; the alignment leaves it unmatched |
| `IDirectSound_SetOrientation` | 0x29133C | ret 32, regs -, len 74, calls 1 | unanchored | unmatched | none with equal ret | no proven anchor in this section; the alignment leaves it unmatched |

#### XPP (3)

| Name | reference | Reference | Bracket | Pick | Others | Why not emitted |
| --- | --- | --- | --- | --- | --- | --- |
| `XInputOpen` | 0x2DAC65 | ret 16, regs -, len 86, calls 4 | backward edge … XInputGetState | 0x1D0DE8 score 6.0, lead 6.0; fails: none | 0x1D2A32 5.1 (none); 0x1D48F5 0.0 (len +145); 0x1D4670 -0.1 (len +27) | anchored on one side only: no anchor below it in reference order |
| `XInputClose` | 0x2DACBB | ret 4, regs -, len 12, calls 1 | backward edge … XInputGetState | 0x1D0E3E score 6.0, lead 6.0; fails: none | 0x1D065D 6.0 (none); 0x1D0A4C 4.2 (none); 0x1D3737 2.5 (none) | anchored on one side only: no anchor below it in reference order; not exclusive in its bracket: 0x1D065D also passes, scoring 6.00 against 6.00 |
| `XInitDevices` | 0x2DA1B3 | ret 8, regs -, len 121, calls 5 | backward edge … XInputGetState | unmatched | 0x1D2279 3.8 (none); 0x1D4FEC 3.1 (calls ±2); 0x1D02C3 3.0 (calls ±3) | anchored on one side only: no anchor below it in reference order; the alignment leaves it unmatched |

## Held-out anchors

Each library anchor, removed from the anchor set and placed by the rest exactly as an unknown name would be. This measures the emission rule on names whose answer is known.

| Anchor | Proven | Bracket without it | Result |
| --- | --- | --- | --- |
| `D3DDevice_SetTexture` | 0x1968C0 | loose | not emitted, no pick: the alignment leaves it unmatched |
| `D3D_InternalRelease` | 0x197310 | backward | not emitted, no pick: anchored on one side only: no anchor below it in reference order; the alignment leaves it unmatched |
| `D3DDevice_SetStreamSource` | 0x1989B0 | inverted | not emitted, pick 0x1989B0 (right): its nearest anchors are in opposite order in the target (a moved block); ambiguous alignment: lead 0.98 < 2.0 |
| `D3DDevice_SetShaderConstantMode` | 0x198C70 | loose | not emitted, no pick: the alignment leaves it unmatched |
| `D3DDevice_CreateVertexShader` | 0x199030 | inverted | not emitted, pick 0x199030 (right): its nearest anchors are in opposite order in the target (a moved block) |
| `D3DDevice_SetVertexShaderConstantNotInlineFast` | 0x199510 | inverted | not emitted, pick 0x199510 (right): its nearest anchors are in opposite order in the target (a moved block) |
| `D3DDevice_DrawVertices` | 0x199E60 | loose | not emitted, no pick: the alignment leaves it unmatched |
| `D3DDevice_DrawIndexedVertices` | 0x199F40 | loose | not emitted, pick 0x199F40 (right): loose bracket and length outside band |
| `D3DDevice_SetRenderState_FogColor` | 0x19A290 | loose | emitted, **correct** |
| `D3DDevice_SetRenderState_CullMode` | 0x19A2F0 | loose | emitted, **correct** |
| `D3DDevice_SetRenderState_StencilEnable` | 0x19A4B0 | inverted | not emitted, pick 0x19A4B0 (right): its nearest anchors are in opposite order in the target (a moved block) |
| `D3DDevice_SetRenderState_StencilFail` | 0x19A540 | inverted | not emitted, pick 0x19A540 (right): its nearest anchors are in opposite order in the target (a moved block) |
| `D3DDevice_SetRenderState_LineWidth` | 0x19A620 | loose | emitted, **correct** |
| `D3DDevice_SetTextureState_TexCoordIndex` | 0x19AC10 | inverted | not emitted, pick 0x19AC10 (right): its nearest anchors are in opposite order in the target (a moved block) |
| `D3DDevice_SetPixelShader` | 0x19BB00 | forward | not emitted, no pick: anchored on one side only: no anchor above it in reference order; the alignment leaves it unmatched |
| `XInputGetState` | 0x1D1028 | backward | not emitted, pick 0x1D1028 (right): anchored on one side only: no anchor below it in reference order |
| `XInputSetState` | 0x1D1094 | forward | not emitted, pick 0x1D2246 (wrong): anchored on one side only: no anchor above it in reference order; ambiguous alignment: lead 0.00 < 2.0; not exclusive in its bracket: 0x1D1094 also passes, scoring 6.00 against 6.00 |

## Validation against the other agents' results

The other `config/found-*.toml` files hold names other agents proved by reading the code. They are never an input to the decisions above; here they serve as a larger set of known answers.

- **Held out against the union.** Taking `config/game.toml` and those files together (19 library names, 2 of them not yet in `config/game.toml`) and removing each name in turn: 5 re-emitted at the proven address, **0 at a different address**, 14 held back.
- **Projection.** With every name those files give merged in as anchors, the alignment emits 10 further names: `D3DDevice_SetPalette` = 0x196A80, `D3DDevice_SetScreenSpaceOffset` = 0x197190, `D3DDevice_Swap` = 0x1983B0, `D3DDevice_SetVertexShader` = 0x1992A0, `D3DDevice_SetVertexShaderConstant1` = 0x199400, `D3DDevice_SetVertexShaderConstant4` = 0x199460, `D3DDevice_SetRenderState_Dxt1NoiseEnable` = 0x19A690, `D3DDevice_SetRenderState_LogicOp` = 0x19AA60, `D3DDevice_SetRenderState_BackFillMode` = 0x19AAC0, `D3DDevice_SetRenderState_VertexBlend` = 0x19AB60.

## Names outside this tool's scope

Target names whose section is not D3D, DSOUND, XPP, XGRPH or XMV (game code and statically linked CRT/XAPI in `.text`, where reference neighbour order says nothing about this game's link order), or that have no reference address:

- `XLaunchNewImageA` (.text): not a library section
- `XMountUtilityDrive` (.text): not a library section (= 0x121465 in game.toml)
- `_CIacos` (.text): not a library section
- `_CIasin` (.text): not a library section
- `crt_acos` (.text): not a library section
- `crt_asin` (.text): not a library section
- `crt_pow` (.text): not a library section (= 0x123934 in game.toml)

## Before merging

This tool identifies addresses; it does not check that the SDK's host body for a name reads this build's data. The SDK runtime uses the XDK 5028 render-state and texture-stage-state tables and the 5028 CDevice layout, and this image is XDK 5028 as well, so the numbering is expected to match - but nothing in this port has exercised it yet. Until one has, the complex render-state setters (every `SetRenderState_*` but `_Simple`) would make the host write 5028 indices into the target state array and can land inside CDevice, the two `NotInline` dispatchers would route by 5028 numbering, and the device-state setters (`SetTexture`, `SetIndices`, `SetStreamSource`, `SetViewport`, `SetTransform`, `SetMaterial`) would read and write 5028 CDevice fields. `SetRenderState_Simple` and the `SetTextureState_*` leaves have no such dependency.

4 of the emitted names fall in those families, so `config/found-align.toml` declares `staged = true`: `tools/merge_symbols.py` skips it unless it is named explicitly. The names: `D3DDevice_SetRenderState_Dxt1NoiseEnable`, `D3DDevice_SetRenderState_LogicOp`, `D3DDevice_SetRenderState_BackFillMode`, `D3DDevice_SetRenderState_VertexBlend`.

## Assessment

Of the 187 library-section target names, 17 were already named in `config/game.toml` when this ran, leaving 170. The alignment proves 10 of those (6%), 10 of which no other agent's file names.

Precision, measured rather than assumed: held out one at a time, the 17 library anchors were re-emitted at a wrong address 0 times (correctly 3 times, the rest held back), and the independent manual results in other agents' files agree with 0 of the 0 emitted names they also give.

Of the 160 names left after this run, 23 have a pick that passes every invariant and is held back only by position or ambiguity (*Strongest leads*), 126 have no pick in their bracket, and the rest have a pick that fails at least one invariant. The automated alignment therefore closes the part of the gap that sits in agreeing brackets with a distinguishing shape; the rest needs a human to read the code, starting from the leads.

Measured against what the other agents found by hand: of this run's 10 names, 10 are in none of their files (`D3DDevice_SetPalette`, `D3DDevice_SetScreenSpaceOffset`, `D3DDevice_Swap`, `D3DDevice_SetVertexShader`, `D3DDevice_SetVertexShaderConstant1`, `D3DDevice_SetVertexShaderConstant4`, `D3DDevice_SetRenderState_Dxt1NoiseEnable`, `D3DDevice_SetRenderState_LogicOp`, `D3DDevice_SetRenderState_BackFillMode`, `D3DDevice_SetRenderState_VertexBlend`); with their files merged in as anchors, the alignment emits 10 names beyond them (`D3DDevice_SetPalette`, `D3DDevice_SetRenderState_BackFillMode`, `D3DDevice_SetRenderState_Dxt1NoiseEnable`, `D3DDevice_SetRenderState_LogicOp`, `D3DDevice_SetRenderState_VertexBlend`, `D3DDevice_SetScreenSpaceOffset`, `D3DDevice_SetVertexShader`, `D3DDevice_SetVertexShaderConstant1`, `D3DDevice_SetVertexShaderConstant4`, `D3DDevice_Swap`). Held out one at a time, it independently re-derives 5 of the 19 library names known so far. So with the anchors available now, the alignment adds little beyond the manual work; its value is confirmation by an independent method and the ranked leads above.

Why the yield is bounded, from the rejection table:

- **Block moves.** Link order holds inside an object, not across a section, so a name is only placed between anchors that agree with each other. Names whose nearest anchors disagree, or that have an anchor on one side only, cannot be emitted however good their candidate looks.
- **Identical-looking runs.** Runs of setters with the same shape (same ret, length, call count and no distinguishing constant) are told apart only by order; the tool refuses to emit those, by design.
- **Absent or rewritten functions.** A title links only what it calls, so this image may lack APIs the reference build has. A name the alignment leaves unmatched has nothing in its bracket with the same ret that scores positively: either it is not in this image (a correct zero), or it moved out of its bracket or was rewritten past what these invariants recognise. The *Others* column is where to look for the latter.
- **Length drift.** this image and the reference build are separate compilations; functions rewritten between them fail the length band, and without a distinctive hardware constant they stay unproven.

Each run uses whatever `config/game.toml` holds. Every name merged into it becomes an anchor that narrows the brackets around its neighbours, so rerun the tool after each merge; the held-out-anchor table above is the running check that the rule stays safe as the anchor set grows.
