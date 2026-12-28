package it.archdroid.app;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.net.LocalSocket;
import android.net.LocalSocketAddress;
import android.text.InputType;
import android.view.InputDevice;
import android.view.KeyCharacterMap;
import android.view.HapticFeedbackConstants;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;
import android.widget.ImageView;
import java.io.BufferedReader;
import java.io.File;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.io.RandomAccessFile;
import java.nio.MappedByteBuffer;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.util.Locale;
import java.util.concurrent.LinkedBlockingQueue;

/**
 * Shows the Plasma desktop rendered by the guest's kwin_wayland and composed by
 * archdroid-display (assets/guest/archdroid-display.c), and forwards input to it.
 * Frames arrive as "frame SEQ W H FILE": FILE is a tightly packed opaque RGBA
 * image next to the socket, read here and acknowledged with "ack SEQ".
 */
final class DisplayView extends SurfaceView implements SurfaceHolder.Callback {
    interface Listener {
        void firstFrame();
        /** The desktop scale changed in the guest (e.g. Plasma's display settings). */
        void scaleChanged(String scale);
        /** Four-finger tap. */
        void toggleTouchpad();
    }

    private final File socketFile;
    private final Listener listener;
    private final LinkedBlockingQueue<String> outbox = new LinkedBlockingQueue<>();
    private volatile boolean active;
    private volatile int width, height;
    private Thread worker;
    private LocalSocket socket;
    private boolean shownFirst;
    private int mouseButtons;
    /** The desktop's pointer, drawn above it while the touchpad moves it (added to the layout by the activity). */
    final ImageView cursor;
    private float pointerX = -1, pointerY = -1, hotX, hotY;
    private boolean cursorHidden; // by the guest: games, typing

    DisplayView(Context context, File socketFile, Listener listener) {
        super(context);
        this.socketFile = socketFile;
        this.listener = listener;
        getHolder().addCallback(this);
        cursor = new ImageView(context);
        cursor.setVisibility(GONE);
        cursor.setImageBitmap(arrow(getResources().getDisplayMetrics().density));
        setFocusable(true);
        setFocusableInTouchMode(true);
        setBackgroundColor(Color.TRANSPARENT);
        setKeepScreenOn(true);
    }

    private void send(String line) { if (active) outbox.offer(line + "\n"); }

    // ---- surface lifecycle / connection ----------------------------------

    @Override public void surfaceCreated(SurfaceHolder holder) { }

    @Override public synchronized void surfaceChanged(SurfaceHolder holder, int format, int w, int h) {
        width = w;
        height = h;
        if (!active) {
            active = true;
            worker = new Thread(this::run, "archdroid-display");
            worker.start();
        }
        send("size " + w + " " + h);
    }

    @Override public void surfaceDestroyed(SurfaceHolder holder) {
        Thread thread;
        synchronized (this) {
            active = false;
            sticky.clear(); // archdroid-display releases what the app held
            closeSocket();
            thread = worker;
            worker = null;
        }
        if (thread != null) {
            // the worker may be drawing: Surface must stay valid until it stops
            thread.interrupt();
            try { thread.join(2000); } catch (InterruptedException ignored) { Thread.currentThread().interrupt(); }
        }
    }

    private synchronized void closeSocket() {
        if (socket != null) {
            try { socket.shutdownInput(); } catch (IOException ignored) { }
            try { socket.close(); } catch (IOException ignored) { }
            socket = null;
        }
    }

    /** Connects (retrying until the session creates the socket), then renders frames until detached. */
    private void run() {
        while (active) {
            LocalSocket local = new LocalSocket();
            try {
                local.connect(new LocalSocketAddress(socketFile.getPath(), LocalSocketAddress.Namespace.FILESYSTEM));
            } catch (IOException notYet) {
                try { local.close(); } catch (IOException ignored) { }
                try { Thread.sleep(500); } catch (InterruptedException stop) { return; }
                continue;
            }
            synchronized (this) {
                if (!active) { try { local.close(); } catch (IOException ignored) { } return; }
                socket = local;
            }
            Logs.write(getContext(), "display", "connected to " + socketFile);
            outbox.clear();
            outbox.offer("size " + width + " " + height + "\n");
            Thread writer = new Thread(() -> write(local), "archdroid-display-out");
            writer.start();
            try { read(local); } catch (IOException | RuntimeException error) {
                if (active) Logs.write(getContext(), "display", "connection lost: " + error);
            }
            writer.interrupt();
            closeSocket();
            if (active) try { Thread.sleep(500); } catch (InterruptedException stop) { return; }
        }
    }

    private void write(LocalSocket local) {
        try {
            OutputStream out = local.getOutputStream();
            while (!Thread.currentThread().isInterrupted()) {
                String line = outbox.take();
                StringBuilder batch = new StringBuilder(line);
                for (String more; (more = outbox.poll()) != null; ) batch.append(more);
                out.write(batch.toString().getBytes(StandardCharsets.US_ASCII));
                out.flush();
            }
        } catch (InterruptedException | IOException ignored) { }
    }

    private void read(LocalSocket local) throws IOException {
        BufferedReader in = new BufferedReader(new InputStreamReader(local.getInputStream(), StandardCharsets.US_ASCII));
        Bitmap bitmap = null;
        MappedByteBuffer map = null;
        String mapped = null;
        for (String line; active && (line = in.readLine()) != null; ) {
            String[] f = line.split(" ");
            if (f.length == 2 && f[0].equals("scale")) {
                post(() -> listener.scaleChanged(f[1]));
                continue;
            }
            if (f[0].equals("cursor")) { readCursor(f); continue; }
            if (f.length != 5 || !f[0].equals("frame")) continue;
            int w = Integer.parseInt(f[2]), h = Integer.parseInt(f[3]);
            String name = f[4];
            if (name.contains("/")) continue;
            if (!name.equals(mapped) || map == null) {
                try (RandomAccessFile file = new RandomAccessFile(new File(socketFile.getParentFile(), name), "r")) {
                    map = file.getChannel().map(FileChannel.MapMode.READ_ONLY, 0, (long) w * h * 4);
                }
                mapped = name;
            }
            if (bitmap == null || bitmap.getWidth() != w || bitmap.getHeight() != h) {
                bitmap = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
                bitmap.setHasAlpha(false);
            }
            map.rewind();
            bitmap.copyPixelsFromBuffer(map);
            Canvas canvas = null;
            try {
                canvas = getHolder().lockHardwareCanvas();
                if (canvas != null) {
                    canvas.drawColor(Color.BLACK);
                    canvas.drawBitmap(bitmap, 0, 0, null);
                }
            } finally {
                if (canvas != null) getHolder().unlockCanvasAndPost(canvas);
            }
            send("ack " + f[1]);
            if (!shownFirst) {
                shownFirst = true;
                post(listener::firstFrame);
            }
        }
    }

    // ---- pointer (touchpad) --------------------------------------------------

    /** "cursor none" or "cursor W H HOTX HOTY FILE": premultiplied RGBA next to the socket. */
    private void readCursor(String[] f) throws IOException {
        if (f.length != 6) { post(() -> { cursorHidden = true; placeCursor(false); }); return; }
        int w = Integer.parseInt(f[1]), h = Integer.parseInt(f[2]), x = Integer.parseInt(f[3]), y = Integer.parseInt(f[4]);
        if (f[5].contains("/") || w < 1 || h < 1 || w > 1024 || h > 1024) return;
        byte[] data = new byte[w * h * 4];
        try (RandomAccessFile file = new RandomAccessFile(new File(socketFile.getParentFile(), f[5]), "r")) { file.readFully(data); }
        Bitmap image = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        image.copyPixelsFromBuffer(java.nio.ByteBuffer.wrap(data));
        post(() -> {
            cursorHidden = false;
            hotX = x;
            hotY = y;
            cursor.setImageBitmap(image);
            placeCursor(false);
        });
    }

    /** Shown until the desktop sends its own pointer. */
    private static Bitmap arrow(float density) {
        Bitmap image = Bitmap.createBitmap((int) (16 * density), (int) (22 * density), Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(image);
        canvas.scale(density, density);
        android.graphics.Path path = new android.graphics.Path();
        float[] points = {1, 1, 1, 17, 5, 13.5f, 8, 20, 11, 18.7f, 8, 12.5f, 13, 12.5f};
        path.moveTo(points[0], points[1]);
        for (int i = 2; i < points.length; i += 2) path.lineTo(points[i], points[i + 1]);
        path.close();
        android.graphics.Paint paint = new android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG);
        paint.setColor(Color.BLACK);
        canvas.drawPath(path, paint);
        paint.setStyle(android.graphics.Paint.Style.STROKE);
        paint.setColor(Color.WHITE);
        canvas.drawPath(path, paint);
        return image;
    }

    private boolean pointerShown;

    private void placeCursor(boolean show) {
        if (show) pointerShown = true;
        cursor.setTranslationX(pointerX - hotX);
        cursor.setTranslationY(pointerY - hotY);
        cursor.setVisibility(pointerShown && !cursorHidden ? VISIBLE : GONE);
    }

    void hidePointer() { pointerShown = false; cursor.setVisibility(GONE); }

    /** Moves the pointer by device pixels; the first call puts it in the middle of the desktop. */
    void pointerBy(float dx, float dy) {
        if (pointerX < 0) { pointerX = width / 2f; pointerY = height / 2f; }
        pointerX = Math.max(0, Math.min(width - 1, pointerX + dx));
        pointerY = Math.max(0, Math.min(height - 1, pointerY + dy));
        send("ptr move " + num(pointerX) + " " + num(pointerY));
        placeCursor(true);
    }

    void pointerButton(int code, boolean down) {
        if (down) pointerBy(0, 0); // also after a touch elsewhere: click where the pointer is shown
        send("ptr button " + code + (down ? " 1" : " 0"));
        used(down);
    }

    void pointerScroll(float dx, float dy) {
        if (!pointerShown) pointerBy(0, 0);
        send("ptr axis " + num(dx) + " " + num(dy));
    }

    void pinchBegin() {
        if (!pointerShown) pointerBy(0, 0); // the program under the pointer gets the gesture
        send("ptr pinch begin");
    }

    /** @param scale distance of the fingers compared with the start of the gesture */
    void pinch(float scale, float dx, float dy) {
        send("ptr pinch " + String.format(Locale.ROOT, "%.3f", scale) + " " + num(dx) + " " + num(dy));
    }

    void pinchEnd(boolean cancelled) { send(cancelled ? "ptr pinch cancel" : "ptr pinch end"); }

    // ---- input -------------------------------------------------------------

    private static String num(float value) { return String.format(Locale.ROOT, "%.1f", value); }

    @Override public boolean onTouchEvent(MotionEvent event) {
        if (event.isFromSource(InputDevice.SOURCE_MOUSE)) return mouse(event);
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            gesture = GESTURE_NONE;
            firstDown = event.getEventTime();
            hidePointer();
            startX = event.getX();
            startY = event.getY();
            postDelayed(hold, HOLD_MS);
        } else if (action != MotionEvent.ACTION_MOVE
                || Math.hypot(event.getX() - startX, event.getY() - startY) > slop()) {
            removeCallbacks(hold);
        }
        if (gesture == GESTURE_HOLD) return held(event, action);
        if (action == MotionEvent.ACTION_POINTER_DOWN && event.getPointerCount() >= 3) {
            // three-finger tap: soft keyboard, four: touchpad (the touches are withdrawn from Plasma)
            if (gesture == GESTURE_NONE) withdraw();
            endPinch(false);
            if (gesture != GESTURE_MANY) gestureStart = event.getEventTime();
            gesture = GESTURE_MANY;
            most = event.getPointerCount();
            return true;
        }
        if (gesture == GESTURE_MANY) {
            if (action == MotionEvent.ACTION_POINTER_UP) {
                gesture = GESTURE_DONE;
                if (event.getEventTime() - gestureStart < TAP_MAX_MS) {
                    if (most == 3) toggleKeyboard();
                    else if (most == 4) listener.toggleTouchpad();
                }
            } else if (action == MotionEvent.ACTION_CANCEL) gesture = GESTURE_NONE; // taken by a system gesture
            return true;
        }
        if (action == MotionEvent.ACTION_POINTER_DOWN && event.getPointerCount() == 2 && gesture == GESTURE_NONE
                && (waiting || event.getEventTime() - firstDown < TWO_FINGER_WINDOW_MS)) {
            // Two fingers landing together: not for Plasma; tap = right click, drag = scroll.
            withdraw();
            gesture = GESTURE_TWO;
            gestureStart = event.getEventTime();
            gestureMoved = false;
            startX = lastX = (event.getX(0) + event.getX(1)) / 2;
            startY = lastY = (event.getY(0) + event.getY(1)) / 2;
            span = span(event);
            return true;
        }
        if (gesture != GESTURE_NONE) return twoFinger(event, action);
        int index = event.getActionIndex();
        if (action == MotionEvent.ACTION_DOWN) { requestFocus(); waiting = true; return true; }
        if (waiting) {
            if (action == MotionEvent.ACTION_CANCEL) { waiting = false; return true; }
            if (action == MotionEvent.ACTION_MOVE && Math.hypot(event.getX() - startX, event.getY() - startY) <= slop()) return true;
            waiting = false;
            send("touch down " + event.getPointerId(0) + " " + num(startX) + " " + num(startY));
            send("touch frame");
        }
        switch (action) {
            case MotionEvent.ACTION_POINTER_DOWN:
                send("touch down " + event.getPointerId(index) + " " + num(event.getX(index)) + " " + num(event.getY(index)));
                break;
            case MotionEvent.ACTION_MOVE:
                for (int i = 0; i < event.getPointerCount(); i++)
                    send("touch move " + event.getPointerId(i) + " " + num(event.getX(i)) + " " + num(event.getY(i)));
                break;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP:
                send("touch up " + event.getPointerId(index) + " 0 0");
                break;
            case MotionEvent.ACTION_CANCEL:
                send("touch cancel");
                return true;
            default:
                return true;
        }
        send("touch frame");
        return true;
    }

    private static final int GESTURE_NONE = 0, GESTURE_TWO = 1, GESTURE_DONE = 2, GESTURE_HOLD = 3, GESTURE_MANY = 4;
    private static final long TWO_FINGER_WINDOW_MS = 250, TAP_MAX_MS = 500, HOLD_MS = 450;
    private int most;
    private final Runnable hold = this::startHold;

    /**
     * The first finger is down but Plasma does not know yet: it is told when the finger moves or
     * lifts. A touch sent and then cancelled leaves Qt programs ignoring the next mouse drag.
     */
    private boolean waiting;

    private void withdraw() {
        if (!waiting) send("touch cancel");
        waiting = false;
    }

    private float slop() { return 10 * getResources().getDisplayMetrics().density; }

    /**
     * One finger held still: from here on it is a mouse, because programs scroll or ignore a finger
     * but all of them select text with the left button. Drag = left button drag, lift = right click.
     */
    private void startHold() {
        if (gesture != GESTURE_NONE || !waiting) return;
        waiting = false;
        gesture = GESTURE_HOLD;
        gestureMoved = false;
        performHapticFeedback(HapticFeedbackConstants.LONG_PRESS);
    }

    private boolean held(MotionEvent event, int action) {
        if (action == MotionEvent.ACTION_MOVE) {
            if (!gestureMoved) {
                if (Math.hypot(event.getX() - startX, event.getY() - startY) < slop() / 2) return true;
                gestureMoved = true;
                send("ptr move " + num(startX) + " " + num(startY));
                send("ptr button 272 1");
            }
            send("ptr move " + num(event.getX()) + " " + num(event.getY()));
        } else if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
            if (gestureMoved) send("ptr button 272 0");
            else if (action == MotionEvent.ACTION_UP) {
                send("ptr move " + num(startX) + " " + num(startY));
                send("ptr button 273 1");
                send("ptr button 273 0");
            }
            gesture = GESTURE_NONE;
        }
        return true;
    }
    private int gesture = GESTURE_NONE;
    private long firstDown, gestureStart;
    private boolean gestureMoved;
    private float startX, startY, lastX, lastY;
    private boolean pinching;
    private float span; // distance of the two fingers when the gesture (then the zoom) began

    private static float span(MotionEvent event) {
        return (float) Math.hypot(event.getX(1) - event.getX(0), event.getY(1) - event.getY(0));
    }

    private void endPinch(boolean cancelled) {
        if (pinching) pinchEnd(cancelled);
        pinching = false;
    }

    /** Touches withdrawn from Plasma: two-finger tap → right click, drag → scroll wheel, pinch → zoom. */
    private boolean twoFinger(MotionEvent event, int action) {
        if (action == MotionEvent.ACTION_CANCEL) { endPinch(true); gesture = GESTURE_NONE; return true; }
        if (gesture == GESTURE_TWO && action == MotionEvent.ACTION_MOVE && event.getPointerCount() >= 2) {
            float x = (event.getX(0) + event.getX(1)) / 2, y = (event.getY(0) + event.getY(1)) / 2;
            float density = getResources().getDisplayMetrics().density;
            if (!gestureMoved) {
                // Decided once, like on the touchpad (TouchpadView.decide).
                double apart = Math.abs(span(event) - span) / 2, along = Math.hypot(x - startX, y - startY);
                pinching = apart > 10 * density && apart >= 0.8 * along;
                if (pinching || along > 16 * density) {
                    gestureMoved = true;
                    lastX = x; lastY = y;
                    send("ptr move " + num(startX) + " " + num(startY));
                    if (pinching) {
                        span = span(event); // zoom from here, without a jump
                        send("ptr pinch begin");
                    }
                }
            }
            if (pinching) {
                float soft = 24 * density;
                pinch((span(event) + soft) / (span + soft), x - lastX, y - lastY);
                lastX = x; lastY = y;
            } else if (gestureMoved) {
                // Content follows the fingers (natural scrolling).
                send("ptr axis " + num(lastX - x) + " " + num(lastY - y));
                lastX = x; lastY = y;
            }
        } else if (action == MotionEvent.ACTION_POINTER_UP && gesture == GESTURE_TWO && !gestureMoved
                && event.getEventTime() - gestureStart < TAP_MAX_MS) {
            // first finger lifted: that ends the tap
            send("ptr move " + num(startX) + " " + num(startY));
            send("ptr button 273 1");
            send("ptr button 273 0");
            gesture = GESTURE_DONE;
        } else if (action == MotionEvent.ACTION_POINTER_UP && gesture == GESTURE_TWO) {
            endPinch(false);
            gesture = GESTURE_DONE;
        } else if (action == MotionEvent.ACTION_UP) {
            gesture = GESTURE_NONE;
        }
        return true;
    }

    private boolean mouse(MotionEvent event) {
        hidePointer(); // Android draws the pointer of a real mouse
        send("ptr move " + num(event.getX()) + " " + num(event.getY()));
        int buttons = event.getButtonState();
        int[][] map = {{MotionEvent.BUTTON_PRIMARY, 0x110}, {MotionEvent.BUTTON_SECONDARY, 0x111}, {MotionEvent.BUTTON_TERTIARY, 0x112}};
        for (int[] button : map) {
            boolean was = (mouseButtons & button[0]) != 0, now = (buttons & button[0]) != 0;
            if (was != now) send("ptr button " + button[1] + (now ? " 1" : " 0"));
        }
        mouseButtons = buttons;
        return true;
    }

    @Override public boolean onGenericMotionEvent(MotionEvent event) {
        if (!event.isFromSource(InputDevice.SOURCE_CLASS_POINTER)) return super.onGenericMotionEvent(event);
        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_HOVER_MOVE:
            case MotionEvent.ACTION_HOVER_ENTER:
                send("ptr move " + num(event.getX()) + " " + num(event.getY()));
                return true;
            case MotionEvent.ACTION_SCROLL:
                float v = event.getAxisValue(MotionEvent.AXIS_VSCROLL), h = event.getAxisValue(MotionEvent.AXIS_HSCROLL);
                send("ptr axis " + num(h * 15) + " " + num(-v * 15));
                return true;
            case MotionEvent.ACTION_BUTTON_PRESS:
            case MotionEvent.ACTION_BUTTON_RELEASE:
                return mouse(event);
            default:
                return super.onGenericMotionEvent(event);
        }
    }

    void toggleKeyboard() {
        requestFocus();
        InputMethodManager imm = getContext().getSystemService(InputMethodManager.class);
        imm.toggleSoftInput(InputMethodManager.SHOW_FORCED, 0);
    }

    @Override public boolean onCheckIsTextEditor() { return true; }

    @Override public InputConnection onCreateInputConnection(EditorInfo info) {
        // TYPE_NULL asks the IME for plain key events; GuestInput still turns the text calls
        // some IMEs make anyway (commit, composing, delete) into key presses for the guest.
        info.inputType = InputType.TYPE_NULL;
        info.imeOptions = EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_FLAG_NO_EXTRACT_UI;
        return new GuestInput();
    }

    /**
     * Key events dispatched to the view (physical keyboards, injected keys) bypass the IME.
     * Otherwise the IME may turn keys such as Backspace into edits of a dummy text buffer (lost),
     * hold letters back while it composes a word, and swallow the release of Ctrl+key (the
     * guest then repeats the key forever). The soft keyboard's own keys arrive through
     * GuestInput, not here.
     */
    @Override public boolean dispatchKeyEventPreIme(KeyEvent event) {
        if (event.getAction() != KeyEvent.ACTION_MULTIPLE
                && key(event.getKeyCode(), event, event.getAction() == KeyEvent.ACTION_DOWN)) return true;
        return super.dispatchKeyEventPreIme(event);
    }

    @Override public boolean onKeyDown(int keyCode, KeyEvent event) { return key(keyCode, event, true) || super.onKeyDown(keyCode, event); }

    @Override public boolean onKeyUp(int keyCode, KeyEvent event) { return key(keyCode, event, false) || super.onKeyUp(keyCode, event); }

    private boolean key(int keyCode, KeyEvent event, boolean down) {
        if (keyCode == KeyEvent.KEYCODE_BACK || keyCode == KeyEvent.KEYCODE_VOLUME_UP || keyCode == KeyEvent.KEYCODE_VOLUME_DOWN) return false;
        if (down && event.getRepeatCount() > 0) return true; // the guest repeats on its own
        int code = event.getScanCode() > 0 ? event.getScanCode() : evdev(keyCode);
        if (code <= 0) return false;
        sendKey(code, down);
        return true;
    }

    private void tap(int code) { sendKey(code, true); sendKey(code, false); }

    // ---- keys of the on-screen touchpad ---------------------------------------

    static final int CAPS_LOCK = 58, NUM_LOCK = 69, SCROLL_LOCK = 70;
    private static final java.util.Set<Integer> MODIFIERS = new java.util.HashSet<>(java.util.Arrays.asList(29, 97, 42, 54, 56, 100, 125, 126));
    /**
     * Lock keys switched on in this Plasma session, counted from the presses that go through here
     * (all keyboards do). Static: they outlive this view. Plasma does not report the real state.
     */
    private static final java.util.Set<Integer> locks = new java.util.HashSet<>();
    /** Modifiers left pressed by a tap: false = until the next key or click, true = until tapped again. */
    private final java.util.Map<Integer, Boolean> sticky = new java.util.HashMap<>();
    /** Keys and clicks sent so far: tells whether something was pressed together with a modifier. */
    int used;
    Runnable keysChanged = () -> { };

    static void resetLocks() { synchronized (locks) { locks.clear(); } }

    static boolean locked(int code) { synchronized (locks) { return locks.contains(code); } }

    void sendKey(int code, boolean down) {
        send("key " + code + (down ? " 1" : " 0"));
        if (down && (code == CAPS_LOCK || code == NUM_LOCK || code == SCROLL_LOCK)) {
            synchronized (locks) { if (!locks.remove(code)) locks.add(code); }
            keysChanged.run();
        }
        if (!MODIFIERS.contains(code)) used(down);
    }

    private void used(boolean down) {
        if (down) { used++; return; }
        if (sticky.containsValue(false)) {
            for (java.util.Map.Entry<Integer, Boolean> e : sticky.entrySet()) if (!e.getValue()) send("key " + e.getKey() + " 0");
            sticky.values().removeIf(locked -> !locked);
            keysChanged.run();
        }
    }

    /** null = not sticky, false = for the next key, true = blocked. */
    Boolean sticky(int code) { return sticky.get(code); }

    /** The modifier is already pressed in the desktop: keep it so after the finger lifts. */
    void stick(int code, boolean locked) { sticky.put(code, locked); }

    void unstick(int code) { if (sticky.remove(code) != null) send("key " + code + " 0"); }

    void unstickAll() { for (Integer code : new java.util.ArrayList<>(sticky.keySet())) unstick(code); }

    /** Soft keyboard text → key presses (US positions; characters without a key are dropped). */
    private final class GuestInput extends BaseInputConnection {
        private final KeyCharacterMap keys = KeyCharacterMap.load(KeyCharacterMap.VIRTUAL_KEYBOARD);
        private String composing = "";

        GuestInput() { super(DisplayView.this, false); }

        private void type(String text) {
            for (int i = 0; i < text.length(); i++) {
                char c = text.charAt(i);
                if (c == '\n') { tap(28); continue; }
                KeyEvent[] events = keys.getEvents(new char[] {c});
                if (events == null) continue;
                for (KeyEvent e : events) key(e.getKeyCode(), e, e.getAction() == KeyEvent.ACTION_DOWN);
            }
        }

        /** Replaces the word being composed in the guest by the IME's new version of it. */
        private void replaceComposing(String text) {
            int same = 0;
            while (same < composing.length() && same < text.length() && composing.charAt(same) == text.charAt(same)) same++;
            for (int i = same; i < composing.length(); i++) tap(14);
            type(text.substring(same));
        }

        @Override public boolean commitText(CharSequence text, int newCursorPosition) {
            replaceComposing(text.toString());
            composing = "";
            return true;
        }

        @Override public boolean setComposingText(CharSequence text, int newCursorPosition) {
            replaceComposing(text.toString());
            composing = text.toString();
            return true;
        }

        @Override public boolean finishComposingText() { composing = ""; return true; }

        @Override public boolean deleteSurroundingText(int beforeLength, int afterLength) {
            for (int i = 0; i < beforeLength; i++) tap(14);
            for (int i = 0; i < afterLength; i++) tap(111);
            return true;
        }

        @Override public boolean sendKeyEvent(KeyEvent event) {
            if (event.getAction() != KeyEvent.ACTION_MULTIPLE) key(event.getKeyCode(), event, event.getAction() == KeyEvent.ACTION_DOWN);
            else if (event.getCharacters() != null) type(event.getCharacters());
            return true;
        }
    }

    /** Android key code → Linux evdev code, for events without a scan code (soft keyboards). */
    static int evdev(int keyCode) {
        if (keyCode >= KeyEvent.KEYCODE_1 && keyCode <= KeyEvent.KEYCODE_9) return 2 + keyCode - KeyEvent.KEYCODE_1;
        if (keyCode >= KeyEvent.KEYCODE_F1 && keyCode <= KeyEvent.KEYCODE_F10) return 59 + keyCode - KeyEvent.KEYCODE_F1;
        if (keyCode >= KeyEvent.KEYCODE_A && keyCode <= KeyEvent.KEYCODE_Z) {
            int[] letters = {30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50, 49, 24, 25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44};
            return letters[keyCode - KeyEvent.KEYCODE_A];
        }
        switch (keyCode) {
            case KeyEvent.KEYCODE_0: return 11;
            case KeyEvent.KEYCODE_ESCAPE: return 1;
            case KeyEvent.KEYCODE_MINUS: return 12;
            case KeyEvent.KEYCODE_EQUALS: return 13;
            case KeyEvent.KEYCODE_DEL: return 14;
            case KeyEvent.KEYCODE_TAB: return 15;
            case KeyEvent.KEYCODE_LEFT_BRACKET: return 26;
            case KeyEvent.KEYCODE_RIGHT_BRACKET: return 27;
            case KeyEvent.KEYCODE_ENTER: case KeyEvent.KEYCODE_NUMPAD_ENTER: return 28;
            case KeyEvent.KEYCODE_CTRL_LEFT: return 29;
            case KeyEvent.KEYCODE_SEMICOLON: return 39;
            case KeyEvent.KEYCODE_APOSTROPHE: return 40;
            case KeyEvent.KEYCODE_GRAVE: return 41;
            case KeyEvent.KEYCODE_SHIFT_LEFT: return 42;
            case KeyEvent.KEYCODE_BACKSLASH: return 43;
            case KeyEvent.KEYCODE_COMMA: return 51;
            case KeyEvent.KEYCODE_PERIOD: return 52;
            case KeyEvent.KEYCODE_SLASH: return 53;
            case KeyEvent.KEYCODE_SHIFT_RIGHT: return 54;
            case KeyEvent.KEYCODE_ALT_LEFT: return 56;
            case KeyEvent.KEYCODE_SPACE: return 57;
            case KeyEvent.KEYCODE_CAPS_LOCK: return 58;
            case KeyEvent.KEYCODE_F11: return 87;
            case KeyEvent.KEYCODE_F12: return 88;
            case KeyEvent.KEYCODE_CTRL_RIGHT: return 97;
            case KeyEvent.KEYCODE_ALT_RIGHT: return 100;
            case KeyEvent.KEYCODE_MOVE_HOME: return 102;
            case KeyEvent.KEYCODE_DPAD_UP: return 103;
            case KeyEvent.KEYCODE_PAGE_UP: return 104;
            case KeyEvent.KEYCODE_DPAD_LEFT: return 105;
            case KeyEvent.KEYCODE_DPAD_RIGHT: return 106;
            case KeyEvent.KEYCODE_MOVE_END: return 107;
            case KeyEvent.KEYCODE_DPAD_DOWN: return 108;
            case KeyEvent.KEYCODE_PAGE_DOWN: return 109;
            case KeyEvent.KEYCODE_INSERT: return 110;
            case KeyEvent.KEYCODE_FORWARD_DEL: return 111;
            case KeyEvent.KEYCODE_META_LEFT: return 125;
            case KeyEvent.KEYCODE_META_RIGHT: return 126;
            default: return 0;
        }
    }
}
