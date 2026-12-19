package com.matiassantoro.lumosar;

import java.util.List;
import java.util.function.Consumer;

/** Built-in connection flows. Add a provider here to expose its setup in the launcher. */
final class LightProviderRegistry {
    record Entry(String id, String title, String description, Consumer<ProviderActivity> connect) {
        void start(ProviderActivity activity) { connect.accept(activity); }
    }

    private static final List<Entry> ENTRIES = List.of(
        new Entry("hue", "Philips Hue", "Bridge conectado al router por Ethernet", ProviderActivity::connectHue),
        new Entry("wiz", "WiZ", "Bombitas Wi-Fi, sin Bridge", ProviderActivity::connectWiz),
        new Entry("demo", "Modo demo", "Luces simuladas para probar los gestos", ProviderActivity::connectDemo)
    );

    static List<Entry> entries() { return ENTRIES; }

    static int indexOf(String id) {
        for (int i = 0; i < ENTRIES.size(); ++i)
            if (ENTRIES.get(i).id().equals(id)) return i;
        return 0;
    }

    private LightProviderRegistry() {}
}
