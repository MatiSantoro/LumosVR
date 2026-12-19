package com.matiassantoro.lumosar;

import android.content.Context;
import android.content.SharedPreferences;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Log;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.ByteArrayInputStream;
import java.io.BufferedReader;
import java.io.FileOutputStream;
import java.io.InputStreamReader;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.security.KeyStore;
import java.security.SecureRandom;
import java.security.cert.Certificate;
import java.security.cert.CertificateFactory;
import java.util.ArrayList;
import java.util.Base64;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.TimeUnit;
import java.util.function.Consumer;

import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;
import javax.net.ssl.HttpsURLConnection;
import javax.net.ssl.SSLContext;
import javax.net.ssl.TrustManagerFactory;
import javax.net.ssl.SSLSession;

/** Local Philips Hue Bridge CLIP v2 provider. All calls are synchronous; Home runs them on its IO pool. */
final class HueBridgeProvider implements LightProvider {
    static final class PairingPendingException extends Exception {}
    private static final String KEY_ALIAS = "lumos-hue-bridge-key";
    private static final String PREFS = "hue_bridge";
    private static final String APP_KEY = "application_key";

    private final Context app;
    private final String ip;
    private final String bridgeId;
    private final SSLContext tls;
    private final Map<String, Integer> levels = new ConcurrentHashMap<>();
    private final Map<String, String> devices = new ConcurrentHashMap<>();
    private final Set<String> deliveryErrors = ConcurrentHashMap.newKeySet();
    private volatile Set<String> offline = Set.of();
    private long nextConnectivityCheck;
    private final Map<String, HueColor.Gamut> gamuts = new ConcurrentHashMap<>();

    @Override public String displayName() { return "Philips Hue"; }
    @Override public String discoveryErrorMessage() {
        return "No se pudieron cargar las luces Hue. Revisá que el Bridge esté encendido y en la misma red.";
    }

    HueBridgeProvider(Context context, String ip, String bridgeId, InputStream hueRootCa) throws Exception {
        this.app = context.getApplicationContext();
        this.ip = ip;
        this.bridgeId = bridgeId.replace(":", "").toLowerCase();
        this.tls = tlsContext(hueRootCa);
    }

    /** Pair the first time and persist the public Bridge CA plus encrypted app key locally. */
    static HueBridgeProvider pairAndStore(Context context, String ip, String bridgeId, InputStream rootCa) throws Exception {
        if(!ip.matches("[0-9]{1,3}(\\.[0-9]{1,3}){3}"))throw new IllegalArgumentException("Enter a valid Bridge IPv4 address");
        bridgeId=bridgeId.replace(":", "").toLowerCase();
        if(!bridgeId.matches("[0-9a-f]{16}"))throw new IllegalArgumentException("Bridge ID must contain 16 hexadecimal characters");
        byte[] ca;
        try (InputStream in=rootCa; ByteArrayOutputStream out=new ByteArrayOutputStream()) { in.transferTo(out); ca=out.toByteArray(); }
        SSLContext tls=tlsContext(new ByteArrayInputStream(ca));
        long deadline=android.os.SystemClock.elapsedRealtime()+45000;
        String key;
        while(true) {
            try { key=pair(ip,bridgeId,tls); break; }
            catch(PairingPendingException pending) {
                if(android.os.SystemClock.elapsedRealtime()>=deadline)throw new java.io.IOException("Pairing timed out; press the Bridge button and retry");
                Thread.sleep(700);
            }
        }
        java.io.File certFile=new java.io.File(context.getFilesDir(),"hue-bridge-root-ca.pem");
        try(FileOutputStream out=new FileOutputStream(certFile)){out.write(ca);}
        HueBridgeProvider provider=new HueBridgeProvider(context,ip,bridgeId,new ByteArrayInputStream(ca));
        provider.saveApplicationKey(key);
        provider.prefs().edit().putString("bridge_ip",ip).putString("bridge_id",bridgeId).apply();
        return provider;
    }

    /** The router may hand the Bridge a new address; follow it by its ID. */
    static void followAddress(Context context, List<HueDiscovery.Bridge> found) {
        SharedPreferences p=context.getSharedPreferences(PREFS,Context.MODE_PRIVATE);
        for(HueDiscovery.Bridge bridge:found)
            if(bridge.id().equalsIgnoreCase(p.getString("bridge_id","")) && !bridge.ip().equals(p.getString("bridge_ip","")))
                p.edit().putString("bridge_ip",bridge.ip()).commit();
    }

    static void forget(Context context) {
        context.getSharedPreferences(PREFS,Context.MODE_PRIVATE).edit().clear().commit();
        new java.io.File(context.getFilesDir(),"hue-bridge-root-ca.pem").delete();
    }

    static HueBridgeProvider configured(Context context) throws Exception {
        Context app=context.getApplicationContext();
        SharedPreferences p=app.getSharedPreferences(PREFS,Context.MODE_PRIVATE);
        String ip=p.getString("bridge_ip",null), id=p.getString("bridge_id",null);
        java.io.File ca=new java.io.File(app.getFilesDir(),"hue-bridge-root-ca.pem");
        if(ip==null||id==null||!p.contains(APP_KEY)||!ca.isFile())return null;
        return new HueBridgeProvider(app,ip,id,new java.io.FileInputStream(ca));
    }

    /** Pair only after the user presses the physical Bridge button. */
    static String pair(String ip, String bridgeId, SSLContext tls) throws Exception {
        bridgeId=bridgeId.replace(":", "").toLowerCase();
        JSONObject body = new JSONObject().put("devicetype", "lumos_ar#quest");
        HttpURLConnection c = request(ip, bridgeId, tls, "/api", "POST", null, body.toString());
        JSONArray result = new JSONArray(read(c));
        JSONObject first = result.getJSONObject(0);
        if (first.has("error")) {
            JSONObject error=first.getJSONObject("error");
            if(error.optInt("type",-1)==101)throw new PairingPendingException();
            throw new IllegalStateException(error.optString("description", "Pairing failed"));
        }
        return first.getJSONObject("success").getString("username");
    }

    void saveApplicationKey(String key) throws Exception {
        Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(Cipher.ENCRYPT_MODE, secretKey());
        byte[] iv = cipher.getIV();
        byte[] encrypted = cipher.doFinal(key.getBytes(StandardCharsets.UTF_8));
        byte[] combined = new byte[iv.length + encrypted.length];
        System.arraycopy(iv, 0, combined, 0, iv.length);
        System.arraycopy(encrypted, 0, combined, iv.length, encrypted.length);
        prefs().edit().putString(APP_KEY, Base64.getEncoder().encodeToString(combined)).apply();
    }

    private String applicationKey() throws Exception {
        String encoded = prefs().getString(APP_KEY, null);
        if (encoded == null) throw new IllegalStateException("Hue Bridge is not paired");
        byte[] all = Base64.getDecoder().decode(encoded), iv = new byte[12];
        System.arraycopy(all, 0, iv, 0, iv.length);
        Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
        cipher.init(Cipher.DECRYPT_MODE, secretKey(), new GCMParameterSpec(128, iv));
        return new String(cipher.doFinal(all, iv.length, all.length - iv.length), StandardCharsets.UTF_8);
    }

    @Override public List<Light> discover() throws Exception {
        JSONObject response = get("/clip/v2/resource/light");
        JSONArray data = response.getJSONArray("data");
        List<Light> result = new ArrayList<>();
        for (int i = 0; i < data.length(); i++) {
            JSONObject light = data.getJSONObject(i);
            String id = light.getString("id");
            JSONObject owner = light.optJSONObject("owner");
            if (owner != null && "device".equals(owner.optString("rtype")))
                devices.put(id, owner.getString("rid"));
            String name = light.optJSONObject("metadata") == null ? "Hue light" : light.getJSONObject("metadata").optString("name", "Hue light");
            JSONObject color = light.optJSONObject("color");
            boolean colorable = color != null && color.has("xy");
            if (colorable) gamuts.put(id, gamut(color.optString("gamut_type", "C")));
            result.add(new Light(id, name, colorable));
            Log.i("LumosHue", "Discovered bulb: " + name + ", color=" + colorable);
        }
        Log.i("LumosHue", "Found " + result.size() + " physical Hue bulbs");
        return List.copyOf(result);
    }

    // All lights share one connectivity snapshot. Hue's color can reflect a
    // requested value even when the device never received the command.
    private synchronized void refreshConnectivity() {
        long now = TimeUnit.NANOSECONDS.toMillis(System.nanoTime());
        if (now < nextConnectivityCheck || devices.isEmpty()) return;
        nextConnectivityCheck = now + 5000;
        try {
            JSONArray resources = get("/clip/v2/resource/zigbee_connectivity").getJSONArray("data");
            Set<String> missing = new HashSet<>();
            for (int i = 0; i < resources.length(); ++i) {
                JSONObject link = resources.getJSONObject(i);
                String owner = link.getJSONObject("owner").getString("rid");
                String status = link.optString("status");
                if ("connected".equals(status) && offline.contains(owner))
                    deliveryErrors.removeIf(id -> owner.equals(devices.get(id)));
                if ("connectivity_issue".equals(status) || "disconnected".equals(status) ||
                    "unidirectional_incoming".equals(status)) missing.add(owner);
            }
            if (!offline.equals(missing))
                Log.i("LumosHue", "Hue reports " + missing.size() + " devices with connectivity issues");
            offline = Set.copyOf(missing);
        } catch (Exception e) {
            offline = Set.of();
            Log.w("LumosHue", "Could not refresh Hue connectivity");
        }
    }

    @Override public boolean unreachable(String id) {
        String device = devices.get(id);
        return deliveryErrors.contains(id) || (device != null && offline.contains(device));
    }

    @Override public boolean identify(String id) throws Exception {
        String device = devices.get(id);
        if (device == null) return false;
        JSONObject body = new JSONObject().put("identify", new JSONObject().put("action", "identify"));
        JSONObject response = new JSONObject(read(request(ip, bridgeId, tls,
            "/clip/v2/resource/device/" + device, "PUT", applicationKey(), body.toString())));
        return response.getJSONArray("errors").length() == 0;
    }

    @Override public int read(String id) throws Exception {
        refreshConnectivity();
        if (unreachable(id)) return UNKNOWN;
        JSONObject light = findLight(get("/clip/v2/resource/light/"+id), id);
        JSONObject dimming = light.optJSONObject("dimming");
        if (dimming != null && dimming.has("brightness"))
            levels.put(id, Math.max(1, Math.min(100, (int)Math.round(dimming.optDouble("brightness", 100)))));
        else levels.remove(id);
        JSONObject on = light.optJSONObject("on");
        if (on == null || !on.optBoolean("on", false)) return OFF;
        JSONObject color = light.optJSONObject("color"), xy = color == null ? null : color.optJSONObject("xy");
        if (xy == null) return WHITE;
        double x = xy.optDouble("x", .3127), y = xy.optDouble("y", .3290);
        double bri = light.optJSONObject("dimming") == null ? 1 : light.getJSONObject("dimming").optDouble("brightness", 100) / 100.0;
        return xyToRgb(x, y, bri);
    }

    @Override public int level(String id) { return levels.getOrDefault(id, 0); }

    @Override public boolean dim(String id, int percent) throws Exception {
        if (level(id) == 0 || percent < 1 || percent > 100 || unreachable(id)) return false;
        JSONObject body = new JSONObject()
            .put("dimming", new JSONObject().put("brightness", percent))
            .put("dynamics", new JSONObject().put("duration", 140));
        JSONObject response = new JSONObject(read(request(ip, bridgeId, tls,
            "/clip/v2/resource/light/" + id, "PUT", applicationKey(), body.toString())));
        return response.getJSONArray("errors").length() == 0;
    }

    @Override public Set<String> apply(List<String> ids, int rgb) throws Exception {
        Set<String> accepted = new HashSet<>();
        for (String id : ids) {
            try {
                JSONObject body;
                if (rgb == OFF) body = new JSONObject().put("on", new JSONObject().put("on", false));
                else {
                    HueColor.XY xy = HueColor.rgbToXy(rgb, gamuts.getOrDefault(id, HueColor.DEFAULT_GAMUT));
                    body = new JSONObject().put("on", new JSONObject().put("on", true))
                        .put("dimming", new JSONObject().put("brightness", Math.max(1, Math.min(100, brightness(rgb)))))
                        .put("color", new JSONObject().put("xy", new JSONObject().put("x", xy.x()).put("y", xy.y())))
                        .put("dynamics", new JSONObject().put("duration", 1000));
                }
                for (int attempt = 0; attempt < 3; attempt++) {
                    HttpURLConnection c = request(ip, bridgeId, tls, "/clip/v2/resource/light/"+id,
                            "PUT", applicationKey(), body.toString());
                    JSONObject response = new JSONObject(read(c));
                    JSONArray errors=response.getJSONArray("errors");
                    if (errors.length() == 0) {
                        deliveryErrors.remove(id);
                        synchronized (this) { nextConnectivityCheck = 0; }
                        accepted.add(id);
                        Log.i("LumosHue", "Hue accepted command for " + id + ", rgb=" + rgb);
                        break;
                    }
                    boolean communicationIssue = true;
                    for (int i = 0; i < errors.length(); i++) {
                        JSONObject error = errors.optJSONObject(i);
                        if (error == null || !"communication_error".equals(error.optString("error_code"))) {
                            communicationIssue = false;
                            break;
                        }
                    }
                    if (!communicationIssue || attempt == 2) {
                        if (communicationIssue) deliveryErrors.add(id);
                        Log.e("LumosHue", "Hue rejected command for " + id + ": " + response);
                        break;
                    }
                    Log.w("LumosHue", "Retrying Hue command for " + id + " after Zigbee communication error (" + (attempt + 1) + "/2)");
                    Thread.sleep(350L * (attempt + 1));
                }
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                break;
            } catch (Exception e) {
                Log.e("LumosHue", "Could not control Hue bulb " + id, e);
            }
        }
        return accepted;
    }

    @Override public void observe(Consumer<String> changedResource) {
        long retryMs=500;
        while(!Thread.currentThread().isInterrupted()) {
            HttpsURLConnection c=null;
            try {
                c=(HttpsURLConnection)new URL("https://"+ip+"/eventstream/clip/v2").openConnection();
                c.setSSLSocketFactory(tls.getSocketFactory());
                c.setHostnameVerifier((host,session)->certificateMatchesBridge(session,bridgeId));
                c.setConnectTimeout(4000); c.setReadTimeout(20000);
                c.setRequestProperty("Accept","text/event-stream");
                c.setRequestProperty("hue-application-key",applicationKey());
                if(c.getResponseCode()<200||c.getResponseCode()>=300)throw new java.io.IOException("Hue event stream rejected");
                retryMs=500;
                try(BufferedReader reader=new BufferedReader(new InputStreamReader(c.getInputStream(),StandardCharsets.UTF_8))) {
                    String line; StringBuilder data=new StringBuilder();
                    while(!Thread.currentThread().isInterrupted()&&(line=reader.readLine())!=null) {
                        if(line.isEmpty()) {
                            if(data.length()>0)notifyChanged(data.toString(),changedResource);
                            data.setLength(0);
                        } else if(line.startsWith("data:")) {
                            if(data.length()>0)data.append('\n');
                            data.append(line.substring(5).trim());
                        }
                    }
                }
            } catch(Exception e) {
                if(Thread.currentThread().isInterrupted())break;
                try { Thread.sleep(retryMs); } catch(InterruptedException interrupted) { Thread.currentThread().interrupt(); }
                retryMs=Math.min(8000,retryMs*2);
            } finally { if(c!=null)c.disconnect(); }
        }
    }

    private static void notifyChanged(String json,Consumer<String> callback) {
        try {
            JSONArray events = json.trim().startsWith("[")
                ? new JSONArray(json) : new JSONArray().put(new JSONObject(json));
            Set<String> changed = new HashSet<>();
            for (int n = 0; n < events.length(); ++n) {
                JSONObject event = events.optJSONObject(n);
                JSONArray data = event == null ? null : event.optJSONArray("data");
                if (data == null) continue;
                for (int i = 0; i < data.length(); ++i) {
                    JSONObject resource = data.optJSONObject(i);
                    if (resource == null) continue;
                    String id = resource.optString("id", "");
                    if (!id.isEmpty() && changed.add(id)) callback.accept(id);
                }
            }
        } catch(Exception ignored) { /* Ignore malformed or non-resource events and keep the stream alive. */ }
    }

    private JSONObject get(String path) throws Exception {
        HttpURLConnection c = request(ip, bridgeId, tls, path, "GET", applicationKey(), null);
        return new JSONObject(read(c));
    }

    private static JSONObject findLight(JSONObject root, String id) throws Exception {
        JSONArray data = root.getJSONArray("data");
        for (int i=0;i<data.length();i++) if (id.equals(data.getJSONObject(i).optString("id"))) return data.getJSONObject(i);
        throw new IllegalArgumentException("Hue light not found: " + id);
    }

    private static HttpURLConnection request(String ip, String bridgeId, SSLContext tls, String path,
            String method, String appKey, String body) throws Exception {
        HttpsURLConnection c = (HttpsURLConnection)new URL("https://" + ip + path).openConnection();
        c.setSSLSocketFactory(tls.getSocketFactory());
        c.setHostnameVerifier((host, session) -> certificateMatchesBridge(session, bridgeId));
        c.setRequestMethod(method);
        c.setConnectTimeout(3500); c.setReadTimeout(4500);
        c.setRequestProperty("Accept", "application/json");
        if (appKey != null) c.setRequestProperty("hue-application-key", appKey);
        if (body != null) {
            c.setDoOutput(true); c.setRequestProperty("Content-Type", "application/json");
            try (OutputStream out = c.getOutputStream()) { out.write(body.getBytes(StandardCharsets.UTF_8)); }
        }
        return c;
    }

    private static boolean certificateMatchesBridge(SSLSession session, String bridgeId) {
        try {
            Certificate cert = session.getPeerCertificates()[0];
            String dn = ((java.security.cert.X509Certificate)cert).getSubjectX500Principal().getName();
            for(String attribute:dn.split(",")) {
                int equals=attribute.indexOf('=');
                if(equals>0 && "CN".equalsIgnoreCase(attribute.substring(0,equals).trim()) &&
                   bridgeId.equalsIgnoreCase(attribute.substring(equals+1).trim()))return true;
            }
            return false;
        } catch (Exception e) { return false; }
    }

    private static String read(HttpURLConnection c) throws Exception {
        int status = c.getResponseCode();
        InputStream stream = status >= 400 ? c.getErrorStream() : c.getInputStream();
        if (stream == null) throw new java.io.IOException("Bridge returned HTTP " + status);
        try (InputStream in = stream; ByteArrayOutputStream out = new ByteArrayOutputStream()) {
            in.transferTo(out);
            String body = out.toString(StandardCharsets.UTF_8);
            if (status < 200 || status >= 300) throw new java.io.IOException("Hue Bridge HTTP " + status + ": " + body);
            return body;
        } finally { c.disconnect(); }
    }

    static SSLContext tlsContext(InputStream rootCa) throws Exception {
        java.util.Collection<? extends Certificate> cas;
        try (InputStream in = rootCa) { cas = CertificateFactory.getInstance("X.509").generateCertificates(in); }
        if(cas.isEmpty())throw new java.security.cert.CertificateException("Hue CA bundle is empty");
        KeyStore store = KeyStore.getInstance(KeyStore.getDefaultType()); store.load(null);
        int index=0; for(Certificate ca:cas)store.setCertificateEntry("hue-root-"+(index++),ca);
        TrustManagerFactory tmf = TrustManagerFactory.getInstance(TrustManagerFactory.getDefaultAlgorithm()); tmf.init(store);
        SSLContext context = SSLContext.getInstance("TLS"); context.init(null, tmf.getTrustManagers(), new SecureRandom()); return context;
    }

    private SharedPreferences prefs() { return app.getSharedPreferences(PREFS, Context.MODE_PRIVATE); }
    private SecretKey secretKey() throws Exception {
        KeyStore ks = KeyStore.getInstance("AndroidKeyStore"); ks.load(null);
        if (ks.containsAlias(KEY_ALIAS)) return (SecretKey)ks.getKey(KEY_ALIAS, null);
        KeyGenerator gen = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore");
        gen.init(new KeyGenParameterSpec.Builder(KEY_ALIAS, KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
            .setBlockModes(KeyProperties.BLOCK_MODE_GCM).setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE).build());
        return gen.generateKey();
    }

    private static double brightness(int rgb) { return Math.max((rgb>>16)&255, Math.max((rgb>>8)&255, rgb&255)) / 255.0 * 100; }

    private static HueColor.Gamut gamut(String type) {
        return switch (type) {
            case "A" -> new HueColor.Gamut(new HueColor.Point(.704,.296), new HueColor.Point(.2151,.7106), new HueColor.Point(.138,.08));
            case "B" -> new HueColor.Gamut(new HueColor.Point(.675,.322), new HueColor.Point(.409,.518), new HueColor.Point(.167,.04));
            default -> new HueColor.Gamut(new HueColor.Point(.692,.308), new HueColor.Point(.17,.7), new HueColor.Point(.153,.048));
        };
    }

    private static int xyToRgb(double x, double y, double brightness) {
        if (y <= 1e-6) return WHITE;
        double Y = Math.max(0, Math.min(1, brightness));
        double X = x * Y / y, Z = (1-x-y)*Y/y;
        double r=1.656492*X-.354851*Y-.255038*Z, g=-.707196*X+1.655397*Y+.036152*Z, b=.051713*X-.121364*Y+1.011530*Z;
        double max=Math.max(r,Math.max(g,b)); if(max>1){r/=max;g/=max;b/=max;}
        return (channel(r)<<16)|(channel(g)<<8)|channel(b);
    }
    private static int channel(double c) { c=Math.max(0,c); double s=c<=.0031308?12.92*c:1.055*Math.pow(c,1/2.4)-.055; return (int)Math.round(Math.min(1,s)*255); }
}
