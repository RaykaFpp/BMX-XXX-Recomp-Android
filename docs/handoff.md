# Xbox → Android Static Recompilation — Port Handoff Playbook

> **Asal dokumen:** proyek *The Sims 2 Recomp* (Android **v1.5.6**, `versionCode 17`, package
> `com.sims2.recomp`) + *Bustin' Out* (`com.sims2.bustinout`). Stack: **XboxXBERecomp**
> (static recompilation XBE → C++, XDK HLE, Vulkan/D3D12, SDL3) + APK Android arm64.
>
> **Tujuan dokumen:** sesi AI baru harus bisa **build APK dan boot game tanpa mengulang
> debugging dari nol**. Yang tersisa hanya bug nyata milik game tersebut.
>
> **Cara pakai:** taruh file ini di root repo baru (atau lampirkan ke sesi baru), lalu suruh AI
> membacanya sampai habis **sebelum** menyentuh file. Bagian 2 adalah pesan pertama yang harus
> dikirim AI ke user.
>
> **Branding contract:** `UI_BRANDING_CONVENTIONS.md` (file terpisah, wajib dibaca dan disalin
> ke `docs/branding.md`). Watermark, performance overlay, touch pad, dan urutan Back **tidak
> boleh dikarang ulang per game** — ikuti kontrak itu.

---

## 1. Aturan main untuk AI

1. **Jangan mulai dari nol.** Pipeline build, packaging, storage, touch, overlay, dan triage
   crash di dokumen ini sudah terbukti. Pakai itu.
2. **Tanya sedikit, lalu kerjakan.** Hanya tanyakan hal yang benar-benar tidak bisa dicek
   sendiri (bagian 2). Jangan minta user memilih arsitektur, versi Gradle, atau nama simbol.
3. **Desktop dulu, APK kedua.** Kalau ada mesin Linux/Windows, boot di desktop lebih cepat
   di-debug (log, gdb, renderdoc). Kalau tidak ada, langsung Android juga boleh — tapi baca
   bagian 8 sebelum menyimpulkan "game-nya rusak".
4. **Jangan pernah commit/distribusi:** XBE, ISO, hasil ekstrak game, keystore, password.
5. **Jangan ubah `generated/`.** Isinya ditulis ulang setiap recompile.
6. **Satu perubahan, satu build, satu tes.** Recompile guest bisa 30–90 menit; jangan
   menumpuk 10 dugaan dalam satu build.
7. **Log dulu, opini belakangan.** Setiap gejala harus dipetakan ke baris log / `logcat`
   sebelum mengubah kode.
8. **Branding mengikuti kontrak.** Watermark, perf overlay, touch, dan Back memakai
   `UI_BRANDING_CONVENTIONS.md`. Jangan mendesain ulang per game; yang berubah hanya judul,
   package, folder, ikon, dan versi.

---

## 2. Pesan pertama yang dikirim AI ke user (siap tempel)

> Bro, biar APK-nya langsung jadi dan kita nggak ngulang debugging dari nol, jawab 6 hal ini:
>
> 1. **Game apa + region XBE-nya?** (USA / PAL / JPN). Kalau sudah punya filenya, taruh di
>    `assets/` dan kasih tau nama filenya.
> 2. **Nama file XBE-nya apa?** (`default.xbe`, `Bustin-default.xbe`, atau lain)
> 3. **Nama folder data di HP mau apa?** Nanti jadi `/storage/emulated/0/<nama>`.
>    Contoh: `Sims2`, `Sims2BustinOut`.
> 4. **Nama app di launcher + package id?** Contoh: `The Sims 2` / `com.sims2.recomp`.
> 5. **HP target:** Android versi berapa, arm64 kan? (butuh Vulkan 1.0, Android 9+)
> 6. **Attribution di pojok layar?** Default: `By RaykaFpp (KopexInd)`.
>
> Kalau ada yang belum tau, bilang **"terserah"** — aku pakai default yang aman dan lanjut build.

### Yang TIDAK perlu ditanyakan (cek sendiri)

| Hal | Cara cek |
| --- | --- |
| Region / Title ID / XDK / SHA-1 XBE | `python tools/xbe_info.py assets/<xbe> --json build/xbe_info.json` |
| Versi NDK / SDK / Gradle | `android/build.sh` sudah auto-detect; jangan tanya |
| Layout `DATA/`, `movies/` | lihat isi folder hasil ekstrak |
| Nama fungsi XDK yang belum ketemu | `config/game.toml` + `docs/analysis-xdk-gaps.md` |
| Apakah device support Vulkan | `adb shell dumpsys | grep -i vulkan` atau install APK, lihat log |

### Setelah user menjawab

Konfirmasi balik dalam 1 pesan pendek:

```
Oke, target:
- Game: <title> (<region>), XBE: <file>, SHA-1: <sha>
- Data folder: /storage/emulated/0/<Folder>
- App: <label> / <package>
- Build: arm64-v8a, minSdk 28, targetSdk 35
Rencana: generate config → recompile → libmain.so → APK → push data → boot → baru debugging.
```

Lalu langsung kerjakan bagian 5. Jangan minta izin per langkah.

---

## 3. Model mental stack (5 menit)

```
retail XBE (x86 Xbox)
   │  xbe_symbols  (host tool, baca XBE + signature XDK)
   ▼
config/game.toml          ← daftar fungsi, entry point, partitions, [symbols] XDK
   │  xbe_recomp  (host tool, dijalankan saat build)
   ▼
generated/<game>/*.cpp    ← satu fungsi C++ per fungsi guest (JANGAN diedit)
   │  + src/<game>/*.cpp  ← hook/override milik port
   │  + sdk/runtime/*     ← kernel HLE, XDK HLE, D3D12/Vulkan, SDL3, ImGui
   ▼
libmain.so (arm64)  →  APK (Java activity + resources + libmain.so)
```

- **Guest code** = hasil recompile. **Host code** = semua yang kita tulis.
- Game hanya membaca **Xbox pad**. Keyboard/mouse dan layar sentuh diterjemahkan jadi pad
  port 0.
- Di Android, `ExeDir()` bukan path binary, tapi **folder data** yang dipilih saat startup
  (`/storage/emulated/0/<GameInfo.name>` atau SD card). Semua `settings.toml`, `logs/`,
  `hdd/`, `shadercache/` ikut di situ.
- Renderer: **Vulkan 1.0** di Android/Linux, D3D12 di Windows. HLSL → SPIR-V 1.0.

### Peta repo (template)

| Path | Isi | Disentuh? |
| --- | --- | --- |
| `assets/<xbe>` | XBE + `DATA/` + `movies/` (tidak di-commit) | ya, user |
| `config/<game>.toml` | output `xbe_symbols`, lalu dikoreksi tangan | ya |
| `generated/` | output `xbe_recomp` | **tidak** |
| `src/common/` | overlay, touch, keyboard pad, profiler | ya (reuse) |
| `src/<game>/` | `game_info.cpp`, `hooks.cpp` | ya |
| `sdk/` | submodule XboxXBERecomp (runtime + recompiler) | hanya kalau perlu patch |
| `android/build.sh` | host tools → `libmain.so` → strip → Gradle | ya (copy/rename) |
| `android/app/` | module APK: manifest, activity, resources, jniLibs | ya |
| `docs/android.md` | catatan Android proyek ini | referensi |
| `docs/status.md` | riwayat bring-up | referensi |

**Sumber SDK / provenance (jangan tertukar):** `sdk/` **bukan** fork dari
`abilliontokens`. Sumber resminya `https://github.com/RaykaFpp/XboxXBERecomp` branch
`bmx3x-android` (commit `4ffa27140cb17470864759d3849dae11dcb2348d`, tree persis 120 file) —
fork dari `TGP482/XboxXBERecomp` (MIT). `abilliontokens` hanya **kredit lineage patch Android**,
bukan upstream dan bukan sumber repo. `.gitmodules` dan `FetchContent_Declare(xbe_sdk ...)` di
`CMakeLists.txt` wajib menunjuk ke fork ini; kalau FetchContent jatuh ke URL lama, berhenti dan
perbaiki dulu sebelum build. Jangan merge commit baru dari upstream TGP482 ke branch ini:
perubahan runtime bisa mengubah perilaku yang sudah teruji.

---

## 4. Yang wajib ada di mesin build

- Linux x86-64 **atau** arm64 (kalau arm64, host tools harus dikonfigurasi native — jangan
  pakai preset x86).
- CMake ≥ 3.25, Ninja, clang/g++, Python 3, git.
- Android SDK platform 35 + build-tools 35.0.0 + platform-tools.
- Android NDK **r27+** (`ANDROID_NDK_HOME`).
- JDK **17** untuk Gradle (AGP 8.7.3, Gradle 8.9+).
- XBE legal milik user + `DATA/` + `movies/`.

Cek cepat:

```sh
cmake --version && ninja --version && java -version && python3 --version
echo "$ANDROID_NDK_HOME" && ls "$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake"
```

---

## 5. Pipeline port (urut, jangan dibalik)

### Fase 0 — Siapkan repo

```sh
git clone <template-repo> <game>-recomp
cd <game>-recomp
git submodule update --init sdk
./android/apply-sdk-patches.sh        # patch Android untuk SDK (kalau belum ada)
mkdir -p assets
# taruh XBE + DATA/ + movies/ di assets/
```

Kalau mulai dari repo Sims 2: **copy repo, jangan fork riwayatnya** kalau tidak perlu.
Ganti nama target, folder, package, dan hapus aset Sims 2.

### Fase 1 — Identifikasi XBE

```sh
python tools/xbe_info.py assets/<xbe> --json build/xbe_info.json --markdown docs/xbe-analysis.md
sha1sum assets/<xbe>
```

Catat: Title ID, region, XDK version, entry point, sections, image size.
**XDK harus ada di `sdk/xdk/<versi>/` lengkap dengan `layout.toml` DAN `signatures.toml`.**
`signatures.toml` saja tidak cukup: `xbe_recomp` menolak config kalau `[xbe] xdk` diset tapi
`<xdk>/layout.toml` tidak ada, dan runtime `XDK_REQUIRE` akan abort di `Direct3D_CreateDevice`
kalau ada device key yang belum dipetakan. Kalau layout belum ada, itu blocker nyata — lapor ke
user, jangan pura-pura bisa, dan jangan mengarang offset. Turunkan layout/signature dari image
sendiri atau dari port saudara lewat **body-shape match**, bukan copy offset mentah.

### Fase 2 — Generate config recompiler

```sh
cmake -S . -B out/build/host-tools -G Ninja -DCMAKE_BUILD_TYPE=Release -DXBE_HOST_TOOLS_ONLY=ON
cmake --build out/build/host-tools --target xbe_recomp xbe_symbols
out/build/host-tools/xbe_symbols assets/<xbe> sdk/xdk --out config/<game>.toml
```

Yang dihasilkan: `[xbe]` (path, title, entry, xdk, out, partitions, code_sections),
`[symbols]` (fungsi XDK yang berhasil dinamai), `[[function]]`, `[[switch]]`.
`xbe_symbols` tidak akan menemukan 100% — itu normal. Yang penting:
- `partitions` masuk akal (Sims 2: 64).
- `code_sections` mencakup semua section kode.
- `out = "generated/<game>"`.

### Fase 3 — Build desktop dulu (sangat disarankan)

```sh
./build.sh            # Linux, preset linux-release
# atau: build.bat     # Windows
```

Yang diuji di sini: recompile selesai, link, kernel/XDK HLE cukup untuk boot, renderer hidup.
Kalau desktop sudah boot, masalah Android hampir pasti di packaging/storage/GPU — bukan di
guest code.

> Build pertama lama (30–90 menit) karena satu file C++ per fungsi guest. Build berikutnya
> incremental.

### Fase 4 — Isi `src/<game>/game_info.cpp`

Ini kontrak runtime. Semua field harus diisi (designated initializer C++20 **wajib urut
sesuai deklarasi** di `sdk/runtime/app/app.h`).

```cpp
const app::GameInfo app::kGame = {
    .title       = L"<Nama Game>",          // window + splash
    .short_title = L"<Nama Pendek>",        // message box
    .name        = L"<FolderData>",         // FOLDER DATA + crash dump + handover
    .log         = "<prefix>",              // logs/<prefix>.log
    .version     = "v1.0.0",                // label build di panel + log
    .settings    = "settings.toml",
    .splash      = L"splash",               // opsional splash.png/bmp
    .missing     = L"Put the game in the assets folder: ...",
    .images      = {{"<xbe>", "<ExeName>"}},// xbe → exe, untuk title launch
    .options     = {},
    .load        = nullptr,
    .save        = nullptr,
    .init        = nullptr,
    .loaded      = &guestprof::Start,
    .window      = nullptr,
    .fonts       = &overlay::LoadFonts,
    .message     = nullptr,                 // Android: nullptr
    .event       = &touch::HandleEvent,     // Android
    .ui          = &overlay::Draw,
    .pad         = &PadHook,
    .rumble      = nullptr,
    .picture_top = 0,                       // lihat pitfall #9
    .picture_height = 0,
    .cheat_object = 0,                      // 0 kalau belum dilacak
    .cheat_ready  = 0,
};
```

**`name` menentukan folder data.** Ganti sebelum build pertama; kalau diganti setelah user
punya data, data lama tidak ditemukan.

### Fase 4.5 — Branding pass (sebelum build pertama)

Kerjakan **sekarang**, bukan setelah APK jadi. Detail angka ada di
`UI_BRANDING_CONVENTIONS.md`; yang wajib disetel:

- [ ] `GameInfo.title` / `short_title` / `name` / `log` / `version`
- [ ] `android/<game>/src/main/res/values/strings.xml` → `app_name` = `title`
- [ ] `android/<game>/build.gradle` → `applicationId`, `namespace`, `versionCode 1`,
      `versionName "1.0.0"`
- [ ] Activity Java: package + class + `getLibraries()` (`{"main"}`)
- [ ] `AndroidManifest.xml`: activity name, label, permission, orientation
- [ ] Ikon: 5 mipmap dari master 512×512
- [ ] `src/common/overlay.h` → `kCopyright = "By RaykaFpp (KopexInd)"`
- [ ] Font watermark (`assets/fonts/<font>.ttf` sesuai `GameInfo.fonts`) + `OFL.txt` ikut
- [ ] Watermark: ukuran `clamp(H/1080*36, 22, 72)`, kanan atas, foreground list
- [ ] `AddFontDefault()` sebelum font kustom
- [ ] Perf overlay default: Android Simple ON, desktop Advanced OFF
- [ ] `settings.gradle` → `include ':<game>'`
- [ ] `CMakeLists.txt` → target + `add_xbe_image(...)`
- [ ] `.recomp.json` → judul, region, serial, SHA-1

Jalankan audit §10 di branding doc sebelum build. Kalau ada sisa nama game lama di kode,
perbaiki dulu — lebih murah daripada menemukannya di APK.

### Fase 5 — Daftarkan target di CMake

`CMakeLists.txt`:

```cmake
file(GLOB XBE_HOST_SOURCES CONFIGURE_DEPENDS src/*/*.cpp)
list(FILTER XBE_HOST_SOURCES EXCLUDE REGEX "/src/(game|bustinout)/")  # tambahkan folder baru
...
add_xbe_image(<Target> <xbe> <game>.toml ${PARTITIONS} <folder>)
```

- Nama target = nama executable.
- Folder `src/<folder>/` dikecualikan dari glob host lalu ditambahkan lagi oleh
  `add_xbe_image()` — kalau lupa menambahkannya ke regex exclude, terjadi duplicate symbol.
- Kalau dua image menghasilkan `libmain.so` di satu build tree, set
  `OUTPUT_NAME main-<game>` untuk yang kedua.

### Fase 6 — Module Android

Cara tercepat: copy `android/app/` → `android/<game>/`, lalu ubah:

| Item | Lokasi |
| --- | --- |
| `namespace` + `applicationId` | `android/<game>/build.gradle` |
| `versionCode` / `versionName` | `android/<game>/build.gradle` |
| activity class + package | `src/main/java/...` |
| `android:label`, permission, `screenOrientation` | `src/main/AndroidManifest.xml` |
| `getLibraries()` | activity: `return new String[] { "main" };` |
| signingConfigs | copy dari `android/app/build.gradle` (baca `rootProject.file('keystore.properties')`) |
| `include ':app'` | `android/settings.gradle` → tambah `include ':<game>'` |
| copy `libmain.so` | script build |

Jangan lupa `java.srcDirs = ['src/main/java', '../shared/java']` dan
`assets.srcDirs = ['src/main/assets', '../shared/assets']`.

Manifest minimum:

```xml
<uses-feature android:name="android.hardware.vulkan.version"
              android:version="0x400000" android:required="true" />
<uses-permission android:name="android.permission.MANAGE_EXTERNAL_STORAGE"
                 tools:ignore="ScopedStorage" />
<uses-permission android:name="android.permission.READ_EXTERNAL_STORAGE"
                 android:maxSdkVersion="32" />
<uses-permission android:name="android.permission.WRITE_EXTERNAL_STORAGE"
                 android:maxSdkVersion="29" />
<application android:largeHeap="true" android:allowBackup="false"
             android:requestLegacyExternalStorage="true">
  <activity android:name=".<Activity>"
            android:screenOrientation="sensorLandscape"
            android:launchMode="singleInstance"
            android:configChanges="orientation|screenSize|screenLayout|smallestScreenSize|keyboard|keyboardHidden|navigation|density|uiMode|locale|layoutDirection|fontScale|grammaticalGender|fontWeightAdjustment"
            android:exported="true" />
</application>
```

### Fase 7 — Build `libmain.so` + APK

Cara normal:

```sh
export ANDROID_HOME=$HOME/Android/Sdk
export ANDROID_NDK_HOME=$ANDROID_HOME/ndk/27.2.12479018
./android/build.sh --release
```

Script melakukan: host tools → CMake NDK (`arm64-v8a`, `android-28`, `c++_static`) →
`libmain.so` → copy ke `jniLibs/` → **strip** → Gradle `assembleRelease`.

Kalau build manual (lingkungan kita):

```sh
cmake -S . -B out/android/arm64-v8a -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-28 \
  -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release \
  -DXBE_HOST_TOOLS_DIR=out/build/host-tools
cmake --build out/android/arm64-v8a --target <Target> -j8

mkdir -p android/<game>/src/main/jniLibs/arm64-v8a
cp out/android/arm64-v8a/libmain.so android/<game>/src/main/jniLibs/arm64-v8a/
"$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin/llvm-strip --strip-unneeded \
  android/<game>/src/main/jniLibs/arm64-v8a/libmain.so
# simpan copy unstripped untuk symbolization:
cp out/android/arm64-v8a/libmain.so /tmp/libmain-unstripped.so

JAVA_HOME=/usr/lib/jvm/java-17-openjdk-arm64 \
ANDROID_HOME=$HOME/Android/Sdk \
./android/gradlew -p android :<game>:assembleRelease
```

> **Selalu strip.** Tanpa strip APK bisa membengkak >100 MB. Simpan yang unstripped untuk
> `addr2line`/`llvm-symbolizer`.

### Fase 8 — Push data + boot pertama

```sh
adb install -r android/<game>/build/outputs/apk/release/<game>-release.apk
adb shell mkdir -p /sdcard/<FolderData>
adb push assets/<xbe> assets/DATA assets/movies /sdcard/<FolderData>/
# atau: adb push assets /sdcard/<FolderData>/   (layout assets/…)
adb logcat -c && adb logcat | grep -Ei "SDL|<logprefix>|AndroidRuntime|DEBUG"
```

Urutan yang benar di device:
1. App minta **All files access** → user izinkan → app restart sendiri (AlarmManager).
2. App resolve `/storage/emulated/0/<FolderData>` dan tulis `root.txt`.
3. Loader cari `<xbe>`, cek SHA-1, lalu boot.
4. Splash → movie → title → gameplay.

Kalau langkah 1 ditolak: app tetap jalan, tapi data ada di
`Android/data/<package>/files` (tidak terlihat file manager).

### Fase 9 — Sign, verifikasi, ekspor

```sh
APK=android/<game>/build/outputs/apk/release/<game>-release.apk
sha256sum "$APK"
"$ANDROID_HOME"/build-tools/35.0.0/aapt2 dump badging "$APK" | head -5
"$ANDROID_HOME"/build-tools/35.0.0/apksigner verify --print-certs "$APK"
unzip -l "$APK" | grep -E "lib/|assets/" | head
```

Ekspor ke Downloads device (skill android-device):

```sh
python3 /root/.config/opencode/skills/android-device/android_device.py \
  file-save --path "<apk>" --destination downloads --name "<apk>"
```

---

## 6. File yang diubah vs tidak

| Ubah | Jangan ubah |
| --- | --- |
| `src/<game>/game_info.cpp`, `hooks.cpp` | `generated/**` |
| `config/<game>.toml` (koreksi analisis) | `sdk/xdk/**` (kecuali menambah signature) |
| `CMakeLists.txt` | `android/app/build/**` |
| `android/<game>/**` | `sdk/runtime/**` (kecuali bug runtime nyata) |
| `src/common/overlay.cpp` (branding/UI) | file `.iso`, `.xbe`, `assets/**` |

---

## 7. Pitfall yang sudah kita bayar mahal

Format: **gejala → sebab → fix.**

1. **APK install tapi langsung force close < 2 detik.**
   → `libmain.so` tidak ketemu / nama library salah / XBE tidak ada / SHA-1 beda.
   → cek `getLibraries()` = `{"main"}`, cek `jniLibs/arm64-v8a/libmain.so` ada di APK,
   cek `logcat` untuk `Game: ... another release`.

2. **Game menolak XBE lain ("another release").**
   → `kImageSha1` di-generate otomatis dari `assets/<xbe>` saat CMake configure
   (`sdk/cmake/XbeRecomp.cmake`). Ganti XBE = wajib reconfigure + rebuild guest.
   → jangan pernah mengakali pengecekan SHA; region/revisi lain butuh analisis sendiri.

3. **UI ImGui membesar/berantakan setelah ganti font.**
   → `ImGui::GetFont()` mengikuti `Fonts[0]`. Kalau font kustom ditambahkan pertama, seluruh
   UI ikut skalanya.
   → **selalu** `io.Fonts->AddFontDefault()` dulu, baru font kustom; simpan pointer-nya
   (`g_mark_font`) dan pakai hanya untuk watermark.

4. **Setiap tap layar malah menekan A.**
   → SDL mensintesis mouse event dari jari pertama; layer keyboard/mouse ikut aktif.
   → di Android, `PadHook` **jangan** panggil `kbm::Apply`; hanya `touch::Apply`.

5. **Tombol Back langsung keluar app.**
   → `SDLActivity.onBackPressed()` default menutup activity.
   → override dan **jangan** panggil `super`; kirim keycode BACK ke native. Urutan yang benar:
   tutup editor → tutup settings → buka menu game (START sintetis) → dialog keluar.
   Performance overlay adalah HUD, jangan dikonsumsi Back.

6. **Layar ada black bar / gambar melar / UI terpotong.**
   → banyak game Xbox menggambar 640×448 di dalam backbuffer 640×480 (overscan TV).
   → cari nilai picture di analisis (`docs/analysis-video-mode.md`), isi `picture_top` dan
   `picture_height`. Jangan menebak dari screenshot saja.

7. **Data folder salah / settings tidak ketemu.**
   → folder berasal dari `app::kGame.name`, bukan dari nama package atau nama exe.
   → ganti `name` sebelum build pertama. `MigrateLegacy()` punya daftar nama hardcoded
   (`default.xbe`, `assets`, `data`, `movies`, …) — sesuaikan untuk XBE baru.

8. **APK 100+ MB.**
   → `libmain.so` tidak di-strip. Build debug membawa `-g` untuk backtrace.
   → `llvm-strip --strip-unneeded` setelah copy ke `jniLibs`, simpan yang unstripped.

9. **Crash ~5 detik setelah intro di HP Mali/Helio.**
   → driver Mali null-deref di `vkCreateGraphicsPipelines` saat kompilasi pipeline pertama;
   fault terjadi di thread worker driver sehingga tidak bisa ditahan in-process.
   → pola yang sudah ada: `faultguard` (sigsetjmp) + varian aman (tanpa cache, lalu
   `VK_PIPELINE_CREATE_DISABLE_OPTIMIZATION_BIT`) + tulis varian yang berhasil ke
   `variants.txt` + restart otomatis. Log menulis `gpu step:` dan `pso <hash>`.

10. **Vulkan device lost / layar freeze.**
    → surface hilang saat background, atau driver timeout.
    → `WILL_ENTER_BACKGROUND` → retire swapchain; `DID_ENTER_FOREGROUND` → surface baru.
    Frame tanpa surface di-skip, jangan present ke surface mati.

11. **Tekstur DXT hitam di device tertentu.**
    → tidak semua GPU punya `textureCompressionBC`.
    → fallback decode DXT1/3/5 → BGRA8 di CPU (sudah ada di runtime; jangan dimatikan).

12. **Build Gradle gagal offline.**
    → butuh cache dependency + `aapt2` lokal.
    → `--offline` + `-Pandroid.aapt2FromMavenOverride=<path/aapt2>`; `lint.checkReleaseBuilds
    = false`. Jangan aktifkan `minifyEnabled`.

13. **`versionCode` di manifest beda dengan Gradle.**
    → Gradle menang; manifest diabaikan. Tetap samakan supaya tidak bingung.
    → sumber kebenaran: `aapt2 dump badging`.

14. **Host tools salah arsitektur (build machine arm64).**
    → preset CMake mengasumsikan x86-64.
    → konfigurasi langsung `-DXBE_HOST_TOOLS_ONLY=ON` tanpa preset, seperti `build.sh`.

15. **Duplicate symbol setelah menambah game kedua.**
    → `src/<folder>/` masih ikut glob host.
    → tambahkan folder ke regex `list(FILTER ... EXCLUDE REGEX ...)`.

16. **Dua image menimpa `libmain.so`.**
    → `set_target_properties(<Target2> PROPERTIES OUTPUT_NAME main-<game>)`.

17. **Settings/touch hilang setelah update APK.**
    → file disimpan di folder data, bukan di APK. Jangan pindahkan folder saat ganti versi.
    → `touch_layout.txt`, `settings.toml`, `logs/`, `hdd/` harus tetap di root folder data.

18. **Input sentuh "lengket" / lepas saat jari geser.**
    → finger harus di-capture oleh kontrol tempat dia mendarat; jangan re-hit-test tiap frame.
    → reset semua finger saat controller connect/disconnect.

19. **Frame rate tidak stabil / berat di scene ramai.**
    → default Android: render height **720p**, texture full, effect resolution Auto,
    dynamic resolution **off** (manual toggle).
    → jangan naikkan default ke Native; itu membuat ponsel kelas menengah drop.

20. **Kecepatan game aneh di FPS tinggi/rendah.**
    → engine mengkuantisasi frame step ke 1/60, dan sering di **lebih dari satu situs** (store,
    read, push immediate, stack lokal, plus time base kedua untuk clock absolut).
    → butuh hook pengganti frame step di **semua** situs itu (`src/<game>/hooks.cpp`, pola
    `docs/analysis-frame-step.md`); `after = true` untuk store/push/local, read pakai default
    *before*. Lihat §7B.3 butir 3 untuk daftar lengkap dan counter pembuktinya.

21. **Audio tidak keluar / crash di audio.**
    → sebagian export DirectSound `.XTLID` masih menjalankan guest code.
    → cek `docs/analysis-dsound*.md`; implementasi HLE bertahap, jangan matikan audio total.

22. **Fungsi XDK tidak ketemu saat boot.**
    → `xbe_symbols` hanya menemukan sebagian (Sims 2: 132/240 fungsi, 11/12 data).
    → yang tidak ketemu jatuh ke guest code; gap nyata didata di
    `docs/analysis-xdk-gaps.md` lalu diimplementasi di runtime.

23. **Crash di `D3DDevice_Reset` / deadlock push-buffer.**
    → pernah terjadi di Sims 2 (XDK 5849). Fix: host replacement + entri `[symbols]`,
    `D3DDevice_InsertCallback` yang menjalankan callback langsung, dan guard read-back
    physical memory.

24. **`root.txt` / SD card tidak terpakai.**
    → `root.txt` ditulis di app-specific folder dan hanya menang kalau path-nya beda dari
    primary. Kalau isinya sama dengan `/storage/emulated/0/<Folder>`, dianggap tidak ada
    override (supaya pindah SD card tetap otomatis).

25. **APK tidak bisa update di atas versi lama.**
    → signature beda (keystore lain) atau `versionCode` turun.
    → selalu naikkan `versionCode`; uninstall hanya kalau user setuju kehilangan data.

26. **Launcher menulis nama berbeda dari window/splash.**
    → `strings.xml` (`app_name`) dan `GameInfo.title` diisi terpisah.
    → samakan; launcher label **harus** = `title`. Cek dengan `aapt2 dump badging`.

27. **Watermark tidak terlihat / tertutup UI game.**
    → digambar di background draw list, atau di dalam frame game.
    → pakai `ImGui::GetForegroundDrawList()`; sembunyikan hanya saat panel settings
    full-screen. Jangan memberi background/timer.

28. **Versi di panel/log tidak berubah padahal APK baru.**
    → `GameInfo.version` lupa dinaikkan, atau `versionName`/`versionCode` tidak diubah.
    → naikkan ketiganya; cek baris pertama log dan footer settings, bukan hanya Gradle.

29. **Branding tiap game jadi beda-beda.**
    → tiap port mendesain ulang watermark/overlay.
    → ikuti `UI_BRANDING_CONVENTIONS.md`; hanya judul, package, folder, ikon, dan versi yang
    boleh berbeda.

---

## 7B. Catatan boot-critical dari port BMX XXX (XDK 5028)

> **Kenapa bagian ini ada:** port ini **tidak** langsung boot. Butuh puluhan run, satu perbaikan
> per build, sebelum gambar pertama muncul. Semua run itu bukan "bug game", tapi **nama XDK yang
> belum dipetakan**, ABI yang ditebak, atau hook yang salah state. Bagian ini merangkum jebakan
> itu supaya sesi AI berikutnya **tidak mengulangnya pada game lain**.
>
> **Yang dijanjikan:** APK bisa sampai splash → movie → title/menu pada putaran-awal yang wajar.
> **Yang tidak dijanjikan:** bebas bug saat gameplay dicoba — itu tetap fase debugging.

### 7B.1 Aturan emas boot (wajib, tidak bisa ditawar)

1. **Satu perbaikan = satu build = satu log.** Jangan pernah mengirim 10 dugaan sekaligus. Kalau
   build gagal/boot crash, kamu tidak tahu perbaikan mana yang bekerja. Di port ini tiap run
   mengubah **tepat satu** nama/entry/ABI, dan hampir tiap baris config punya komentar bukti.
2. **"Indirect call to unknown code" = tambah entry point.** Bukan bug recompiler. Scan data untuk
   pointer ke kode yang belum punya fungsi, lalu daftarkan di `[functions]` dengan nilai `""`.
   Contoh nyata: handler XPP `0x1CFCF8/0x1D033C/0x1D0545`, slot WMADEC `0x1554C4`, dan
   character-create `0x74E40` (crash ketemu di log `bmx_005.log`, bukan ditebak).
3. **SEGV di subtree driver XDK = export belum bernama.** Kalau export XDK tidak ada di
   `[symbols]`, body guest-nya jalan melawan objek yang dibuat HLE → null-deref. Fix-nya selalu
   **satu nama**, bukan matikan HLE. Turunkan alamat dari **disassembly image ini** dengan
   *body-shape match* terhadap port saudara — **jangan copy offset mentah**.
4. **Offset port saudara bisa menipu.** Contoh: vtable `CDirectSoundStream` awalnya dipasang di
   `0x1D7D20`, padahal constructor menyimpan `0x1D7C18`/`0x1D7C0C`; tujuh method jadi salah.
   Struct juga bisa drift antar XDK (5028 vs 5558: field +`0x238`). Ambil alamat dari **store
   constructor**, bukan dari tabel saudara.
5. **`[abi]` jangan ditebak dan jangan dihapus karena config "referensi".** Grammar yang diterima
   hanya `stack` / `eax` / `ebx` / `ecx` / `edx` / `esi` / `edi` / `ebp`; `"?"` ditolak saat
   codegen. Di port ini 4 baris `[abi]` sempat dihapus karena perbandingan "byte-identical" —
   ternyata file referensinya di-generate dari XBE **game lain**, jadi yang dibanding 5558-vs-5558.
   Kesimpulannya salah dan harus di-revert. Turunkan konvensi dari prologue + `retn N` image ini.
   Salah ABI → parameter kacau (`Reset 1952960x1952952`).
6. **Jangan pernah masukkan return-site `setjmp` ke `[functions]`.** `_setjmp3` + `longjmp` (D3DX
   libjpeg error manager) menjadikan alamat setelah call sebagai *continuation*, bukan fungsi.
   Kalau didaftarkan sebagai fungsi, recompiler memanggilnya bertingkat → crash yang tampak seperti
   "resource E_FAIL". Pakai `[xbe] setjmp = [0x1237E0]`, hapus entri `[functions]` yang salah.

### 7B.2 Tangga boot yang benar-benar terjadi (urutan, bukan alamat siap pakai)

| State yang tercapai | Gejala | Fix (satu perubahan) |
| --- | --- | --- |
| kernel up | trap `call [eax+4]` unknown code | 3 handler XPP ke `[functions]` |
| input hidup | SEGV di USB host-controller `0xFED00000` | `XInitDevices`, `XPP_GamepadType` dinamai |
| Vulkan adapter | SEGV di guest driver-init | `Direct3D_CreateDevice` + `[abi]` 6 arg |
| CreateDevice HLE | SEGV baca arg | `[abi]` dari body `0x199A00` |
| parameter benar | SEGV `[device+0x30]` | `D3D_BlockOnTime` dinamai |
| render target | SEGV `[device+0x37C]` | `D3DDevice_SetRenderTarget` dinamai |
| state helper | device null setelah memset | `D3D_InitDefaultState` + `D3D_FvfShader` |
| push-buffer jalan | `Walk` rekursi tak berhenti | sdk: maju lewat end marker sebelum flush |
| shader compile | mode-set chain crash | `D3DDevice_Reset` + `[abi] ["edi"]` |
| resource VM | E_FAIL palsu dari longjmp | `[xbe] setjmp`, hapus entry functions |
| textur load | SEGV `MakeRequestedSpace` | nama `0x19C110` |
| audio init | satu crash per export DSOUND | 8+ nama `DirectSound*`/`IDirectSound*` |
| intro movie | `contiguous allocation failed, 64 MB in use` | sdk: `InsertCallback` write callback → buffer didaur ulang |
| title | semua frame hitam | shader Load/Select dinamai + `Walk` simpan simple-state (colour mask) |
| menu | masih hitam | `rs[kRsZEnable]` di-mirror dari method `0x30C` |
| save | "tidak cukup blok" | HLE jawab MODE SENSE sebagai disc retail terautentikasi |
| level | 0.1 fps, 1 juta draw | sdk: `Walk` tidak reentrant |
| gameplay | save/create-character crash | `NtDeviceIoControlFile` + `0x74E40` |

> Angka-angka di atas **khusus BMX XXX**. Yang dipakai ulang adalah **pola gejala → sebab → fix**,
> bukan alamatnya.

### 7B.3 Kesalahan konsep yang paling mahal

1. **Mengira "gpu starvation"/driver yang salah, padahal HLE yang menjawab nol.** `<process>:disk$N`
   ternyata thread cache shader Mesa, bukan thread game. Selalu buktikan dengan stack sebelum
   menyalahkan driver.
2. **Hook yang kelihatan global ternyata mode-specific.** `bmx_frame_dt` di `0x1E306` cuma jalan
   di gameplay (`frame=0` saat menu), sementara `bmx_clock_dt` di `0xAA405` jalan di semua state.
   Cheat yang ditulis di hook gameplay tidak pernah berefek di menu, walaupun toggle menyala.
   → **Pasang counter 1/detik di `dt-diag`** (`frame= read= push= local= clock= cheat=`) supaya log
   membuktikan hook mana yang benar-benar jalan di state mana. Ini bukan optional.
3. **Frame-step bukan satu konstanta.** Game meng-hardcode 1/60 di **store** (`0x1E306`), **read**
   (`0x1E347` + 3 copy), **stack lokal** (`0x53AF9`), belasan **push immediate**, **dan** time base
   kedua untuk clock absolut (`0xAA405` → `0x1E8D4C` → `0x2427DC`). Hook store/push/local pakai
   `after = true`; read pakai default *before*. Kalau hanya satu situs yang di-hook, kecepatan tetap
   mengikuti jumlah frame (lambat di 30 fps, 2–4× di 120/240).
4. **Perbaikan SDK sering jadi "bug game".** Black frame, world tembus pandang, dan memory
   exhausted berasal dari push-buffer `Walk` yang membuang method NV2A — bukan dari guest. Cek
   `g_state.simple[]`, callback recycling, dan reentrancy **sebelum** menyentuh `src/<game>/`.
5. **State yang diam bukan selalu idle.** Game yang "berhenti setelah 4 frame" bisa saja masuk
   fatal screen yang spin di `while(1)`. Cek flag yang mematikan task pump, jangan langsung
   menyimpulkan decoder/XMV macet.

### 7B.4 Checklist sebelum bilang "boot berhasil"

- [ ] Setiap perbaikan punya komentar bukti di `config/game.toml` (alamat + alasan + nomor run).
- [ ] `sdk/xdk/<versi>/layout.toml` **dan** `signatures.toml` ada; tidak ada placeholder di `[abi]`.
- [ ] Semua `indirect call to unknown code` sudah punya entri `[functions]`.
- [ ] Tidak ada entri `[functions]` yang sebenarnya continuation `setjmp`.
- [ ] `dt-diag` punya counter `cheat=` dan angkanya naik-turun sesuai toggle saat diuji.
- [ ] Boot desktop sampai title/menu sebelum APK diserahkan (kalau mesin desktop tersedia).
- [ ] Baru setelah itu branding, strip, sign, verifikasi (§9), dan test HP.

---

## 8. Playbook debugging (mulai dari tengah)

### 8.0 Error build yang sering muncul

| Error | Sebab | Fix |
| --- | --- | --- |
| `No Android NDK found` | env belum diset | `export ANDROID_NDK_HOME=.../ndk/27.x` |
| `Could not download aapt2` / `aapt2 not found` | Gradle offline | `-Pandroid.aapt2FromMavenOverride=<path/aapt2>` |
| `Unsupported class file major version` | JDK salah | pakai JDK 17 (`JAVA_HOME`) |
| `Plugin [id: 'com.android.application'] was not found` | cache Gradle kosong / offline | isi `GRADLE_USER_HOME` sekali saat online |
| `ninja: error: unknown target '<X>'` | nama target CMake beda | samakan dengan `add_xbe_image(<X> ...)` |
| `undefined reference to kImageSha1` | configure belum jalan / XBE tidak ada | taruh `assets/<xbe>`, configure ulang |
| `xbe_recomp: cannot open assets/...` | nama XBE di CMake beda dengan file | samakan `add_xbe_image(... <xbe> ...)` |
| `OutOfMemoryError` saat Gradle | heap kurang | naikkan `org.gradle.jvmargs=-Xmx4g` |
| `libmain.so` tidak ada di APK | path `jniLibs/<abi>` salah | copy ke `android/<game>/src/main/jniLibs/arm64-v8a/` |
| `INSTALL_FAILED_UPDATE_INCOMPATIBLE` | signature beda | uninstall (data di folder luar aman) |
| `INSTALL_FAILED_NO_MATCHING_ABIS` | APK bukan arm64 | build `arm64-v8a` |
| APK besar >100 MB | belum di-strip | `llvm-strip --strip-unneeded` |

### 8.1 Triage 60 detik

| Gejala | Cek pertama | Alat |
| --- | --- | --- |
| APK gagal install | signature, minSdk, ABI | `apksigner verify`, `aapt2 dump badging` |
| Install OK, tutup <2 s | library, XBE, SHA, storage | `adb logcat` + `logs/<prefix>.log` |
| Splash lalu hitam | Vulkan surface/pipeline | logcat `Vulkan`, `gpu step:` |
| Masuk menu, crash saat gameplay | guest bug / XDK gap / memori | log + backtrace + `addr2line` |
| Crash hanya di satu HP | driver GPU | `libGLES_*.so+offset`, `pso_*.txt` |
| Tidak ada suara | DirectSound/XTLID | log audio |
| Tap = A | layer kbm di Android | `PadHook` |
| Layar melar/terpotong | `picture_top/height`, aspect | screenshot + analisis video |
| FPS rendah | render height, texture, shadow | overlay STATS |

### 8.2 Baca log dengan benar

```sh
# log runtime game (release: satu file; debug: per-run, 30 terakhir)
adb shell ls -l /sdcard/<FolderData>/logs
adb pull /sdcard/<FolderData>/logs/<prefix>.log

# log platform
adb logcat -d -v time | grep -Ei "SDL|Vulkan|AndroidRuntime|FATAL|<package>"
```

Yang dicari lebih dulu:
- baris versi build + attribution (memastikan APK yang diuji benar),
- `Game: <xbe> in <path>, sha1 ...` (file ketemu & cocok),
- `signal 11 at <pc>` + modul + offset,
- `gpu step:` terakhir,
- `VK_ERROR_DEVICE_LOST` / `vkCreateGraphicsPipelines`,
- `allocation failed` / out of memory.

### 8.3 Symbolize crash

Simpan `libmain.so` **unstripped** dari build tree. Lalu:

```sh
llvm-symbolizer --obj=/tmp/libmain-unstripped.so 0x<offset>
# atau
"$ANDROID_NDK_HOME"/toolchains/llvm/prebuilt/*/bin/llvm-addr2line \
  -e /tmp/libmain-unstripped.so -f -C 0x<offset>
```

Kalau PC ada di `libGLES_mali.so`, itu **driver**, bukan kode kita. Lihat pitfall #9.

### 8.4 Urutan isolasi (dari murah ke mahal)

1. **Bandingkan dengan desktop.** Boot di Linux/Windows. Kalau desktop juga crash → guest/
   runtime. Kalau desktop bersih → Android packaging/GPU.
2. **Matikan fitur host** satu per satu: overlay, touch, audio, shadows, FXAA.
3. **Ganti setting grafis** ke 480p + texture half + shadow off.
4. **Cek file game** di device (ukuran, jumlah file, `DATA/` lengkap).
5. **Baru** sentuh `src/<game>/hooks.cpp` atau runtime.
6. Setiap perubahan: satu build, satu log baru, satu kesimpulan.

### 8.5 Kesalahan yang sering dilakukan AI

- Menyimpulkan "recompiler rusak" padahal XBE region lain.
- Menyalahkan Vulkan padahal APK tidak menemukan `libmain.so`.
- Menghapus/mengganti `generated/` manual.
- Menambah `printf` di ratusan tempat sekaligus.
- Menaikkan `minSdk`/menurunkan `targetSdk` tanpa alasan.
- Mengaktifkan dynamic resolution otomatis "biar lancar" (di proyek ini **manual**).

---

## 9. Verifikasi sebelum APK diserahkan

- [ ] `aapt2 dump badging`: package, `versionCode`, `versionName`, `minSdk 28`,
      `native-code: arm64-v8a`, **`application-label` = `GameInfo.title`**.
- [ ] `apksigner verify --print-certs`: signed, cert sesuai keystore user.
- [ ] `unzip -l`: ada `lib/arm64-v8a/libmain.so`, `assets/fonts/<font watermark>.ttf`,
      `assets/fonts/<font heading>.ttf`, `assets/fonts/<font body>.ttf`, license OFL masing-masing,
      dan mipmap ikon; **tidak ada** XBE/ISO/DATA/movies.
- [ ] `libmain.so` stripped (ukuran wajar, tidak ada section `.debug_*`).
- [ ] `sha256sum` dicatat dan dilaporkan ke user.
- [ ] Install di device bersih: permission muncul, app restart, boot sampai menu.
- [ ] Gameplay 2–3 menit: tidak force close, input touch benar, Back benar.
- [ ] Log bersih: tidak ada `signal`, `allocation failed`, `DEVICE_LOST`.
- [ ] **Watermark** terlihat di 720p, 1080p, 20:9, dan tablet 4:3; ukuran/warna sesuai
      kontrak; tidak tertutup UI game.
- [ ] **Baris pertama log** dan **footer settings** menampilkan versi + credit yang sama.
- [ ] **Perf overlay** default Android = Simple ON; STATS/F2 men-toggle; scale 50–200%
      tidak memotong teks.
- [ ] **Launcher** menampilkan label + ikon yang benar.
- [ ] Settings tersimpan setelah app ditutup (settings.toml ada di folder data).
- [ ] APK diekspor ke Downloads device dan user diberi path + SHA-256.

---

## 10. Konvensi visual & perilaku yang dipakai ulang

> Ringkasan kerja. **Sumber kebenaran tetap `UI_BRANDING_CONVENTIONS.md`** — kalau ada
> perbedaan angka, file itu yang menang. Salin juga ke `docs/branding.md` di repo baru.
>
> Bagian ini yang paling sering dipakai di semua port. **Salin persis** kecuali ada alasan kuat.
> Angka di bawah sudah teruji di HP 20:9 dan tablet 16:9.

### 10.1 Watermark / attribution

Teks dipecah 3 segmen supaya bisa beda warna:

| Segmen | Teks | Warna RGBA |
| --- | --- | --- |
| 1 | `By ` | `214, 222, 235, 175` (abu terang) |
| 2 | `RaykaFpp` | `255, 255, 255, 240` (putih) |
| 3 | ` (KopexInd)` | `122, 188, 255, 225` (biru pad) |

Aturan:

- **Posisi:** pojok kanan atas. `pad = px * 0.55`;
  `x = max(pad, W - totalTextW - pad)`; `y = pad * 0.70`.
- **Ukuran:** `px = clamp(H / 1080 * 36, 22, 72)` → 36 px di layar 1080p, minimal 22 px,
  maksimal 72 px. Skala dari **tinggi**, bukan lebar, supaya HP landscape dan tablet terasa
  sama.
- **Tanpa background/plate/timer.** Selalu terlihat.
- Digambar di **foreground draw list** supaya UI game dan touch pad tidak bisa menutupinya.
- Satu-satunya pengecualian: panel settings full-screen → watermark disembunyikan (footer
  panel sudah menampilkan credit yang sama).
- **Shadow:** offset `px * 0.045`, hitam alpha `145`, digambar di bawah tiap segmen; ini yang
  membuat putih tetap terbaca di langit/salju tanpa kotak.
- **Accent rule:** bar vertikal 2 px, tinggi `px * 0.62`, di `x - px * 0.42`, warna
  `92, 166, 255, 205`. Ini yang membuatnya terlihat seperti signature, bukan label tempelan.
- **Font:** Montserrat SemiBold di `fonts/Montserrat-SemiBold.ttf`; hanya glyph `0x20–0x7E`;
  `RasterizerDensity = 4`, `OversampleH/V = 1`, `FontDataOwnedByAtlas = false` (buffer
  static); kalau file hilang → fallback ke font bawaan, jangan crash.
- **WAJIB:** `io.Fonts->AddFontDefault()` **sebelum** menambah font kustom. Kalau tidak,
  font 30 px menjadi `Fonts[0]` dan seluruh UI membesar ~2.3× (pernah terjadi, lihat
  pitfall #3). Simpan pointer font kustom (`g_mark_font`) dan pakai hanya untuk watermark.
- **Footer settings:** `"<version>  |  By RaykaFpp (KopexInd)"`; konstanta di
  `src/common/overlay.h` (`kCopyright`).
- Jangan jadikan opsional, jangan beri timeout, jangan pindah ke pojok yang bisa tertutup
  notch/gesture.

### 10.2 Performance overlay

Default per platform:

| Field | Android | Desktop |
| --- | --- | --- |
| `show_perf` | `true` | `false` |
| `perf_style` | `0` = Simple (satu baris) | `1` = Advanced (graph) |
| `perf_scale` | `100` | `100` |

- **Toggle:** tombol STATS (touch) / F2 (desktop). State disimpan di `settings.toml`
  (`show_perf`, `perf_style`, `perf_scale`), jadi tetap sama setelah app ditutup.
- **Style di UI:** `Simple (one row)` dan `Advanced (graph)`.
- **Scale 50–200%.** Font efektif Android `0.45 * percent` (≈17 px @1080p); desktop
  `percent`. Panel performa **tidak** ikut density panel settings.
- **Posisi:** kiri atas, flush: `(WindowPadding.x * fs, WindowPadding.y * fs)`. Sengaja di
  atas tombol HOME/STATS (yang berada di `y ≈ 0.095H`), jadi tidak saling menutup.
- **Background alpha `0.52`.** Tanpa title bar, tidak bisa digeser, tidak menangkap mouse,
  tidak ikut gamepad navigation (`ImGuiConfigFlags_NavEnableGamepad` dibersihkan tiap frame
  — pad milik game).
- **Advanced:** lebar `280 * ui_scale * fs`, tinggi auto; graph `38 * ui_scale * fs`,
  ring **120 sample** (~2 detik @60 fps).
- **Simple:** satu baris `FPS | CPU | GPU | RAM`. Label dim, value terang, pemisah `|`
  berupa teks (bukan table border, supaya tidak melebar di ponsel).
  - CPU = total proses dibagi jumlah core online, di-clamp 0–100% (bukan 0–800%).
  - GPU = ms per frame kalau timestamp tersedia, kalau tidak persen busy.
  - RAM = `used/total GB`.
- **Advanced rows:** `fps / ms / avg / max` → graph frame-time → `cpu` (total + 2 thread
  tersibuk) → `gpu` (ms + busy%) → `ram` (used/free GB) → `render` (WxH, `drs N%`, draws,
  passes) → `frame` (draw ms, present ms) → `game` (dt ms, speed ×, frame-step mode).
- **HUD, bukan modal:** tombol Back **tidak** mengonsumsi overlay performa.
- Di ponsel jangan pernah menaikkan default ke Advanced; satu baris adalah default yang
  disepakati supaya tidak menutupi sepertiga layar.
- Baris settings: checkbox `Performance overlay`, combo `Overlay style`, slider
  `Overlay size` 50–200 — masing-masing dengan `(?)`.

### 10.3 Touch pad

- Semua posisi dalam **height units**: `x` fraksi lebar, `y` fraksi tinggi, `r` fraksi
  tinggi. Offset horizontal dibagi aspect (`1/aspect`) supaya lingkaran tetap bulat di
  16:9 maupun 20:9 (bukan melar ke samping).
- **HOME & STATS di kiri atas:** `(0.055, 0.095)`, `r = 0.040`, jarak `0.100/aspect`.
  Jangan taruh di kanan atas — tap penutup panel pernah nyasar ke START dan membuka pause
  menu.
- **Finger capture:** finger di-bind ke kontrol saat down dan dilepas saat up. Geser keluar
  lingkaran tidak boleh menghilangkan input (stick tetap mengarah, tombol tetap ditekan).
- **Gamepad fisik connect** → separuh game pad disembunyikan (HOME tetap ada); editor
  layout selalu menampilkan semua kontrol. Reset semua finger saat connect/disconnect.
- **Editor layout:** SIZE 60–160%, OPACITY 25–100%, per-kontrol 50–200%; tiap baris punya
  kotak reset `100%`. DONE menyimpan `touch_layout.txt`; RESET mengembalikan default.
  Menyimpan tuning saja tidak boleh mematikan layout default yang mengikuti aspect.
- **Palet:** base `(18,20,28,90)`, line `(255,255,255,90)`, hot `(70,170,255,150)`,
  text `(255,255,255,190)`, host idle `(18,20,28,120)` — semua di-fade oleh opacity.
- Panel settings terbuka → pad disembunyikan kecuali tombol yang menutupnya.
- HOME membuka settings (F1), STATS membuka performance (F2). Keduanya **host control**:
  input-nya tidak pernah diteruskan ke guest.

### 10.4 Settings panel

- F1 / HOME. Panel bertema project: rail kiri berisi logo `<NamaGame>` (titik aksen) dan menu
  `Display / Graphics / Cheats`, konten kanan berisi eyebrow, judul besar, subtitle, lalu grup
  setting. Di layar sempit rail berubah jadi tab horizontal.
- Scroll: wheel, drag background, dan scrollbar; footer tidak ikut bergulir. Jangan hanya
  mengandalkan scrollbar samping.
- Footer hanya `RESET` + `APPLY`. `RESET` membuang draft yang belum di-apply; `APPLY` langsung
  berlaku **dan** menulis `settings.toml`. Close tetap lewat F1 / HOME / Back — jangan tambahkan
  tombol Close baru.
- Setiap baris punya `(?)` berisi satu kalimat penjelasan. Kontrol toggle memakai pill switch,
  bukan checkbox bawaan.
- Palet/font panel **di-scope ke window settings** (`PushStyleColor` / `PushStyleVar` / `PushFont`),
  jangan mengubah `BaseStyle()` global: watermark, perf overlay, touch pad, dan urutan Back harus
  tetap memakai gaya project semula. Font judul/body boleh berbeda dari font watermark.
- Footer menampilkan versi + attribution.

### 10.5 Urutan Back

`editor layout` → `settings panel` → `menu game` (Back pertama mengirim START sintetis) →
`dialog keluar` (Back kedua). Overlay performa tidak termasuk urutan ini.

### 10.6 Versi & build label

- Tampil di panel settings dan baris pertama log: `v<major>.<minor>.<patch>`.
- `versionCode` naik setiap rilis; `versionName` mengikuti label.
- Sumber kebenaran metadata APK: `aapt2 dump badging`, bukan manifest.

### 10.7 Dynamic resolution

Manual, default **off**. Jangan pernah mengaktifkan otomatis "biar lancar". Kalau user mau,
dia yang menyalakan di Graphics.

### 10.8 Bahasa & commit

- UI, dialog, log, dan pesan error: **Inggris**.
- Komunikasi dengan user: **Indonesia**.
- Semua perubahan tetap **uncommitted** kecuali user minta commit/push.

### 10.9 First-run setup: file picker + pindah SD card (pola reusable)

Launcher bukan lagi activity game (`<Game>Activity`), tapi **`SetupActivity`**. Tujuannya: user
tidak perlu disuruh pasang data manual lewat file manager di tiap port. **Pola ini reusable untuk
semua port**; yang berganti antar-game hanya konstanta, judul/attribution, palet, dan string.

1. Install fresh → `SetupActivity` minta **Akses semua file** (Android 9/10: legacy read/write).
2. Habis grant, cek data di root game (`/storage/emulated/0/<FolderGame>`, atau path dari
   `root.txt`). Kalau sudah ada `default.xbe` / `*.iso` / `DATA` / `movies` → **langsung** ke
   `<Game>Activity`. Kalau belum ada → tampil **layar setup fullscreen** dengan background
   gradasi gelap, judul `<NamaGame>` redup, ikon aplikasi, dan attribution yang dipakai game
   (di referensi: `By RaykaFpp (KopexInd)`), plus popup **Data Game Tidak Ada** /
   **Pilih file** / **Nanti**. Picker **tidak** langsung muncul.
3. Popup ini sengaja di `SetupActivity`, bukan di activity game: tanpa data, native
   `FindGame()` gagal → `ShowMissingGame()` memunculkan message box English lalu `SDLMain`
   memanggil `finish()`, sehingga popup di activity game akan tertutup. `sdk/` tidak diubah.
4. **Pilih file** → `ACTION_OPEN_DOCUMENT` `*/*`. Habis user pilih file:
   - `.iso` → dialog **Pindahkan** (default; sumber dihapus hanya kalau berhasil) / **Salin**.
   - `.zip` → dialog **Hapus ZIP** (default; sumber dihapus hanya kalau berhasil) / **Simpan ZIP**.
   - **Batal** / **Kembali** → kembali ke popup; **Nanti** menutup aplikasi dengan toast.
5. `.iso` → dipindah/disalin ke `<root>/Assets/<nama>.iso`; runtime me-mount ISO langsung
   (tidak diekstrak; pencarian `Assets` case-insensitive). `.zip` → diekstrak otomatis;
   folder top-level `NamaGame/` dibuang supaya hasilnya `<root>/Assets/...`. Entry di-sanitize
   (tolak `..`, absolut, `:`) — anti zip-slip. Semua di background thread + dialog loading bertema.
6. Teks loading dibedakan: `Memindahkan game` / `Menyalin game` / `Mengekstrak game`, masing-masing
   menyebut nama file, folder `<FolderGame>`, dan "Harap tunggu, jangan tutup aplikasi". ZIP
   menambahkan "Game besar bisa butuh beberapa menit".
7. Selesai → toast **Selesai — game siap dimainkan.**, launch `<Game>Activity`, `SetupActivity`
   di-`finish()`. Kalau hapus sumber gagal, toast memberitahu user untuk menghapus manual.
8. Dialog **jangan** pakai `AlertDialog` / `ProgressDialog` bawaan Android. Pakai panel kustom
   (`Dialog` + `R.style.SetupDialog`) yang meniru panel settings in-game project yang sedang
   diport. Ambil warna/rounding dari gaya panel project itu (palet yang di-scope di
   `DrawSettings()`, atau `BaseStyle()` bila tidak ada palet terpisah): background panel, judul,
   tombol, aksen, `WindowRounding`, `FrameRounding` — lalu mirror ke drawable Android. Fontnya
   pakai file yang memang dikirimkan APK project itu (`assets/fonts/...`, heading dan body boleh
   berbeda); font watermark tidak harus dipakai ulang. **Jangan menyalin angka warna atau font
   dari port lain.**

**Checklist porting (salin file, lalu ganti yang ditandai):**

| File | Tindakan |
| --- | --- |
| `SetupActivity.java` | Salin utuh. Ganti judul layar, attribution, `WARN_SD`, dan semua string popup/loading. Palet + font diambil dari project tujuan (lihat poin 8). |
| `GameImporter.java` | Ganti `GAME_FOLDER` (satu konstanta). Logika zip-slip, `root.txt`, dan move-tree jangan diubah. |
| `<Game>Activity.java` | Pastikan ada `onDataSettingsRequested()` + `restartTo(action)`. |
| `AndroidManifest.xml` | `SetupActivity` = MAIN/LAUNCHER; USB device filter tetap di activity game. |
| `res/drawable/setup_*.xml` + `R.style.SetupDialog` | Salin kerangkanya, tapi isi warna/rounding-nya dari gaya panel project tujuan. |
| `assets/fonts/...` | Pakai font heading/body yang sudah dikirimkan project tujuan; jangan bawa font port sebelumnya. Font watermark tetap didaftarkan lebih dulu lewat `AddFontDefault()`. |

**Yang tidak boleh ikut berubah antar-port:** `sdk/` (snapshot fork harus tetap utuh), watermark,
perf overlay, touch pad, urutan Back, VSync, frame-rate target, cheat, dan hook private game.
Kalau project tujuan memakai target frame rate atau overlay berbeda, ikuti project itu — jangan
paksakan nilai dari port referensi.

**Pindah SD card.** Tombol satu baris di panel settings: label `Game data / storage`, tombol
`Pindahkan data`. Native (`src/common/overlay.cpp`) manggil JNI
`<Game>Activity.onDataSettingsRequested()V` lewat `SDL_GetAndroidJNIEnv()` /
`SDL_GetAndroidActivity()` (render thread sudah ter-attach ke JVM). Activity game menampilkan
pilihan **Pindahkan ke SD Card** / **Pindahkan ke Internal** / Batal, lalu me-restart lewat
`AlarmManager` + `killProcess()` ke `SetupActivity` dengan extra `action`. Di `SetupActivity`
muncul konfirmasi terakhir **YA / TIDAK** dengan warning persis:

> Memindahkan game ke sd card bisa menyebabkan performa game sedikit berkurang

`GameImporter.moveTree()` = **copy dulu, verifikasi, baru hapus sumber** — tidak pernah
kehilangan data kalau copy gagal. SD card dideteksi dari `getExternalFilesDirs(null)` (index ≥ 2),
bukan hardcode. SD ditulis sebagai pointer `root.txt` di app-specific folder; native
`PickAndroidRoot()` memakai pointer itu sebelum jatuh ke `/storage/emulated/0/<game>`.
**Pindahkan ke Internal** menghapus `root.txt` supaya kembali ke primary.

Catatan bahasa: dialog first-run ini **sengaja Bahasa Indonesia** (string yang diminta user),
pengecualian dari aturan UI Inggris di 10.8. Panel settings in-game tetap mengikuti bahasa project
tujuan.

---

## 11. Legal & higiene repo

- Jangan commit/distribusi XBE, ISO, hasil ekstrak, `generated/`, `out/`, APK, `libmain.so`,
  keystore, atau password.
- `.gitignore` minimal: `assets/`, `generated/`, `out/`, `*.iso`, `*.xbe`, `*.apk`,
  `android/keystore.properties`, `android/**/jniLibs/`, `android/**/build/`.
- Keystore disimpan di luar repo; `keystore.properties` menunjuk ke sana.
- Tanpa `keystore.properties`, release build **unsigned** (bukan gagal) — itu perilaku yang
  diinginkan untuk clone bersih.
- SDK MIT; SDL3 zlib; glslang/SPIRV Apache-2.0/BSD-3-Clause. Cantumkan `THIRD_PARTY.md`.

---

## 12. Quirk lingkungan (OpenCode sandbox yang kita pakai)

- `git clone` / `curl` bisa crash (`free(): invalid pointer`). Pakai `python3 -c` +
  `urllib.request`, atau `webfetch`.
- Android device bridge di sini **tidak** menyediakan install/logcat. Yang tersedia:
  notifikasi, alarm, toast, clipboard, buka URL, dan aksi file
  (list/share/save/pick/capture/events/backup). Install APK dilakukan user.
- Ekspor APK ke Downloads:
  `python3 /root/.config/opencode/skills/android-device/android_device.py file-save ...`
- Gradle offline butuh `GRADLE_USER_HOME` yang sudah terisi cache + override `aapt2`.
- Emulator/lavapipe di sandbox tidak bisa jadi bukti renderer (SIGILL / tanpa GPU Mali).

### 12.1 Build & deliverable di lingkungan ini (dari port BMX XXX)

Command yang dipakai di sandbox ini (path disesuaikan per sesi):

```sh
ANDROID_HOME=/tmp/opencode/android-tools/sdk \
JAVA_HOME=/usr/lib/jvm/java-17-openjdk-arm64 \
GRADLE_USER_HOME=/tmp/opencode/gradle-home \
ANDROID_NDK_HOME=/tmp/opencode/android-tools/android-ndk-r27c \
XBE_HOST_TOOLS_DIR=/tmp/opencode/host-tools-bmx104 \
./android/build.sh --release
```

- `android/build.sh --release` **strip** `libmain.so` yang dipaket, tapi menyisakan copy
  unstripped di `out/android/arm64-v8a/libmain.so` untuk symbolization. Jangan strip copy itu.
- **Salin APK langsung dari output Gradle**
  `android/<game>/build/outputs/apk/release/<game>-release.apk` ke root workspace. Jangan pakai
  jembatan/link seperti `<NamaGame> Recomp/` — di sesi ini path itu sering kosong/tidak bisa
  diandalkan.
- **Verifikasi wajib sebelum diserahkan:** `aapt2 dump badging` (package, `versionCode`,
  `versionName`, `minSdk 28`, `arm64-v8a`) dan `apksigner verify --print-certs`.
  DN dan SHA-256 sertifikat **harus identik** dengan rilis project yang bersangkutan supaya APK
  bisa meng-update yang terinstall. Pakai keystore user yang sama untuk semua port; jangan generate
  yang baru. Pola DN: `CN=RaykaFpp, OU=<SingkatanGame>, O=RaykaFpp, L=Indonesia, ST=Indonesia,
  C=ID` (port referensi memakai `OU=BMX3X`), cert SHA-256 keystore tersebut
  `94fdf23c14267b7e158a540030423ca9d1f614be97815b27f7cb2ff7f4b78bd6`.
- **Naikkan `versionCode` dan `versionName` tiap kali mengganti APK yang terinstall**, dan samakan
  `GameInfo.version` — kalau tidak, user tidak bisa membedakan APK mana yang sedang diuji.
- Tidak ada `adb` di sini: **user yang install APK dan mengirim `<prefix>_*.log`** (`prefix` dari
  `GameInfo.log`). Jangan menunggu
  logcat; minta log dari user dan baca counter diagnostik di dalamnya.

---

## 13. Definisi selesai

Port dianggap **berhasil tahap pertama** kalau:

1. `cmake --build` menghasilkan `libmain.so` tanpa error.
2. APK signed, terinstall, dan **tidak** force close saat dibuka.
3. Game melewati splash/movie dan mencapai **title screen atau menu**.
4. Log menunjukkan XBE yang benar, SHA-1 cocok, dan tidak ada `signal`/`DEVICE_LOST`.
5. Input sentuh + Back berfungsi.
6. Data folder, settings, dan log berada di `/storage/emulated/0/<FolderData>`.
7. **Branding sesuai kontrak:** launcher label = `title`, ikon benar, watermark
   `By RaykaFpp (KopexInd)` terlihat di 4 ukuran layar, footer settings + baris pertama log
   memuat versi & credit yang sama, perf overlay default Android = Simple ON.

Bug gameplay setelah titik itu adalah **fase kedua** — bukan kegagalan bring-up.

Artinya: "boot dijamin dari awal" yang dimaksud dokumen ini adalah **sampai splash/movie/title/menu
tanpa force-close**, bukan "semua fitur langsung berfungsi". Cheat, timing, dan perilaku game
tetap butuh debugging di device — itu fase dua dan wajar. Yang **tidak** wajar adalah mengulang
jebakan §7B: satu perbaikan per build, bukti di config, dan counter untuk membuktikan hook jalan
di state yang benar. Kalau sesi baru sampai ke title/menu tanpa FC, bring-up berhasil — sisanya
bukan kegagalan bring-up.

---

## 14. Quick reference

```sh
# identifikasi
python tools/xbe_info.py assets/<xbe> --json build/xbe_info.json

# host tools
cmake -S . -B out/build/host-tools -G Ninja -DCMAKE_BUILD_TYPE=Release -DXBE_HOST_TOOLS_ONLY=ON
cmake --build out/build/host-tools --target xbe_recomp xbe_symbols

# config
out/build/host-tools/xbe_symbols assets/<xbe> sdk/xdk --out config/<game>.toml

# desktop
./build.sh

# android (normal)
./android/build.sh --release

# android (manual)
cmake --build out/android/arm64-v8a --target <Target> -j8
llvm-strip --strip-unneeded android/<game>/src/main/jniLibs/arm64-v8a/libmain.so
./android/gradlew -p android :<game>:assembleRelease

# device
adb install -r <apk>
adb push assets/<xbe> assets/DATA assets/movies /sdcard/<FolderData>/
adb logcat -c && adb logcat | grep -Ei "SDL|Vulkan|AndroidRuntime"

# verifikasi
aapt2 dump badging <apk>
apksigner verify --print-certs <apk>
sha256sum <apk>

# branding audit
grep -rn "com\.sims2\|Sims2\|The Sims 2" --include="*.gradle" --include="*.xml" \
  --include="*.java" --include="*.cpp" --include="*.h" --include="*.toml" --include="*.sh" .
unzip -l <apk> | grep -E "mipmap|assets/fonts"
```

---

### Penutup

Yang membuat proyek Sims 2 akhirnya stabil bukan satu trik, tapi **urutan**: XBE yang benar →
config yang benar → guest code ter-recompile → host layer yang tidak mencuri input → packaging
yang tidak membuang simbol/ABI → storage yang terlihat user → baru debugging bug game.
Ikuti urutan itu, dan sesi baru bisa mulai dari "mana XBE-nya" — bukan dari "kenapa APK-nya
force close".

Port BMX XXX menambahkan satu pelajaran: urutan itu **tidak otomatis membuat boot langsung
sukses**. Boot butuh tangga satu-nama-per-crash (§7B), dan hampir semua run yang kita habiskan
bukan karena recompiler rusak, tapi karena satu export XDK belum diberi nama, satu ABI ditebak
dari referensi yang salah, atau satu continuation `setjmp` salah dianggap fungsi. Semua itu sudah
didokumentasikan supaya tidak terulang. Yang bisa diwariskan ke game berikutnya adalah **metode
dan disiplinnya**, bukan alamat-alamatnya — alamat selalu spesifik per image. Dengan itu, sesi
baru bisa langsung menjawab "export mana yang belum dikenal di image ini?", bukan "kenapa APK-nya
force close lagi?".
