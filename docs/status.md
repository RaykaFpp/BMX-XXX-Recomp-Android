# Status — BMX XXX (USA) port, XDK 5028

Honest state as of 2026-10-21. Evidence for every claim: `docs/boot-log.md` (runs 0–40),
`config/game.toml` (per-address comments), `config/found-dsound.toml`, `sdk/xdk/5028/layout.toml`
(per-line proofs).

## What works (verified by runs, frame dumps and logs)

- Native Linux build (Vulkan + SDL3); `./build.sh` end to end.
- Boot to gameplay with picture and sound, driven unattended with `BMX_STEP` (run 40): loading
  screen, Z-Axis splash, intro movies, title screen, "Checking hard disk" / "Save game not found",
  main menu, Hardcore Tour, level select (live level previews), the loading screen, the Bronx level
  (`CHL_MULY`) with its challenge briefing, then riding: rider, bike, traffic, crashes, HUD.
  60 fps in the level at about 600 draws a frame; no errors over 230 s.
- Save drive: XAPI mounts `T:`, `U:` and `Z:` (the DVD authentication probe is answered), and the
  game writes its title metadata under `hdd/E/UDATA/4143000e`.
- Audio: DirectSound HLE streams and buffers; menu music and the level's WMA soundtrack start.
- The menu UI's own shader management (`LoadVertexShader` / `SelectVertexShader`), its dynamic
  vertex-buffer pool (fence-gated push-buffer write callbacks), clears and the library's pushed
  render state all reach the host.

## Untested

Completing a challenge, saving and loading a game, the other levels, multiplayer, rider editor,
Acclaim extras, options. Input was scripted pad presses only; feel and keyboard mapping in play are
unchecked.

## Known gaps

- `D3DDevice_DrawIndexedVerticesUP` (0x199CE0, one call site) still runs guest code; the host has
  no HLE for it. If that path draws garbage or crashes, it needs one.
- DSOUND: 33 names placed, 44 left 0 rather than guessed; `config/found-dsound.toml` lists what was
  proven and how. Of the game's direct calls into DSOUND, five unnamed targets still run guest-side
  without trouble so far: 0x149BAC, the format builders 0x149C1F/0x149C24, 0x14A8BD, 0x14AA6E.

## Symbol/naming state

- 79 of 242 reference names placed, every one with in-image evidence comments.
- 8 `[abi]` rows (5028 LTCG register conventions), 11 `[data]` rows, 4 extra entry points.
- `sdk/xdk/5028/layout.toml`: 36/45 offsets proven from this image (9 UNPROVEN-flagged from 5558).
- Render-state numbering: same as 5849, no override table needed (`docs/render-states-5028.md`).
- XGRPH/XMV: host replaces nothing; sections run guest-side by design (`docs/xgrph-xmv.md`).
- Kernel coverage: `docs/kernel-coverage.md`. XBE identity: `docs/xbe-analysis.md`.

## Not done

- Input feel, overlay settings panel adaptation, timing investigation, picture rect, movie
  upscaling.
- Release packaging: the `bmxxx-port` SDK branch has to be pushed before any tag.

## Build/run

```
./build.sh                     # linux-release preset, needs clang/cmake/ninja
out/build/linux-release/BMX    # run from repo root; assets/ beside it (bring your own disc)
```

The SDK lives in `sdk/` on fork branch `bmxxx-port` (unpushed local commits).
