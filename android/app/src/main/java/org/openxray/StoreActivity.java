package org.openxray;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Bitmap;
import android.os.*;
import android.text.InputType;
import android.view.*;
import android.widget.*;
import com.google.zxing.BarcodeFormat;
import com.google.zxing.qrcode.QRCodeWriter;
import com.google.zxing.common.BitMatrix;
import java.io.*;
import java.nio.file.*;
import java.util.*;
import java.util.concurrent.*;
import java.util.function.Consumer;

public final class StoreActivity extends Activity implements StoreJob {
    private static final ExecutorService IO=Executors.newSingleThreadExecutor();
    private LinearLayout root, body;
    private ScrollView scroll;
    private StoreAuth browser;
    private TextView title, status;
    private ProgressBar bar;
    private boolean ru, steam, extra;
    private String store, current, stage;
    private Future<?> task;
    private volatile boolean stopped;
    private long lastReport;

    private String tr(String russian,String english) { return ru ? russian : english; }
    private int dp(int n) { return Math.round(n*getResources().getDisplayMetrics().density); }
    private LinearLayout column() {
        LinearLayout l=new LinearLayout(this);
        l.setOrientation(LinearLayout.VERTICAL);
        l.setGravity(Gravity.CENTER_HORIZONTAL);
        return l;
    }
    private TextView label(LinearLayout parent,String text,int size,int color) {
        TextView view=new TextView(this);
        view.setText(text);
        view.setTextColor(color);
        view.setTextSize(size);
        view.setPadding(dp(8),dp(6),dp(8),dp(6));
        view.setGravity(Gravity.CENTER);
        parent.addView(view,-1,-2);
        return view;
    }
    private void note(String text) { label(body,text,16,0xffd0dbd3); }
    private Button button(LinearLayout parent,String text,boolean primary,Runnable action) {
        Button b=new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setTextSize(16);
        b.setBackgroundResource(primary ? R.drawable.primary : R.drawable.control);
        b.setTextColor(primary ? 0xff191b16 : 0xffffe6b8);
        b.setPadding(dp(12),dp(4),dp(12),dp(4));
        b.setOnClickListener(v->action.run());
        LinearLayout.LayoutParams lp=new LinearLayout.LayoutParams(-1,-2);
        lp.setMargins(0,dp(6),0,0);
        parent.addView(b,lp);
        return b;
    }
    private void page(String text) {
        if(browser!=null) {
            root.removeView(browser);
            browser.discard();
            browser=null;
        }
        scroll.setVisibility(View.VISIBLE);
        body.removeAllViews();
        scroll.scrollTo(0,0);
        title.setText(store+"   /   "+text);
        bar=null;
    }
    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        ru=getIntent().getBooleanExtra("russian",false);
        steam=getIntent().getBooleanExtra("steam",false);
        current=getIntent().getStringExtra("current");
        store=steam ? "Steam" : "GOG";
        root=column();
        root.setPadding(dp(24),dp(8),dp(24),dp(12));
        title=label(root,"",21,0xfff2c582);
        scroll=new ScrollView(this);
        root.addView(scroll,new LinearLayout.LayoutParams(-1,0,1));
        body=column();
        scroll.addView(body,-1,-2);
        button(root,tr("Вернуться в лаунчер","Back to launcher"),false,this::finish);
        setContentView(root);
        menu();
    }
    private void menu() {
        page("S.T.A.L.K.E.R.  •  Call of Pripyat");
        note(tr("Нужна классическая версия в вашей библиотеке. Вход действует до конца загрузки.",
                "Requires the classic edition in your library. Login lasts for this download only."));
        button(body,tr("Установить или проверить игру","Install or verify game"),true,()->start(false));
        note("Games/CoPVR-"+store);
        if(current!=null) {
            button(body,tr("Добавить только озвучку","Add a voice pack only"),false,()->start(true));
            note(current);
        }
        note(tr("При выходе загрузка остановится. Чтобы продолжить, выберите тот же магазин и язык.",
                "Leaving pauses the download. Select the same store and language to resume."));
    }
    private void ui(Runnable action) {
        runOnUiThread(()->{ if(!stopped && !isFinishing() && !isDestroyed()) action.run(); });
    }
    private <T> T ask(Consumer<CompletableFuture<T>> draw) throws Exception {
        CompletableFuture<T> result=new CompletableFuture<>();
        ui(()->{
            try { draw.accept(result); }
            catch(RuntimeException | LinkageError error) { result.completeExceptionally(error); }
        });
        try { return result.get(5,TimeUnit.MINUTES); }
        finally { result.cancel(false); }
    }
    private void waiting(String message) {
        page(message);
        body.addView(new ProgressBar(this));
    }
    private EditText field(String hint,boolean secret) {
        EditText input=new EditText(this);
        input.setHint(hint);
        input.setSingleLine();
        input.setSaveEnabled(false);
        input.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS);
        input.setImeOptions(android.view.inputmethod.EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING);
        input.setInputType(InputType.TYPE_CLASS_TEXT | (secret ? InputType.TYPE_TEXT_VARIATION_PASSWORD :
            InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS));
        body.addView(input,-1,-2);
        return input;
    }
    private void secure() { getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE); }
    private void hideKeyboard(View input) {
        getSystemService(android.view.inputmethod.InputMethodManager.class)
            .hideSoftInputFromWindow(input.getWindowToken(),0);
    }
    @Override public String[] account() throws Exception {
        return ask(result->{
            page(tr("Вход в аккаунт","Sign in"));
            button(body,tr("QR-код Steam Guard","Steam Guard QR code"),true,()->{
                getWindow().clearFlags(WindowManager.LayoutParams.FLAG_SECURE);
                waiting(tr("Подключение…","Connecting…"));
                result.complete(null);
            });
            note(tr("Для сканирования телефоном откройте трансляцию шлема на другом экране.",
                    "Cast the headset to another screen to scan with your phone."));
            button(body,tr("Войти в шлеме по логину","Sign in on the headset"),false,()->{
                secure();
                page(tr("Вход через JavaSteam","Sign in via JavaSteam"));
                note(tr("Неофициальный клиент. Данные входа не сохраняются.", "Unofficial client. Login details are not saved."));
                EditText user=field(tr("Имя аккаунта","Account name"),false);
                EditText password=field(tr("Пароль","Password"),true);
                button(body,tr("Войти","Sign in"),true,()->{
                    if(user.length()==0 || password.length()==0) return;
                    String[] login={user.getText().toString().trim(),password.getText().toString()};
                    user.getText().clear(); password.getText().clear();
                    hideKeyboard(password);
                    waiting(tr("Подключение…","Connecting…"));
                    result.complete(login);
                });
            });
        });
    }
    @Override public String guard(boolean email) throws Exception {
        return ask(result->{
            page("Steam Guard");
            EditText code=field(email ? tr("Код из письма","Code from email") : tr("Код из приложения","Mobile app code"),false);
            button(body,tr("Подтвердить","Confirm"),true,()->{
                if(code.length()==0) return;
                String value=code.getText().toString().trim();
                code.getText().clear();
                hideKeyboard(code);
                waiting("Steam Guard");
                result.complete(value);
            });
        });
    }
    @Override public void approve() {
        ui(()->waiting(tr("Подтвердите вход в Steam Guard или в письме","Approve sign-in via Steam Guard or email")));
    }
    @Override public void qr(String url) {
        ui(()->{
            page("Steam Guard");
            try {
                BitMatrix matrix=new QRCodeWriter().encode(url,BarcodeFormat.QR_CODE,600,600);
                Bitmap image=Bitmap.createBitmap(600,600,Bitmap.Config.RGB_565);
                int[] pixels=new int[600*600];
                for(int y=0;y<600;y++) for(int x=0;x<600;x++) pixels[y*600+x]=matrix.get(x,y)?0xff000000:0xffffffff;
                image.setPixels(pixels,0,600,0,0,600,600);
                ImageView view=new ImageView(this);
                view.setImageBitmap(image);
                int size=Math.min(dp(280),Math.max(dp(190),scroll.getHeight()-dp(48)));
                body.addView(view,size,size);
                note(tr("Сканируйте код в Steam Guard. Подтвердите вход на CoP VR - Quest.",
                        "Scan with Steam Guard and approve CoP VR - Quest."));
            } catch(Exception error) { note(tr("Не удалось создать QR-код","QR code unavailable")); }
        });
    }
    @Override public String gogLogin(String url) throws Exception {
        return ask(result->{
            secure();
            page("auth.gog.com");
            browser=new StoreAuth(this,url,result);
            scroll.setVisibility(View.GONE);
            root.addView(browser,1,new LinearLayout.LayoutParams(-1,0,1));
        });
    }
    @Override public void checking() {
        stage=tr("Проверка библиотеки","Checking library");
        ui(()->waiting(tr("Проверка библиотеки…","Checking library…")));
    }
    private VoicePacks choose(List<VoicePacks> packs) throws Exception {
        return ask(result->{
            page(tr("Выберите озвучку","Choose a voice language"));
            note(tr("Текст можно выбрать отдельно в лаунчере.","Text language can be selected separately in the launcher."));
            for(VoicePacks pack:packs) {
                boolean have=extra && pack.installed(new File(current));
                button(body,pack.label+(have ? "   ✓" : ""),false,()->{
                    waiting(tr("Проверка состава файлов…","Checking files…"));
                    result.complete(pack);
                });
            }
        });
    }
    private void start(boolean voicesOnly) {
        extra=voicesOnly;
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        stage=tr("Вход","Sign-in");
        waiting(stage);
        task=IO.submit(()->{
            try {
                File storage=Environment.getExternalStorageDirectory();
                File target=GameFolder.underStorage(storage,extra ? current : "Games/CoPVR-"+store);
                if(extra && GameFolder.missing(target)!=null) throw new IOException("Folder");
                VoicePacks chosen;
                try(Source source=steam ? new SteamSource() : new GogSource()) {
                    List<VoicePacks> choices=source.login(this);
                    if(choices.isEmpty()) throw new NoLicense();
                    chosen=choose(choices);
                    stage=tr("Список файлов","File list");
                    Map<String,StoreFiles.Entry> entries=source.plan(chosen);
                    if(!extra) StoreFiles.claim(target,store);
                    byte[] paths;
                    try(InputStream in=getResources().openRawResource(R.raw.quest_paths);
                        ByteArrayOutputStream data=new ByteArrayOutputStream()) {
                        byte[] buf=new byte[4096];
                        for(int n;(n=in.read(buf))!=-1;) data.write(buf,0,n);
                        paths=data.toByteArray();
                    }
                    stage=tr("Проверка и загрузка","Verify and download");
                    lastReport=0;
                    StoreFiles.install(target,entries,chosen,extra,paths,this::progress);
                }
                ui(()->{
                    setResult(RESULT_OK,new Intent().putExtra("game_dir",target.getPath()).putExtra("game_voice",chosen.code));
                    Toast.makeText(this,tr("Файлы проверены. Озвучка — ","Verified. Voice language — ")+chosen.label,Toast.LENGTH_LONG).show();
                    finish();
                });
            } catch(InterruptedException ignored) {
                Thread.currentThread().interrupt();
                ui(this::finish);
            } catch(Exception | LinkageError error) {
                String reason=explain(error);
                ui(()->{
                    getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
                    page(stage);
                    note(reason);
                    button(body,tr("Повторить","Retry"),true,()->start(extra));
                    button(body,tr("К вариантам установки","Installation options"),false,this::menu);
                });
            }
        });
    }
    private String explain(Throwable failure) {
        while(failure instanceof ExecutionException && failure.getCause()!=null) failure=failure.getCause();
        if(failure instanceof NoLicense) return tr("Нет доступа к классической версии «Зова Припяти» в этой библиотеке.",
            "The classic Call of Pripyat is unavailable in this library.");
        if(failure instanceof FileAlreadyExistsException) return tr("Здесь уже есть другие файлы. Они сохранены. Выберите отдельную установку.",
            "Existing files were preserved. Choose a separate installation.");
        if("storage".equals(failure.getMessage())) return tr("Не хватает места. Освободите память и повторите загрузку.",
            "Free some storage and retry the download.");
        if(failure instanceof TimeoutException) return tr("Время ожидания истекло. Войдите снова.","Session timed out. Please sign in again.");
        if("Checksum mismatch".equals(failure.getMessage())) return tr("Контрольная сумма не совпала. Повторите загрузку.",
            "Checksum mismatch. Please retry.");
        if(failure.getClass().getSimpleName().equals("AuthenticationException"))
            return tr("Вход отклонён. Проверьте данные аккаунта и подтверждение Steam Guard.",
                "Sign-in failed. Check your account and Steam Guard confirmation.");
        if(failure instanceof FileNotFoundException) return tr("Не найден обязательный архив игры. Проверьте издание и язык.",
            "Missing a required game archive. Check the edition and language.");
        return tr("Не удалось завершить операцию. Проверьте соединение и повторите попытку.",
            "Could not finish. Check your connection and try again.")+" ("+failure.getClass().getSimpleName()+")";
    }
    private void progress(String path,long done,long total) {
        long now=SystemClock.elapsedRealtime();
        if(now-lastReport<200 && done!=total) return;
        lastReport=now;
        ui(()->{
            if(bar==null) {
                page(stage);
                status=label(body,"",17,0xffebeee9);
                bar=new ProgressBar(this,null,android.R.attr.progressBarStyleHorizontal);
                bar.setMax(1000);
                body.addView(bar,-1,dp(26));
                note(tr("Оставьте окно открытым. При выходе проверенные части сохранятся.",
                    "Keep this window open. Verified parts are kept if you leave."));
            }
            status.setText(String.format(Locale.ROOT,"%s\n%.1f / %.1f MiB   •   %.1f%%",path,
                done/1048576.0,total/1048576.0,100.0*done/total));
            bar.setProgress((int)(1000L*done/total));
        });
    }
    @Override protected void onDestroy() {
        stopped=true;
        if(task!=null) task.cancel(true);
        if(browser!=null) { root.removeView(browser); browser.discard(); browser=null; }
        super.onDestroy();
    }
}
