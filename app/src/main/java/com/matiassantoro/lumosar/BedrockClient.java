package com.matiassantoro.lumosar;

import android.content.Context;
import android.content.SharedPreferences;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Base64;
import android.util.Log;
import java.io.*;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.KeyStore;
import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;
import org.json.JSONArray;
import org.json.JSONObject;

/** Asks Amazon Ergo on Bedrock for the colors of a spoken ambience. */
final class BedrockClient {
    private static final String ENDPOINT =
        "https://bedrock-runtime.us-east-1.amazonaws.com/model/us.amazon.ergo-1.0/converse";
    private static final String ALIAS = "lumos-bedrock", PREFS = "bedrock", SAVED = "key";
    /** set-bedrock-key.sh drops the key here; it is encrypted and deleted on first use. */
    private static final String INCOMING = "bedrock.key";
    private static final String SYSTEM =
        "You design RGB room lighting. The user asks in Spanish. Recall the real signature colors of what "
        + "they mention, then reply with JSON only: {\"colors\":[\"#RRGGBB\",\"#RRGGBB\",\"#RRGGBB\"],"
        + "\"level\":20-100}. Order the colors by importance: a room may have only two lamps, so the first two must be the most "
        + "recognizable pair and clearly different. Use saturated LED colors. "
        + "Lamps cannot show black, gray or brown: render silver as cool white. When a previous request "
        + "is given and the new one adjusts it, change the previous colors.";

    static String key(Context app) {
        SharedPreferences prefs = app.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        try {
            File incoming = new File(app.getFilesDir(), INCOMING);
            if (incoming.isFile()) {
                String key = new String(Files.readAllBytes(incoming.toPath()), StandardCharsets.UTF_8).trim();
                if (!key.isEmpty()) {
                    Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
                    cipher.init(Cipher.ENCRYPT_MODE, secret());
                    String sealed = Base64.encodeToString(cipher.getIV(), Base64.NO_WRAP) + ":"
                        + Base64.encodeToString(cipher.doFinal(key.getBytes(StandardCharsets.UTF_8)), Base64.NO_WRAP);
                    if (!prefs.edit().putString(SAVED, sealed).commit()) return key;
                }
                Files.delete(incoming.toPath());
            }
            String[] sealed = prefs.getString(SAVED, "").split(":");
            if (sealed.length != 2) return null;
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.DECRYPT_MODE, secret(),
                new GCMParameterSpec(128, Base64.decode(sealed[0], Base64.NO_WRAP)));
            return new String(cipher.doFinal(Base64.decode(sealed[1], Base64.NO_WRAP)), StandardCharsets.UTF_8);
        } catch (Exception e) {
            Log.w("LumosVoice", "Bedrock key unavailable: " + e.getClass().getSimpleName());
            return null;
        }
    }

    private static SecretKey secret() throws Exception {
        KeyStore store = KeyStore.getInstance("AndroidKeyStore");
        store.load(null);
        if (store.containsAlias(ALIAS)) return (SecretKey) store.getKey(ALIAS, null);
        KeyGenerator generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore");
        generator.init(new KeyGenParameterSpec.Builder(ALIAS,
                KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
            .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
            .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE).build());
        return generator.generateKey();
    }

    private static JSONArray text(String value) throws Exception {
        return new JSONArray().put(new JSONObject().put("text", value));
    }

    static String colors(String key, String request, String previous, String previousReply) throws Exception {
        String ask = previousReply.isEmpty() ? request
            : "Previous request: " + previous + "\nPrevious answer: " + previousReply + "\nNew request: " + request;
        JSONObject body = new JSONObject()
            .put("system", text(SYSTEM))
            .put("messages", new JSONArray().put(new JSONObject().put("role", "user").put("content", text(ask))))
            // Ergo reasons before answering, and that counts against the limit.
            .put("inferenceConfig", new JSONObject().put("maxTokens", 2000));
        HttpURLConnection http = (HttpURLConnection) new URL(ENDPOINT).openConnection();
        try {
            http.setConnectTimeout(8000);
            http.setReadTimeout(25000);
            http.setRequestMethod("POST");
            http.setRequestProperty("Authorization", "Bearer " + key);
            http.setRequestProperty("Content-Type", "application/json");
            http.setDoOutput(true);
            try (OutputStream out = http.getOutputStream()) {
                out.write(body.toString().getBytes(StandardCharsets.UTF_8));
            }
            int status = http.getResponseCode();
            if (status != 200) throw new IOException("Bedrock HTTP " + status);
            JSONArray content;
            try (InputStream in = http.getInputStream()) {
                content = new JSONObject(new String(in.readAllBytes(), StandardCharsets.UTF_8))
                    .getJSONObject("output").getJSONObject("message").getJSONArray("content");
            }
            StringBuilder reply = new StringBuilder();
            for (int i = 0; i < content.length(); i++) reply.append(content.getJSONObject(i).optString("text"));
            return reply.toString();
        } catch (IOException e) {
            Log.w("LumosVoice", String.valueOf(e.getMessage()));
            throw e;
        } finally {
            http.disconnect();
        }
    }
}
