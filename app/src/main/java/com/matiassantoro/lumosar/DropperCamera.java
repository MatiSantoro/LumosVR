package com.matiassantoro.lumosar;

import android.app.Activity;
import android.content.pm.PackageManager;
import android.graphics.ImageFormat;
import android.hardware.camera2.*;
import android.media.Image;
import android.media.ImageReader;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.SystemClock;
import android.util.Log;
import android.util.Size;
import java.util.List;

/** A new instance per pinch. All Camera2 state lives on the camera thread. */
final class DropperCamera {
    // Horizon OS needs both to open a passthrough camera.
    private static final String[] PERMISSIONS = {
        android.Manifest.permission.CAMERA, "horizonos.permission.HEADSET_CAMERA"};
    static final int REQUEST = 81;
    private static final CameraCharacteristics.Key<Integer> SOURCE =
        new CameraCharacteristics.Key<>("com.meta.extra_metadata.camera_source", Integer.class);
    private static final CameraCharacteristics.Key<Integer> POSITION =
        new CameraCharacteristics.Key<>("com.meta.extra_metadata.position", Integer.class);
    private final Handler worker;
    private final MainActivity app;
    private CameraDevice device;
    private CameraCaptureSession stream;
    private ImageReader reader;
    private volatile boolean stopped;
    private volatile int[] sample;
    private volatile long captured;
    private long started;
    private boolean described;

    DropperCamera(MainActivity app, Handler worker) {
        this.app = app;
        this.worker = worker;
    }

    void start() {
        if (java.util.Arrays.stream(PERMISSIONS)
                .anyMatch(p -> app.checkSelfPermission(p) != PackageManager.PERMISSION_GRANTED)) {
            app.runOnUiThread(() -> {
                if (!stopped && !app.isFinishing()) app.requestPermissions(PERMISSIONS, REQUEST);
            });
            return;
        }
        worker.post(this::open);
        worker.postDelayed(() -> { if (!stopped && sample == null) fail(); }, 4000);
    }

    int[] latest() {
        return !stopped && SystemClock.elapsedRealtime() - captured <= 250 ? sample : null;
    }

    void stop() {
        stopped = true;
        sample = null;
        worker.post(this::release);
    }

    private void release() {
        if (stream != null) stream.close();
        if (device != null) device.close();
        if (reader != null) reader.close();
        stream = null;
        device = null;
        reader = null;
    }

    private void fail() {
        if (stopped) return;
        stopped = true;
        release();
        app.toolNotice("No pude abrir la cámara del visor. Soltá y volvé a intentar.");
    }

    @android.annotation.SuppressLint("MissingPermission")
    private void open() {
        if (stopped) return;
        try {
            CameraManager manager = app.getSystemService(CameraManager.class);
            for (String id : manager.getCameraIdList()) {
                CameraCharacteristics c = manager.getCameraCharacteristics(id);
                if (!Integer.valueOf(0).equals(c.get(SOURCE)) || !Integer.valueOf(0).equals(c.get(POSITION))) continue;
                Size best = null;
                for (Size s : c.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP)
                        .getOutputSizes(ImageFormat.YUV_420_888)) {
                    if (s.getWidth() < 320 || s.getHeight() < 240) continue;
                    if (best == null || Math.abs(s.getWidth() - 1280) < Math.abs(best.getWidth() - 1280)) best = s;
                }
                if (best == null) break;
                reader = ImageReader.newInstance(best.getWidth(), best.getHeight(), ImageFormat.YUV_420_888, 3);
                reader.setOnImageAvailableListener(this::image, worker);
                manager.openCamera(id, new CameraDevice.StateCallback() {
                    public void onOpened(CameraDevice camera) {
                        if (stopped) { camera.close(); return; }
                        device = camera;
                        try {
                            camera.createCaptureSession(List.of(reader.getSurface()), session, worker);
                        } catch (Exception e) { fail(); }
                    }
                    public void onDisconnected(CameraDevice camera) { camera.close(); fail(); }
                    public void onError(CameraDevice camera, int error) { camera.close(); fail(); }
                }, worker);
                return;
            }
        } catch (Exception e) { Log.w("Lumos AR", "Camera unavailable", e); }
        fail();
    }

    private final CameraCaptureSession.StateCallback session = new CameraCaptureSession.StateCallback() {
        public void onConfigured(CameraCaptureSession s) {
            if (stopped) { s.close(); return; }
            stream = s;
            try {
                CaptureRequest.Builder request = device.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW);
                request.addTarget(reader.getSurface());
                started = SystemClock.elapsedRealtime();
                s.setRepeatingRequest(request.build(), null, worker);
            } catch (Exception e) { fail(); }
        }
        public void onConfigureFailed(CameraCaptureSession s) { s.close(); fail(); }
    };

    private static ColorSample.Plane plane(Image.Plane p) {
        return new ColorSample.Plane(p.getBuffer(), p.getRowStride(), p.getPixelStride());
    }

    private void image(ImageReader source) {
        if (stopped) return;
        try (Image frame = source.acquireLatestImage()) {
            long now = SystemClock.elapsedRealtime();
            if (frame == null || now - started < 180 || now - captured < 50) return;
            Image.Plane[] p = frame.getPlanes();
            sample = ColorSample.loupe(plane(p[0]), plane(p[1]), plane(p[2]), frame.getWidth(), frame.getHeight());
            captured = now;
            if (!described) {
                described = true;
                // Luma below 16 or above 235 means full range, which ColorSample would clip.
                int low = 255, high = 0;
                ColorSample.Plane luma = plane(p[0]);
                for (int y = 0; y < frame.getHeight(); y += 4)
                    for (int x = 0; x < frame.getWidth(); x += 4) {
                        int value = luma.at(x, y);
                        low = Math.min(low, value);
                        high = Math.max(high, value);
                    }
                Log.i("LumosCamera", frame.getWidth() + "x" + frame.getHeight() + " luma " + low + ".." + high);
            }
        } catch (RuntimeException e) { fail(); }
    }
}
