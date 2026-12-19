package org.openxray;

import java.io.*;
import java.nio.file.*;
import java.security.*;
import java.util.*;
import java.util.concurrent.atomic.*;
import java.util.concurrent.CancellationException;

public class StoreFilesTest {
    private static final byte[] PATHS={123};
    private static final AtomicInteger first=new AtomicInteger(), calls=new AtomicInteger();
    private static final StoreFiles.Progress progress=(name,n,total)->{assert n>=0 && n<=total;};
    private static byte[] hash(String algo,byte[] buf) throws Exception {
        return MessageDigest.getInstance(algo).digest(buf);
    }
    private static StoreFiles.Entry file(String name,String algo) throws Exception {
        List<StoreFiles.Part> parts=new ArrayList<>();
        ByteArrayOutputStream data=new ByteArrayOutputStream();
        for(int i=0;i<4;i++) {
            byte[] buf=(name+i).getBytes("UTF-8");
            boolean initial=i==0 && name.equals(StoreFiles.CORE.get(0));
            parts.add(new StoreFiles.Part(buf.length,hash(algo,buf),attempt->{
                if(initial) first.incrementAndGet();
                calls.incrementAndGet();
                return buf;
            }));
            data.write(buf);
        }
        return new StoreFiles.Entry(name,hash(algo,data.toByteArray()),parts);
    }
    public static void main(String[] args) throws Exception {
        File root=new File(args[0]).getCanonicalFile();
        for(String algo:new String[]{"SHA-1","MD5"}) {
            File game=new File(root,algo);
            StoreFiles.claim(game,algo);
            StoreFiles.claim(game,algo);
            try { StoreFiles.claim(game,"different"); throw new AssertionError(); }
            catch(FileAlreadyExistsException ok) {}
            assert !StoreFiles.allowed("../user.ltx");
            assert !StoreFiles.allowed("bin/xrEngine.exe");
            Map<String,StoreFiles.Entry> plan=new HashMap<>();
            for(String name:StoreFiles.CORE) plan.put(name,file(name,algo));
            for(String name:Arrays.asList(StoreFiles.MOVIES,StoreFiles.GERMAN)) plan.put(name,file(name,algo));
            for(VoicePacks p:VoicePacks.values()) for(String f:p.files) {
                String name="localization/"+f;
                plan.put(name,file(name,algo));
            }
            first.set(0);
            try {
                StoreFiles.install(game,plan,VoicePacks.RU,false,PATHS,(name,n,total)->{
                    if(n>0) throw new CancellationException();
                });
                throw new AssertionError();
            } catch(CancellationException ok) {}
            assert !new File(game,"fsgame.ltx").exists();
            File tmp=new File(game,".copvr-parts/configs.db.part");
            assert tmp.length()>0;
            Files.write(tmp.toPath(),new byte[120],StandardOpenOption.APPEND);
            StoreFiles.install(game,plan,VoicePacks.RU,false,PATHS,progress);
            assert first.get()==1 && GameFolder.missing(game)==null;
            assert VoicePacks.installedIn(game).equals(Arrays.asList(VoicePacks.RU));
            File save=new File(game,"_userdara/savedgames/profile.sav");
            Files.createDirectories(save.getParentFile().toPath());
            Files.write(save.toPath(),PATHS);
            calls.set(0);
            StoreFiles.install(game,plan,VoicePacks.RU,false,PATHS,progress);
            assert calls.get()==0;
            File cfg=new File(game,"resources/configs.db");
            byte[] copy=Files.readAllBytes(cfg.toPath());
            copy[0]^=1;
            Files.write(cfg.toPath(),copy);
            StoreFiles.install(game,plan,VoicePacks.RU,false,PATHS,progress);
            assert calls.get()==4 && first.get()==2;
            for(VoicePacks pack:VoicePacks.values()) {
                StoreFiles.install(game,plan,pack,true,PATHS,progress);
                assert pack.installed(game);
                assert VoicePacks.arguments(game,"cze",pack.code,true).equals(" -copvr_lang_cze -copvr_voice_"+pack.code);
            }
            File manual=new File(game,"localization/xenglish.db");
            Files.write(manual.toPath(),PATHS);
            try { StoreFiles.install(game,plan,VoicePacks.EN,true,PATHS,progress); throw new AssertionError(); }
            catch(FileAlreadyExistsException expected) {}
            assert Arrays.equals(PATHS,Files.readAllBytes(manual.toPath()));
            assert Arrays.equals(PATHS,Files.readAllBytes(save.toPath()));
            assert GameFolder.discover(root).contains(game);
        }
        System.out.println("PASS resume, corrupt tail, repair, ownership, manual archives, all voices and saves");
    }
}

