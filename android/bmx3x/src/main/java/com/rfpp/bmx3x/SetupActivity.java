package com.rfpp.bmx3x;

import android.Manifest;
import android.app.Activity;
import android.app.Dialog;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * First-run gate in front of the game activity. It asks for the same storage access as before,
 * then, only when the game folder is empty, shows a themed screen with a dialog that lets the
 * player choose an ISO or a ZIP. An existing install goes straight to the game and this screen
 * is never seen. Keeping the prompt here (instead of in Bmx3xActivity) means the native side
 * never starts without game data, so its English "missing game" box cannot cover the dialog.
 *
 * The look follows the v1.0.0 in-game settings mockup: #12161d panel, 18dp rounding, white/7%
 * border, safety-orange #ff6b1a accent, Rajdhani for titles and Inter for body copy. Only the Java
 * setup screen is themed; the runtime watermark, perf overlay and touch pad are untouched.
 */
public class SetupActivity extends Activity {
    private static final int REQ_ALL_FILES = 41;
    private static final int REQ_LEGACY = 42;
    private static final int REQ_PICK = 43;

    private static final String WARN_SD =
            "Memindahkan game ke sd card bisa menyebabkan performa game sedikit berkurang";
    private static final String ATTRIBUTION = "By RaykaFpp (KopexInd)";

    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private String pendingAction;
    private Uri pickedUri;
    private String pickedName;
    private Dialog activeDialog;
    private Typeface font;
    private Typeface headFont;
    private static final int ACCENT = 0xFFFF6B1A;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        pendingAction = getIntent().getStringExtra("action");
        if (!hasStorageAccess()) {
            askStorageAccess();
            return;
        }
        dispatch();
    }

    private boolean hasStorageAccess() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R)
            return Environment.isExternalStorageManager();
        return checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED;
    }

    private void askStorageAccess() {
        Toast.makeText(this, "Izinkan akses semua file agar game bisa disiapkan otomatis.",
                Toast.LENGTH_LONG).show();
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            Intent intent = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                    Uri.parse("package:" + getPackageName()));
            try {
                startActivityForResult(intent, REQ_ALL_FILES);
            } catch (Exception e) {
                try {
                    startActivityForResult(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION),
                            REQ_ALL_FILES);
                } catch (Exception ignored) {
                    // No settings page: the app-specific fallback still works.
                    continueAfterPermission();
                }
            }
        } else {
            requestPermissions(new String[] { Manifest.permission.WRITE_EXTERNAL_STORAGE,
                    Manifest.permission.READ_EXTERNAL_STORAGE }, REQ_LEGACY);
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_ALL_FILES || requestCode == REQ_LEGACY) {
            continueAfterPermission();
            return;
        }
        if (requestCode == REQ_PICK) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null) {
                pickedUri = data.getData();
                pickedName = GameImporter.displayName(this, pickedUri);
                final String lower = pickedName.toLowerCase(Locale.ROOT);
                if (lower.endsWith(".zip")) showZipChoice();
                else if (lower.endsWith(".iso")) showIsoChoice();
                else showBadFile();
            } else {
                showFilePrompt();
            }
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        if (requestCode == REQ_LEGACY) {
            continueAfterPermission();
            return;
        }
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
    }

    private void continueAfterPermission() {
        if (!hasStorageAccess())
            Toast.makeText(this, "Akses ditolak; game tetap bisa jalan di folder aplikasi.",
                    Toast.LENGTH_LONG).show();
        dispatch();
    }

    private void dispatch() {
        if (pendingAction != null) {
            String action = pendingAction;
            pendingAction = null;
            handleDataAction(action);
            return;
        }
        if (GameImporter.hasGameData(GameImporter.currentRoot(this))) {
            launchGame();
        } else {
            showFilePrompt();
        }
    }

    // -----------------------------------------------------------------------------------------
    // Theme helpers. The values below are the Java mirror of overlay.cpp's BaseStyle().
    // -----------------------------------------------------------------------------------------

    private int dp(float value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    /** Body face: Inter SemiBold, with Montserrat as the fallback. */
    private Typeface font() {
        if (font == null) {
            try {
                font = Typeface.createFromAsset(getAssets(), "fonts/Inter-SemiBold.ttf");
            } catch (Exception e) {
                try {
                    font = Typeface.createFromAsset(getAssets(), "fonts/Montserrat-SemiBold.ttf");
                } catch (Exception ignored) {
                    font = Typeface.DEFAULT_BOLD;
                }
            }
        }
        return font;
    }

    /** Heading face: Rajdhani Bold, with the body face as the fallback. */
    private Typeface head() {
        if (headFont == null) {
            try {
                headFont = Typeface.createFromAsset(getAssets(), "fonts/Rajdhani-Bold.ttf");
            } catch (Exception e) {
                headFont = font();
            }
        }
        return headFont;
    }

    private LinearLayout newPanel() {
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setBackgroundResource(R.drawable.setup_panel);
        panel.setMinimumWidth(dp(340));
        return panel;
    }

    private TextView makeTitle(String text) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTypeface(head(), Typeface.BOLD);
        view.setTextSize(17f);
        view.setTextColor(0xFFEEF3FA);
        view.setGravity(Gravity.CENTER);
        view.setBackgroundResource(R.drawable.setup_title);
        view.setPadding(dp(24), dp(13), dp(24), dp(13));
        return view;
    }

    private View divider() {
        View view = new View(this);
        view.setBackgroundResource(R.drawable.setup_divider);
        return view;
    }

    private TextView makeMessage(String text) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTypeface(font());
        view.setTextSize(14f);
        view.setTextColor(0xFFEEF3FA);
        view.setLineSpacing(dp(3), 1.12f);
        view.setPadding(dp(22), dp(18), dp(22), dp(10));
        return view;
    }

    /** One dialog button. "primary" wears the safety-orange accent from the v1.0.0 settings mockup. */
    private static final class Choice {
        final String label;
        final boolean primary;
        final Runnable action;

        Choice(String label, boolean primary, Runnable action) {
            this.label = label;
            this.primary = primary;
            this.action = action;
        }
    }

    private TextView makeButton(Choice choice) {
        TextView button = new TextView(this);
        button.setText(choice.label);
        button.setTypeface(font(), Typeface.BOLD);
        button.setTextSize(13f);
        button.setTextColor(choice.primary ? 0xFF1A120B : 0xFFEEF3FA);
        button.setGravity(Gravity.CENTER);
        button.setBackgroundResource(choice.primary
                ? R.drawable.setup_button_primary : R.drawable.setup_button);
        button.setMinimumWidth(dp(82));
        button.setPadding(dp(12), dp(10), dp(12), dp(10));
        button.setOnClickListener(v -> choice.action.run());
        return button;
    }

    private void showPanel(View content) {
        dismissDialog();
        content.setLayoutParams(new ViewGroup.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        Dialog dialog = new Dialog(this, R.style.SetupDialog);
        dialog.setContentView(content);
        Window window = dialog.getWindow();
        if (window != null) window.setLayout(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        dialog.setCancelable(false);
        activeDialog = dialog;
        dialog.show();
    }

    private void showChoice(String titleText, String body, Choice... choices) {
        LinearLayout panel = newPanel();
        panel.addView(makeTitle(titleText), new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        panel.addView(divider(), new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(1)));
        panel.addView(makeMessage(body), new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.END);
        row.setPadding(dp(16), dp(2), dp(16), dp(15));
        for (Choice choice : choices) {
            LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            params.leftMargin = dp(8);
            row.addView(makeButton(choice), params);
        }
        panel.addView(row, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        showPanel(panel);
    }

    private void showLoading(String titleText, String body) {
        LinearLayout panel = newPanel();
        panel.addView(makeTitle(titleText), new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        panel.addView(divider(), new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(1)));
        panel.addView(makeMessage(body), new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        ProgressBar spinner = new ProgressBar(this);
        spinner.setIndeterminate(true);
        spinner.setIndeterminateTintList(ColorStateList.valueOf(ACCENT));
        LinearLayout spinnerRow = new LinearLayout(this);
        spinnerRow.setPadding(dp(22), dp(0), dp(22), dp(18));
        spinnerRow.addView(spinner, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        panel.addView(spinnerRow, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        showPanel(panel);
    }

    private void dismissDialog() {
        if (activeDialog != null && activeDialog.isShowing()) activeDialog.dismiss();
        activeDialog = null;
    }

    /** Landscape, fullscreen backdrop so the first screen reads as the game opening. The real
     *  splash image lives inside the game data, which is exactly what is missing here, so the
     *  backdrop uses the app icon and the same title / attribution the game itself uses. */
    private void showSetupScreen() {
        FrameLayout root = new FrameLayout(this);
        root.setBackgroundResource(R.drawable.setup_background);

        LinearLayout center = new LinearLayout(this);
        center.setOrientation(LinearLayout.VERTICAL);
        center.setGravity(Gravity.CENTER);

        ImageView icon = new ImageView(this);
        icon.setImageResource(R.mipmap.ic_launcher);
        icon.setAlpha(120);
        int iconSize = dp(104);
        center.addView(icon, new LinearLayout.LayoutParams(iconSize, iconSize));

        TextView title = new TextView(this);
        title.setText("BMX XXX");
        title.setTypeface(head(), Typeface.BOLD);
        title.setTextSize(40f);
        title.setLetterSpacing(0.08f);
        title.setTextColor(0xFFEEF3FA);
        title.setGravity(Gravity.CENTER);
        LinearLayout.LayoutParams titleParams = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        titleParams.topMargin = dp(10);
        center.addView(title, titleParams);

        root.addView(center, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        TextView attribution = new TextView(this);
        attribution.setText(ATTRIBUTION);
        attribution.setTypeface(font());
        attribution.setTextColor(0xFF7F8B9E);
        attribution.setTextSize(11f);
        FrameLayout.LayoutParams attrParams = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT,
                Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL);
        attrParams.setMargins(0, 0, 0, dp(14));
        root.addView(attribution, attrParams);
        setContentView(root);
    }

    // -----------------------------------------------------------------------------------------
    // Dialogs. Text is kept exactly as approved; only the shell is restyled.
    // -----------------------------------------------------------------------------------------

    private void showFilePrompt() {
        showSetupScreen();
        showChoice("Data Game Tidak Ada",
                "Pilih file game-mu di sini — bisa ISO, atau ZIP hasil ekstrak game.",
                new Choice("Pilih file", true, this::openPicker),
                new Choice("Nanti", false, () -> {
                    Toast.makeText(this, "Buka aplikasi lagi setelah file game siap.", Toast.LENGTH_LONG).show();
                    finish();
                }));
    }

    private void openPicker() {
        dismissDialog();
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        intent.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
        try {
            startActivityForResult(intent, REQ_PICK);
        } catch (Exception e) {
            Toast.makeText(this, "Tidak ada file picker di perangkat ini.", Toast.LENGTH_LONG).show();
            showFilePrompt();
        }
    }

    private void showIsoChoice() {
        showChoice("File ISO dipilih",
                pickedName + "\n\n"
                        + "Pindahkan → lebih hemat storage (disarankan).\n"
                        + "Salin → membutuhkan ruang tambahan.",
                new Choice("Pindahkan", true, () -> startImport(true)),
                new Choice("Salin", false, () -> startImport(false)),
                new Choice("Batal", false, this::showFilePrompt));
    }

    private void showZipChoice() {
        showChoice("File ZIP dipilih",
                pickedName + "\n\n"
                        + "Isi ZIP akan diekstrak otomatis ke folder game. Hapus ZIP setelah ekstrak?\n\n"
                        + "Hapus ZIP → lebih hemat storage (disarankan).\n"
                        + "Simpan ZIP → membutuhkan ruang tambahan.",
                new Choice("Hapus ZIP", true, () -> startImport(true)),
                new Choice("Simpan ZIP", false, () -> startImport(false)),
                new Choice("Batal", false, this::showFilePrompt));
    }

    private void showBadFile() {
        showChoice("File tidak dikenali",
                "Pilih file .iso, atau .zip berisi data game yang sudah diekstrak.",
                new Choice("Pilih lagi", true, this::openPicker),
                new Choice("Kembali", false, this::showFilePrompt));
    }

    private void startImport(final boolean removeSource) {
        final boolean zip = pickedName.toLowerCase(Locale.ROOT).endsWith(".zip");
        final String title = zip ? "Mengekstrak game"
                : (removeSource ? "Memindahkan game" : "Menyalin game");
        final String body = zip
                ? "Mengekstrak " + pickedName + " ke folder BMX3X…\nHarap tunggu, jangan tutup aplikasi. "
                        + "Game besar bisa butuh beberapa menit."
                : (removeSource ? "Memindahkan " : "Menyalin ") + pickedName
                        + " ke folder BMX3X…\nHarap tunggu, jangan tutup aplikasi.";
        showLoading(title, body);
        worker.execute(() -> {
            try {
                File root = GameImporter.currentRoot(this);
                final boolean sourceGone =
                        GameImporter.importFile(this, pickedUri, pickedName, removeSource, root);
                runOnUiThread(() -> {
                    dismissDialog();
                    if (removeSource && !sourceGone)
                        Toast.makeText(this,
                                "Game siap, tapi file sumber tidak bisa dihapus otomatis. Hapus manual kalau perlu.",
                                Toast.LENGTH_LONG).show();
                    else
                        Toast.makeText(this, "Selesai — game siap dimainkan.", Toast.LENGTH_SHORT).show();
                    launchGame();
                });
            } catch (Exception e) {
                String message = e.getMessage() == null ? "Gagal menyiapkan file game." : e.getMessage();
                runOnUiThread(() -> {
                    dismissDialog();
                    showChoice("Gagal menyiapkan game",
                            message + "\n\nCoba lagi, atau salin manual ke folder BMX3X.",
                            new Choice("Coba lagi", true, this::openPicker),
                            new Choice("Tutup", false, this::finish));
                });
            }
        });
    }

    private void handleDataAction(String action) {
        if ("move_to_sd".equals(action)) {
            final List<File> cards = GameImporter.sdRoots(this);
            if (cards.isEmpty()) {
                Toast.makeText(this, "SD card tidak ditemukan.", Toast.LENGTH_LONG).show();
                launchGame();
                return;
            }
            showChoice("Pindahkan data ke SD Card", WARN_SD,
                    new Choice("YA", true, () -> moveData(GameImporter.currentRoot(this),
                            new File(cards.get(0), GameImporter.GAME_FOLDER), true)),
                    new Choice("TIDAK", false, this::launchGame));
            return;
        }
        if ("move_to_internal".equals(action)) {
            showChoice("Pindahkan data ke internal",
                    "Game akan dipindahkan kembali ke /storage/emulated/0/" +
                            GameImporter.GAME_FOLDER + ".",
                    new Choice("YA", true, () -> moveData(GameImporter.currentRoot(this),
                            new File("/storage/emulated/0", GameImporter.GAME_FOLDER), false)),
                    new Choice("TIDAK", false, this::launchGame));
            return;
        }
        launchGame();
    }

    private void moveData(final File from, final File to, final boolean writePointer) {
        showLoading("Memindahkan data", "Jangan tutup aplikasi sampai selesai.");
        worker.execute(() -> {
            try {
                GameImporter.moveTree(from, to);
                if (writePointer) GameImporter.writeRoot(this, to);
                else GameImporter.clearRoot(this);
                runOnUiThread(() -> {
                    dismissDialog();
                    Toast.makeText(this, "Data game berhasil dipindahkan.", Toast.LENGTH_SHORT).show();
                    launchGame();
                });
            } catch (Exception e) {
                String message = e.getMessage() == null ? "Gagal memindahkan data game." : e.getMessage();
                runOnUiThread(() -> {
                    dismissDialog();
                    showChoice("Gagal memindahkan data",
                            message + "\n\nData lama belum dihapus.",
                            new Choice("OK", true, this::launchGame));
                });
            }
        });
    }

    private void launchGame() {
        Intent intent = new Intent(this, Bmx3xActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_CLEAR_TASK | Intent.FLAG_ACTIVITY_NEW_TASK);
        startActivity(intent);
        finish();
    }

    @Override
    protected void onDestroy() {
        dismissDialog();
        super.onDestroy();
    }
}
