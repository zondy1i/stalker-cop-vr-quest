package org.openxray;

import java.io.BufferedWriter;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.OutputStreamWriter;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.TimeZone;
import java.util.UUID;
import java.util.concurrent.TimeUnit;

/** A fresh, isolated writable profile for one measurement run. No source file is modified. */
final class BenchmarkSession
{
    final String id;
    final File directory;
    final File userData;
    final File logs;
    final File fsGame;
    final File sourceUserData;
    final File sourceSaves;

    private BenchmarkSession(String id, File directory, File fsGame, File sourceUserData, File sourceSaves)
    {
        this.id = id;
        this.directory = directory;
        this.userData = new File(directory, "userdata");
        this.logs = new File(userData, "logs");
        this.fsGame = fsGame;
        this.sourceUserData = sourceUserData;
        this.sourceSaves = sourceSaves;
    }

    static BenchmarkSession prepare(File gameDir, File originalFsGame, Map<String, String> cvars)
        throws IOException, InterruptedException
    {
        File game = gameDir.getCanonicalFile();
        if (originalFsGame == null || !originalFsGame.isFile())
            throw new IOException("Не найден fsgame.ltx: тест не запущен");
        File original = originalFsGame.getCanonicalFile();
        if (!original.getParentFile().equals(game))
            throw new IOException("fsgame.ltx должен находиться в папке игры");
        // Native argument parsing does not support quoting whitespace in -fsltx.
        if (game.getPath().matches(".*[\\s|\\r\\n].*"))
            throw new IOException("Для теста нужна папка игры без пробелов и символа |");

        List<String> originalLines = Files.readAllLines(original.toPath(), StandardCharsets.ISO_8859_1);
        Map<String, File> sourcePaths = resolvePaths(game, originalLines);
        File sourceData = sourcePaths.get("$app_data_root$");
        File sourceSaves = sourcePaths.get("$game_saves$");
        if (sourceData == null || !new File(sourceData, "user.ltx").isFile())
            throw new IOException("Не найден текущий user.ltx: исходные настройки не менялись");
        if (sourceSaves == null || !sourceSaves.isDirectory())
            throw new IOException("Не найдена папка текущих сохранений");

        File parent = new File(game, "_copvr_benchmarks");
        mkdir(parent);
        if (!parent.getCanonicalFile().getParentFile().equals(game))
            throw new IOException("Папка тестов не должна быть ссылкой за пределы игры");
        SimpleDateFormat format = new SimpleDateFormat("yyyyMMdd-HHmmss", Locale.ROOT);
        format.setTimeZone(TimeZone.getTimeZone("UTC"));
        String id = format.format(new Date()) + "-" + UUID.randomUUID().toString().substring(0, 8);
        File directory = new File(parent, id);
        if (!directory.mkdir()) throw new IOException("Не удалось создать новую папку теста");
        // LocatorAPI sets cwd/$fs_root$ to the parent of -fsltx. Keep this new,
        // unique test config beside the original so all content roots stay exact.
        File fsGame = new File(game, "_copvr_benchmark_" + id + ".ltx");
        BenchmarkSession session = new BenchmarkSession(id, directory, fsGame, sourceData, sourceSaves);
        mkdir(session.userData);
        mkdir(session.logs);
        mkdir(new File(session.userData, "screenshots"));
        mkdir(new File(session.userData, "downloads"));
        File copiedSaves = new File(session.userData, "savedgames");
        mkdir(copiedSaves);

        // Android Java filenames cannot round-trip legacy CP1251 save names.
        // Native cp enumerates raw directory bytes; no shell/glob is involved.
        copyNative(sourceSaves, copiedSaves, true, directory);
        copyNative(new File(sourceData, "user.ltx"), new File(session.userData, "user.ltx"), false, directory);
        // Reuse a COPY of the warm shader cache, never a writable link to it.
        File cache = new File(sourceData, "shaders_cache_oxr");
        if (cache.isDirectory())
        {
            File copiedCache = new File(session.userData, "shaders_cache_oxr");
            mkdir(copiedCache);
            copyNative(cache, copiedCache, true, directory);
        }
        patchCopiedSettings(new File(session.userData, "user.ltx"), cvars);
        String generated = isolatedFsGame(originalLines, session.userData);
        // Fail closed on any preparation error. There is no ordinary-profile fallback.
        if (!fsGame.createNewFile()) throw new IOException("Имя тестового fsgame.ltx уже занято");
        Files.write(fsGame.toPath(), generated.getBytes(StandardCharsets.ISO_8859_1));
        Files.write(new File(directory, "fsgame_snapshot.ltx").toPath(), generated.getBytes(StandardCharsets.ISO_8859_1));
        return session;
    }

    private static void mkdir(File directory) throws IOException
    {
        if (!directory.isDirectory() && !directory.mkdirs())
            throw new IOException("Не удалось создать " + directory.getPath());
    }

    private static void copyNative(File source, File target, boolean contents, File session)
        throws IOException, InterruptedException
    {
        // Do not preserve ownership/modes: shared Android storage can reject
        // chown/chmod, and the copied user.ltx must remain writable for the test.
        ProcessBuilder builder = new ProcessBuilder("/system/bin/toybox", "cp", "-R", "-L", "--",
            source.getAbsolutePath() + (contents ? "/." : ""), target.getAbsolutePath());
        builder.redirectErrorStream(true);
        builder.redirectOutput(ProcessBuilder.Redirect.appendTo(new File(session, "prepare.log")));
        Process process = builder.start();
        if (!process.waitFor(120, TimeUnit.SECONDS))
        {
            process.destroyForcibly();
            throw new IOException("Копирование заняло слишком долго; тест не запущен");
        }
        if (process.exitValue() != 0)
            throw new IOException("Не удалось скопировать настройки/сохранения; подробности в prepare.log");
    }

    static Map<String, File> resolvePaths(File game, List<String> lines) throws IOException
    {
        Map<String, File> paths = new LinkedHashMap<>();
        paths.put("$fs_root$", game);
        for (String line : lines)
        {
            String[] entry = aliasEntry(line);
            if (entry == null) continue;
            String[] fields = entry[1].split("\\|", -1);
            if (fields.length < 3) continue;
            String root = fields[2].trim().replace('\\', '/');
            File base = paths.get(root.toLowerCase(Locale.ROOT));
            if (base == null)
            {
                if (root.startsWith("$")) continue;
                base = new File(root);
                if (!base.isAbsolute()) base = new File(game, root);
            }
            String add = fields.length > 3 ? fields[3].trim().replace('\\', '/') : "";
            paths.put(entry[0], new File(base, add).getCanonicalFile());
        }
        return paths;
    }

    private static String[] aliasEntry(String line)
    {
        String trimmed = line.trim();
        if (trimmed.startsWith(";") || trimmed.startsWith("#")) return null;
        int equals = trimmed.indexOf('=');
        if (equals <= 0) return null;
        return new String[] {trimmed.substring(0, equals).trim().toLowerCase(Locale.ROOT), trimmed.substring(equals + 1)};
    }

    static String isolatedFsGame(List<String> originalLines, File userData)
    {
        Map<String, String> redirects = new LinkedHashMap<>();
        redirects.put("$app_data_root$", "true | false | " + userData.getAbsolutePath() + "/");
        redirects.put("$logs$", "true | false | $app_data_root$ | logs/");
        redirects.put("$game_saves$", "true | false | $app_data_root$ | savedgames/");
        redirects.put("$screenshots$", "true | false | $app_data_root$ | screenshots/");
        redirects.put("$downloads$", "false | false | $app_data_root$ | downloads/");
        StringBuilder generated = new StringBuilder("; Isolated CoPVR measurement profile\n");
        for (Map.Entry<String, String> entry : redirects.entrySet())
            generated.append(entry.getKey()).append(" = ").append(entry.getValue()).append('\n');
        for (String line : originalLines)
        {
            String[] entry = aliasEntry(line);
            if (entry == null || !redirects.containsKey(entry[0])) generated.append(line).append('\n');
        }
        return generated.toString();
    }

    static void patchCopiedSettings(File target, Map<String, String> cvars) throws IOException
    {
        Map<String, String> remaining = new LinkedHashMap<>(cvars);
        List<String> lines = new ArrayList<>();
        for (String line : Files.readAllLines(target.toPath(), StandardCharsets.ISO_8859_1))
        {
            String trimmed = line.trim();
            String key = trimmed.split("\\s+", 2)[0];
            if (cvars.containsKey(key))
            {
                // Skip duplicate old values too, so no later line undoes the selected preset.
                if (remaining.containsKey(key)) lines.add(key + " " + remaining.remove(key));
            }
            else lines.add(line);
        }
        for (Map.Entry<String, String> entry : remaining.entrySet())
            lines.add(entry.getKey() + " " + entry.getValue());
        try (BufferedWriter out = new BufferedWriter(new OutputStreamWriter(new FileOutputStream(target), StandardCharsets.ISO_8859_1)))
        {
            for (String line : lines) { out.write(line); out.newLine(); }
        }
    }
}
