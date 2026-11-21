package com.rfpp.bmx3x;

import android.Manifest;
import android.app.AlarmManager;
import android.app.PendingIntent;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.view.KeyEvent;
import android.widget.Toast;

import org.libsdl.app.SDLActivity;

/**
 * SDL's activity with two changes: SDL3 is linked statically into libmain.so, so the
 * only shared object to load is the game itself, and the app asks for the storage
 * access that lets the game live in /storage/emulated/0/BMX3X instead of the hidden
 * Android/data folder.
 */
public class Bmx3xActivity extends SDLActivity {
    private static final int REQ_ALL_FILES = 41;
    private static final int REQ_LEGACY_STORAGE = 42;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        ensureStorageAccess();
    }

    /**
     * Android 11+ needs the all-files grant for a folder at the root of shared storage;
     * Android 9/10 use the legacy read/write permission. The native side falls back to
     * its app-specific folder while the grant is missing, so a refusal never stops the
     * game from running - it only keeps the data inside Android/data.
     */
    private void ensureStorageAccess() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            if (Environment.isExternalStorageManager()) return;
            Toast.makeText(this, "Allow all files access so the game can use /storage/emulated/0/BMX3X",
                    Toast.LENGTH_LONG).show();
            Intent intent = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                    Uri.parse("package:" + getPackageName()));
            try {
                startActivityForResult(intent, REQ_ALL_FILES);
            } catch (Exception e) {
                try {
                    startActivityForResult(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION),
                            REQ_ALL_FILES);
                } catch (Exception ignored) {
                    // No settings page at all: the app-specific fallback still works.
                }
            }
        } else {
            if (checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED)
                return;
            requestPermissions(new String[] { Manifest.permission.WRITE_EXTERNAL_STORAGE,
                    Manifest.permission.READ_EXTERNAL_STORAGE }, REQ_LEGACY_STORAGE);
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        // resultCode is often RESULT_CANCELED even when the toggle was switched on, so ask
        // the system rather than trusting it.
        if (requestCode == REQ_ALL_FILES && Build.VERSION.SDK_INT >= Build.VERSION_CODES.R &&
                Environment.isExternalStorageManager())
            restartSoon();
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        if (requestCode == REQ_LEGACY_STORAGE) {
            if (grantResults.length > 0 && grantResults[0] == PackageManager.PERMISSION_GRANTED) restartSoon();
            return;
        }
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
    }

    /**
     * The native process resolved its data folder at startup, before the dialog was
     * answered, so the only way to pick up the new path is a fresh process. An alarm
     * relaunches the activity after this one is gone; a plain startActivity followed by
     * kill is racy on some launchers.
     */
    private void restartSoon() {
        restartSoon("Storage granted, restarting...");
    }

    private void restartSoon(String message) {
        Toast.makeText(this, message, Toast.LENGTH_SHORT).show();
        Intent intent = new Intent(this, Bmx3xActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_CLEAR_TASK | Intent.FLAG_ACTIVITY_NEW_TASK);
        PendingIntent pending = PendingIntent.getActivity(this, 0, intent,
                PendingIntent.FLAG_CANCEL_CURRENT | PendingIntent.FLAG_IMMUTABLE);
        AlarmManager alarms = (AlarmManager) getSystemService(ALARM_SERVICE);
        if (alarms != null) alarms.set(AlarmManager.RTC, System.currentTimeMillis() + 400, pending);
        android.os.Process.killProcess(android.os.Process.myPid());
    }

    /**
     * Called from native Vulkan code (via SDL_GetAndroidJNIEnv/SDL_GetAndroidActivity)
     * when the driver reports VK_ERROR_DEVICE_LOST. A lost device cannot be recovered
     * inside the process, so offer a restart instead of leaving a frozen frame.
     */
    public void onGpuDeviceLost(final String detail) {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                if (isFinishing() || isDestroyed()) return;
                new android.app.AlertDialog.Builder(Bmx3xActivity.this)
                        .setTitle("GPU error")
                        .setMessage("The graphics driver stopped responding (" + detail + ").\n\n"
                                + "The game has to restart to recover. The log in the BMX3X/logs folder "
                                + "records what was running.")
                        .setCancelable(false)
                        .setPositiveButton("Restart", new android.content.DialogInterface.OnClickListener() {
                            @Override
                            public void onClick(android.content.DialogInterface dialog, int which) {
                                restartSoon("Restarting the game...");
                            }
                        })
                        .setNegativeButton("Close", new android.content.DialogInterface.OnClickListener() {
                            @Override
                            public void onClick(android.content.DialogInterface dialog, int which) {
                                finish();
                            }
                        })
                        .show();
            }
        });
    }

    /**
     * Called from native Vulkan code when vkCreateGraphicsPipelines faulted the driver. On
     * several Mali drivers the fault cannot be contained (the compiler crashes on its own
     * worker thread a few milliseconds later), so the native side leaves the process and the
     * journal it wrote names the pipeline to build more safely next time. Schedule that
     * relaunch first, then say what is happening: the next launch applies the workaround.
     */
    public void onGpuDriverBug(final String detail) {
        Intent intent = new Intent(this, Bmx3xActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_CLEAR_TASK | Intent.FLAG_ACTIVITY_NEW_TASK);
        PendingIntent pending = PendingIntent.getActivity(this, 0, intent,
                PendingIntent.FLAG_CANCEL_CURRENT | PendingIntent.FLAG_IMMUTABLE);
        AlarmManager alarms = (AlarmManager) getSystemService(ALARM_SERVICE);
        if (alarms != null) alarms.set(AlarmManager.RTC, System.currentTimeMillis() + 600, pending);
        final String text = "The graphics driver could not compile one effect (" + detail + ").\n"
                + "Restarting with a workaround - the game will not crash there again.";
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                if (isFinishing() || isDestroyed()) return;
                Toast.makeText(Bmx3xActivity.this, text, Toast.LENGTH_LONG).show();
            }
        });
    }

    /**
     * Called on the launch after a driver fault: the workaround recorded in the journal is in
     * effect. Without this the game would look like it simply crashed and restarted.
     */
    public void onGpuRecovered(final String detail) {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                if (isFinishing() || isDestroyed()) return;
                Toast.makeText(Bmx3xActivity.this, detail, Toast.LENGTH_LONG).show();
            }
        });
    }

    /**
     * Called from native Vulkan code when the driver-fault policy had to skip
     * something that costs the whole picture (the final present). The game keeps
     * running but the screen stops updating, so offer the restart, and name the
     * way back for a driver that has since been fixed.
     */
    public void onGpuSkipped(final String detail) {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                if (isFinishing() || isDestroyed()) return;
                new android.app.AlertDialog.Builder(Bmx3xActivity.this)
                        .setTitle("Graphics workaround applied")
                        .setMessage("The graphics driver faulted while building " + detail + ", so the game is "
                                + "skipping it to keep running. The picture may stop updating.\n\n"
                                + "Restart to try again. If this keeps happening after a driver update, open "
                                + "Settings > Graphics > Clear graphics workarounds, then restart.")
                        .setCancelable(false)
                        .setPositiveButton("Restart", new android.content.DialogInterface.OnClickListener() {
                            @Override
                            public void onClick(android.content.DialogInterface dialog, int which) {
                                restartSoon("Restarting the game...");
                            }
                        })
                        .setNegativeButton("Later", null)
                        .show();
            }
        });
    }

    /**
     * The Android back gesture is the game's own back button, not a request to leave the app.
     * Native decides what it means (close a panel, open the game menu with a synthetic START,
     * or ask for the exit prompt). SDL's default implementation finishes the activity, which
     * is exactly the wrong answer mid-game, so this override never calls super.
     */
    @Override
    public void onBackPressed() {
        SDLActivity.onNativeKeyDown(KeyEvent.KEYCODE_BACK);
        SDLActivity.onNativeKeyUp(KeyEvent.KEYCODE_BACK);
    }

    /**
     * Called from native input code (via SDL_GetAndroidJNIEnv/SDL_GetAndroidActivity) on the
     * second back press inside the game menu. Finishing the activity runs SDL's onDestroy,
     * which sends the quit event: the guest shuts down normally instead of being killed.
     */
    public void onQuitRequested() {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                if (isFinishing() || isDestroyed()) return;
                new android.app.AlertDialog.Builder(Bmx3xActivity.this)
                        .setTitle("Quit the game?")
                        .setMessage("Any progress since the last save is lost.")
                        .setNegativeButton("Cancel", null)
                        .setPositiveButton("Exit", new android.content.DialogInterface.OnClickListener() {
                            @Override
                            public void onClick(android.content.DialogInterface dialog, int which) {
                                finishAndRemoveTask();
                            }
                        })
                        .show();
            }
        });
    }

    /**
     * Called from the settings panel (via JNI). The game cannot move its own files while they
     * are open, so hand the decision to SetupActivity, which stops this process first.
     */
    public void onDataSettingsRequested() {
        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                if (isFinishing() || isDestroyed()) return;
                new android.app.AlertDialog.Builder(Bmx3xActivity.this)
                        .setTitle("Data game")
                        .setMessage("Pilih tujuan data game. Konfirmasi terakhir muncul setelah game ditutup.")
                        .setPositiveButton("Pindahkan ke SD Card",
                                new android.content.DialogInterface.OnClickListener() {
                                    @Override
                                    public void onClick(android.content.DialogInterface dialog, int which) {
                                        restartTo("move_to_sd");
                                    }
                                })
                        .setNeutralButton("Pindahkan ke Internal",
                                new android.content.DialogInterface.OnClickListener() {
                                    @Override
                                    public void onClick(android.content.DialogInterface dialog, int which) {
                                        restartTo("move_to_internal");
                                    }
                                })
                        .setNegativeButton("Batal", null)
                        .show();
            }
        });
    }

    private void restartTo(String action) {
        Intent intent = new Intent(this, SetupActivity.class);
        intent.putExtra("action", action);
        intent.addFlags(Intent.FLAG_ACTIVITY_CLEAR_TASK | Intent.FLAG_ACTIVITY_NEW_TASK);
        PendingIntent pending = PendingIntent.getActivity(this, 0, intent,
                PendingIntent.FLAG_CANCEL_CURRENT | PendingIntent.FLAG_IMMUTABLE);
        AlarmManager alarms = (AlarmManager) getSystemService(ALARM_SERVICE);
        if (alarms != null) alarms.set(AlarmManager.RTC, System.currentTimeMillis() + 400, pending);
        android.os.Process.killProcess(android.os.Process.myPid());
    }

    @Override
    protected String[] getLibraries() {
        return new String[] { "main" };
    }
}