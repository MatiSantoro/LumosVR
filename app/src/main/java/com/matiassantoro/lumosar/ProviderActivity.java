package com.matiassantoro.lumosar;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.text.InputType;
import android.util.Log;
import android.widget.*;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.TimeUnit;

/**
 * 2D panel where lights are connected. It is separate from MainActivity because Quest does not
 * show Android views inside an immersive activity.
 */
public final class ProviderActivity extends Activity {
    private final ExecutorService io = Executors.newSingleThreadExecutor();
    /** Changes whenever a screen is left, so late results are dropped. */
    private volatile int screen;
    private LinearLayout content;
    private TextView status;

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        String saved = getSharedPreferences("providers", MODE_PRIVATE).getString("selected", "");
        if (saved.equals("hue") && hueReady()) connectSaved("Philips Hue", this::connectHue);
        else if (saved.equals("wiz")) connectSaved("WiZ", () -> launch("wiz"));
        else showChooser();
    }

    private boolean hueReady() {
        try { return HueBridgeProvider.configured(this) != null; }
        catch (Exception e) { return false; }
    }

    /** Goes straight to the room, leaving a moment to change provider or fix a permission. */
    private void connectSaved(String title, Runnable connect) {
        newScreen("Conectando con " + title + "…");
        int ticket = screen;
        button("Cambiar proveedor o permisos", this::showChooser);
        content.postDelayed(() -> { if (ticket == screen) connect.run(); }, 2500);
    }

    private List<String> missingPermissions() {
        List<String> missing = new ArrayList<>();
        for (String name : new String[]{android.Manifest.permission.CAMERA, DropperCamera.HEADSET_CAMERA,
                android.Manifest.permission.RECORD_AUDIO})
            if (checkSelfPermission(name) != android.content.pm.PackageManager.PERMISSION_GRANTED) missing.add(name);
        return missing;
    }

    private void openPermissionSettings() {
        startActivity(new Intent(android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
            android.net.Uri.fromParts("package", getPackageName(), null)));
    }

    @Override public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(request, permissions, results);
        showChooser();
        if (!missingPermissions().isEmpty())
            text("Sigue faltando un permiso. Activalo en los ajustes de la app.", 16);
    }

    @Override public void onDestroy() {
        screen++;
        io.shutdownNow();
        super.onDestroy();
    }

    private int newScreen(String title) {
        content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        int pad = Math.round(24 * getResources().getDisplayMetrics().density);
        content.setPadding(pad, pad, pad, pad);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(content);
        setContentView(scroll);
        text(title, 24);
        return ++screen;
    }

    private TextView text(String value, int size) {
        TextView view = new TextView(this);
        view.setText(value);
        view.setTextSize(size);
        view.setPadding(0, 8, 0, 8);
        content.addView(view);
        return view;
    }

    private void button(String label, Runnable action) {
        Button view = new Button(this);
        view.setText(label);
        view.setOnClickListener(v -> action.run());
        content.addView(view);
    }

    private void showChooser() {
        newScreen("Conectar luces");
        List<LightProviderRegistry.Entry> entries = LightProviderRegistry.entries();
        RadioGroup group = new RadioGroup(this);
        String selected = getSharedPreferences("providers", MODE_PRIVATE).getString("selected", "hue");
        for (int i = 0; i < entries.size(); i++) {
            RadioButton choice = new RadioButton(this);
            choice.setId(i + 1);
            choice.setText(entries.get(i).title() + " — " + entries.get(i).description());
            group.addView(choice);
        }
        group.check(LightProviderRegistry.indexOf(selected) + 1);
        content.addView(group);
        button("Conectar", () -> entries.get(group.getCheckedRadioButtonId() - 1).start(this));
        button("Vincular el Bridge Hue de nuevo", () -> {
            HueBridgeProvider.forget(this);
            connectHue();
        });
        if (!missingPermissions().isEmpty()) {
            text("Faltan permisos para la lupa o la voz.", 16);
            button("Habilitar cámara y micrófono",
                () -> requestPermissions(missingPermissions().toArray(new String[0]), 1));
            button("Abrir ajustes de Lumos", this::openPermissionSettings);
        }
    }

    private void showProgress(String title, String message) {
        newScreen(title);
        status = text(message, 18);
        button("Volver", this::showChooser);
    }

    private void report(int ticket, String message) {
        runOnUiThread(() -> { if (ticket == screen) status.setText(message); });
    }

    void connectDemo() { launch("demo"); }

    void connectHue() {
        showProgress("Philips Hue", "Buscando el Bridge Hue en la red local…");
        int ticket = screen;
        io.execute(() -> {
            try {
                if (HueBridgeProvider.configured(this) != null) {
                    HueBridgeProvider.followAddress(this, HueDiscovery.find(this, 3, TimeUnit.SECONDS));
                    runOnUiThread(() -> { if (ticket == screen) launch("hue"); });
                    return;
                }
                while (ticket == screen) {
                    List<HueDiscovery.Bridge> bridges = HueDiscovery.find(this, 5, TimeUnit.SECONDS);
                    if (bridges.isEmpty()) {
                        report(ticket, "No encontramos el Bridge. Revisá que esté encendido y en la misma red que el Quest.");
                        Thread.sleep(3000);
                        continue;
                    }
                    HueDiscovery.Bridge bridge = bridges.get(0);
                    report(ticket, (bridges.size() == 1 ? "Bridge encontrado." : "Hay varios Bridges; usamos " + bridge.id() + ".")
                        + " Apretá ahora su botón redondo.");
                    try {
                        HueBridgeProvider.pairAndStore(this, bridge.ip(), bridge.id(),
                            getResources().openRawResource(R.raw.hue_bridge_roots));
                        runOnUiThread(() -> { if (ticket == screen) launch("hue"); });
                        return;
                    } catch (Exception e) {
                        Log.w("Lumos AR", "Hue pairing attempt failed", e);
                        report(ticket, "No se pudo vincular. Apretá el botón del Bridge; reintentamos en unos segundos.");
                        Thread.sleep(5000);
                    }
                }
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
            } catch (Exception e) {
                Log.e("Lumos AR", "Hue setup failed", e);
                report(ticket, "No se pudo leer la configuración. Volvé y vinculá el Bridge de nuevo.");
            }
        });
    }

    void connectWiz() {
        showProgress("WiZ", "Buscando bombitas en la red local…");
        int ticket = screen;
        io.execute(() -> {
            WizProvider provider = new WizProvider(this);
            try {
                List<LightProvider.Light> lights = provider.discover();
                runOnUiThread(() -> { if (ticket == screen) showWizNames(provider, lights); });
            } catch (Exception e) {
                Log.w("Lumos AR", "WiZ discovery failed", e);
                report(ticket, "No encontramos bombitas. Configuralas en la app WiZ, activá Permitir comunicación "
                    + "local en Ajustes > Seguridad y revisá que estén en la misma red que el Quest, sin red de invitados.");
                runOnUiThread(() -> { if (ticket == screen) button("Reintentar", this::connectWiz); });
            }
        });
    }

    private void showWizNames(WizProvider provider, List<LightProvider.Light> lights) {
        newScreen("Nombrá tus luces");
        text("Para pedir “mi cuarto” o “el jardín” por voz, incluí Cuarto, Habitación, Farol, Patio o Jardín en el nombre.", 16);
        var saved = WizProvider.names(this);
        List<EditText> fields = new ArrayList<>();
        for (LightProvider.Light light : lights) {
            text(light.name(), 16);
            EditText field = new EditText(this);
            field.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES);
            field.setHint("Nombre, por ejemplo Cuarto 1");
            field.setText(saved.getString(light.id(), ""));
            fields.add(field);
            content.addView(field);
            button("Hacer parpadear", () -> io.execute(() -> {
                try { provider.identify(light.id()); }
                catch (Exception e) { Log.w("Lumos AR", "Could not blink a WiZ light", e); }
            }));
        }
        button("Continuar", () -> {
            var edit = saved.edit();
            for (int i = 0; i < lights.size(); i++)
                edit.putString(lights.get(i).id(), fields.get(i).getText().toString().trim());
            edit.apply();
            launch("wiz");
        });
        button("Volver", this::showChooser);
    }

    private void launch(String provider) {
        getSharedPreferences("providers", MODE_PRIVATE).edit().putString("selected", provider).apply();
        startActivity(new Intent(this, MainActivity.class)
            .setAction(Intent.ACTION_MAIN)
            .addCategory("com.oculus.intent.category.VR")
            .putExtra(MainActivity.PROVIDER, provider)
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        finish();
    }
}
