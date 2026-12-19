package com.matiassantoro.lumosar;

import java.util.Arrays;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ConcurrentHashMap;

final class DemoLights implements LightProvider {
    @Override public String displayName() { return "demo"; }
    private final List<Light> lights = Arrays.asList(
        new Light("demo.floor", "Floor lamp", true),
        new Light("demo.desk", "Desk lamp", true),
        new Light("demo.string", "String lights", false)
    );
    private final Map<String, Integer> states = new ConcurrentHashMap<>();

    private final Map<String, Integer> levels = new ConcurrentHashMap<>();
    public int level(String id) { return levels.getOrDefault(id, 100); }
    public boolean dim(String id, int percent) {
        if (read(id) <= OFF) return false;
        levels.put(id, percent);
        return true;
    }

    DemoLights() {
        states.put("demo.floor", 0xff5211);
        states.put("demo.desk", OFF);
        states.put("demo.string", WHITE);
    }

    public List<Light> discover() { return lights; }

    public int read(String id) { return states.getOrDefault(id, UNKNOWN); }

    public Set<String> apply(List<String> ids, int rgb) throws InterruptedException {
        Thread.sleep(360); // Simulate the delay before a light responds.
        Set<String> accepted = new HashSet<>();
        for (Light light : lights) {
            if (!ids.contains(light.id())) continue;
            states.put(light.id(), rgb != OFF && !light.colorable() ? WHITE : rgb);
            accepted.add(light.id());
        }
        return accepted;
    }
}
