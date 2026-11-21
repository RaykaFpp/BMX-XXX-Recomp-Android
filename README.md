# BMX XXX Recomp (Android arm64)

Port Android dari rekompilasi statis **BMX XXX (USA, original Xbox)** ke `libmain.so`
arm64-v8a. Game tidak dibundel — XBE dan data milik user disiapkan di
`/storage/emulated/0/BMX3X/`.

## Ringkasan

| | |
| --- | --- |
| Package | `com.rfpp.bmx3x` |
| Nama app | `BMX3X` — attribution `By RaykaFpp (KopexInd)` |
| Minimal Android | 9 (API 28), arm64-v8a |
| XBE | `default.xbe`, SHA-1 `666619b4b103b41c33f66d07ed4ee9245e2df934` |
| XDK | 5028 (layout + signatures], region `Terserah`) |
| Stack | XboxXBERecomp → C++ → SDL3 + Vulkan, NDK r27c |
| Versi | `1.0.0` (`versionCode 1`), fixed 60 fps, VSync on |

## Pasang data (first-run)

Buka aplikasi → izinkan **Akses semua file**. Kalau folder `BMX3X/` masih kosong, muncul
layar bergaya game dengan popup **Data Game Tidak Ada** → tombol **Pilih file** membuka
picker. Pilih `.iso` (lalu **Pindahkan** / **Salin**) atau `.zip` hasil ekstrak
(`NamaGame/Assets/...`, lalu **Hapus ZIP** / **Simpan ZIP**). Data masuk ke
`/storage/emulated/0/BMX3X/Assets/` dan game langsung jalan. Kalau data sudah ada, buka
aplikasi = langsung ke game.

Popup first-run dan panel settings in-game memakai tema mockup yang sama: panel `#12161d`,
border putih 7%, rounding 18dp, aksen safety-orange `#ff6b1a`, font **Rajdhani Bold** untuk
judul dan **Inter SemiBold** untuk isi (Montserrat tetap khusus watermark). Panel settings
punya rail kiri `Display / Graphics / Cheats`, toggle pill, slider aksen, serta footer ringkas
`RESET` + `APPLY` (Apply sekali klik = apply + simpan `settings.toml`). Scroll bisa pakai wheel
atau drag background, bukan cuma scrollbar. Popup tetap kustom, bukan `AlertDialog` bawaan,
dan semua teks first-run tidak berubah.

Ini rilis `1.0.0` dengan `versionCode 1` (versi awal, bukan update dari build internal
sebelumnya). Kalau kamu pernah memasang build internal dengan `versionCode` lebih tinggi,
**uninstall dulu** sebelum memasang APK ini — Android tidak mengizinkan downgrade `versionCode`.

Settings → **Game data / storage → Pindahkan data** memindahkan game ke SD card atau
kembali ke internal (dengan konfirmasi **YA / TIDAK**). Rincian ada di handoff §10.9.

## Build

Lihat **`XBOX_RECOMP_ANDROID_HANDOFF.md`** (salinan identik ada di `docs/handoff.md`).
Baca sampai habis **sebelum** menyentuh file. Ringkasnya:

```bash
ANDROID_HOME=... JAVA_HOME=... GRADLE_USER_HOME=... \
ANDROID_NDK_HOME=... XBE_HOST_TOOLS_DIR=... \
./android/build.sh --release
```

Hasil: `android/bmx3x/build/outputs/apk/release/bmx3x-release.apk`.
`libmain.so` di-strip di APK; salinan unstripped disimpan di build tree untuk debug.

## Sumber SDK

`sdk/` adalah snapshot kerja yang sudah diverifikasi, diimpor sebagai satu commit dari
**[`RaykaFpp/XboxXBERecomp` branch `bmx3x-android`](https://github.com/RaykaFpp/XboxXBERecomp/tree/bmx3x-android)**
(commit `4ffa27140cb17470864759d3849dae11dcb2348d`). Itu fork dari
[TGP482/XboxXBERecomp](https://github.com/TGP482/XboxXBERecomp) (MIT). Repo ini **bukan**
fork dari `abilliontokens`; `abilliontokens` hanya dikreditkan sebagai lineage patch runtime
Android. Tidak ada commit upstream baru yang di-merge ke snapshot ini.

Lihat [`THIRD_PARTY.md`](THIRD_PARTY.md) untuk kredit dan lisensi.
