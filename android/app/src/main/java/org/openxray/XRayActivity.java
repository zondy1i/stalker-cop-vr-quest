package org.openxray;

import android.content.Intent;
import android.os.Bundle;
import android.util.Log;
import android.view.View;
import android.view.WindowManager;

import org.libsdl.app.SDL;
import org.libsdl.app.SDLActivity;

import java.io.File;
import java.lang.reflect.Method;
import java.util.ArrayList;
import java.util.List;

/**
 * Main Activity for OpenXRay on Android.
 * Extends SDLActivity to host the SDL2 surface and forward game execution.
 */
public class XRayActivity extends SDLActivity
{
    private static final String TAG = "OpenXRay";

    public static final String EXTRA_COMMAND_LINE = "command_line";
    public static final String EXTRA_WORKING_DIR = "working_dir";
    public static final String EXTRA_GAME_MODE = "game_mode";
    public static final String EXTRA_FS_GAME_LTX = "fs_game_ltx";
    public static final String EXTRA_PROFILE_DIR = "profile_dir";

    private String[] mLaunchArguments = null;
    private File mProfileDirectory;
    private BenchmarkTelemetry mDeviceTelemetry;
    private boolean mBenchmarkLaunch;

    public static File findFsGameLtx(File dir)
    {
        return GameFolder.fsGame(dir);
    }

    @Override
    protected void onCreate(Bundle savedInstanceState)
    {
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        applyImmersiveStickyMode();

        Intent intent = getIntent();
        String workingDir = intent != null ? intent.getStringExtra(EXTRA_WORKING_DIR) : null;
        if (workingDir == null || workingDir.trim().isEmpty())
        {
            workingDir = "/sdcard/stalker_cop";
        }
        String gameMode = intent != null ? intent.getStringExtra(EXTRA_GAME_MODE) : null;
        if (gameMode == null || gameMode.trim().isEmpty())
        {
            gameMode = "-cop";
        }
        String commandLine = intent != null ? intent.getStringExtra(EXTRA_COMMAND_LINE) : null;
        if (commandLine == null || commandLine.trim().isEmpty())
        {
            commandLine = "-copvr -copvr_eye 1184x1184 -copvr_max_local_shadows 4 -copvr_skip_base_camera_work -copvr_shadow_face_cull -nointro -nogameintro";
        }
        final boolean benchmark = java.util.Arrays.asList(commandLine.trim().split("\\s+")).contains("-copvr_benchmark");
        mBenchmarkLaunch = benchmark;
        if (benchmark)
        {
            try { validateBenchmarkIntent(intent, new File(workingDir)); }
            catch (Exception failure)
            {
                // Refuse the launch before SDL/native code can touch a normal profile.
                throw new IllegalStateException("Benchmark requires an isolated copied profile; use the launcher", failure);
            }
        }

        {
            workingDir = workingDir.trim();
            System.setProperty("user.dir", workingDir);

            try
            {
                Class<?> libcoreClass = Class.forName("libcore.io.Libcore");
                Object os = libcoreClass.getField("os").get(null);
                Method chdirMethod = os.getClass().getMethod("chdir", String.class);
                chdirMethod.invoke(os, workingDir);
                Log.i(TAG, "Changed process working directory to: " + workingDir);
            }
            catch (Throwable t)
            {
                Log.w(TAG, "Internal chdir not accessible: " + t.getMessage());
            }

            List<String> argsList = new ArrayList<>();

            // 1. Game mode flag (e.g. -soc, -cs, -cop, -unlock_game_mode)
            argsList.add(gameMode.trim());

            // 2. Working directory and fsgame.ltx forwarding
            File dir = new File(workingDir);
            File fsltx = findFsGameLtx(dir);
            String explicitFsGame = intent != null ? intent.getStringExtra(EXTRA_FS_GAME_LTX) : null;
            if (explicitFsGame != null && !explicitFsGame.isEmpty()) fsltx = new File(explicitFsGame);
            if (fsltx != null && (fsltx.exists() || (explicitFsGame != null && !explicitFsGame.isEmpty())))
            {
                argsList.add("-fsltx");
                argsList.add(fsltx.getAbsolutePath());
            }
            else
            {
                argsList.add("-fsltx");
                argsList.add(new File(dir, "fsgame.ltx").getAbsolutePath());
            }

            argsList.add("-dir");
            argsList.add(workingDir);

            // 3. User-defined additional command-line parameters
            String targetHz = "72";
            String noMetaSharp = "0";
            boolean profile = false;
            boolean xrMetrics = false;
            String[] split = commandLine.trim().split("\\s+");
            for (int i = 0; i < split.length; i++)
            {
                String arg = split[i];
                if (arg.isEmpty()) continue;
                if ("-copvr_hz".equals(arg) && i + 1 < split.length)
                {
                    targetHz = split[i + 1];
                    i++;
                    continue;
                }
                if ("-copvr_no_meta_sharp".equals(arg))
                {
                    noMetaSharp = "1";
                    continue;
                }
                if ("-copvr_profile".equals(arg))
                {
                    profile = true;
                }
                if ("-copvr_xr_perf_metrics".equals(arg)) xrMetrics = true;
                argsList.add(arg);
            }
            try
            {
                android.system.Os.setenv("COPVR_REFRESH_HZ", targetHz, true);
                android.system.Os.setenv("COPVR_APPSW", argsList.contains("-copvr_appsw") ? "1" : "0", true);
                android.system.Os.setenv("COPVR_TEMPORAL", argsList.contains("-copvr_fused_aa") ? "4" :
                    argsList.contains("-copvr_stable_aa") ? "3" :
                    argsList.contains("-copvr_taau") ? "2" :
                    argsList.contains("-copvr_taa") ? "1" : "0", true);
                android.system.Os.setenv("COPVR_NO_META_SHARP", noMetaSharp, true);
                android.system.Os.setenv("COPVR_XR_PERF_METRICS", xrMetrics ? "1" :
                    argsList.contains("-copvr_pace_stats") ? "pace" : "0", true);
                if (profile)
                {
                    // Per-stage CPU (engine/renderer/bridge .csv) and GPU (gpu.csv) timings.
                    String explicitProfile = intent != null ? intent.getStringExtra(EXTRA_PROFILE_DIR) : null;
                    File ud = new File(workingDir, "_userdara");
                    File profileDir = explicitProfile != null && !explicitProfile.isEmpty() ? new File(explicitProfile)
                        : new File(ud.exists() ? ud : new File(workingDir, "_userdata"), "logs");
                    profileDir.mkdirs();
                    android.system.Os.setenv("COPVR_PROFILE_DIR", profileDir.getAbsolutePath(), true);
                    mProfileDirectory = profileDir;
                }
                else
                {
                    android.system.Os.unsetenv("COPVR_PROFILE_DIR");
                }
                Log.i(TAG, "Set COPVR_REFRESH_HZ=" + targetHz + " COPVR_NO_META_SHARP=" + noMetaSharp);
            }
            catch (Throwable t)
            {
                if (benchmark) throw new IllegalStateException("Cannot enable benchmark log directory", t);
                Log.w(TAG, "Failed to set COPVR_REFRESH_HZ: " + t.getMessage());
            }

            mLaunchArguments = argsList.toArray(new String[0]);
            Log.i(TAG, "Prepared " + mLaunchArguments.length + " launch arguments for SDL_main");
            for (int i = 0; i < mLaunchArguments.length; i++)
            {
                Log.i(TAG, "  argv[" + (i + 1) + "]: " + mLaunchArguments[i]);
            }
        }

        super.onCreate(savedInstanceState);
        if (mProfileDirectory != null) mDeviceTelemetry = new BenchmarkTelemetry(this, mProfileDirectory);
    }

    private static void validateBenchmarkIntent(Intent intent, File gameDir) throws Exception
    {
        String fsPath = intent != null ? intent.getStringExtra(EXTRA_FS_GAME_LTX) : null;
        String logPath = intent != null ? intent.getStringExtra(EXTRA_PROFILE_DIR) : null;
        if (fsPath == null || logPath == null) throw new IllegalArgumentException("Missing isolated profile paths");
        File game = gameDir.getCanonicalFile();
        File fs = new File(fsPath).getCanonicalFile();
        File logs = new File(logPath).getCanonicalFile();
        File data = logs.getParentFile();
        File session = data != null ? data.getParentFile() : null;
        File expectedRoot = new File(game, "_copvr_benchmarks").getCanonicalFile();
        if (!expectedRoot.getParentFile().equals(game)
            || !fs.isFile() || !fs.getParentFile().equals(game) || !fs.getName().startsWith("_copvr_benchmark_")
            || !logs.isDirectory() || !logs.getName().equals("logs") || data == null || !data.getName().equals("userdata")
            || session == null || !expectedRoot.equals(session.getParentFile()))
            throw new IllegalArgumentException("Invalid isolated benchmark profile");
        java.util.Map<String, File> paths = BenchmarkSession.resolvePaths(game,
            java.nio.file.Files.readAllLines(fs.toPath(), java.nio.charset.StandardCharsets.ISO_8859_1));
        if (!data.equals(paths.get("$app_data_root$")) || !logs.equals(paths.get("$logs$"))
            || !new File(data, "savedgames").equals(paths.get("$game_saves$")))
            throw new IllegalArgumentException("Benchmark aliases must target the copied profile");
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus)
    {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus)
        {
            applyImmersiveStickyMode();
        }
    }

    private void applyImmersiveStickyMode()
    {
        View decorView = getWindow().getDecorView();
        decorView.setSystemUiVisibility(
            View.SYSTEM_UI_FLAG_LAYOUT_STABLE
            | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
            | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
            | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
            | View.SYSTEM_UI_FLAG_FULLSCREEN
            | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
        );
    }

    @Override
    protected String[] getArguments()
    {
        if (mLaunchArguments != null)
        {
            return mLaunchArguments;
        }
        return super.getArguments();
    }

    @Override
    public void loadLibraries()
    {
        for (String lib : getLibraries())
        {
            Log.i(TAG, "Loading native library: " + lib);
            SDL.loadLibrary(lib, this);
        }
    }

    @Override
    protected String[] getLibraries()
    {
        return new String[] {
            "c++_shared",
            "openxr_loader",
            "SDL2",
            "openal",
            "ogg",
            "theoradec",
            "theora",
            "vorbis",
            "vorbisenc",
            "vorbisfile",
            "lzo2",
            "main"
        };
    }

    @Override
    protected void onDestroy()
    {
        if (mDeviceTelemetry != null) mDeviceTelemetry.close();
        super.onDestroy();
        SDLActivity.initialize();
        if (mBenchmarkLaunch)
        {
            // SDL has joined its native main thread and shut down. Reset only
            // this isolated :game process so static profilers cannot retain a
            // previous capture path. The launcher runs in a separate process.
            Log.i(TAG, "Benchmark shutdown complete; resetting isolated game process");
            android.os.Process.killProcess(android.os.Process.myPid());
        }
    }
}

