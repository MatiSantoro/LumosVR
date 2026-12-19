package com.matiassantoro.lumosar;

import android.util.Log;

import java.util.ArrayList;
import java.util.List;
import java.util.Set;
import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import static com.matiassantoro.lumosar.LightProvider.*;

final class Home implements AutoCloseable {
    static final int PENDING = -2;

    static final class Lamp {
        final Light light;
        int state = UNKNOWN;
        long seen;
        boolean pending, dimming;
        int requestedLevel;
        int sourceColor = UNKNOWN;

        Lamp(Light light) { this.light = light; }
    }

    private final LightProvider provider;
    private final ScheduledExecutorService io = Executors.newScheduledThreadPool(3);
    private final AtomicBoolean observing = new AtomicBoolean();
    private volatile Thread observer;
    volatile Lamp[] lamps;
    volatile boolean active;
    private volatile long lastFrame;
    private volatile boolean unavailable;
    private volatile String warningMessage = "";
    private volatile int identifying = -1;

    Home(LightProvider provider) {
        this.provider = provider;
        io.execute(this::discover);
    }

    public void close() {
        io.shutdownNow();
        Thread listening = observer;
        if (listening != null) listening.interrupt();
    }

    void identify(int i) {
        identifying = i;
        if (i < 0 || !active || io.isShutdown()) return;
        Light light = lamps[i].light;
        io.execute(() -> {
            if (identifying != i || !active) return;
            try {
                if (provider.identify(light.id())) return;
            } catch (Exception e) {
                Log.e("LumosHue", "Identification failed for " + light.name(), e);
            }
        });
    }

    private static long now() { return TimeUnit.NANOSECONDS.toMillis(System.nanoTime()); }

    private void discover() {
        List<Light> found;
        try {
            found = provider.discover();
            if (found.isEmpty()) throw new IllegalStateException("No lights");
        } catch (Exception e) {
            Log.e("LumosLights", "Could not discover lights from " + provider.displayName(), e);
            unavailable = true;
            warningMessage = provider.discoveryErrorMessage();
            if (!io.isShutdown()) io.schedule(this::discover, 8, TimeUnit.SECONDS);
            return;
        }
        Lamp[] result = new Lamp[found.size()];
        for (int i = 0; i < result.length; i++) {
            Lamp lamp = new Lamp(found.get(i));
            result[i] = lamp;
            io.scheduleWithFixedDelay(() -> poll(lamp), i * 180L, 6500, TimeUnit.MILLISECONDS);
        }
        lamps = result;
        unavailable = false;
        warningMessage = "";
        Log.i("LumosLights", "Loaded " + result.length + " lights from " + provider.displayName());
        if(observing.compareAndSet(false,true)){
            observer = new Thread(()->{
            try { provider.observe(id->{
                Lamp[] snapshot=lamps;
                if(snapshot==null)return;
                for(Lamp lamp:snapshot)if(lamp.light.id().equals(id)&&!io.isShutdown())io.execute(()->poll(lamp));
            }); } catch(Exception ignored) { /* Polling continues as the recovery path. */ }
            }, "lights-observer");
            observer.setDaemon(true);
            observer.start();
        }
    }

    private void poll(Lamp lamp) {
        long before;
        synchronized (this) {
            if (lamp.pending || (lamp.seen != 0 && (!active || now() - lastFrame >= 8000))) return;
            before = lamp.seen;
        }
        int state;
        try {
            state = provider.read(lamp.light.id());
        } catch (Exception e) {
            state = UNKNOWN;
        }
        synchronized (this) {
            // Ignore stale reads that overlap a command.
            if (!lamp.pending && before == lamp.seen) {
                if (lamp.seen == 0 || (lamp.state == UNKNOWN) != (state == UNKNOWN))
                    Log.i("LumosHue", lamp.light.name() + " reachable=" + !provider.unreachable(lamp.light.id())
                        + " stateKnown=" + (state != UNKNOWN));
                lamp.state = state;
                lamp.seen = now();
            }
        }
    }

    synchronized int level(int i) {
        Lamp lamp = lamps[i];
        return lamp.dimming ? lamp.requestedLevel : provider.level(lamp.light.id());
    }

    // Keep one in-flight request and only the most recent hand position per lamp.
    synchronized void dim(int i, int percent) {
        Lamp lamp = lamps[i];
        if (!active || io.isShutdown() || state(i) <= OFF || level(i) <= 0 || percent < 1 || percent > 100) return;
        lamp.requestedLevel = percent;
        if (!lamp.dimming) {
            lamp.dimming = true;
            io.execute(() -> sendLevel(lamp));
        }
    }

    private void sendLevel(Lamp lamp) {
        int target;
        synchronized (this) {
            if (!active || lamp.pending || io.isShutdown()) {
                lamp.dimming = false;
                return;
            }
            target = lamp.requestedLevel;
        }
        boolean accepted = false;
        try {
            accepted = provider.dim(lamp.light.id(), target);
        } catch (Exception e) { Log.w("LumosHue", "Dimmer unavailable"); }
        synchronized (this) {
            if (accepted && active && !lamp.pending && !io.isShutdown() && target != lamp.requestedLevel) {
                io.schedule(() -> sendLevel(lamp), 110, TimeUnit.MILLISECONDS);
                return;
            }
            lamp.dimming = false;
            if (!accepted) Log.w("LumosHue", "Could not dim " + lamp.light.name());
            if (!io.isShutdown()) io.schedule(() -> poll(lamp), 300, TimeUnit.MILLISECONDS);
        }
    }

    synchronized int state(int i) {
        Lamp lamp = lamps[i];
        if (lamp.pending) return PENDING;
        return now() - lamp.seen < 16000 ? lamp.state : UNKNOWN;
    }

    // Only release a color after Hue reports that this particular light is off.
    synchronized int pullResult(int i) {
        if (!active) return UNKNOWN;
        Lamp lamp = lamps[i];
        if (lamp.pending) return PENDING;
        return lamp.state == OFF ? lamp.sourceColor : UNKNOWN;
    }

    synchronized boolean pull(int i) {
        Lamp lamp = lamps[i];
        if (!active || lamp.pending || state(i) <= OFF) return false;
        lamp.pending = true;
        lamp.sourceColor = UNKNOWN;
        io.execute(() -> {
            int color = UNKNOWN;
            try {
                color = provider.read(lamp.light.id());
            } catch (Exception e) {
                Log.e("LumosHue", "Could not sample " + lamp.light.name(), e);
            }
            synchronized (this) {
                if (color <= OFF || provider.unreachable(lamp.light.id()) || !active || io.isShutdown()) {
                    lamp.state = color == OFF ? OFF : UNKNOWN;
                    lamp.seen = now();
                    lamp.pending = false;
                    return;
                }
                lamp.sourceColor = color;
            }
            send(List.of(lamp), OFF);
        });
        return true;
    }

    synchronized void change(int[] indices, int rgb) {
        if (!active) {
            Log.w("LumosHue", "Ignored light command because the app is inactive");
            return;
        }
        List<Lamp> group = new ArrayList<>();
        for (int i : indices) {
            Lamp lamp = lamps[i];
            if (lamp.pending || (rgb == OFF && lamp.state == OFF)) continue;
            lamp.pending = true;
            lamp.sourceColor = UNKNOWN;
            group.add(lamp);
        }
        Log.i("LumosHue", "Sending rgb=" + rgb + " to " + group.size() + " selected bulbs");
        if (!group.isEmpty()) {
            io.execute(() -> send(group, rgb));
        }
    }

    private void send(List<Lamp> group, int rgb) {
        List<String> ids = new ArrayList<>();
        for (Lamp lamp : group) ids.add(lamp.light.id());
        Set<String> accepted;
        try {
            accepted = provider.apply(ids, rgb);
        } catch (Exception e) {
            Log.e("LumosHue", "Light provider command failed", e);
            accepted = java.util.Collections.emptySet(); // Check the light state even if the reply was lost.
        }
        Log.i("LumosHue", "Provider accepted " + accepted.size() + "/" + ids.size() + " bulb commands");
        for (Lamp lamp : group) {
            boolean ok = accepted.contains(lamp.light.id());
            if (!io.isShutdown()) io.execute(() -> verify(lamp, rgb, ok));
        }
    }

    static boolean matches(Light light, int actual, int wanted) {
        if (actual < 0 || (actual == OFF) != (wanted == OFF)) return false;
        if (wanted == OFF || !light.colorable()) return true;
        for (int shift = 0; shift <= 16; shift += 8)
            if (Math.abs(((actual >> shift) & 255) - ((wanted >> shift) & 255)) > 42) return false;
        return true;
    }

    private void verify(Lamp lamp, int rgb, boolean accepted) {
        int actual = UNKNOWN;
        try {
            for (int n = 1; n <= 3; n++) {
                Thread.sleep(350L * n);
                actual = provider.read(lamp.light.id());
                if (provider.unreachable(lamp.light.id()) || matches(lamp.light, actual, rgb)) break;
            }
        } catch (Exception e) {
            Log.e("LumosHue", "Could not verify bulb " + lamp.light.name(), e);
            actual = UNKNOWN;
        }
        synchronized (this) {
            boolean unreachable = provider.unreachable(lamp.light.id());
            lamp.state = unreachable ? UNKNOWN : actual;
            lamp.seen = now();
            if (unreachable || !matches(lamp.light, actual, rgb)) {
                Log.w("LumosHue", "Not confirmed: " + lamp.light.name() + " unreachable=" + unreachable
                    + " accepted=" + accepted + " actual=" + actual + " wanted=" + rgb);
            } else if (!accepted) {
                Log.w("LumosHue", "Bridge reported a communication issue, but " + lamp.light.name() + " now matches the requested color.");
            }
            lamp.pending = false;
        }
    }

    int notice() {
        lastFrame = now();
        return unavailable ? 2 : 0;
    }

    String noticeMessage() {
        return unavailable ? warningMessage : "";
    }
}
