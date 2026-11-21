# ISO Extraction Record

## Image

`BMX XXX (USA).xiso.iso`, 792,788,992 bytes, at the repository root.

## Tool

`tools/xiso_extract.py` — a stdlib-only XDVDFS reader with subcommands `info`, `list`, and `extract`.

## Reproduce

```
python3 tools/xiso_extract.py info "BMX XXX (USA).xiso.iso"
python3 tools/xiso_extract.py list "BMX XXX (USA).xiso.iso"
python3 tools/xiso_extract.py extract "BMX XXX (USA).xiso.iso" assets
```

## Volume geometry

Measured on the image above:

- Partition base: `0x00000000` — the image is a bare game partition, not a full dual-layer dump.
- Root directory sector: 264 (offset `0x84000`).
- Root table size: 48 bytes.
- Volume FILETIME: `0x01C27BB768BAF630`.
- Files: 328.
- File data: 791,817,810 bytes (755.1 MiB).

## Contents

- `assets/default.xbe`: 2,207,744 bytes, magic `XBEH`, SHA-1 `666619b4b103b41c33f66d07ed4ee9245e2df934`.
  Title `BMX XXX` (`0x4143000E`, AC-14), retail, north_america / dvd_x2, XDK 5028, entry
  `0x0011C8A4`, base `0x00010000`.

The extracted tree: `default.xbe` beside a single `media/` folder, which holds the fonts, the
XACT sound bank, `Scene.txt` and a flat `assets/` tree of the game's own data (`.zal` archives per
subsystem, per-sport movie folders, WMA tracks, level and editor data).

| Path | Files | Bytes | Notes |
|---|---:|---:|---|
| `media/assets/movies/` | 36 | 371,757,056 | `.XMV` movies, in per-sport folders (CompEdge, and others) |
| `media/assets/audio/` | 79 | 180,483,776 | `.WMA` tracks, `.zsd` cutscene audio |
| `media/assets/create/` | 14 | 102,694,512 | create-a-rider data |
| `media/assets/levels/` | 98 | 94,267,302 | level data |
| `media/assets/editor/` | 50 | 5,460,955 | editor data |
| `media/assets/models.zal` | 1 | 21,442,720 | model archive |
| `media/assets/uilib.zal` | 1 | 4,467,680 | UI archive |
| `media/assets/motgame.zal` | 1 | 3,513,440 | motion archive (gameplay) |
| `media/assets/screens/` | 3 | 2,211,840 | |
| `media/assets/replay.zal` | 1 | 1,394,080 | |
| `media/assets/string.zal` | 1 | 563,968 | |
| `media/assets/motmenu.zal` | 1 | 301,408 | motion archive (menus) |
| `media/wave.xpr` | 1 | 317,440 | |
| `media/Fonts/` | 5 | — | `.Abc` / `.Tga` fonts |
| `media/` | 5 | — | `dsstdfx.bin`, `implicit.xpr`, `scratchimg.bin`, `Scene.txt`, `vssver.scc` |

`default.xbe` is the only file at the root.

## Notes

The extracted tree in `assets/` and the ISO itself are the user's own game data. They are never
committed and live only in `assets/`. The SDK can also read the ISO directly.
