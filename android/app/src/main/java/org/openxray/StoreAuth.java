package org.openxray;

import android.annotation.SuppressLint;
import android.content.Context;
import android.net.Uri;
import android.webkit.*;
import java.util.concurrent.CompletableFuture;
import java.io.IOException;

/** One transient GOG login in the dedicated store process. No JavaScript bridge. */
final class StoreAuth extends WebView {
    @SuppressLint("SetJavaScriptEnabled")
    StoreAuth(Context context, String login, CompletableFuture<String> result) {
        super(context);
        setSaveEnabled(false);
        setImportantForAutofill(IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS);
        WebSettings settings=getSettings();
        settings.setAllowFileAccess(false);
        settings.setAllowContentAccess(false);
        settings.setMixedContentMode(WebSettings.MIXED_CONTENT_NEVER_ALLOW);
        settings.setCacheMode(WebSettings.LOAD_NO_CACHE);
        settings.setJavaScriptEnabled(true);
        settings.setDomStorageEnabled(true);
        CookieManager.getInstance().setAcceptThirdPartyCookies(this,false);
        setWebViewClient(new WebViewClient() {
            private boolean intercept(Uri uri) {
                String host=uri.getHost();
                if(!"https".equals(uri.getScheme()) || host==null || uri.getUserInfo()!=null ||
                    (uri.getPort()!=-1 && uri.getPort()!=443) ||
                    (!host.equals("gog.com") && !host.endsWith(".gog.com"))) return true;
                if(("embed.gog.com".equals(host) || "www.gog.com".equals(host))
                    && "/on_login_success".equals(uri.getPath())) {
                    String code=uri.getQueryParameter("code");
                    if(code!=null && !code.isEmpty()) result.complete(code);
                    else result.completeExceptionally(new IOException("Login"));
                    return true;
                }
                return false;
            }
            @Override public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
                return request.isForMainFrame() && intercept(request.getUrl());
            }
            @Override public void onPageStarted(WebView view,String url,android.graphics.Bitmap icon) {
                if(intercept(Uri.parse(url))) view.stopLoading();
            }
            @Override public void onReceivedError(WebView view,WebResourceRequest request,WebResourceError error) {
                if(request.isForMainFrame()) result.completeExceptionally(new IOException("Web"));
            }
        });
        CookieManager.getInstance().removeAllCookies(done->{ if(!result.isDone()) loadUrl(login); });
    }
    void discard() {
        stopLoading();
        clearHistory();
        clearCache(true);
        CookieManager.getInstance().removeAllCookies(null);
        WebStorage.getInstance().deleteAllData();
        destroy();
    }
}
