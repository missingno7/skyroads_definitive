package com.skyroads.definitive;

import android.content.pm.ActivityInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.res.AssetManager;
import android.media.MediaScannerConnection;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.view.KeyEvent;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.window.OnBackInvokedCallback;
import android.window.OnBackInvokedDispatcher;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

import org.libsdl.app.SDLActivity;

/**
 * Android host for the SkyRoads Definitive native product (libmain.so).
 *
 * Game library locations handed to the native side as {@code --library}
 * arguments (the native default-root logic is bypassed when any are given):
 *
 * <ol>
 *   <li>{@code <external files dir>/games} - user-visible:
 *       {@code Android/data/<package>/files/games} over USB/MTP or
 *       {@code adb push}. This is where users copy their own distributions.</li>
 *   <li>{@code <internal files dir>/games} - the same directory the native
 *       side derives from {@code SDL_GetPrefPath()}; used by imports.</li>
 *   <li>{@code <internal files dir>/bundled-games} - only when the APK was
 *       built with the LOCAL-ONLY {@code -PskyroadsBundleGamesDir} option:
 *       {@code assets/games/**} is copied here once per installed APK
 *       version, because the native library scanner uses std::filesystem,
 *       which cannot see inside the APK.</li>
 * </ol>
 */
public final class SkyRoadsActivity extends SDLActivity {
    private static final String TAG = "SkyRoads";
    private static final long BACK_ESCAPE_HOLD_MS = 120L;
    private static final String BUNDLED_ASSET_ROOT = "games";
    private static final String BUNDLED_STAMP = ".bundled-stamp";

    private final Handler inputHandler = new Handler(Looper.getMainLooper());
    private final OnBackInvokedCallback backCallback = this::mapBackToEscape;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                OnBackInvokedDispatcher.PRIORITY_DEFAULT, backCallback);
        }
        hideSystemBars();
    }

    @Override
    protected String[] getLibraries() {
        // The OPL3 emulator before the game that needs it: Android before 6
        // does not load a library's dependencies from the app by itself.
        return new String[] {"SDL3", "nuked-opl3", "main"};
    }

    /** Runs on SDL's native thread, just before SDL_main. */
    @Override
    protected String[] getArguments() {
        final List<String> args = new ArrayList<>();
        final File external = externalGamesDir();
        if (external != null) {
            args.add("--library");
            args.add(external.getAbsolutePath());
        }
        final File internal = new File(getFilesDir(), "games");
        if (!internal.isDirectory() && !internal.mkdirs()) {
            Log.w(TAG, "could not create " + internal);
        }
        args.add("--library");
        args.add(internal.getAbsolutePath());

        final File bundled = extractBundledGames();
        if (bundled != null) {
            args.add("--library");
            args.add(bundled.getAbsolutePath());
        }
        Log.i(TAG, "native arguments: " + args);
        return args.toArray(new String[0]);
    }

    // SDL asks the host to follow unrestricted device rotation after it
    // creates the window. SkyRoads has a landscape-only logical display, so
    // keep the Android-owned activity policy authoritative.
    @Override
    public void setRequestedOrientation(int requestedOrientation) {
        super.setRequestedOrientation(
            ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            hideSystemBars();
        }
    }

    @Override
    @SuppressWarnings("deprecation")
    public void onBackPressed() {
        mapBackToEscape();
    }

    @Override
    protected void onDestroy() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            getOnBackInvokedDispatcher().unregisterOnBackInvokedCallback(
                backCallback);
        }
        super.onDestroy();
    }

    // ------------------------------------------------------------ game data

    /** Android/data/<package>/files/games, created so it shows up over MTP. */
    private File externalGamesDir() {
        final File root = getExternalFilesDir(null);
        if (root == null) {
            return null;  // shared storage not mounted
        }
        final File games = new File(root, "games");
        if (!games.isDirectory() && !games.mkdirs()) {
            Log.w(TAG, "could not create " + games);
            return null;
        }
        final File hint = new File(games, "README.txt");
        if (!hint.exists()) {
            try (OutputStream out = new FileOutputStream(hint)) {
                out.write((
                    "Copy SkyRoads distributions (extracted folders or .zip "
                    + "archives) into this folder, then restart "
                    + "SkyRoads Definitive.\n").getBytes(StandardCharsets.UTF_8));
            } catch (IOException e) {
                Log.w(TAG, "could not write " + hint, e);
            }
            // Make the new folder visible to MTP clients without a reboot.
            MediaScannerConnection.scanFile(
                this, new String[] {hint.getAbsolutePath()}, null, null);
        }
        return games;
    }

    /**
     * LOCAL-ONLY test builds: copies assets/games/** into internal storage.
     * Returns null when the APK carries no bundled games (the default).
     */
    private File extractBundledGames() {
        final AssetManager assets = getAssets();
        final String[] top;
        try {
            top = assets.list(BUNDLED_ASSET_ROOT);
        } catch (IOException e) {
            return null;
        }
        if (top == null || top.length == 0) {
            return null;
        }
        final File target = new File(getFilesDir(), "bundled-games");
        final String stamp = apkStamp();
        final File stampFile = new File(target, BUNDLED_STAMP);
        if (stamp.equals(readText(stampFile))) {
            return target;
        }
        Log.i(TAG, "extracting bundled games (local test build) to " + target);
        deleteRecursively(target);
        try {
            copyAssetTree(assets, BUNDLED_ASSET_ROOT, target);
            try (OutputStream out = new FileOutputStream(stampFile)) {
                out.write(stamp.getBytes(StandardCharsets.UTF_8));
            }
        } catch (IOException e) {
            Log.e(TAG, "bundled game extraction failed", e);
            deleteRecursively(target);
            return null;
        }
        return target;
    }

    private String apkStamp() {
        try {
            final PackageInfo info = getPackageManager().getPackageInfo(
                getPackageName(), 0);
            return info.lastUpdateTime + ":" + info.versionName;
        } catch (PackageManager.NameNotFoundException e) {
            return "unknown";
        }
    }

    private static void copyAssetTree(AssetManager assets, String path, File dest)
            throws IOException {
        final String[] children = assets.list(path);
        if (children != null && children.length > 0) {
            if (!dest.isDirectory() && !dest.mkdirs()) {
                throw new IOException("mkdir failed: " + dest);
            }
            for (String child : children) {
                copyAssetTree(assets, path + "/" + child, new File(dest, child));
            }
            return;
        }
        // AssetManager.list() returns an empty array for files (and for empty
        // directories, which are not packaged anyway).
        try (InputStream in = assets.open(path, AssetManager.ACCESS_STREAMING);
             OutputStream out = new FileOutputStream(dest)) {
            final byte[] buffer = new byte[1 << 16];
            int n;
            while ((n = in.read(buffer)) > 0) {
                out.write(buffer, 0, n);
            }
        }
    }

    private static String readText(File file) {
        if (!file.isFile()) {
            return "";
        }
        try (InputStream in = new java.io.FileInputStream(file)) {
            final byte[] data = new byte[(int) Math.min(file.length(), 4096)];
            final int n = in.read(data);
            return n > 0 ? new String(data, 0, n, StandardCharsets.UTF_8) : "";
        } catch (IOException e) {
            return "";
        }
    }

    private static void deleteRecursively(File file) {
        final File[] children = file.listFiles();
        if (children != null) {
            for (File child : children) {
                deleteRecursively(child);
            }
        }
        if (file.exists() && !file.delete()) {
            Log.w(TAG, "could not delete " + file);
        }
    }

    // ---------------------------------------------------------------- input

    private void mapBackToEscape() {
        // Gameplay samples Escape as a held key, unlike menu navigation
        // which consumes a key-down edge. Keep this synthetic press alive
        // through at least one 30 Hz gameplay frame.
        sendKeyPress(KeyEvent.KEYCODE_ESCAPE, BACK_ESCAPE_HOLD_MS);
    }

    private void sendKeyPress(int keyCode, long holdMillis) {
        dispatchSyntheticKey(keyCode, KeyEvent.ACTION_DOWN);
        if (holdMillis == 0L) {
            dispatchSyntheticKey(keyCode, KeyEvent.ACTION_UP);
            return;
        }
        inputHandler.postDelayed(
            () -> dispatchSyntheticKey(keyCode, KeyEvent.ACTION_UP), holdMillis);
    }

    private void dispatchSyntheticKey(int keyCode, int action) {
        final long now = SystemClock.uptimeMillis();
        final KeyEvent event = new KeyEvent(now, now, action, keyCode, 0);
        if (mSurface != null) {
            // Feed the SDL-owned surface directly: same native keyboard path
            // as a physical keyboard, even with no focused child view.
            mSurface.onKey(mSurface, keyCode, event);
        } else {
            super.dispatchKeyEvent(event);
        }
    }

    @SuppressWarnings("deprecation")
    private void hideSystemBars() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            getWindow().setDecorFitsSystemWindows(false);
            final WindowInsetsController controller =
                getWindow().getInsetsController();
            if (controller != null) {
                controller.hide(
                    WindowInsets.Type.statusBars() |
                    WindowInsets.Type.navigationBars());
                controller.setSystemBarsBehavior(
                    WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            }
            return;
        }
        getWindow().getDecorView().setSystemUiVisibility(
            View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY |
            View.SYSTEM_UI_FLAG_FULLSCREEN |
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION |
            View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN |
            View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION |
            View.SYSTEM_UI_FLAG_LAYOUT_STABLE);
    }
}
