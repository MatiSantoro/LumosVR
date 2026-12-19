package com.matiassantoro.lumosar;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.ProgressDialog;
import android.graphics.*;
import android.os.Bundle;
import android.view.WindowManager;
import android.util.Log;

import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.TimeUnit;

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
    private final ExecutorService setupIo = Executors.newSingleThreadExecutor();
    private boolean xrStarted;
    private volatile boolean restartAfterXrExit;
    private volatile boolean closing;
    private final Bitmap panel = Bitmap.createBitmap(512, 112, Bitmap.Config.ARGB_8888);
    private volatile String setupMessage = "";

    @Override
    public void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        showProviderChooser();
    }

    private void showProviderChooser() {
        List<LightProviderRegistry.Entry> entries = LightProviderRegistry.entries();
        String[] choices = entries.stream()
            .map(entry -> entry.title() + " — " + entry.description())
            .toArray(String[]::new);
        String selected = getSharedPreferences("providers", MODE_PRIVATE).getString("selected", "hue");
        AtomicInteger choice = new AtomicInteger(LightProviderRegistry.indexOf(selected));
        new AlertDialog.Builder(this)
            .setTitle("Conectar luces")
            .setMessage("Elegí cómo conectar tus bombitas. Podés cambiar el proveedor cuando abras Lumos.")
            .setSingleChoiceItems(choices, choice.get(), (dialog, which) -> choice.set(which))
            .setNegativeButton("Salir", (dialog, which) -> finish())
            .setPositiveButton("Conectar", (dialog, which) -> {
                LightProviderRegistry.Entry entry = entries.get(choice.get());
                getSharedPreferences("providers", MODE_PRIVATE).edit().putString("selected", entry.id()).apply();
                entry.start(this);
            })
            .setCancelable(true)
            .show();
    }

    void connectDemo() { startXR(new DemoLights()); }

    void connectHue() {
        HueBridgeProvider provider = null;
        try { provider = HueBridgeProvider.configured(this); }
        catch (Exception e) { Log.e("Lumos AR", "Could not load the saved Hue Bridge configuration", e); }
        if (provider == null) startHueSetup();
        else startXR(provider);
    }

    void connectWiz() {
        ProgressDialog progress = new ProgressDialog(this);
        progress.setTitle("Buscando luces WiZ");
        progress.setMessage("Buscando bombitas en la red local…");
        progress.setIndeterminate(true);
        progress.setCancelable(false);
        progress.show();
        setupIo.execute(() -> {
            WizProvider provider = new WizProvider(this);
            Exception failure = null;
            try { provider.discover(); }
            catch (Exception e) { failure = e; }
            Exception error = failure;
            runOnUiThread(() -> {
                if (closing || isFinishing()) { progress.dismiss(); return; }
                progress.dismiss();
                if (error != null) {
                    Log.w("Lumos AR", "WiZ discovery failed", error);
                    new AlertDialog.Builder(this)
                        .setTitle("No encontramos bombitas WiZ")
                        .setMessage("Configurá las luces primero en la app WiZ. En la app WiZ, activá " +
                            "Permitir comunicación local en Ajustes > Seguridad. Quest y las bombitas " +
                            "deben estar en la misma red Wi-Fi, sin red de invitados ni aislamiento de dispositivos.")
                        .setNegativeButton("Elegir otro proveedor", (dialog, which) -> showProviderChooser())
                        .setPositiveButton("Reintentar", (dialog, which) -> connectWiz())
                        .show();
                    return;
                }
                setupMessage = "";
                startXR(provider);
            });
        });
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
        setupIo.shutdownNow();
        if(home!=null)home.close();
        super.onDestroy();
    }

    private void startXR(LightProvider provider) {
        if(xrStarted||closing)return;
        xrStarted=true;
        home=new Home(provider);
        new Thread(this::runXR,"LumosAR-XR").start();
    }

    private void startHueSetup() {
        setupMessage="Buscando el Bridge Hue en la red local…";
        setupIo.execute(()->{
            while(!closing&&!setupIo.isShutdown()) {
                List<HueDiscovery.Bridge> bridges;
                try { bridges=HueDiscovery.find(this,5,TimeUnit.SECONDS); }
                catch(Exception e) { bridges=List.of(); }
                if(bridges.isEmpty()) {
                    setupMessage="No encontramos el Bridge Hue. Revisá que Quest y Bridge estén en la misma red.";
                    pauseSetup(10000);
                    continue;
                }
                HueDiscovery.Bridge bridge=bridges.get(0);
                setupMessage=bridges.size()==1
                    ? "Bridge Hue encontrado. Presioná ahora el botón redondo del Bridge para vincularlo."
                    : "Hay varios Bridges. Intentamos con "+bridge.id()+". Presioná su botón redondo ahora.";
                try {
                    HueBridgeProvider.pairAndStore(this,bridge.ip(),bridge.id(),getResources().openRawResource(R.raw.hue_bridge_roots));
                    setupMessage="Bridge vinculado. Cargando tus luces…";
                    runOnUiThread(this::restartWithHue);
                    return;
                } catch(Exception e) {
                    Log.w("Lumos AR","Hue pairing attempt failed",e);
                    setupMessage="No se pudo vincular. Presioná el botón redondo del Bridge; reintentaremos en unos segundos.";
                    pauseSetup(10000);
                }
            }
        });
    }

    private void pauseSetup(long ms) {
        try { Thread.sleep(ms); } catch(InterruptedException e) { Thread.currentThread().interrupt(); }
    }

    String setupMessage() {
        return android.os.SystemClock.elapsedRealtime() < toolUntil ? toolMessage : setupMessage;
    }

    private void restartWithHue() {
        restartAfterXrExit=true;
        finish();
    }
    void ended(String error) {
        runOnUiThread(() -> {
            if (!error.isEmpty())
                Log.e("Lumos AR", error);
            if(restartAfterXrExit) {
                restartAfterXrExit=false;
                startActivity(new android.content.Intent(this,MainActivity.class));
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
