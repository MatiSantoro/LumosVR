package com.matiassantoro.lumosar;

import java.util.Locale;

/** WiZ naming and capability rules, kept free of Android so they can be tested. */
final class WizRules {
    static boolean colorable(String model) {
        return model.toUpperCase(Locale.ROOT).contains("RGB");
    }

    /** WiZ does not share the names set in its app, so the headset keeps its own. */
    static String name(String mac, String model, String custom) {
        if (custom != null && !custom.isBlank()) return custom.trim();
        String suffix = mac.substring(Math.max(0, mac.length() - 4)).toUpperCase(Locale.ROOT);
        return model.isBlank() ? "WiZ " + suffix : "WiZ " + suffix + " · " + model;
    }
}
