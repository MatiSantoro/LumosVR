package com.matiassantoro.lumosar;

import android.app.Activity;
import android.graphics.*;
import android.os.Bundle;
import android.view.WindowManager;
import android.util.Log;


public final class MainActivity extends Activity {
    static {
        System.loadLibrary("openxr_loader");
        System.loadLibrary("lumos_ar");
    }
    private native void runXR();
    private Home home;
    private final SceneVoice voice = new SceneVoice(this);
    int listen(int action) { return voice.control(home.active ? action : -1); }
    int[] plan(int[] order) { return voice.compose(order, home); }
    private final android.os.HandlerThread cameraThread = new android.os.HandlerThread("Lumos-camera");
    private DropperCamera camera;
    private volatile String toolMessage = "";
    private volatile long toolUntil;

    void toolNotice(String message) {
        toolMessage = message;
        toolUntil = android.os.SystemClock.elapsedRealtime() + 3200;
    }

    synchronized int[] sample(boolean enabled) {
        if (!enabled || closing || !home.active) {
            if (camera != null) camera.stop();
            camera = null;
            return null;
        }
        if (camera == null) {
            if (!cameraThread.isAlive()) cameraThread.start();
            camera = new DropperCamera(this, new android.os.Handler(cameraThread.getLooper()));
            camera.start();
        }
        return camera.latest();
    }

    @Override public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(request, permissions, results);
        boolean granted = results.length > 0 && java.util.Arrays.stream(results)
            .allMatch(r -> r == android.content.pm.PackageManager.PERMISSION_GRANTED);
        if (request == SceneVoice.REQUEST) {
            toolNotice(granted ? "Micrófono listo. Repetí el gesto de voz."
                : "Para pedir ambientes, habilitá el micrófono en los permisos de Lumos.");
        }
        if (request == DropperCamera.REQUEST) {
            sample(false);
            toolNotice(granted ? "Cámara lista. Volvé a hacer la L con pulgar e índice."
                : "Para tomar colores, habilitá la cámara del visor en los permisos de Lumos.");
        }
    }
    static final String PROVIDER = "provider";
    private boolean xrStarted;
    private volatile boolean restartAfterXrExit;
    private String providerId = "";
    private volatile boolean closing;
    private final Bitmap panel = Bitmap.createBitmap(512, 112, Bitmap.Config.ARGB_8888);

    @Override
    public void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        providerId = requested(getIntent());
        LightProvider provider = provider(providerId);
        if (provider == null) {
            startActivity(new android.content.Intent(this, ProviderActivity.class));
            finish();
            return;
        }
        startXR(provider);
    }

    private String requested(android.content.Intent intent) {
        String id = intent.getStringExtra(PROVIDER);
        return id != null ? id : getSharedPreferences("providers", MODE_PRIVATE).getString("selected", "hue");
    }

    /** Null when the choice still needs setup in ProviderActivity. */
    private LightProvider provider(String id) {
        if (id.equals("demo")) return new DemoLights();
        if (id.equals("wiz")) return new WizProvider(this);
        try { return HueBridgeProvider.configured(this); }
        catch (Exception e) {
            Log.e("Lumos AR", "Could not load the saved Hue Bridge configuration", e);
            return null;
        }
    }

    // A different provider chosen while the room is running needs a fresh XR session.
    @Override
    public void onNewIntent(android.content.Intent intent) {
        super.onNewIntent(intent);
        if (requested(intent).equals(providerId)) return;
        setIntent(intent);
        restartAfterXrExit = true;
        finish();
    }
    @Override
    public void onResume() {
        super.onResume();
        if(home!=null)home.active = true;
    }
    @Override
    public void onPause() {
        if(home!=null)home.active = false;
        sample(false);
        voice.control(-1);
        super.onPause();
    }
    @Override
    public void onDestroy() {
        closing = true;
        sample(false);
        cameraThread.quitSafely();
        voice.close();
        if(home!=null)home.close();
        super.onDestroy();
    }

    private void startXR(LightProvider provider) {
        if(xrStarted||closing)return;
        xrStarted=true;
        home=new Home(provider);
        new Thread(this::runXR,"LumosAR-XR").start();
    }

    String setupMessage() {
        return android.os.SystemClock.elapsedRealtime() < toolUntil ? toolMessage : "";
    }

    void ended(String error) {
        runOnUiThread(() -> {
            if (!error.isEmpty())
                Log.e("Lumos AR", error);
            if(restartAfterXrExit) {
                restartAfterXrExit=false;
                startActivity(new android.content.Intent(getIntent()).addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK));
                return;
            }
            finish();
        });
    }
    int count() { return home.lamps == null ? 0 : home.lamps.length; }
    boolean pull(int i) { return home.pull(i); }
    int pullResult(int i) { return home.pullResult(i); }
    int level(int i) { return home.level(i); }
    void dim(int i, int percent) { home.dim(i, percent); }
    int state(int i) { return home.state(i); }
    String name(int i) { return home.lamps[i].light.name(); }
    int notice() { return home.notice(); }
    String noticeMessage() { return home.noticeMessage(); }
    boolean primaryRight(boolean defaultRight) {
        return getSharedPreferences("controls", MODE_PRIVATE).getBoolean("primaryRight", defaultRight);
    }
    void savePrimaryRight(boolean right) {
        getSharedPreferences("controls", MODE_PRIVATE).edit().putBoolean("primaryRight", right).apply();
    }
    boolean hidden(int i) {
        return getPreferences(0).getBoolean("hidden." + home.lamps[i].light.id(), false);
    }
    void setHidden(int i, boolean hidden) {
        getPreferences(0).edit().putBoolean("hidden." + home.lamps[i].light.id(), hidden).apply();
    }
    String anchor(int i) { return getPreferences(0).getString(home.lamps[i].light.id(), ""); }
    boolean save(int i, String uuid) {
        return getPreferences(0).edit().putString(home.lamps[i].light.id(), uuid).commit();
    }
    boolean colorable(int i) {
        return home.lamps[i].light.colorable();
    }
    void change(int[] indices, int rgb) { home.change(indices, rgb); }
    void identify(int i) { home.identify(i); }

    Bitmap label(String text, boolean accent) {
        panel.eraseColor(0);
        Canvas canvas = new Canvas(panel);
        Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        paint.setColor(accent ? 0xff95ffe1 : 0xe50e1624);
        canvas.drawRoundRect(3, 3, 509, 109, 53, 53, paint);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(3);
        paint.setColor(accent ? 0xffd5fff5 : 0x6593dedb);
        canvas.drawRoundRect(4, 4, 508, 108, 52, 52, paint);
        paint.setStyle(Paint.Style.FILL);
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTypeface(Typeface.create("sans-serif-medium", 0));
        paint.setColor(accent ? 0xff06271e : 0xfff1fffe);
        String[] lines = text.split("\n", 2);
        for (int i = 0; i < lines.length; ++i) {
            float size = lines.length == 1 ? 51 : 32;
            paint.setTextSize(size);
            float width = paint.measureText(lines[i]);
            if (width > 446) paint.setTextSize(size * 446 / width);
            float y = lines.length == 1 ? 56 : 35 + i * 42;
            canvas.drawText(lines[i], 256, y - (paint.ascent() + paint.descent()) * .5f, paint);
        }
        return panel;
    }
}
