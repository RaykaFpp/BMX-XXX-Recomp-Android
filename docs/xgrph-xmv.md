# XGRPH (XGRAPHCL) and XMV survey — BMX XXX (USA), XDK 5028

## Host requirement verdict: none

`sdk/runtime` contains **no** reference to XGrph/XGRAPH/XMV and no `HLE_STDCALL` name containing
Movie/Video/Xmv (checked across `sdk/runtime/**` — the xdk runtime files are bink.cpp,
crt_math.cpp, d3d8.cpp, dsound.cpp, xapi.cpp, xnet.cpp; BINK has its own lane, XMV does not).
The host therefore replaces nothing from either section:

- **XGRPH** (0x1A9480, 157 KB, XGRAPHCL 1.0.5028): the 2D blitter/graphics helper library runs
  entirely as guest code. It issues draws through the D3D push-buffer paths the host already owns
  (D3D_* symbols + the Walk machinery), so it needs no names unless a trap lands inside it.
- **XMV** (0x16DFA0, 163 KB, XMV 1.0.5028): the video decoder runs as guest code and writes
  decoded frames into guest surfaces, which the host renderer picks up as textures — the same
  path urbz-recomp (XDK 5849, also XMV-linked) uses with no XMV names.

Both sections are in `code_sections`, so their functions ARE recompiled; the reference signature
sets carry no names for either section (verified: the 5558/5849 sets have no XGRPH/XMV `sec`
values), which matches the host's zero requirement — expected zeros, not gaps.

## If a future trap lands here

Name the trapping function into `config/found-xgrph.toml` from its body shape (XGRPH: DPBLT push
tokens, surface-header walks; XMV: the `XMV`/`WMDM` container magics and packet-size constants via
xrefs from .data strings) — there is no sibling precedent to lean on; no port on disk names either
section.
