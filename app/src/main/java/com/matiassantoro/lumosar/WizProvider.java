package com.matiassantoro.lumosar;

import android.content.Context;
import android.net.wifi.WifiManager;
import android.util.Log;

import org.json.JSONObject;

import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.NetworkInterface;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Enumeration;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;

/** Direct local-network provider for WiZ bulbs. It does not use a Bridge or cloud API. */
final class WizProvider implements LightProvider {
    private static final int PORT = 38899;
    private static final String TAG = "LumosWiZ";
    private static final long DISCOVERY_MS = 4200;
    private static final int REQUEST_TIMEOUT_MS = 1100;

    private record Device(String id, String ip, String mac, String model, boolean colorable) {}

    private final Context app;
    private final Map<String, Device> devices = new ConcurrentHashMap<>();
    private final Map<String, Integer> levels = new ConcurrentHashMap<>();
    private final Set<String> offline = ConcurrentHashMap.newKeySet();
    private volatile List<Light> discovered;

    WizProvider(Context context) { app = context.getApplicationContext(); }

    static android.content.SharedPreferences names(Context context) {
        return context.getSharedPreferences("wiz_names", Context.MODE_PRIVATE);
    }

    @Override public String displayName() { return "WiZ"; }
    @Override public String discoveryErrorMessage() {
        return "No se encontraron bombitas WiZ. Conectalas al Wi-Fi con la app WiZ y activá " +
               "Permitir comunicación local. Quest y bombitas deben estar en la misma red.";
    }

    @Override public synchronized List<Light> discover() throws Exception {
        if (discovered != null && !discovered.isEmpty()) return discovered;
        Map<String, String> found = scanNetwork();
        Map<String, Device> result = new HashMap<>();
        for (Map.Entry<String, String> bulb : found.entrySet()) {
            try {
                JSONObject config = request(bulb.getValue(), "getSystemConfig", new JSONObject()).optJSONObject("result");
                if (config == null) continue;
                String mac = normalizeMac(config.optString("mac", bulb.getKey()));
                String model = config.optString("moduleName", "");
                boolean colorable = WizRules.colorable(model);
                String id = "wiz:" + mac;
                result.put(id, new Device(id, bulb.getValue(), mac, model, colorable));
            } catch (Exception e) {
                Log.w(TAG, "Could not read WiZ device at " + bulb.getValue());
            }
        }
        devices.clear();
        devices.putAll(result);
        List<Light> lights = new ArrayList<>();
        for (Device device : result.values()) {
            String name = WizRules.name(device.mac(), device.model(), names(app).getString(device.id(), ""));
            lights.add(new Light(device.id(), name, device.colorable()));
        }
        lights.sort((a, b) -> a.name().compareToIgnoreCase(b.name()));
        discovered = List.copyOf(lights);
        Log.i(TAG, "Discovered " + discovered.size() + " WiZ lights on the local network");
        if (discovered.isEmpty()) throw new IllegalStateException(discoveryErrorMessage());
        return discovered;
    }

    private Map<String, String> scanNetwork() throws Exception {
        Map<String, String> found = new HashMap<>();
        WifiManager wifi = (WifiManager) app.getApplicationContext().getSystemService(Context.WIFI_SERVICE);
        WifiManager.MulticastLock multicast = wifi == null ? null : wifi.createMulticastLock("Lumos-WiZ-discovery");
        if (multicast != null) multicast.acquire();
        try (DatagramSocket socket = new DatagramSocket(null)) {
            socket.setReuseAddress(true);
            socket.bind(new InetSocketAddress(PORT));
            socket.setBroadcast(true);
            socket.setSoTimeout(250);
            byte[] request = registrationProbe().getBytes(StandardCharsets.UTF_8);
            List<InetAddress> broadcasts = broadcastAddresses();
            long deadline = System.nanoTime() + DISCOVERY_MS * 1_000_000L;
            long nextSend = 0;
            byte[] buffer = new byte[2048];
            while (System.nanoTime() < deadline) {
                long now = System.nanoTime();
                if (now >= nextSend) {
                    for (InetAddress broadcast : broadcasts) {
                        try {
                            socket.send(new DatagramPacket(request, request.length, broadcast, PORT));
                        } catch (Exception e) { Log.d(TAG, "WiZ broadcast failed for " + broadcast); }
                    }
                    nextSend = now + 1_000_000_000L;
                }
                DatagramPacket packet = new DatagramPacket(buffer, buffer.length);
                try {
                    socket.receive(packet);
                    JSONObject response = new JSONObject(new String(packet.getData(), packet.getOffset(),
                        packet.getLength(), StandardCharsets.UTF_8));
                    JSONObject values = response.optJSONObject("result");
                    if (values == null) continue;
                    String mac = normalizeMac(values.optString("mac", ""));
                    if (!mac.isBlank()) found.put(mac, packet.getAddress().getHostAddress());
                } catch (java.net.SocketTimeoutException ignored) {
                } catch (Exception e) { Log.d(TAG, "Ignoring an unrecognized WiZ discovery packet"); }
            }
        } finally {
            if (multicast != null && multicast.isHeld()) multicast.release();
        }
        return found;
    }

    private static String registrationProbe() {
        // With register=false WiZ uses these fields only as a discovery request.
        return "{\"method\":\"registration\",\"params\":{" +
            "\"phoneMac\":\"AAAAAAAAAAAA\",\"register\":false," +
            "\"phoneIp\":\"1.2.3.4\",\"id\":\"1\"}}";
    }

    private static List<InetAddress> broadcastAddresses() throws Exception {
        Map<String, InetAddress> addresses = new HashMap<>();
        addresses.put("255.255.255.255", InetAddress.getByName("255.255.255.255"));
        Enumeration<NetworkInterface> interfaces = NetworkInterface.getNetworkInterfaces();
        while (interfaces != null && interfaces.hasMoreElements()) {
            NetworkInterface network = interfaces.nextElement();
            if (!network.isUp() || network.isLoopback()) continue;
            network.getInterfaceAddresses().forEach(address -> {
                InetAddress broadcast = address.getBroadcast();
                if (broadcast != null) addresses.put(broadcast.getHostAddress(), broadcast);
            });
        }
        return List.copyOf(addresses.values());
    }

    private static String normalizeMac(String mac) {
        return mac.replace(":", "").replace("-", "").toLowerCase(Locale.ROOT);
    }

    private Device device(String id) {
        Device result = devices.get(id);
        if (result == null) throw new IllegalArgumentException("Unknown WiZ light: " + id);
        return result;
    }

    private static JSONObject request(String ip, String method, JSONObject params) throws Exception {
        JSONObject body = new JSONObject().put("method", method).put("params", params);
        byte[] bytes = body.toString().getBytes(StandardCharsets.UTF_8);
        Exception failure = null;
        for (int attempt = 0; attempt < 2; attempt++) {
            try (DatagramSocket socket = new DatagramSocket()) {
                socket.setSoTimeout(REQUEST_TIMEOUT_MS);
                InetAddress address = InetAddress.getByName(ip);
                socket.send(new DatagramPacket(bytes, bytes.length, address, PORT));
                byte[] buffer = new byte[4096];
                DatagramPacket response = new DatagramPacket(buffer, buffer.length);
                socket.receive(response);
                return new JSONObject(new String(response.getData(), response.getOffset(),
                    response.getLength(), StandardCharsets.UTF_8));
            } catch (Exception e) {
                failure = e;
            }
        }
        throw failure == null ? new java.io.IOException("No reply from WiZ light") : failure;
    }

    private JSONObject request(Device device, String method, JSONObject params) throws Exception {
        JSONObject response = request(device.ip(), method, params);
        if (response.has("error")) {
            offline.add(device.id());
            throw new java.io.IOException("WiZ rejected " + method + " for " + device.mac());
        }
        offline.remove(device.id());
        return response;
    }

    @Override public int read(String id) throws Exception {
        Device device = device(id);
        JSONObject result = request(device, "getPilot", new JSONObject()).optJSONObject("result");
        if (result == null || !result.has("state")) throw new java.io.IOException("WiZ returned no light state");
        levels.put(id, Math.max(1, Math.min(100, result.optInt("dimming", 100))));
        if (!result.optBoolean("state", false)) return OFF;
        if (!result.has("r") || !result.has("g") || !result.has("b")) return WHITE;
        return (result.optInt("r") & 255) << 16 | (result.optInt("g") & 255) << 8 | (result.optInt("b") & 255);
    }

    @Override public int level(String id) { return levels.getOrDefault(id, 0); }

    @Override public boolean dim(String id, int percent) throws Exception {
        Device device = device(id);
        JSONObject params = new JSONObject().put("state", true).put("dimming", Math.max(10, Math.min(100, percent)));
        return accepted(request(device, "setPilot", params));
    }

    @Override public Set<String> apply(List<String> ids, int rgb) {
        Set<String> accepted = new HashSet<>();
        for (String id : ids) {
            try {
                Device device = device(id);
                JSONObject params = new JSONObject().put("state", rgb != OFF);
                if (rgb != OFF) {
                    params.put("dimming", 100);
                    if (device.colorable())
                        params.put("r", rgb >> 16 & 255).put("g", rgb >> 8 & 255).put("b", rgb & 255);
                }
                if (accepted(request(device, "setPilot", params))) accepted.add(id);
            } catch (Exception e) {
                offline.add(id);
                Log.w(TAG, "Could not control WiZ light " + id, e);
            }
        }
        return accepted;
    }

    private static boolean accepted(JSONObject response) {
        JSONObject result = response.optJSONObject("result");
        return result != null && result.optBoolean("success", true);
    }

    @Override public boolean unreachable(String id) { return offline.contains(id); }
    /** Blinks by toggling once; turning a WiZ bulb back on restores its color. */
    @Override public boolean identify(String id) throws Exception {
        Device device = device(id);
        boolean on = read(id) != OFF;
        request(device, "setPilot", new JSONObject().put("state", !on));
        Thread.sleep(700);
        return accepted(request(device, "setPilot", new JSONObject().put("state", on)));
    }
}
