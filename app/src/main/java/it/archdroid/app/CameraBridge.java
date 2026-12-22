package it.archdroid.app;

import android.Manifest;
import android.content.Context;
import android.content.pm.PackageManager;
import android.graphics.ImageFormat;
import android.hardware.camera2.CameraAccessException;
import android.hardware.camera2.CameraCaptureSession;
import android.hardware.camera2.CameraCharacteristics;
import android.hardware.camera2.CameraDevice;
import android.hardware.camera2.CameraManager;
import android.hardware.camera2.CaptureRequest;
import android.hardware.camera2.params.OutputConfiguration;
import android.hardware.camera2.params.SessionConfiguration;
import android.hardware.camera2.params.StreamConfigurationMap;
import android.media.Image;
import android.media.ImageReader;
import android.os.Handler;
import android.os.HandlerThread;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.util.Range;
import android.util.Size;
import android.view.Surface;
import android.view.WindowManager;

import java.io.File;
import java.io.FileDescriptor;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Collections;
import java.util.concurrent.Executor;

/**
 * Webcam for the guest. Android keeps /dev/video* to its camera server, so ArchDroid captures
 * with Camera2 and hands I420 frames to archdroid-camera (guest), which publishes the PipeWire
 * nodes "Fotocamera frontale" / "Fotocamera posteriore" (one bridge and one guest process per
 * Android camera). An Android camera is open only while a Linux program streams from its node:
 * archdroid-camera writes "on"/"off" to {@code camera-<front|back>-state}.
 *
 * Frames: "ADCF" + little-endian u32 size + 1280x720 I420, into the FIFO {@code camera-<front|back>-in}.
 */
final class CameraBridge {
    static final int WIDTH = 1280, HEIGHT = 720, FRAME = WIDTH * HEIGHT * 3 / 2;

    private final Context context;
    private final File fifo, state;
    private final boolean wantFront;
    private final String tag;
    private volatile boolean running, failed;
    private Thread watcher;
    private HandlerThread cameraThread;
    private Handler handler;
    private CameraDevice device;
    private CameraCaptureSession session;
    private ImageReader reader;
    private FileDescriptor out;
    private int rotation; // 0 or 180: applied to the frames
    private final byte[] frame = new byte[8 + FRAME];
    private final byte[] row = new byte[WIDTH * 2];

    CameraBridge(Context context, File runDir, boolean front) {
        this.context = context;
        wantFront = front;
        String id = front ? "front" : "back";
        tag = "camera-" + id;
        fifo = new File(runDir, "camera-" + id + "-in");
        state = new File(runDir, "camera-" + id + "-state");
        ByteBuffer.wrap(frame).order(ByteOrder.LITTLE_ENDIAN).put((byte) 'A').put((byte) 'D').put((byte) 'C').put((byte) 'F').putInt(FRAME);
    }

    synchronized void start() {
        if (running) return;
        running = true;
        watcher = new Thread(this::watch, "archdroid-" + tag + "-state");
        watcher.start();
    }

    synchronized void stop() {
        running = false;
        if (watcher != null) watcher.interrupt();
        watcher = null;
        close();
    }

    private boolean permitted() {
        return context.checkSelfPermission(Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED;
    }

    /** Opens the Android camera while the guest node streams, closes it when it stops. */
    private void watch() {
        boolean open = false;
        while (running) {
            boolean wanted = permitted() && "on".equals(read(state));
            try {
                if (wanted && !open) open = open();
                else if (!wanted && open) { close(); open = false; }
                else if (open && failed) { close(); open = false; } // camera taken away or guest restarted: retry
            } catch (Exception e) {
                Logs.write(context, tag, "error: " + e);
                close();
                open = false;
            }
            try { Thread.sleep(400); } catch (InterruptedException e) { break; }
        }
        close();
    }

    private static String read(File file) {
        try { return new String(java.nio.file.Files.readAllBytes(file.toPath())).trim(); }
        catch (java.io.IOException e) { return ""; }
    }

    private boolean open() throws Exception {
        if (!fifo.exists()) return false;
        failed = false;
        CameraManager manager = context.getSystemService(CameraManager.class);
        String id = null;
        int sensor = 0;
        boolean front = false;
        for (String candidate : manager.getCameraIdList()) {
            CameraCharacteristics c = manager.getCameraCharacteristics(candidate);
            Integer facing = c.get(CameraCharacteristics.LENS_FACING);
            StreamConfigurationMap map = c.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
            if (map == null || !supports(map)) continue;
            boolean isFront = facing != null && facing == CameraCharacteristics.LENS_FACING_FRONT;
            if (isFront != wantFront || id != null) continue; // first camera facing the wanted way
            id = candidate;
            front = isFront;
            Integer o = c.get(CameraCharacteristics.SENSOR_ORIENTATION);
            sensor = o == null ? 0 : o;
        }
        if (id == null) throw new IllegalStateException("no " + (wantFront ? "front" : "back") + " camera offers 1280x720 YUV");
        // Upright picture for the current screen rotation; the guest frame stays 1280x720, so a
        // quarter turn (portrait) is left as is.
        int screen = 90 * context.getSystemService(WindowManager.class).getDefaultDisplay().getRotation();
        int turn = front ? (sensor + screen) % 360 : (sensor - screen + 360) % 360;
        rotation = turn == 180 ? 180 : 0;
        out = Os.open(fifo.getPath(), OsConstants.O_WRONLY, 0);
        cameraThread = new HandlerThread("archdroid-" + tag);
        cameraThread.start();
        handler = new Handler(cameraThread.getLooper());
        reader = ImageReader.newInstance(WIDTH, HEIGHT, ImageFormat.YUV_420_888, 3);
        reader.setOnImageAvailableListener(r -> {
            Image image = r.acquireLatestImage();
            if (image == null) return;
            try { send(image); } finally { image.close(); }
        }, handler);
        Logs.write(context, tag, "opening camera " + id + (front ? " (front)" : "") + ", sensor " + sensor + ", screen " + screen + ", turn " + turn);
        final String cameraId = id;
        Executor executor = handler::post;
        manager.openCamera(cameraId, executor, new CameraDevice.StateCallback() {
            @Override public void onOpened(CameraDevice camera) {
                device = camera;
                try {
                    OutputConfiguration output = new OutputConfiguration(reader.getSurface());
                    camera.createCaptureSession(new SessionConfiguration(SessionConfiguration.SESSION_REGULAR,
                        Collections.singletonList(output), executor, new CameraCaptureSession.StateCallback() {
                            @Override public void onConfigured(CameraCaptureSession s) {
                                session = s;
                                try {
                                    CaptureRequest.Builder request = camera.createCaptureRequest(CameraDevice.TEMPLATE_RECORD);
                                    request.addTarget(reader.getSurface());
                                    request.set(CaptureRequest.CONTROL_AE_TARGET_FPS_RANGE, new Range<>(15, 30));
                                    s.setRepeatingRequest(request.build(), null, handler);
                                    Logs.write(context, tag, "streaming");
                                } catch (CameraAccessException | IllegalStateException e) {
                                    Logs.write(context, tag, "request failed: " + e);
                                }
                            }
                            @Override public void onConfigureFailed(CameraCaptureSession s) {
                                Logs.write(context, tag, "session configuration failed");
                            }
                        }));
                } catch (CameraAccessException e) {
                    Logs.write(context, tag, "session failed: " + e);
                }
            }
            @Override public void onDisconnected(CameraDevice camera) { camera.close(); device = null; failed = true; }
            @Override public void onError(CameraDevice camera, int error) {
                Logs.write(context, tag, "camera error " + error);
                camera.close();
                device = null;
                failed = true;
            }
        });
        return true;
    }

    private static boolean supports(StreamConfigurationMap map) {
        Size[] sizes = map.getOutputSizes(ImageFormat.YUV_420_888);
        if (sizes == null) return false;
        for (Size s : sizes) if (s.getWidth() == WIDTH && s.getHeight() == HEIGHT) return true;
        return false;
    }

    private synchronized void close() {
        try { if (session != null) session.close(); } catch (RuntimeException ignored) { }
        session = null;
        try { if (device != null) device.close(); } catch (RuntimeException ignored) { }
        device = null;
        if (reader != null) reader.close();
        reader = null;
        if (cameraThread != null) cameraThread.quitSafely();
        cameraThread = null;
        handler = null;
        if (out != null) try { Os.close(out); } catch (ErrnoException ignored) { }
        out = null;
    }

    /** YUV_420_888 (any strides) to I420, turned by {@link #rotation}, then into the FIFO. */
    private void send(Image image) {
        Image.Plane[] planes = image.getPlanes();
        int at = 8;
        at = plane(planes[0], WIDTH, HEIGHT, at);
        at = plane(planes[1], WIDTH / 2, HEIGHT / 2, at);
        plane(planes[2], WIDTH / 2, HEIGHT / 2, at);
        FileDescriptor fd = out;
        if (fd == null) return;
        try {
            int done = 0;
            while (done < frame.length) done += Os.write(fd, frame, done, frame.length - done);
        } catch (ErrnoException | java.io.InterruptedIOException e) {
            Logs.write(context, tag, "frame write: " + e.getMessage());
            failed = true; // reopen on the next check
        }
    }

    private int plane(Image.Plane plane, int width, int height, int at) {
        ByteBuffer buffer = plane.getBuffer();
        int rowStride = plane.getRowStride(), pixelStride = plane.getPixelStride();
        boolean turn = rotation == 180;
        for (int y = 0; y < height; y++) {
            int target = at + (turn ? height - 1 - y : y) * width;
            buffer.position(y * rowStride);
            if (pixelStride == 1 && !turn) {
                buffer.get(frame, target, width);
                continue;
            }
            int length = (width - 1) * pixelStride + 1;
            buffer.get(row, 0, length);
            if (turn) for (int x = 0; x < width; x++) frame[target + width - 1 - x] = row[x * pixelStride];
            else for (int x = 0; x < width; x++) frame[target + x] = row[x * pixelStride];
        }
        return at + width * height;
    }
}
