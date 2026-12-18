package org.openxray;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

final class GameFolder {
    static final String DEFAULT = "/sdcard/stalker_cop";

    static File fsGame(File dir) {
        if (dir == null || !dir.isDirectory()) return null;
        File direct = new File(dir, "fsgame.ltx");
        if (direct.exists()) return direct;
        File[] matches = dir.listFiles((root, name) -> name.equalsIgnoreCase("fsgame.ltx"));
        return matches != null && matches.length > 0 ? matches[0] : direct;
    }

    private static boolean present(File file) {
        return file != null && file.isFile() && file.canRead() && file.length() > 0;
    }

    // Only check the root and common USB transfer locations, never recurse
    // through arbitrary shared storage.
    static List<File> discover(File storage) {
        List<File> matches = new ArrayList<>();
        for (String parent : new String[] { "", "Download", "Documents", "Games" }) {
            File base = parent.isEmpty() ? storage : new File(storage, parent);
            File[] children = base.listFiles();
            if (children == null) continue;
            for (File child : children) {
                if (child.getName().startsWith(".") || child.getName().equals("Android")) continue;
                if (present(new File(child, "resources/configs.db")) && missing(child) == null)
                    matches.add(child);
            }
        }
        matches.sort((a, b) -> a.getPath().compareToIgnoreCase(b.getPath()));
        return matches;
    }

    static String missing(File dir) {
        if (!dir.isDirectory()) return "";
        if (!present(fsGame(dir))) return "fsgame.ltx";
        for (String file : new String[] { "resources/configs.db", "resources/resources.db0",
                "resources/resources.db1", "resources/resources.db2", "resources/resources.db3",
                "resources/resources.db4", "levels/levels.db0", "levels/levels.db1",
                "patches/xpatch_02.db", "localization/base_sounds.db" }) {
            if (!present(new File(dir, file))) return file;
        }
        File[] voices = new File(dir, "localization").listFiles((parent, name) ->
            name.startsWith("x") && name.endsWith(".db") && !name.equals("xefis_movies.db"));
        if (voices == null || voices.length == 0) return "localization/x*.db";
        return null;
    }

    static File underStorage(File storage, String input) throws IOException {
        File root = storage.getCanonicalFile();
        String path = input.trim();
        if (path.startsWith("/sdcard/")) path = path.substring(8);
        File file = (new File(path).isAbsolute() ? new File(path) : new File(root, path)).getCanonicalFile();
        if (!file.getPath().startsWith(root.getPath() + File.separator))
            throw new IOException("Outside primary storage");
        return file;
    }

    // One byte per character preserves CP1251 and UTF-8 alike outside ASCII settings.
    static void apply(File dir, Map<String, String> settings) throws IOException {
        File target = new File(dir, "_userdara/user.ltx");
        File fallback = new File(dir, "_userdata/user.ltx");
        if (!target.exists() && fallback.isFile()) target = fallback;
        File parent = target.getParentFile();
        Files.createDirectories(parent.toPath());
        List<String> lines = new ArrayList<>();
        Set<String> seen = new HashSet<>();
        if (target.exists()) {
            for (String line : Files.readAllLines(target.toPath(), StandardCharsets.ISO_8859_1)) {
                String key = line.trim().split("\\s+", 2)[0];
                if (!settings.containsKey(key)) lines.add(line);
                else if (seen.add(key)) lines.add(key + " " + settings.get(key));
            }
        }
        for (Map.Entry<String, String> entry : settings.entrySet()) {
            if (!seen.contains(entry.getKey())) lines.add(entry.getKey() + " " + entry.getValue());
        }
        File tmp = File.createTempFile("launch-", ".tmp", parent);
        try {
            Files.write(tmp.toPath(), lines, StandardCharsets.ISO_8859_1);
            Files.move(tmp.toPath(), target.toPath(), StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE);
        } finally {
            tmp.delete();
        }
    }

    private GameFolder() {}
}
