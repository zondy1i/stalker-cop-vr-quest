package org.openxray;

import java.io.IOException;
import java.util.*;
import java.util.concurrent.*;
import in.dragonbra.javasteam.enums.EResult;
import in.dragonbra.javasteam.networking.steam3.ProtocolTypes;
import in.dragonbra.javasteam.steam.authentication.*;
import in.dragonbra.javasteam.steam.cdn.Client;
import in.dragonbra.javasteam.steam.cdn.Server;
import in.dragonbra.javasteam.steam.handlers.steamapps.*;
import in.dragonbra.javasteam.steam.handlers.steamcontent.SteamContent;
import in.dragonbra.javasteam.steam.handlers.steamuser.*;
import in.dragonbra.javasteam.steam.handlers.steamuser.callback.LoggedOnCallback;
import in.dragonbra.javasteam.steam.steamclient.SteamClient;
import in.dragonbra.javasteam.steam.steamclient.callbacks.*;
import in.dragonbra.javasteam.steam.steamclient.configuration.SteamConfigurationBuilder;
import in.dragonbra.javasteam.types.*;
import in.dragonbra.javasteam.util.SteamKitWebRequestException;
import kotlinx.coroutines.CoroutineScope;
import kotlinx.coroutines.CoroutineScopeKt;
import kotlinx.coroutines.Dispatchers;
import kotlinx.coroutines.future.FutureKt;

final class SteamSource implements StoreJob.Source {
    private static final int APP=41700, BASE=41701;
    private final CoroutineScope scope=CoroutineScopeKt.CoroutineScope(Dispatchers.getIO());
    private final SteamClient client;
    private final SteamContent content;
    private final SteamApps apps;
    private final SteamUser user;
    private final Client cdn;
    private final Map<Integer,byte[]> keys=new HashMap<>();
    private final Map<Integer,Long> manifests=new HashMap<>();
    private final Map<String,String> tickets=new ConcurrentHashMap<>();
    private final List<Server> servers=new ArrayList<>();

    SteamSource() {
        // JavaSteam requests BC by name. Some Android releases ship a reduced
        // provider with the same name. Only change the dedicated store process.
        try {
            for(String transform:new String[]{"RSA/None/PKCS1Padding","AES/ECB/NoPadding","AES/CBC/PKCS7Padding"})
                javax.crypto.Cipher.getInstance(transform,"BC");
        } catch(java.security.GeneralSecurityException unsupported) {
            java.security.Provider bc=new org.bouncycastle.jce.provider.BouncyCastleProvider();
            java.security.Security.removeProvider("BC");
            java.security.Security.addProvider(bc);
        }
        SteamConfigurationBuilder b=new SteamConfigurationBuilder();
        b.withProtocolTypes(ProtocolTypes.WEB_SOCKET);
        b.withConnectionTimeout(15000);
        client=new SteamClient(b.build());
        content=client.getHandler(SteamContent.class);
        apps=client.getHandler(SteamApps.class);
        user=client.getHandler(SteamUser.class);
        cdn=new Client(client);
    }
    private static <T> T waitFor(Future<T> future) throws Exception {
        try { return future.get(40,TimeUnit.SECONDS); }
        catch(InterruptedException | TimeoutException e) { future.cancel(true); throw e; }
    }
    private <T> T callback(Class<T> type) throws Exception {
        long end=System.nanoTime()+TimeUnit.SECONDS.toNanos(40);
        while(System.nanoTime()<end) {
            StoreFiles.check();
            Object event=client.waitForCallback(350L);
            if(type.isInstance(event)) return type.cast(event);
            if(event instanceof DisconnectedCallback) throw new IOException("Disconnected");
        }
        throw new TimeoutException();
    }
    @Override public List<VoicePacks> login(StoreJob ui) throws Exception {
        String[] login=ui.account();
        client.connect();
        callback(ConnectedCallback.class);
        AuthSessionDetails details=new AuthSessionDetails();
        details.deviceFriendlyName="CoP VR - Quest";
        details.persistentSession=false;
        AuthSession session;
        if(login==null) {
            QrAuthSession qr=waitFor(client.getAuthentication().beginAuthSessionViaQR(details));
            qr.setChallengeUrlChanged(changed->{ if(changed!=null) ui.qr(changed.getChallengeUrl()); });
            ui.qr(qr.getChallengeUrl());
            session=qr;
        } else {
            details.username=login[0];
            details.password=login[1];
            Arrays.fill(login,null);
            CredentialsAuthSession auth;
            try { auth=waitFor(client.getAuthentication().beginAuthSessionViaCredentials(details)); }
            finally { details.password=null; details.username=null; }
            var guard=auth.getAllowedConfirmations().get(0).getConfirmationType();
            switch (guard) {
                case k_EAuthSessionGuardType_DeviceConfirmation:
                case k_EAuthSessionGuardType_EmailConfirmation:
                    ui.approve();
                    break;
                case k_EAuthSessionGuardType_EmailCode:
                case k_EAuthSessionGuardType_DeviceCode:
                    String code=ui.guard(guard.name().endsWith("EmailCode"));
                    waitFor(auth.sendSteamGuardCode(code,guard));
                    break;
                case k_EAuthSessionGuardType_None: break;
                default: throw new IOException("Guard");
            }
            session=auth;
        }
        long end=System.nanoTime()+TimeUnit.MINUTES.toNanos(3);
        AuthPollResult result;
        do {
            if (System.nanoTime()>end) throw new TimeoutException();
            Thread.sleep(Math.max(2000L,(long)(1000*session.getPollingInterval())));
            result=waitFor(session.pollAuthSessionStatus());
        } while(result==null);
        ui.checking();
        LogOnDetails logon=new LogOnDetails();
        logon.setUsername(result.getAccountName());
        logon.setAccessToken(result.getRefreshToken());
        user.logOn(logon);
        if(callback(LoggedOnCallback.class).getResult()!=EResult.OK) throw new IOException("Login");
        long token=waitFor(apps.picsGetAccessTokens(APP,null).toFuture()).getAppTokens().getOrDefault(APP,0L);
        var info=waitFor(apps.picsGetProductInfo(new PICSRequest(APP,token),null,false).toFuture());
        for(var response:info.getResults()) {
            var game=response.getApps().get(APP);
            if(game==null) continue;
            KeyValue depots=game.getKeyValues().get("depots");
            if(!allow(depots,BASE)) throw new StoreJob.NoLicense();
            List<VoicePacks> choices=new ArrayList<>();
            for(VoicePacks p:VoicePacks.values()) if(allow(depots,p.depot)) choices.add(p);
            if(choices.isEmpty()) throw new StoreJob.NoLicense();
            return choices;
        }
        throw new StoreJob.NoLicense();
    }
    private boolean allow(KeyValue depots,int depot) throws Exception {
        StoreFiles.check();
        KeyValue branch=depots.get(""+depot).get("manifests").get("public");
        String id=branch.get("gid").asString();
        if(id==null) id=branch.asString();
        if(id==null) return false;
        var reply=waitFor(apps.getDepotDecryptionKey(depot,APP).toFuture());
        if(reply.getResult()==EResult.AccessDenied) return false;
        if(reply.getResult()!=EResult.OK) throw new IOException("Depot unavailable");
        keys.put(depot,reply.getDepotKey());
        manifests.put(depot,Long.parseUnsignedLong(id));
        return true;
    }
    @Override public Map<String,StoreFiles.Entry> plan(VoicePacks pack) throws Exception {
        for(Server s:waitFor(FutureKt.asCompletableFuture(content.getServersForSteamPipe(null,60,scope)))) {
            if (s.getUseAsProxy() || s.getProtocol()!=Server.ConnectionProtocol.HTTPS ||
                !("CDN".equals(s.getType()) || "SteamCache".equals(s.getType()))) continue;
            if (s.getAllowedAppIds().length==0 || Arrays.stream(s.getAllowedAppIds()).anyMatch(id->id==APP))
                servers.add(s);
        }
        if(servers.isEmpty()) throw new IOException("CDN");
        Map<String,StoreFiles.Entry> files=new HashMap<>();
        add(files,BASE);
        add(files,pack.depot);
        if(!files.containsKey("localization/base_sounds.db") || !files.containsKey(StoreFiles.MOVIES)) {
            for (VoicePacks shared:new VoicePacks[]{VoicePacks.EN,VoicePacks.FR,VoicePacks.IT,VoicePacks.ES,VoicePacks.DE}) {
                if(shared==pack || !keys.containsKey(shared.depot)) continue;
                add(files,shared.depot);
                if(files.containsKey("localization/base_sounds.db") && files.containsKey(StoreFiles.MOVIES)) break;
            }
        }
        return files;
    }
    private interface Request<T> { Future<T> start(Server host,String ticket); }
    private <T> T request(int depot,int attempt,Request<T> task) throws Exception {
        Server host=servers.get(attempt%servers.size());
        String key=depot+"/"+host.getHost();
        try { return waitFor(task.start(host,tickets.get(key))); }
        catch(ExecutionException e) {
            if(!(e.getCause() instanceof SteamKitWebRequestException) ||
                ((SteamKitWebRequestException)e.getCause()).getStatusCode()!=403) throw e;
            var token=waitFor(FutureKt.asCompletableFuture(content.getCDNAuthToken(APP,depot,host.getHost(),scope)));
            if(token.getResult()!=EResult.OK) throw e;
            tickets.put(key,token.getToken().replaceFirst("^\\?",""));
            return waitFor(task.start(host,tickets.get(key)));
        }
    }
    private void add(Map<String,StoreFiles.Entry> files,int depot) throws Exception {
        long manifest=manifests.get(depot);
        long code=waitFor(FutureKt.asCompletableFuture(
            content.getManifestRequestCode(depot,APP,manifest,"public",null,scope)));
        if(code==0) throw new StoreJob.NoLicense();
        byte[] key=keys.get(depot);
        DepotManifest data;
        for(int attempt=0;;attempt++) {
            StoreFiles.check();
            try {
                data=request(depot,attempt,(s,t)->cdn.downloadManifestFuture(depot,manifest,code,s,key,null,t));
                break;
            } catch(InterruptedException e) { throw e; }
            catch(Exception e) { if(attempt==3) throw e; }
        }
        for(FileData file:data.getFiles()) {
            String name=StoreFiles.normalize(file.getFileName());
            if(!StoreFiles.allowed(name) || files.containsKey(name)) continue;
            List<StoreFiles.Part> parts=new ArrayList<>();
            List<ChunkData> chunks=new ArrayList<>(file.getChunks());
            chunks.sort(Comparator.comparingLong(ChunkData::getOffset));
            long offset=0;
            for(ChunkData chunk:chunks) {
                int size=chunk.getUncompressedLength(),compressed=chunk.getCompressedLength();
                if(offset!=chunk.getOffset() || compressed<=0 || compressed>StoreFiles.MAX_CHUNK)
                    throw new IOException("Chunk layout");
                offset+=size;
                parts.add(new StoreFiles.Part(size,chunk.getChunkID(),attempt->{
                    byte[] dest=new byte[Math.max(size,compressed)];
                    int n=request(depot,attempt,(s,t)->cdn.downloadDepotChunkFuture(depot,chunk,s,dest,key,null,t));
                    if(n!=size) throw new IOException("Chunk size");
                    return dest.length==size ? dest : Arrays.copyOf(dest,size);
                }));
            }
            if(offset!=file.getTotalSize()) throw new IOException("File size");
            files.put(name,new StoreFiles.Entry(name,file.getFileHash(),parts));
        }
    }
    @Override public void close() {
        CoroutineScopeKt.cancel(scope,(java.util.concurrent.CancellationException)null);
        cdn.close();
        try { if(client.isConnected()) user.logOff(); }
        finally { client.disconnect(); tickets.clear(); keys.clear(); }
    }
}
