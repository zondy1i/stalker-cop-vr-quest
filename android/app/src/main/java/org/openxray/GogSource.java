package org.openxray;

import java.io.*;
import java.net.*;
import java.util.*;
import org.json.*;

final class GogSource implements StoreJob.Source {
    static final String PRODUCT="1207660583";
    private static final String API="https://content-system.gog.com/products/"+PRODUCT;
    private static final String META="https://gog-cdn-fastly.gog.com/content-system/v2/meta/";
    private static final String AUTH="https://auth.gog.com/";
    // Public native client parameters documented at gogapidocs.readthedocs.io/en/latest/auth.html.
    private static final String CLIENT="client_id=46899977096215655";
    private static final String REDIRECT="&redirect_uri=https%3A%2F%2Fembed.gog.com%2Fon_login_success%3Forigin%3Dclient";
    static final String LOGIN=AUTH+"auth?"+CLIENT+REDIRECT+"&response_type=code&layout=client2";
    private String access, refresh;
    private volatile JSONArray links;
    private JSONArray depots;

    private void token(String grant,String value) throws Exception {
        JSONObject session=StoreHttp.json(AUTH+"token?"+CLIENT+
            "&client_secret=9d85c43b1482497dbbce61f6e4aa173a433796eeae2ca8c5f6129f2dc4de46d9"+
            "&grant_type="+grant+(grant.equals("authorization_code") ? REDIRECT+"&code=" : "&refresh_token=")+
            URLEncoder.encode(value,"UTF-8"),null,false);
        access=session.getString("access_token");
        refresh=session.optString("refresh_token",refresh);
    }
    private synchronized void authorize(JSONArray previous) throws Exception {
        if (links!=previous) return;
        for(int i=0;;i++) {
            try {
                JSONArray urls=StoreHttp.json(API+"/secure_link?_version=2&generation=2&path=/",access,false)
                    .getJSONArray("urls");
                if(urls.length()==0) throw new StoreJob.NoLicense();
                links=urls;
                return;
            } catch(StoreHttp.Status ex) {
                if (ex.code==403 || ex.code==404) throw new StoreJob.NoLicense();
                if (ex.code!=401 || refresh==null || i>0) throw ex;
                token("refresh_token",refresh);
            }
        }
    }
    @Override public List<VoicePacks> login(StoreJob ui) throws Exception {
        String code=ui.gogLogin(LOGIN);
        ui.checking();
        token("authorization_code",code);
        authorize(null);
        return catalog();
    }
    List<VoicePacks> catalog() throws Exception {
        JSONArray builds=StoreHttp.json(API+"/os/windows/builds?generation=2",null,false).getJSONArray("items");
        for (int i=0;i<builds.length();i++) {
            JSONObject b=builds.getJSONObject(i);
            if (!b.optBoolean("public") || !b.isNull("branch") || b.optInt("generation")!=2) continue;
            URL link=new URL(b.getString("link"));
            if(!link.getHost().endsWith(".gog.com") && !link.getHost().endsWith(".gcdn.co")) continue;
            JSONObject meta=StoreHttp.json(link.toString(),null,true);
            if (!PRODUCT.equals(meta.optString("baseProductId"))) continue;
            depots=meta.getJSONArray("depots");
            List<VoicePacks> choices=new ArrayList<>();
            for(VoicePacks p:VoicePacks.values()) if(!manifests(p.gog).isEmpty()) choices.add(p);
            if(!choices.isEmpty()) return choices;
        }
        throw new IOException("Missing build");
    }
    private Set<String> manifests(String language) throws Exception {
        Set<String> found=new LinkedHashSet<>();
        for(int i=0;i<depots.length();i++) {
            JSONObject d=depots.getJSONObject(i);
            if(!PRODUCT.equals(d.optString("productId")) || d.optLong("size")<1024*1024) continue;
            JSONArray langs=d.getJSONArray("languages");
            for(int j=0;j<langs.length();j++) if(language.equals(langs.getString(j))) found.add(d.getString("manifest"));
        }
        return found;
    }
    static byte[] md5(String hex) throws IOException {
        if(!hex.matches("[a-fA-F0-9]{32}")) throw new IOException("Digest");
        byte[] bytes=new byte[16];
        for(int i=0;i<16;i++) bytes[i]=(byte)Integer.parseInt(hex.substring(i*2,i*2+2),16);
        return bytes;
    }
    private static String path(String hash) throws IOException {
        md5(hash);
        return hash.substring(0,2)+"/"+hash.substring(2,4)+"/"+hash;
    }
    static String endpoint(JSONObject cdn,String hash) throws Exception {
        JSONObject params=cdn.getJSONObject("parameters");
        String url=cdn.getString("url_format");
        for(Iterator<String> it=params.keys();it.hasNext();) {
            String key=it.next(),value=String.valueOf(params.get(key));
            if("path".equals(key)) value=value.replaceFirst("/+$","")+"/"+path(hash);
            url=url.replace("{"+key+"}",value);
        }
        return url;
    }
    private byte[] fetch(int attempt,String hash,int size,int compressed) throws Exception {
        JSONArray urls=links;
        if(urls==null) throw new IOException("Session");
        try {
            String url=endpoint(urls.getJSONObject(attempt%urls.length()),hash);
            return StoreHttp.chunk(url,size,compressed,md5(hash));
        } catch(StoreHttp.Status status) {
            if(status.code==401 || status.code==403) authorize(urls);
            throw status;
        }
    }
    @Override public Map<String,StoreFiles.Entry> plan(VoicePacks pack) throws Exception {
        Set<String> ids=manifests("*");
        ids.addAll(manifests(pack.gog));
        Map<String,StoreFiles.Entry> files=new HashMap<>();
        for(String id:ids) {
            JSONObject root=StoreHttp.json(META+path(id),null,true);
            JSONArray items=root.getJSONObject("depot").getJSONArray("items");
            for(int i=0;i<items.length();i++) {
                JSONObject file=items.getJSONObject(i);
                String name=StoreFiles.normalize(file.getString("path"));
                if(!StoreFiles.allowed(name)) continue;
                List<StoreFiles.Part> parts=new ArrayList<>();
                JSONArray chunks=file.getJSONArray("chunks");
                for(int j=0;j<chunks.length();j++) {
                    JSONObject c=chunks.getJSONObject(j);
                    int size=c.getInt("size"),compressed=c.getInt("compressedSize");
                    String hash=c.getString("compressedMd5");
                    parts.add(new StoreFiles.Part(size,md5(c.getString("md5")),n->fetch(n,hash,size,compressed)));
                }
                byte[] sum=parts.size()==1 ? parts.get(0).hash : md5(file.getString("md5"));
                files.put(name,new StoreFiles.Entry(name,sum,parts));
            }
        }
        return files;
    }
    @Override public synchronized void close() { access=null; refresh=null; links=null; }
}
