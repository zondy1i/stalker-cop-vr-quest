package org.openxray;

import java.io.*;
import java.nio.file.*;
import java.security.*;
import java.util.*;
import java.util.concurrent.*;

/** Only install the original game's data archives. Never run store executables. */
final class StoreFiles {
    static final List<String> CORE = Arrays.asList("resources/configs.db", "resources/resources.db0",
        "resources/resources.db1", "resources/resources.db2", "resources/resources.db3",
        "resources/resources.db4", "levels/levels.db0", "levels/levels.db1", "patches/xpatch_02.db",
        "localization/base_sounds.db");
    static final String MOVIES = "localization/xefis_movies.db", GERMAN = "localization/xger_movies.db";
    static final int MAX_CHUNK = 40*1024*1024;
    interface Progress { void report(String path, long done, long total); }
    interface Fetch { byte[] read(int attempt) throws Exception; }
    static class Part {
        final int length;
        final byte[] hash;
        final Fetch fetch;
        Part(int size, byte[] digest, Fetch task) throws IOException {
            if (size<=0 || size>MAX_CHUNK || digest==null || (digest.length!=16 && digest.length!=20))
                throw new IOException("Invalid chunk");
            length=size; hash=digest; fetch=task;
        }
        byte[] download() throws Exception {
            for (int attempt=0;;attempt++) {
                check();
                try {
                    byte[] data=fetch.read(attempt);
                    if (data.length==length && Arrays.equals(digest(hash).digest(data),hash)) return data;
                    throw new IOException("Checksum mismatch");
                } catch (InterruptedException stopped) { throw stopped; }
                catch (Exception problem) {
                    if (attempt==3) throw problem;
                    Thread.sleep(500L<<attempt);
                }
            }
        }
    }
    static class Entry {
        final String path;
        final byte[] hash;
        final List<Part> parts;
        final long size;
        Entry(String path, byte[] hash, List<Part> parts) throws IOException {
            if (!allowed(path) || parts.isEmpty() || parts.size()>8192 ||
                hash==null || (hash.length!=16 && hash.length!=20)) throw new IOException("Invalid file");
            this.path=path; this.parts=parts; this.hash=hash;
            long length=0;
            for (Part p:parts) length+=p.length;
            if (length>1024L*1024*1024) throw new IOException("Invalid size");
            size=length;
        }
    }
    static boolean allowed(String name) {
        if (CORE.contains(name) || MOVIES.equals(name) || GERMAN.equals(name)) return true;
        for (VoicePacks pack:VoicePacks.values())
            for (String file:pack.files) if (("localization/"+file).equals(name)) return true;
        return false;
    }
    static String normalize(String path) {
        return path.replace('\\','/').toLowerCase(Locale.ROOT);
    }
    static void check() throws InterruptedException {
        if (Thread.currentThread().isInterrupted()) throw new InterruptedException();
    }
    static MessageDigest digest(byte[] expected) throws NoSuchAlgorithmException {
        return MessageDigest.getInstance(expected.length==16 ? "MD5" : "SHA-1");
    }
    static File safe(File dir,String name) throws IOException {
        File f=new File(dir,name);
        if (!f.getCanonicalFile().equals(f.getAbsoluteFile()) || !f.getCanonicalPath().startsWith(dir.getCanonicalPath()+File.separator))
            throw new IOException("Unsafe path");
        return f;
    }
    static void claim(File game,String store) throws IOException {
        File marker=safe(game,".copvr-store");
        byte[] expected=("CoP VR / "+store).getBytes(java.nio.charset.StandardCharsets.UTF_8);
        Files.createDirectories(game.getParentFile().toPath());
        if (game.mkdir()) {
            Files.write(marker.toPath(),expected,StandardOpenOption.CREATE_NEW);
        } else if (!marker.isFile() || marker.length()!=expected.length ||
                   !Arrays.equals(expected,Files.readAllBytes(marker.toPath()))) {
            throw new FileAlreadyExistsException(game.getName());
        }
    }
    private static boolean valid(File f,Entry e) throws Exception {
        if (!f.isFile() || f.length()!=e.size) return false;
        MessageDigest md=digest(e.hash);
        byte[] buf=new byte[256*1024];
        try(InputStream in=new BufferedInputStream(new FileInputStream(f))) {
            for(int n;(n=in.read(buf))!=-1;) { check(); md.update(buf,0,n); }
        }
        return Arrays.equals(e.hash,md.digest());
    }
    static void install(File game, Map<String,Entry> catalog, VoicePacks selected,
                        boolean extra, byte[] paths, Progress progress) throws Exception {
        game=game.getCanonicalFile();
        Set<String> wanted=new LinkedHashSet<>();
        if (!extra) {
            wanted.addAll(CORE);
            wanted.add(catalog.containsKey(MOVIES) ? MOVIES : GERMAN);
        }
        if (selected==VoicePacks.DE && catalog.containsKey(GERMAN)) wanted.add(GERMAN);
        if (extra && selected!=VoicePacks.DE && !new File(game,MOVIES).isFile() && catalog.containsKey(MOVIES))
            wanted.add(MOVIES);
        for (String file:selected.files) wanted.add("localization/"+file);
        long total=0;
        for (String n:wanted) {
            Entry e=catalog.get(n);
            if (e==null || !n.equals(e.path)) throw new FileNotFoundException(n);
            total+=e.size;
        }
        Files.createDirectories(game.toPath());
        File work=safe(game,".copvr-parts");
        Files.createDirectories(work.toPath());
        ExecutorService workers=Executors.newFixedThreadPool(2);
        try {
            long done=0;
            for (String n:wanted) {
                check();
                Entry e=catalog.get(n);
                File f=safe(game,n);
                progress.report(n,done,total);
                if (valid(f,e)) { done+=e.size; progress.report(n,done,total); continue; }
                if (extra && f.exists()) throw new FileAlreadyExistsException(n);
                Files.createDirectories(f.getParentFile().toPath());
                File tmp=safe(work,f.getName()+".part");
                long offset=0;
                try(RandomAccessFile out=new RandomAccessFile(tmp,"rw")) {
                    int i=0;
                    for (;i<e.parts.size();i++) {
                        check();
                        Part part=e.parts.get(i);
                        if (offset+part.length>out.length()) break;
                        byte[] bytes=new byte[part.length];
                        out.readFully(bytes);
                        if (!Arrays.equals(digest(part.hash).digest(bytes),part.hash)) break;
                        offset+=bytes.length;
                        progress.report(n,done+offset,total);
                    }
                    out.setLength(offset); out.seek(offset);
                    if (game.getUsableSpace()<e.size-offset+128L*1024*1024) throw new IOException("storage");
                    Deque<Future<byte[]>> queue=new ArrayDeque<>();
                    while (i<e.parts.size() || !queue.isEmpty()) {
                        check();
                        while (queue.size()<2 && i<e.parts.size()) queue.add(workers.submit(e.parts.get(i++)::download));
                        byte[] bytes=queue.remove().get();
                        out.write(bytes); offset+=bytes.length;
                        progress.report(n,done+offset,total);
                    }
                    out.getFD().sync();
                }
                check();
                if(!valid(tmp,e)) {
                    Files.deleteIfExists(tmp.toPath());
                    throw new IOException("Checksum mismatch");
                }
                Files.move(tmp.toPath(),f.toPath(),StandardCopyOption.ATOMIC_MOVE,StandardCopyOption.REPLACE_EXISTING);
                done+=e.size;
            }
            if (!extra && GameFolder.fsGame(game).length()==0) {
                File tmp=safe(work,"paths.part");
                Files.write(tmp.toPath(),paths);
                Files.move(tmp.toPath(),safe(game,"fsgame.ltx").toPath(),StandardCopyOption.ATOMIC_MOVE);
            }
            if (GameFolder.missing(game)!=null || !selected.installed(game)) throw new IOException("Incomplete game");
        } finally { workers.shutdownNow(); }
    }
}

