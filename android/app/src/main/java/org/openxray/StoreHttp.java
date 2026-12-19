package org.openxray;

import java.io.*;
import java.net.*;
import java.nio.charset.StandardCharsets;
import java.security.*;
import java.util.Arrays;
import java.util.zip.InflaterInputStream;
import javax.net.ssl.HttpsURLConnection;
import org.json.JSONObject;

final class StoreHttp {
    static final class Status extends IOException {
        final int code;
        Status(int code) { super("HTTP "+code); this.code=code; }
    }
    private static HttpsURLConnection open(String url,String bearer) throws Exception {
        StoreFiles.check();
        URL target=new URL(url);
        if (!"https".equals(target.getProtocol()) || target.getUserInfo()!=null ||
            (bearer!=null && !"content-system.gog.com".equals(target.getHost()))) throw new IOException("Host");
        HttpsURLConnection c=(HttpsURLConnection)target.openConnection();
        c.setConnectTimeout(15000);
        c.setReadTimeout(30000);
        c.setInstanceFollowRedirects(false);
        c.setRequestProperty("Accept-Encoding","identity");
        c.setUseCaches(false);
        if (bearer!=null) c.setRequestProperty("Authorization","Bearer "+bearer);
        try {
            int code=c.getResponseCode();
            if (code!=200) throw new Status(code);
            return c;
        } catch(Exception failure) { c.disconnect(); throw failure; }
    }
    static JSONObject json(String url,String bearer,boolean zipped) throws Exception {
        HttpsURLConnection c=open(url,bearer);
        try(InputStream in=zipped ? new InflaterInputStream(c.getInputStream()) : c.getInputStream();
            ByteArrayOutputStream data=new ByteArrayOutputStream()) {
            byte[] buf=new byte[32768];
            for(int n;(n=in.read(buf))!=-1;) {
                StoreFiles.check();
                if (data.size()+n>16*1024*1024) throw new IOException("Oversized metadata");
                data.write(buf,0,n);
            }
            return new JSONObject(data.toString(StandardCharsets.UTF_8.name()));
        } finally { c.disconnect(); }
    }
    static byte[] chunk(String url,int size,int compressed,byte[] hash) throws Exception {
        HttpsURLConnection c=open(url,null);
        try(InputStream in=c.getInputStream()) {
            int length=c.getContentLength();
            if(length!=-1 && length!=compressed) throw new IOException("Compressed chunk length");
            return inflate(in,size,compressed,hash);
        } finally { c.disconnect(); }
    }
    static byte[] inflate(InputStream in,int size,int compressed,byte[] hash) throws Exception {
        if (size<=0 || size>StoreFiles.MAX_CHUNK || compressed<=0 || compressed>StoreFiles.MAX_CHUNK)
            throw new IOException("Chunk length");
        MessageDigest md=StoreFiles.digest(hash);
        DigestInputStream raw=new DigestInputStream(in,md);
        try (InflaterInputStream z=new InflaterInputStream(new BufferedInputStream(raw,65536))) {
            byte[] data=new byte[size];
            for(int at=0;at<size;) {
                StoreFiles.check();
                int n=z.read(data,at,Math.min(65536,size-at));
                if (n<0) throw new EOFException();
                at+=n;
            }
            if (z.read()!=-1 || raw.read()!=-1 || !Arrays.equals(md.digest(),hash))
                throw new IOException("Checksum mismatch");
            return data;
        }
    }
}
