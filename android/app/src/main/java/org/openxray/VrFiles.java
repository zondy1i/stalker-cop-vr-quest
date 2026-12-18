package org.openxray;

import java.io.BufferedInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.function.IntConsumer;
import java.util.zip.CRC32;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/** Only the VR additions are packaged. Never unpack into a profile or save folder. */
final class VrFiles {
    interface Source { InputStream open(String name) throws IOException; }

    private static File inside(File root, String name) throws IOException {
        File file = new File(root, name).getCanonicalFile();
        if (!file.getPath().startsWith(root.getPath() + File.separator))
            throw new IOException("Invalid VR path");
        return file;
    }

    private static boolean matches(File file, ZipEntry entry, byte[] buffer) throws IOException {
        if (!file.isFile() || file.length() != entry.getSize()) return false;
        CRC32 crc = new CRC32();
        try (InputStream input = new FileInputStream(file)) {
            for (int n; (n = input.read(buffer)) != -1;) crc.update(buffer, 0, n);
        }
        return crc.getValue() == entry.getCrc();
    }

    private static void replace(File tmp, File target) throws IOException {
        Files.move(tmp.toPath(), target.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
    }

    static synchronized void install(File game, Source assets, IntConsumer progress) throws IOException {
        File root = game.getCanonicalFile();
        String id;
        try (InputStream input = assets.open("copvr.id")) {
            byte[] bytes = new byte[128];
            int size = 0;
            for (int n; size < bytes.length && (n = input.read(bytes, size, bytes.length - size)) > 0;) size += n;
            id = new String(bytes, 0, size, StandardCharsets.US_ASCII);
        }
        if (!id.matches("[0-9a-f]{64} [0-9]+ [0-9]+")) throw new IOException("Invalid VR manifest");
        String[] parts = id.split(" ");
        int count = Integer.parseInt(parts[1]);
        long total = Long.parseLong(parts[2]);
        File marker = inside(root, ".copvr-installed");
        File data = inside(root, "gamedata");
        if (marker.length() == id.length() &&
            id.equals(new String(Files.readAllBytes(marker.toPath()), StandardCharsets.US_ASCII)) &&
            new File(data, "configs/copvr_rig.ltx").isFile() &&
            new File(data, "shaders/gl/copvr_watch.s").isFile() &&
            new File(data, "shaders/gl/combine_2_naa.ps").isFile()) return;

        progress.accept(0);
        Files.createDirectories(data.toPath());
        File backup = inside(root, ".copvr-backups/" + parts[0]);
        int done = 0, last = 0;
        long bytes = 0;
        byte[] buffer = new byte[65536];
        try (ZipInputStream zip = new ZipInputStream(new BufferedInputStream(assets.open("copvr.zip"), buffer.length))) {
            for (ZipEntry entry; (entry = zip.getNextEntry()) != null;) {
                String name = entry.getName();
                if (entry.isDirectory() || !name.startsWith("gamedata/") || name.contains("..") || name.contains("\\"))
                    throw new IOException("Unexpected VR entry");
                String relative = name.substring("gamedata/".length());
                File dest = inside(data, relative);
                if (!matches(dest, entry, buffer)) {
                    Files.createDirectories(dest.getParentFile().toPath());
                    File temp = File.createTempFile("vr-", ".tmp", dest.getParentFile());
                    try {
                        try (OutputStream out = Files.newOutputStream(temp.toPath())) {
                            for (int n; (n = zip.read(buffer)) != -1;) out.write(buffer, 0, n);
                        }
                        // Preserve pre-existing custom files before replacing them.
                        if (dest.isFile()) {
                            File original = inside(backup, relative);
                            if (!original.exists()) {
                                Files.createDirectories(original.getParentFile().toPath());
                                File copy = File.createTempFile("old-", ".tmp", original.getParentFile());
                                try {
                                    Files.copy(dest.toPath(), copy.toPath(), StandardCopyOption.REPLACE_EXISTING);
                                    replace(copy, original);
                                } finally { copy.delete(); }
                            }
                        }
                        replace(temp, dest);
                    } finally { temp.delete(); }
                }
                zip.closeEntry();
                bytes += entry.getSize();
                ++done;
                int percent = (int)(100L * done / count);
                if (percent >= last + 2) { progress.accept(percent); last = percent; }
            }
        }
        if (done != count || bytes != total) throw new IOException("Incomplete VR installation");
        File temp = File.createTempFile("copvr-", ".tmp", root);
        try {
            Files.write(temp.toPath(), id.getBytes(StandardCharsets.US_ASCII));
            replace(temp, marker);
        } finally { temp.delete(); }
    }

    private VrFiles() {}
}
