package com.matiassantoro.lumosar;

import java.util.List;
import java.util.Set;
import java.util.function.Consumer;

/** Calls can run at the same time on different background threads. */
public interface LightProvider {
    int UNKNOWN = -1, OFF = 0, WHITE = 0xffda99;

    /** Name shown in connection and error messages. */
    default String displayName() { return "proveedor de luces"; }

    /** User-facing hint when discovery returns no devices. */
    default String discoveryErrorMessage() {
        return "No se encontraron luces de " + displayName() + ". Revisá la conexión de red.";
    }

    /** Keep each ID stable so the app can restore the light's position. */
    record Light(String id, String name, boolean colorable) {}

    List<Light> discover() throws Exception;

    /** Return UNKNOWN, OFF or a positive RGB value. Use WHITE for an on/off light that is on. */
    int read(String id) throws Exception;

    /** Use 0 for off and a positive RGB value for on. Set the color if supported.
     * Return only the IDs that the provider confirmed. Home checks each light again. */
    Set<String> apply(List<String> ids, int rgb) throws Exception;

    /** Cached level from the last read. Zero means no usable dimmer. */
    default int level(String id) { return 0; }
    default boolean dim(String id, int percent) throws Exception { return false; }

    /** Request a temporary identification pulse, preserving light settings. */
    default boolean identify(String id) throws Exception { return false; }

    /** A reported delivery error takes priority over a cached color. */
    default boolean unreachable(String id) { return false; }

    /** Optional long-lived state event stream; providers without push support may leave this empty. */
    default void observe(Consumer<String> changedResource) throws Exception {}
}
