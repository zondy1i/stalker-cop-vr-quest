package org.openxray;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.app.Dialog;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.content.res.Configuration;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.DocumentsContract;
import android.provider.Settings;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.style.ForegroundColorSpan;
import android.text.style.RelativeSizeSpan;
import android.util.Log;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.ArrayAdapter;
import android.widget.Spinner;
import android.widget.LinearLayout;
import java.util.ArrayList;
import android.widget.EditText;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.IOException;
import java.util.Locale;
import java.util.List;
import java.util.Collections;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public class LauncherActivity extends Activity {
    private static final String PREFS = "OpenXRayPrefs";
    private static final String LANGUAGE = "launcher_language";
    private static final int PICK_FOLDER = 1001, FILE_PERMISSION = 1002, STORE = 1003;
    private static final int[] CARDS = { R.id.performance, R.id.balanced, R.id.quality };
    private static final int[] NAMES = { R.string.perf, R.string.balanced, R.string.quality };
    private static final String[] LANGUAGES = { "system", "ru", "en" };
    private static final int[] LANGUAGE_BUTTONS = { R.id.systemLanguage, R.id.russian, R.id.english };

    private SharedPreferences prefs;
    private QuestProfile profile;
    private String device, language;
    private File directory;
    private int preset, hz;
    private boolean smooth, warp, russian, installing;
    private static final ExecutorService IO = Executors.newSingleThreadExecutor();
    private List<File> candidates = Collections.emptyList();
    private int search;

    @Override protected void attachBaseContext(Context base) {
        String choice = base.getSharedPreferences(PREFS, MODE_PRIVATE).getString(LANGUAGE, "system");
        Configuration config = new Configuration(base.getResources().getConfiguration());
        String system = config.getLocales().get(0).getLanguage();
        russian = "ru".equals(choice) || (!"en".equals(choice) && "ru".equals(system));
        config.setLocale(russian ? new Locale("ru") : Locale.ENGLISH);
        super.attachBaseContext(base.createConfigurationContext(config));
    }

    static boolean detectQuest2() {
        return "hollywood".equalsIgnoreCase(Build.DEVICE) || "hollywood".equalsIgnoreCase(Build.PRODUCT)
            || Build.MODEL.toLowerCase(Locale.ROOT).contains("quest 2");
    }

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        setContentView(R.layout.activity_launcher);
        prefs = getSharedPreferences(PREFS, MODE_PRIVATE);
        boolean quest2 = detectQuest2();
        profile = new QuestProfile(quest2);
        device = quest2 ? "quest2" : "quest3";
        boolean previousDevice = !device.equals(prefs.getString("vr_profile_device", device));
        preset = previousDevice ? QuestProfile.PRESET_BALANCED : QuestProfile.preset(prefs.getInt("vr_preset", 1));
        hz = previousDevice ? 72 : QuestProfile.refresh(prefs.getInt(profile.refreshKey(), 72));
        smooth = prefs.getBoolean("vr_smooth_turn", false);
        warp = prefs.getBoolean(profile.warpKey(), profile.defaultWarp());
        language = prefs.getString(LANGUAGE, "system");
        String saved = prefs.getString("game_dir", GameFolder.DEFAULT);
        directory = new File(saved.trim().isEmpty() ? GameFolder.DEFAULT : saved);

        for (int i = 0; i < LANGUAGE_BUTTONS.length; i++) {
            String tag = LANGUAGES[i];
            View button = findViewById(LANGUAGE_BUTTONS[i]);
            button.setSelected(tag.equals(language));
            button.setOnClickListener(v -> {
                if (language.equals(tag)) return;
                prefs.edit().putString(LANGUAGE, tag).apply();
                recreate();
            });
        }
        for (int i = 0; i < CARDS.length; i++) {
            int index = i;
            option(CARDS[i], () -> preset = index);
        }
        ((Button)findViewById(R.id.hz72)).setText(getString(R.string.hz, 72));
        ((Button)findViewById(R.id.hz90)).setText(getString(R.string.hz, 90));
        option(R.id.hz72, () -> hz = 72);
        option(R.id.hz90, () -> hz = 90);
        option(R.id.snap, () -> smooth = false);
        option(R.id.smooth, () -> smooth = true);
        option(R.id.warpOn, () -> warp = true);
        option(R.id.warpOff, () -> warp = false);
        findViewById(R.id.guide).setOnClickListener(v -> showGuide());
        findViewById(R.id.folder).setOnClickListener(v -> chooseFolder());
        findViewById(R.id.launch).setOnClickListener(v -> launch());
        findViewById(R.id.steamStore).setOnClickListener(v -> store(true));
        findViewById(R.id.gogStore).setOnClickListener(v -> store(false));
        findViewById(R.id.voices).setOnClickListener(v -> languages());
        link(R.id.github, "https://github.com/zondy1i");
        link(R.id.telegram, "https://t.me/zondybtw");
        link(R.id.issues, "https://github.com/zondy1i/stalker-cop-vr-quest/issues");
        showOptions();
    }

    private void link(int id, String address) {
        findViewById(id).setOnClickListener(v -> {
            try {
                startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(address)));
            } catch (android.content.ActivityNotFoundException | SecurityException unavailable) {
                TextView url = new TextView(this);
                int inset = Math.round(20 * getResources().getDisplayMetrics().density);
                url.setPadding(inset, inset, inset, inset);
                url.setText(address);
                url.setTextIsSelectable(true);
                new AlertDialog.Builder(this).setTitle(((Button)v).getText())
                    .setView(url).setPositiveButton(R.string.close, null).show();
            }
        });
    }

    @Override protected void onResume() {
        super.onResume();
        if (!installing) findGame();
    }

    private void option(int id, Runnable change) {
        findViewById(id).setOnClickListener(v -> {
            change.run();
            prefs.edit().putString("vr_profile_device", device).putInt("vr_preset", preset)
                .putInt(profile.refreshKey(), hz).putBoolean("vr_smooth_turn", smooth)
                .putBoolean(profile.warpKey(), warp).apply();
            showOptions();
        });
    }

    private void showOptions() {
        for (int i = 0; i < CARDS.length; i++) {
            Button button = findViewById(CARDS[i]);
            boolean selected = i == preset;
            button.setSelected(selected);
            String title = (selected ? "✓  " : "") + getString(NAMES[i]);
            String size = getString(R.string.resolution, profile.eyeSize(i));
            SpannableString label = new SpannableString(title + "\n" + size);
            int start = title.length() + 1;
            label.setSpan(new RelativeSizeSpan(.78f), start, label.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            label.setSpan(new ForegroundColorSpan(selected ? 0xFFFFCE80 : 0xFFB4C0B9),
                start, label.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            button.setText(label);
        }
        findViewById(R.id.hz72).setSelected(hz == 72);
        findViewById(R.id.hz90).setSelected(hz == 90);
        findViewById(R.id.snap).setSelected(!smooth);
        findViewById(R.id.smooth).setSelected(smooth);
        findViewById(R.id.warpOn).setSelected(warp);
        findViewById(R.id.warpOff).setSelected(!warp);
        ((TextView)findViewById(R.id.warpLabel)).setText(warp
            ? getString(R.string.warp_target, hz / 2, hz) : getString(R.string.warp));
    }

    private boolean hasAccess() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) return Environment.isExternalStorageManager();
        return checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED
            && checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED;
    }

    private void findGame() {
        int request = ++search;
        if (!hasAccess() || (prefs.contains("game_dir") && GameFolder.missing(directory) == null)) {
            checkFolder();
            return;
        }
        checkFolder();
        File storage = Environment.getExternalStorageDirectory();
        IO.execute(() -> {
            List<File> matches = GameFolder.discover(storage);
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed() || request != search || installing) return;
                candidates = matches;
                if (matches.size() == 1) directory = matches.get(0);
                checkFolder();
            });
        });
    }

    private boolean checkFolder() {
        boolean access = hasAccess();
        String missing = access ? GameFolder.missing(directory) : null;
        boolean ready = access && missing == null && candidates.size() <= 1;
        TextView status = findViewById(R.id.status);
        TextView path = findViewById(R.id.path);
        status.setTextColor(ready ? 0xFF9BD6A2 : 0xFFF9C17D);
        path.setVisibility(ready || (access && candidates.size() <= 1 && missing != null && !missing.isEmpty()) ? View.VISIBLE : View.GONE);
        path.setText(directory.getPath());
        if (!access) status.setText(R.string.permission);
        else if (candidates.size() > 1) status.setText(R.string.files_multiple);
        else if (ready) status.setText(R.string.files_ready);
        else if (missing.isEmpty()) status.setText(R.string.missing_root);
        else status.setText(getString(R.string.missing_file, missing));
        findViewById(R.id.folder).setVisibility(ready ? View.VISIBLE : View.GONE);
        ((Button)findViewById(R.id.launch)).setText(!access ? R.string.allow : ready ? R.string.play : R.string.choose);
        return ready;
    }

    private void store(boolean steam) {
        if (!hasAccess()) { requestAccess(); return; }
        Intent intent = new Intent(this, StoreActivity.class);
        intent.putExtra("steam", steam).putExtra("russian", russian);
        if (checkFolder()) intent.putExtra("current", directory.getPath());
        startActivityForResult(intent, STORE);
    }

    private Spinner languageList(LinearLayout box, int label, List<String> codes, String key) {
        TextView title = new TextView(this);
        title.setText(label);
        title.setTextColor(0xFFF2C582);
        box.addView(title);
        List<String> names = new ArrayList<>();
        codes.add("");
        names.add(getString(R.string.auto));
        for (VoicePacks p : VoicePacks.values()) {
            if (label == R.string.voice_language && (!hasAccess() || !p.installed(directory))) continue;
            codes.add(p.code);
            names.add(p.label);
        }
        if (label == R.string.text_language) { codes.add("cze"); names.add("Čeština"); }
        Spinner spinner = new Spinner(this, Spinner.MODE_DIALOG);
        spinner.setPrompt(getString(label));
        spinner.setAdapter(new ArrayAdapter<>(this, android.R.layout.simple_spinner_dropdown_item, names));
        spinner.setSelection(Math.max(0, codes.indexOf(prefs.getString(key, ""))));
        box.addView(spinner);
        return spinner;
    }

    private void languages() {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        int pad = Math.round(22 * getResources().getDisplayMetrics().density);
        box.setPadding(pad, pad/2, pad, pad/2);
        List<String> texts = new ArrayList<>(), voices = new ArrayList<>();
        Spinner text = languageList(box, R.string.text_language, texts, "game_text");
        Spinner voice = languageList(box, R.string.voice_language, voices, "game_voice");
        TextView hint = new TextView(this);
        hint.setText(R.string.voices_hint);
        box.addView(hint);
        new AlertDialog.Builder(this).setTitle(R.string.audio_options).setView(box)
            .setNegativeButton(android.R.string.cancel, null)
            .setPositiveButton(android.R.string.ok, (d, w) -> prefs.edit()
                .putString("game_text", texts.get(text.getSelectedItemPosition()))
                .putString("game_voice", voices.get(voice.getSelectedItemPosition())).apply()).show();
    }

    private void showGuide() {
        Dialog guide = new Dialog(this);
        guide.requestWindowFeature(Window.FEATURE_NO_TITLE);
        guide.setContentView(R.layout.setup_guide);
        if (hasAccess() && directory.isDirectory()) {
            ((TextView)guide.findViewById(R.id.guidePath)).setText(directory.getPath());
        } else {
            guide.findViewById(R.id.pathLabel).setVisibility(View.GONE);
            guide.findViewById(R.id.guidePath).setVisibility(View.GONE);
        }
        guide.findViewById(R.id.close).setOnClickListener(v -> guide.dismiss());
        guide.findViewById(R.id.manual).setVisibility(hasAccess() ? View.VISIBLE : View.GONE);
        guide.findViewById(R.id.manual).setOnClickListener(v -> {
            guide.dismiss();
            folderOptions();
        });
        Button action = guide.findViewById(R.id.guideAction);
        action.setText(hasAccess() ? R.string.choose : R.string.allow);
        action.setOnClickListener(v -> {
            guide.dismiss();
            chooseFolder();
        });
        guide.show();
        guide.getWindow().setLayout(WindowManager.LayoutParams.MATCH_PARENT, WindowManager.LayoutParams.MATCH_PARENT);
    }

    private void requestAccess() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) {
            requestPermissions(new String[] { Manifest.permission.READ_EXTERNAL_STORAGE,
                Manifest.permission.WRITE_EXTERNAL_STORAGE }, FILE_PERMISSION);
            return;
        }
        try {
            startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                Uri.parse("package:" + getPackageName())));
        } catch (RuntimeException unavailable) {
            try { startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION)); }
            catch (RuntimeException ignored) {
                Toast.makeText(this, R.string.permission_help, Toast.LENGTH_LONG).show();
            }
        }
    }

    @Override public void onRequestPermissionsResult(int code, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(code, permissions, results);
        if (code == FILE_PERMISSION) findGame();
    }

    private void chooseFolder() {
        if (!hasAccess()) { requestAccess(); return; }
        if (candidates.size() < 2) { pickFolder(); return; }
        List<File> choices = candidates;
        String[] items = new String[choices.size() + 1];
        for (int i = 0; i < choices.size(); i++) items[i] = choices.get(i).getPath();
        items[choices.size()] = getString(R.string.choosing);
        new AlertDialog.Builder(this).setTitle(R.string.files_multiple)
            .setItems(items, (dialog, index) -> {
                if (index == choices.size()) pickFolder();
                else selectFolder(items[index]);
            }).show();
    }

    private void folderOptions() {
        if (!hasAccess()) { requestAccess(); return; }
        EditText path = new EditText(this);
        path.setSingleLine();
        path.setText(directory.getPath());
        new AlertDialog.Builder(this).setTitle(R.string.folder).setMessage(R.string.folder_help)
            .setView(path)
            .setPositiveButton(android.R.string.ok, (d, w) -> selectFolder(path.getText().toString()))
            .setNeutralButton(R.string.reset, (d, w) -> selectFolder(GameFolder.DEFAULT))
            .setNegativeButton(R.string.choose, (d, w) -> pickFolder()).show();
    }

    private void pickFolder() {
        try {
            startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), PICK_FOLDER);
        } catch (RuntimeException unavailable) {
            folderOptions();
        }
    }

    @Override protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == STORE && resultCode == RESULT_OK && data != null) {
            selectFolder(data.getStringExtra("game_dir"));
            prefs.edit().putString("game_voice", data.getStringExtra("game_voice")).apply();
            return;
        }
        if (requestCode != PICK_FOLDER || resultCode != RESULT_OK || data == null || data.getData() == null) return;
        try {
            String[] parts = DocumentsContract.getTreeDocumentId(data.getData()).split(":", 2);
            if (parts.length == 2 && ("primary".equalsIgnoreCase(parts[0]) || "raw".equals(parts[0]))) {
                selectFolder(parts[1]);
                return;
            }
        } catch (IllegalArgumentException ignored) {}
        Toast.makeText(this, R.string.invalid_path, Toast.LENGTH_LONG).show();
    }

    private void selectFolder(String input) {
        try {
            File selected = GameFolder.underStorage(Environment.getExternalStorageDirectory(), input);
            ++search;
            candidates = Collections.emptyList();
            directory = selected;
            prefs.edit().putString("game_dir", directory.getPath()).apply();
            checkFolder();
        } catch (IOException | SecurityException invalid) {
            Toast.makeText(this, R.string.invalid_path, Toast.LENGTH_LONG).show();
        }
    }

    private void busy(boolean value) {
        installing = value;
        for (int id : new int[]{ R.id.performance, R.id.balanced, R.id.quality,
                R.id.hz72, R.id.hz90, R.id.snap, R.id.smooth, R.id.warpOn, R.id.warpOff,
                R.id.systemLanguage, R.id.russian, R.id.english, R.id.guide, R.id.folder, R.id.launch,
                R.id.steamStore, R.id.gogStore, R.id.voices, R.id.github, R.id.telegram, R.id.issues })
            findViewById(id).setEnabled(!value);
        if (value) ((Button)findViewById(R.id.launch)).setText(R.string.preparing);
        else checkFolder();
    }

    private void launch() {
        if (installing) return;
        if (!hasAccess()) { requestAccess(); return; }
        if (candidates.size() > 1) { chooseFolder(); return; }
        if (!checkFolder()) { chooseFolder(); return; }
        ++search;
        File game = directory;
        int graphics = preset;
        String args = profile.arguments(graphics, hz, smooth, warp, russian)
            .replace(russian ? " -copvr_lang_rus" : " -copvr_lang_eng",
                VoicePacks.arguments(game, prefs.getString("game_text", ""), prefs.getString("game_voice", ""), russian));
        prefs.edit().putString("game_dir", game.getPath()).apply();
        busy(true);
        IO.execute(() -> {
            try {
                VrFiles.install(game, getAssets()::open, percent -> runOnUiThread(() -> {
                    if (!isDestroyed()) ((Button)findViewById(R.id.launch))
                        .setText(getString(R.string.installing, percent));
                }));
                GameFolder.apply(game, profile.cvars(graphics));
            } catch (IOException | RuntimeException error) {
                Log.e("OpenXRayLauncher", "Cannot prepare game folder", error);
                runOnUiThread(() -> {
                    if (isFinishing() || isDestroyed()) return;
                    busy(false);
                    Toast.makeText(this, R.string.write_error, Toast.LENGTH_LONG).show();
                });
                return;
            }
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                busy(false);
                Intent intent = new Intent(this, XRayActivity.class);
                intent.putExtra(XRayActivity.EXTRA_GAME_MODE, "-cop");
                intent.putExtra(XRayActivity.EXTRA_WORKING_DIR, game.getPath());
                intent.putExtra(XRayActivity.EXTRA_COMMAND_LINE, args);
                startActivity(intent);
                // SDL finishes XRayActivity when native main returns. Do not
                // leave the preset picker underneath it on the Quest stack.
                finish();
            });
        });
    }
}
