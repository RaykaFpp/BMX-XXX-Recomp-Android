# Branding & UI Contract — Xbox Recomp → Android

> **Status:** v1.0 — diekstrak dari *The Sims 2 Recomp* **v1.5.6** (`versionCode 17`).
> **Tujuan:** semua port game memakai branding, watermark, performance overlay, touch pad,
> urutan Back, dan skema versi yang **identik**. Yang berbeda hanya judul game, package,
> folder data, ikon, dan nomor versi.
>
> **Cara pakai:** salin file ini ke `docs/branding.md` di repo port baru. AI **wajib**
> membacanya sebelum Fase 4.5 (branding pass) dan tidak boleh mengubah angka di sini tanpa
> alasan teknis yang jelas.

---

## 0. Aturan emas

1. **Branding bukan setting.** Tidak ada toggle, tidak ada timer, tidak ada "sembunyikan
   credit". Credit tampil selama game berjalan.
2. **Angka di dokumen ini adalah kontrak.** Kalau harus berubah, ubah di satu tempat
   (konstanta) dan perbarui dokumen ini.
3. **Global vs per-game** (tabel §1): hanya kolom "per-game" yang boleh berbeda.
4. **UI, dialog, log, dan pesan error berbahasa Inggris.** Credit tidak diterjemahkan.
5. **Jangan menaruh branding di dalam render target game.** Watermark dan overlay adalah
   layer host (ImGui), supaya tetap tajam di resolusi apa pun dan tidak ikut letterbox.
6. **Satu sumber kebenaran:** `src/common/overlay.h` (`kCopyright`) + `app::kGame.version`.
   Jangan menulis ulang string credit di file lain.

---

## 1. Branding lock table

| Token | Nilai | Global? |
| --- | --- | --- |
| Author | `RaykaFpp` | **ya** |
| Tag | ` (KopexInd)` | **ya** |
| Credit lengkap | `By RaykaFpp (KopexInd)` | **ya** |
| Warna segmen 1 (`By `) | `214, 222, 235, 175` | **ya** |
| Warna segmen 2 (`RaykaFpp`) | `255, 255, 255, 240` | **ya** |
| Warna segmen 3 (` (KopexInd)`) | `122, 188, 255, 225` | **ya** |
| Accent rule | `92, 166, 255, 205`, 2 px | **ya** |
| Ukuran watermark | `clamp(H/1080*36, 22, 72)` px | **ya** |
| Font watermark | Montserrat SemiBold, 4× raster | **ya** |
| Posisi watermark | kanan atas, tanpa background | **ya** |
| Format footer settings | `<version>  \|  By RaykaFpp (KopexInd)` | **ya** |
| Format baris 1 log | `<version>  \|  By RaykaFpp (KopexInd)` | **ya** |
| Touch palette | lihat §5 | **ya** |
| Perf overlay default Android | `Simple`, `100%`, ON | **ya** |
| Perf overlay default desktop | `Advanced`, `100%`, OFF | **ya** |
| Urutan Back | editor → settings → menu → exit | **ya** |
| Dynamic resolution | manual, default OFF | **ya** |
| Judul game (`title`, `short_title`) | per game | tidak |
| Nama folder data (`name`) | per game, PascalCase tanpa spasi | tidak |
| Log prefix (`log`) | per game, lowercase tanpa spasi | tidak |
| Package / applicationId | per game | tidak |
| Launcher label | = `title` | tidak |
| Ikon aplikasi | per game | tidak |
| Splash desktop | per game (opsional) | tidak |
| Versi awal | `v1.0.0` / `versionCode 1` | tidak |

---

## 2. Di mana branding wajib muncul

| Tempat | Nilai | File |
| --- | --- | --- |
| Launcher label | `<GameInfo.title>` | `android/<game>/src/main/res/values/strings.xml` (`app_name`) |
| Activity label | `@string/app_name` | `AndroidManifest.xml` |
| Watermark in-game | `By RaykaFpp (KopexInd)` | `src/common/overlay.cpp` (`DrawLaunchMark`) |
| Footer panel settings | `<version>  \|  By RaykaFpp (KopexInd)` | `src/common/overlay.cpp` |
| Baris pertama log | `<version>  \|  By RaykaFpp (KopexInd)` | `sdk/runtime/app/main_sdl.cpp` (sudah ada) |
| Metadata APK | `versionCode`, `versionName` | `android/<game>/build.gradle` |
| Ikon | `@mipmap/ic_launcher` (5 density) | `android/<game>/src/main/res/mipmap-*` |
| Splash (desktop saja) | `splash.png` / `splash.bmp` di samping exe | `GameInfo.splash` |

Aturan konsistensi:

- **Launcher label = `GameInfo.title`.** Kalau launcher menulis "The Sims 2" tapi window
  menulis "Sims 2", itu bug branding.
- **`GameInfo.version` = `"v" + versionName`.** Contoh: Gradle `1.5.6`, runtime `v1.5.6`.
- **`GameInfo.name`** (folder data) tidak boleh mengandung spasi/simbol; contoh `Sims2`,
  `Sims2BustinOut`, `GtaViceCity`.
- **`GameInfo.log`** lowercase, tanpa spasi; contoh `sims2`, `bustinout`.
- **Splash tidak jalan di Android** (satu surface, tanpa relaunch); jangan mengandalkannya
  untuk branding di HP.

---

## 3. Watermark — spesifikasi persis

### 3.1 Teks dan warna

Tiga segmen, digambar berurutan:

| # | Teks | RGBA |
| --- | --- | --- |
| 1 | `By ` | `(214, 222, 235, 175)` |
| 2 | `RaykaFpp` | `(255, 255, 255, 240)` |
| 3 | ` (KopexInd)` | `(122, 188, 255, 225)` |

### 3.2 Geometri

```cpp
const float px  = std::clamp(display_h / 1080.0f * 36.0f, 22.0f, 72.0f);
const float pad = px * 0.55f;
const float x   = std::max(pad, display_w - text_width - pad);
const float y   = pad * 0.70f;
```

- Skala dari **tinggi** layar, bukan lebar: 36 px @1080p, minimum 22 px, maksimum 72 px.
- `text_width` = jumlah lebar ketiga segmen pada `px`.
- Posisi kanan atas; `x` tidak pernah kurang dari `pad` (layar sempit).

### 3.3 Gaya

- **Tanpa background, plate, border, atau timer.**
- **Shadow:** offset `px * 0.045`, hitam alpha `145`, digambar di bawah setiap segmen.
  Ini yang menjaga teks putih tetap terbaca di langit/salju.
- **Accent rule:** bar vertikal 2 px, tinggi `px * 0.62`, di `x - px * 0.42`,
  vertikal center, warna `(92, 166, 255, 205)`.
- **Layer:** `ImGui::GetForegroundDrawList()` — di atas UI game dan touch pad.
- **Sembunyi hanya** saat panel settings full-screen terbuka (footer panel sudah memuat
  credit). Selain itu selalu terlihat, termasuk saat performance overlay terbuka.

### 3.4 Font

- File: `fonts/Montserrat-SemiBold.ttf` (SIL OFL, ikut di APK assets).
- Glyph range: `0x20–0x7E` saja (95 glyph), bukan Latin lengkap.
- `RasterizerDensity = 4.0`, `OversampleH = 1`, `OversampleV = 1`.
- `FontDataOwnedByAtlas = false`; buffer font harus **static** (hidup lebih lama dari atlas).
- Kalau file hilang: fallback ke font bawaan, log sekali, **jangan crash**.
- **Wajib:** `io.Fonts->AddFontDefault()` **sebelum** `AddFontFromMemoryTTF`.
  Tanpa ini font 30 px menjadi `Fonts[0]` dan seluruh UI membesar ~2.3×.
- Simpan pointer hasilnya (`g_mark_font`) dan pakai **hanya** untuk watermark; jangan
  pernah `ImGui::GetFont()` untuk credit.

### 3.5 Known limitation

Belum ada inset display-cutout. Di HP dengan punch-hole di sudut kanan atas, credit bisa
tertutup kamera. Kalau user melaporkan itu, offset `y` dengan safe-area inset dari SDL
(`SDL_GetWindowSafeArea`) — jangan menggeser ke kiri tanpa alasan.

---

## 4. Performance overlay — spesifikasi persis

### 4.1 Default

| Field | Android | Desktop |
| --- | --- | --- |
| `show_perf` | `true` | `false` |
| `perf_style` | `0` = Simple | `1` = Advanced |
| `perf_scale` | `100` | `100` |

Disimpan di `settings.toml` sebagai `show_perf`, `perf_style`, `perf_scale`.

### 4.2 Toggle dan posisi

- Toggle: tombol **STATS** (touch) / **F2** (desktop).
- Posisi: kiri atas, flush:
  `(WindowPadding.x * fs, WindowPadding.y * fs)`.
- Sengaja di atas tombol HOME/STATS (yang di `y ≈ 0.095H`), supaya tidak saling menutup.
- Background alpha `0.52`.
- Flag window: no decoration, no saved settings, no focus, no move, no nav, no mouse input.
- `ImGuiConfigFlags_NavEnableGamepad` dibersihkan **setiap frame** — pad milik game.
- **HUD:** tombol Back tidak mengonsumsi overlay ini.

### 4.3 Skala font

```cpp
const float percent = std::clamp(perf_scale, 50.0f, 200.0f) / 100.0f;
#if defined(__ANDROID__)
const float fs = 0.45f * percent;   // ≈17 px @1080p pada 100%
#else
const float fs = percent;
#endif
```

Panel performa **tidak** mengikuti density panel settings.

### 4.4 Simple (default ponsel)

Satu baris: `FPS | CPU | GPU | RAM`.

- Label dim, value terang, pemisah `|` berupa teks (bukan table border — table membuat
  panel melebar di ponsel).
- **FPS:** bilangan bulat.
- **CPU:** total proses / jumlah core online, clamp `0–100%` (bukan `0–800%`).
- **GPU:** ms per frame kalau timestamp tersedia; kalau tidak persen busy; kalau tidak
  ada data `--`.
- **RAM:** `used/total GB` (fallback `used GB`, lalu `--`).
- Window `AlwaysAutoResize`; tinggi mengikuti satu baris.

### 4.5 Advanced (default desktop)

Lebar `280 * ui_scale * fs`, tinggi auto. Isi berurutan:

1. `fps`, `ms` terakhir, `avg`, `max`.
2. Graph frame-time: ring **120 sample** (~2 detik @60 fps), tinggi
   `38 * ui_scale * fs`, skala `0 .. max*1.25+1`.
3. `cpu` — total + 2 thread tersibuk.
4. `gpu` — ms + `busy %` (kalau ada).
5. `ram` — used/free GB.
6. `render` — `WxH`, `drs N%` (kalau aktif), `draws`, `passes`.
7. `frame` — `draw ms`, `present ms`.
8. `game` — `dt ms`, `speed ×`, nama frame-step mode.
9. Hint: `STATS button toggles this, F1 settings`.

### 4.6 Baris di panel settings

- Checkbox: `Performance overlay`
- Combo: `Overlay style` → `Simple (one row)`, `Advanced (graph)`
- Slider: `Overlay size` 50–200%
- Masing-masing punya `(?)`.

Jangan menaikkan default ponsel ke Advanced.

---

## 5. Touch pad — spesifikasi persis

### 5.1 Satuan dan geometri

- Semua posisi dalam **height units**: `x` fraksi lebar, `y` fraksi tinggi, `r` fraksi
  tinggi.
- Offset horizontal dibagi aspect (`1/aspect`) supaya lingkaran tetap bulat di 16:9 dan
  20:9, bukan melar.
- **HOME & STATS:** kiri atas, `(0.055, 0.095)`, `r = 0.040`, jarak `0.100/aspect`.
  Jangan taruh di kanan atas — tap penutup pernah nyasar ke START.
- Sticks: kiri `(0.165, 0.720, 0.125)`, kanan `(0.805, 0.720, 0.115)`.
- D-pad: pusat `(0.165, 0.430)`, `r = 0.041`, jarak `0.090`.
- Face diamond: `r = 0.054`, offset `0.085`, `y = 0.450`, margin kanan `0.10H`.
- Top row (BACK/START/BLK/WHT): `y = 0.095`, `r = 0.044`, jarak `0.122/aspect`.
- Shoulders (LT/RT): `x` margin `0.10H`, `y = 0.175` / `0.295`, `r = 0.048`.

### 5.2 Perilaku

- Finger di-bind ke kontrol saat **down**, dilepas saat **up**. Geser keluar lingkaran
  tidak boleh menghilangkan input (stick tetap mengarah, tombol tetap ditekan).
- Reset semua finger saat gamepad connect/disconnect.
- **Gamepad fisik connect** → separuh game pad disembunyikan; HOME tetap; editor layout
  selalu menampilkan semua.
- Panel settings terbuka → pad disembunyikan kecuali tombol yang menutupnya.
- HOME = settings (F1), STATS = performance (F2). Keduanya host control: input tidak
  pernah diteruskan ke guest.
- HOME yang ditekan juga melepas semua tombol game yang sedang ditahan.

### 5.3 Warna

| Token | RGBA |
| --- | --- |
| base | `(18, 20, 28, 90)` |
| line | `(255, 255, 255, 90)` |
| hot (aktif) | `(70, 170, 255, 150)` |
| text | `(255, 255, 255, 190)` |
| host idle | `(18, 20, 28, 120)` |

Semua di-fade oleh opacity global.

### 5.4 Editor layout

- SIZE 60–160% (global), OPACITY 25–100%, per-kontrol 50–200%.
- Setiap baris punya kotak reset `100%`.
- DONE menyimpan `touch_layout.txt`; RESET mengembalikan default.
- Menyimpan tuning saja **tidak boleh** mematikan layout default yang mengikuti aspect.
- Hapus `touch_layout.txt` = reset.

---

## 6. Panel settings

- F1 / HOME. Di ponsel dua kolom: Display kiri, Graphics kanan, cheats full width di bawah.
- Scroll di child area sendiri; footer `Apply / Save / Close` + `^ / v` tetap di bawah.
- Setiap baris punya `(?)` berisi satu kalimat.
- `Apply` langsung berlaku; `Save` juga menulis `settings.toml`.
- Footer: `<version>  |  By RaykaFpp (KopexInd)`.
- Di Android tidak ada pilihan display mode / window size (surface selalu fullscreen).

---

## 7. Urutan Back

```
editor layout  →  panel settings  →  menu game  →  dialog keluar
```

- Back pertama saat gameplay: kirim **START sintetis** untuk membuka menu game.
- Back kedua: dialog "Quit the game?".
- Overlay performa **tidak** termasuk urutan ini (HUD).
- `onBackPressed()` di activity **tidak boleh** memanggil `super` (default-nya menutup app).

---

## 8. Versi dan nama APK

- `versionName`: `major.minor.patch` (contoh `1.5.6`).
- `versionCode`: integer, **selalu naik** setiap rilis.
- `GameInfo.version`: `"v" + versionName` (contoh `v1.5.6`).
- Nama file APK: `<ExeName>-android-arm64-v<versionName>.apk`
  (contoh `Sims2-android-arm64-v1.5.6.apk`).
- Sertakan `sha256sum` di laporan ke user.
- Jangan menurunkan `versionCode`; APK tidak akan bisa update di atas versi lama.
- Kalau signature berubah, user harus uninstall (data di folder luar tetap aman).

---

## 9. Yang boleh berbeda per game

| Item | Contoh |
| --- | --- |
| `title` / `short_title` | `The Sims 2` / `The Sims 2` |
| `name` (folder data) | `Sims2`, `Sims2BustinOut` |
| `log` prefix | `sims2`, `bustinout` |
| `package` / `applicationId` | `com.sims2.recomp` |
| Launcher label | sama dengan `title` |
| Ikon | 5 PNG mipmap dari master 512×512 |
| Splash desktop | `splash.png` (opsional) |
| Versi awal | `v1.0.0` / `versionCode 1` |
| Cheat object | `0` kalau belum dilacak (jangan menebak) |
| `picture_top/height` | sesuai game (lihat handoff §7) |

**Tidak boleh berbeda:** teks/ warna/ ukuran/ posisi watermark, font, format footer,
format log, palet & geometri touch, default perf overlay, urutan Back, DRS manual.

---

## 10. Branding audit

### 10.1 Cek teks (sebelum build)

```sh
# Tidak boleh ada sisa nama/package game lama
grep -rn "com\.sims2\|Sims2\|The Sims 2" \
  --include="*.gradle" --include="*.xml" --include="*.java" \
  --include="*.cpp" --include="*.h" --include="*.toml" --include="*.sh" .
```

Yang **boleh** tersisa hanya di dokumentasi/credit history, bukan di kode.

### 10.2 Cek APK

```sh
aapt2 dump badging app-release.apk | head -8
# package name, versionCode, versionName, application-label, native-code

unzip -l app-release.apk | grep -E "mipmap|assets/fonts"
# ikon + Montserrat + OFL ikut

apksigner verify --print-certs app-release.apk
```

### 10.3 Visual QA (wajib, 4 ukuran)

| Layar | Yang dicek |
| --- | --- |
| 1280×720 (720p) | watermark ≥ 22 px, tidak menutupi HOME/STATS |
| 1920×1080 (16:9) | watermark 36 px, shadow terbaca di scene terang |
| 2400×1080 (20:9) | watermark tidak terpotong, touch tidak melar |
| 1024×768 (4:3 tablet) | watermark tidak menabrak tepi, D-pad tetap bulat |

Cek juga:

- [ ] Panel settings: footer menampilkan versi + credit.
- [ ] Log baris pertama: versi + credit.
- [ ] Launcher: label dan ikon benar.
- [ ] Watermark hilang saat panel settings terbuka, muncul lagi setelah ditutup.
- [ ] Perf overlay Simple: tidak menutupi HOME/STATS; Advanced: graph muncul.
- [ ] Scale 50% dan 200% tidak memotong teks.

### 10.4 Cek versi

- [ ] `versionCode` naik dibanding rilis sebelumnya.
- [ ] `versionName` = `GameInfo.version` tanpa `v`.
- [ ] Log dan panel menampilkan versi yang sama.

---

## 11. Recipe copy-paste

### 11.1 Konstanta

`src/common/overlay.h`:

```cpp
inline constexpr const char* kCopyright = "By RaykaFpp (KopexInd)";
```

Jangan menduplikasi string ini. Untuk segmen watermark, pecah dari konstanta yang sama
atau tulis tiga literal di satu fungsi (`DrawLaunchMark`) — jangan di tempat lain.

### 11.2 Ukuran watermark

```cpp
float MarkPx(float display_h) {
    return std::clamp(display_h / 1080.0f * 36.0f, 22.0f, 72.0f);
}
```

### 11.3 Urutan gambar

```cpp
ImDrawList* dl = ImGui::GetForegroundDrawList();
const float px  = MarkPx(io.DisplaySize.y);
const float pad = px * 0.55f;
const float y   = pad * 0.70f;
// 1. hitung lebar tiga segmen
// 2. x = max(pad, W - total - pad)
// 3. shadow tiap segmen di (x + px*0.045, y + px*0.045), hitam 145
// 4. teks tiap segmen di (x, y) dengan warna tabel §3.1
// 5. accent rule 2 px di x - px*0.42, tinggi px*0.62
```

### 11.4 `GameInfo` branding

```cpp
.title       = L"<Judul Lengkap>",
.short_title = L"<Judul Pendek>",
.name        = L"<FolderData>",
.log         = "<prefix>",
.version     = "v1.0.0",
.settings    = "settings.toml",
.splash      = L"splash",
```

### 11.5 strings.xml

```xml
<resources>
    <string name="app_name">Judul Lengkap</string>
</resources>
```

`app_name` **harus sama** dengan `GameInfo.title`.

---

## 12. Definition of done (branding)

1. Launcher label, ikon, dan `GameInfo.title` sama.
2. Watermark `By RaykaFpp (KopexInd)` terlihat di 4 ukuran layar, ukuran dan warna sesuai
   §3, tidak tertutup UI game.
3. Footer settings dan baris pertama log memuat versi + credit yang sama.
4. Perf overlay default Android = Simple ON; desktop = Advanced OFF; scale 50–200%.
5. Touch pad: HOME/STATS kiri atas, finger capture, editor SIZE/OPACITY berfungsi.
6. Back: editor → settings → menu → exit; overlay performa tidak mengonsumsi Back.
7. `versionCode` naik, `versionName` cocok dengan `GameInfo.version`.
8. APK tidak memuat aset game; hanya kode, resource, font, dan ikon.
