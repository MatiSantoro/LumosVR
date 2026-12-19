package com.matiassantoro.lumosar;

import android.Manifest;
import android.content.pm.PackageManager;
import android.media.AudioFormat;
import android.media.AudioRecord;
import android.media.MediaRecorder;
import android.os.Process;
import android.os.SystemClock;
import android.util.Log;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.concurrent.*;

/** One local utterance at a time. Only the last confirmed scene is retained in memory. */
final class SceneVoice {
    static final int REQUEST = 82;
    private static final int RATE = 16000;
    private static final String WHISPER = "ggml-small-q5_1.bin";
    private static final String QWEN = "Qwen3-1.7B-Q4_K_M.gguf";
    private static native long createJob();
    private static native void cancelJob(long ptr);
    private static native void freeJob(long ptr);
    private static native byte[] decode(long ptr, String path, short[] audio, int length);
    private static native String interpret(long ptr, String path, String text, String previous);

    private final MainActivity app;
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private volatile int generation;
    private int status; // 0 idle, 1 preparing, 2 listening, 3 ready, 4 transcribing, 5 planning
    private long job;
    private String transcript, proposal, previousText = "", previousReply = "";
    private boolean cloud;
    private int[] preview, previous;
    private boolean closed;
    SceneVoice(MainActivity activity) { app = activity; }

    synchronized int control(int action) {
        if (closed) return 0;
        if (action < 0) {
            if (action == -2 && preview != null) {
                previous = preview;
                previousText = transcript;
                previousReply = cloud ? proposal : "";
            }
            if (job != 0) cancelJob(job);
            preview = null;
            transcript = proposal = null;
            generation++;
            status = 0;
        } else if (action == 1 && status == 0 && !app.isFinishing()) {
            if (app.checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
                app.runOnUiThread(() -> {
                    if (!app.isFinishing()) app.requestPermissions(new String[]{Manifest.permission.RECORD_AUDIO}, REQUEST);
                });
                return 0;
            }
            status = 1;
            int ticket = ++generation;
            String prior = previousText, priorReply = previousReply;
            worker.execute(() -> listen(ticket, prior, priorReply));
        }
        return status;
    }

    synchronized void close() {
        control(-1);
        closed = true;
        worker.shutdown();
    }

    // llama.cpp needs a regular file for mmap. Publish only fully copied models.
    private File prepare(String name, int ticket) throws IOException {
        File dir = new File(app.getNoBackupFilesDir(), "models-v1");
        if (!dir.isDirectory() && !dir.mkdirs()) throw new IOException("Cannot create model directory");
        File out = new File(dir, name);
        long expected;
        try (var asset = app.getAssets().openFd(name)) { expected = asset.getLength(); }
        if (out.length() == expected && expected > 0) return out;
        File tmp = File.createTempFile("loading", ".part", dir);
        try {
            try (InputStream in = app.getAssets().open(name); OutputStream sink = new FileOutputStream(tmp)) {
                byte[] buf = new byte[1024*1024];
                for (int n; (n = in.read(buf)) >= 0;) {
                    if (ticket != generation) throw new InterruptedIOException();
                    sink.write(buf,0,n);
                }
            }
            if (tmp.length() != expected) throw new IOException("Incomplete model");
            Files.move(tmp.toPath(), out.toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
            return out;
        } finally {
            Files.deleteIfExists(tmp.toPath());
        }
    }

    @android.annotation.SuppressLint("MissingPermission")
    private int capture(short[] samples, int ticket) throws IOException {
        int min = AudioRecord.getMinBufferSize(RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT);
        AudioRecord audio = new AudioRecord(MediaRecorder.AudioSource.VOICE_RECOGNITION, RATE,
            AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT, Math.max(16384, 2*min));
        try {
            if (ticket != generation) return 0;
            audio.startRecording();
            if (audio.getRecordingState() != AudioRecord.RECORDSTATE_RECORDING) throw new IOException("Mic");
            if (!phase(ticket,2)) return 0;
            int total = 0, lastSpeech = 0, voiced = 0;
            long until = SystemClock.elapsedRealtime() + 10000;
            while (ticket == generation && total < samples.length && SystemClock.elapsedRealtime() < until) {
                int n = audio.read(samples, total, Math.min(800, samples.length-total));
                if (n <= 0) throw new IOException("Audio input failed");
                double power = 0;
                for (int i = total; i < total+n; i++) power += (double)samples[i]*samples[i];
                total += n;
                if (power > n*130.0*130.0) {
                    lastSpeech = total;
                    voiced += n;
                }
                if (voiced >= RATE/6 && total-lastSpeech >= RATE*9/10) break;
            }
            return voiced < RATE/6 ? 0 : total;
        } finally {
            audio.release();
        }
    }

    private synchronized boolean phase(int ticket, int state) {
        if (generation != ticket) return false;
        status = state;
        return true;
    }

    private void listen(int ticket, String prior, String priorReply) {
        Process.setThreadPriority(Process.THREAD_PRIORITY_BACKGROUND);
        long ptr = 0;
        String problem = "No pude preparar la voz. Revisá que haya 1,6 GB libres.";
        try {
            File whisper = prepare(WHISPER,ticket);
            // With a Bedrock key the colors come from the cloud; otherwise from the bundled model.
            String key = BedrockClient.key(app);
            if (key == null && !java.util.Arrays.asList(app.getAssets().list("")).contains(QWEN)) {
                problem = "Este APK no trae el modelo local. Cargá una API key de Bedrock con set-bedrock-key.sh.";
                return;
            }
            File qwen = key == null ? prepare(QWEN,ticket) : null;
            problem = "No pude iniciar la voz. Revisá el permiso del micrófono.";
            short[] pcm = new short[RATE*9];
            int n = capture(pcm,ticket);
            problem = "No escuché el pedido. Acercate al micrófono y probá otra vez.";
            if (n == 0 || !phase(ticket,4)) return;
            synchronized (this) {
                if (ticket != generation) return;
                ptr = job = createJob();
            }
            long start = SystemClock.elapsedRealtime();
            byte[] words = decode(ptr, whisper.getPath(), pcm, n);
            java.util.Arrays.fill(pcm, (short)0);
            if (words == null || words.length == 0 || !phase(ticket,5)) return;
            String text = new String(words, StandardCharsets.UTF_8).trim();
            problem = "No entendí el ambiente. Probá con otra descripción.";
            long decoded = SystemClock.elapsedRealtime();
            String plan;
            if (key == null) plan = interpret(ptr, qwen.getPath(), text, prior);
            else {
                problem = "No pude consultar a Ergo. Revisá internet y la clave de Bedrock.";
                plan = BedrockClient.colors(key, text, prior, priorReply);
            }
            Log.i("LumosVoice", "Whisper ms=" + (decoded-start) +
                " plan ms=" + (SystemClock.elapsedRealtime()-decoded));
            if (!(key == null ? SceneComposer.valid(plan) : SceneComposer.validCloud(plan))) return;
            synchronized (this) {
                if (ticket != generation) return;
                transcript = text;
                proposal = plan;
                cloud = key != null;
                status = 3;
            }
        } catch (Exception | LinkageError e) {
            Log.w("LumosVoice","Local voice failed: " + e.getClass().getSimpleName());
        } finally {
            synchronized (this) {
                if (ptr != 0) { job = 0; freeJob(ptr); }
                if (ticket == generation && status != 3) {
                    status = 0;
                    app.toolNotice(problem);
                }
            }
        }
    }

    synchronized int[] compose(int[] order, Home home) {
        if (status != 3 || home.lamps == null) return null;
        String[] names = new String[order.length];
        int[] last = previous == null ? null : new int[order.length];
        for (int i = 0; i < order.length; i++) {
            int index = order[i];
            names[i] = home.lamps[index].light.name();
            if (last != null && index < previous.length) last[i] = previous[index];
        }
        int[] colors = cloud ? SceneComposer.composeCloud(transcript, proposal, names, last)
                             : SceneComposer.compose(transcript, proposal, names, last);
        if (colors == null) {
            app.toolNotice("Pedido cancelado o sin luces disponibles en esa zona.");
            return null;
        }
        preview = new int[home.lamps.length];
        for (int i = 0; i < order.length; i++) preview[order[i]] = colors[i];
        return preview;
    }
}
