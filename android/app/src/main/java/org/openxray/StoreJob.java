package org.openxray;

import java.util.List;
import java.util.Map;

interface StoreJob {
    interface Source extends AutoCloseable {
        List<VoicePacks> login(StoreJob ui) throws Exception;
        Map<String,StoreFiles.Entry> plan(VoicePacks pack) throws Exception;
        @Override void close();
    }
    class NoLicense extends Exception {}
    default String[] account() throws Exception { return null; }
    default String guard(boolean email) throws Exception { throw new UnsupportedOperationException(); }
    default void approve() {}
    void qr(String url);
    String gogLogin(String url) throws Exception;
    void checking();
}
