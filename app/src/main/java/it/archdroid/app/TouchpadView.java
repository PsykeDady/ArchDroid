package it.archdroid.app;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.MotionEvent;
import android.view.View;

/**
 * On-screen touchpad next to the desktop (MainActivity.placeTouchpad). One finger moves the
 * pointer, tap = click, tap and drag again = drag, two fingers = right click / scroll, three = soft
 * keyboard. The two buttons can be held while another finger moves the pointer. Optional keys on
 * top (setKeys), arranged by PadLayout.
 */
final class TouchpadView extends View {
    private static final int LEFT = 0x110, RIGHT = 0x111;
    private static final long TAP_MS = 300, TAP_DRAG_MS = 180;

    private final DisplayView desktop;
    private final Runnable close;
    private static final int SHIFT = 42;
    private static final long STICKY_TAP_MS = 500;
    private final float density;
    private boolean meta, lock, number;
    private static final int DARK = 0xff5c6670; // the meaning a keypad key does not have now
    private PadLayout layout;
    private float layoutWidth, layoutHeight;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final int[] buttonPointer = {-1, -1}; // pointer id holding the left / right button
    private final Runnable releaseTap = () -> { tapHeld = false; desktopButton(LEFT, false); };
    private boolean tapHeld;    // the click of a tap, kept pressed for a moment: it may become a drag
    private boolean tapDrag;    // finger back in time: the left button stays pressed until it lifts
    private boolean moved, closing;
    private int fingers, mostFingers;
    private long downTime, lastTime;
    private float lastX, lastY, travelX, travelY;
    /** What two fingers are doing: decided once, kept until one of them lifts. */
    private static final int UNDECIDED = 0, SCROLL = 1, PINCH = 2, PINCHED = 3;
    private int two = UNDECIDED;
    private float span, pairX, pairY; // distance and middle of the two fingers when the gesture began

    TouchpadView(Context context, DisplayView desktop, Runnable close) {
        super(context);
        this.desktop = desktop;
        this.close = close;
        density = getResources().getDisplayMetrics().density;
        desktop.keysChanged = this::postInvalidate;
        setContentDescription("Touchpad");
    }

    private void desktopButton(int code, boolean down) { desktop.pointerButton(code, down); }

    /** Which optional keys to show: ESC WIN ~ CTRL ALT; the three locks; navigation and numeric keypad. */
    void setKeys(boolean meta, boolean lock, boolean number) {
        if (meta == this.meta && lock == this.lock && number == this.number) return;
        releaseAll();
        this.meta = meta;
        this.lock = lock;
        this.number = number;
        layout = null;
        invalidate();
    }

    /** The layout for the current size; a change of size lets go of everything held. */
    private PadLayout layout() {
        float w = getWidth() / density, h = (getHeight() - getPaddingBottom()) / density;
        if (layout == null || w != layoutWidth || h != layoutHeight) {
            if (layout != null) releaseAll();
            layout = new PadLayout(w, h, meta, lock, number);
            layoutWidth = w;
            layoutHeight = h;
        }
        return layout;
    }

    @Override protected void onDraw(Canvas canvas) {
        PadLayout l = layout();
        canvas.drawColor(0xff14181c);
        canvas.save();
        canvas.scale(density, density); // everything below in dp
        for (PadLayout.Key key : l.keys) {
            Boolean sticky = desktop.sticky(key.code);
            boolean on = key.pointer >= 0 || key.kind == PadLayout.MODIFIER && Boolean.TRUE.equals(sticky)
                || key.kind == PadLayout.LOCK && DisplayView.locked(key.code);
            boolean next = key.kind == PadLayout.MODIFIER && Boolean.FALSE.equals(sticky);
            paint.setColor(on ? 0xff1793d1 : next ? 0xff2b5f86 : 0xff262c33);
            canvas.drawRoundRect(key.left + 1.5f, key.top + 1.5f, key.right - 1.5f, key.bottom - 1.5f, 5, 5, paint);
            boolean second = key.small != null && !key.small.isEmpty(), two = second && key.height() >= 34;
            // Numeric keypad: what the key does now (Num Lock) is bright, the other meaning dark.
            boolean digit = key.small != null && key.kind == PadLayout.NORMAL, moves = digit && !DisplayView.locked(DisplayView.NUM_LOCK);
            float middle = (key.top + key.bottom) / 2;
            paint.setFakeBoldText(digit && !moves);
            paint.setColor(moves && (two || !second) ? DARK : 0xffe0e4e8);
            text(canvas, moves && second && !two ? key.small : key.label, key, two ? middle + 1 : middle + 5, 15);
            paint.setFakeBoldText(moves);
            paint.setColor(moves ? 0xffe0e4e8 : digit ? DARK : 0xff9aa4ae);
            if (two) text(canvas, key.small, key, middle + 14, 10);
            paint.setFakeBoldText(false);
        }
        for (int i = 0; i < 2; i++) {
            PadLayout.Box box = i == 0 ? l.leftButton : l.rightButton;
            paint.setColor(buttonPointer[i] >= 0 ? 0xff2b5f86 : 0xff1b2026);
            canvas.drawRect(box.left, box.top, box.right, box.bottom, paint);
            paint.setColor(0xff3a4148);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1);
            canvas.drawRect(box.left, box.top, box.right, box.bottom, paint);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(0xff8a949e);
            text(canvas, i == 0 ? "sinistro" : "destro", box, (box.top + box.bottom) / 2 + 5, 13);
        }
        float w = layoutWidth, h = layoutHeight;
        paint.setColor(0xff3a4148);
        canvas.drawRect(0, 0, w > h ? w : 2, w > h ? 2 : h, paint); // edge towards the desktop
        paint.setColor(0xff8a949e);
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTextSize(24);
        canvas.drawText("×", l.pad.right - 24, l.pad.top + 32, paint);
        canvas.restore();
    }

    /** Centred in the box, smaller when it would not fit. */
    private void text(Canvas canvas, String text, PadLayout.Box box, float baseline, float size) {
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTextSize(Math.min(size, box.height() * 0.7f));
        float width = paint.measureText(text), room = box.width() - 6;
        if (width > room) paint.setTextSize(paint.getTextSize() * room / width);
        canvas.drawText(text, (box.left + box.right) / 2, baseline, paint);
    }

    // ---- keys ------------------------------------------------------------------

    private void press(PadLayout.Key key, int pointer) {
        key.pointer = pointer;
        performHapticFeedback(android.view.HapticFeedbackConstants.KEYBOARD_TAP);
        if (key.kind == PadLayout.MODIFIER) {
            key.stickyBefore = desktop.sticky(key.code);
            key.usedBefore = desktop.used;
            key.downTime = android.os.SystemClock.uptimeMillis();
            if (key.stickyBefore == null) desktop.sendKey(key.code, true);
        } else {
            if (key.kind == PadLayout.TILDE) desktop.sendKey(SHIFT, true);
            desktop.sendKey(key.code, true); // held: the guest repeats it
        }
        invalidate();
    }

    /**
     * CTRL and ALT: a tap keeps the key pressed until the next key or click, a second tap until a
     * third one; held while something else is pressed, it is a normal key.
     */
    private void release(PadLayout.Key key, boolean cancelled) {
        key.pointer = -1;
        if (key.kind != PadLayout.MODIFIER) {
            desktop.sendKey(key.code, false);
            if (key.kind == PadLayout.TILDE) desktop.sendKey(SHIFT, false);
        } else if (key.stickyBefore == null) {
            boolean tap = desktop.used == key.usedBefore && android.os.SystemClock.uptimeMillis() - key.downTime < STICKY_TAP_MS;
            if (tap && !cancelled) desktop.stick(key.code, false);
            else desktop.sendKey(key.code, false);
        } else if (!cancelled) {
            // A modifier for "the next key" may have been used up while the finger was down.
            if (key.stickyBefore || desktop.sticky(key.code) == null) desktop.unstick(key.code);
            else desktop.stick(key.code, true);
        }
        invalidate();
    }

    private PadLayout.Key keyOf(int id) {
        if (layout != null) for (PadLayout.Key key : layout.keys) if (key.pointer == id) return key;
        return null;
    }

    @Override public boolean onTouchEvent(MotionEvent event) {
        int action = event.getActionMasked(), index = event.getActionIndex();
        switch (action) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN: {
                PadLayout l = layout();
                float x = event.getX(index) / density, y = event.getY(index) / density;
                PadLayout.Key hit = null;
                for (PadLayout.Key key : l.keys) if (key.contains(x, y)) hit = key;
                if (hit != null) {
                    if (hit.pointer < 0) press(hit, event.getPointerId(index));
                    break;
                }
                int side = l.leftButton.contains(x, y) ? 0 : l.rightButton.contains(x, y) ? 1 : -1;
                if (side >= 0) {
                    if (buttonPointer[side] < 0) {
                        buttonPointer[side] = event.getPointerId(index);
                        desktopButton(side == 0 ? LEFT : RIGHT, true);
                        invalidate();
                    }
                    break;
                }
                if (++fingers == 1) {
                    downTime = event.getEventTime();
                    mostFingers = 0;
                    moved = false;
                    travelX = travelY = 0;
                    closing = x > l.pad.right - 48 && y < l.pad.top + 48;
                    if (tapHeld) { removeCallbacks(releaseTap); tapHeld = false; tapDrag = true; }
                }
                mostFingers = Math.max(mostFingers, fingers);
                endPinch(false);
                anchor(event, -1);
                two = UNDECIDED;
                if (fingers == 2) { span = span(event); pairX = lastX; pairY = lastY; }
                break;
            }
            case MotionEvent.ACTION_MOVE:
                if (fingers > 0) move(event);
                break;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP: {
                int side = buttonOf(event.getPointerId(index));
                PadLayout.Key key = keyOf(event.getPointerId(index));
                if (key != null) release(key, false);
                else if (side >= 0) {
                    buttonPointer[side] = -1;
                    desktopButton(side == 0 ? LEFT : RIGHT, false);
                    invalidate();
                } else if (fingers > 0) {
                    endPinch(false);
                    if (--fingers == 0) lifted(event.getEventTime());
                    else {
                        anchor(event, index);
                        if (fingers == 2) two = SCROLL; // a third finger lifted: no new gesture to guess
                    }
                }
                break;
            }
            case MotionEvent.ACTION_CANCEL:
                releaseAll();
                break;
            default:
        }
        return true;
    }

    private int buttonOf(int id) { return buttonPointer[0] == id ? 0 : buttonPointer[1] == id ? 1 : -1; }

    /** Sets lastX/lastY to the middle of the fingers on the pad, without the one being lifted. */
    private void anchor(MotionEvent event, int without) {
        float x = 0, y = 0;
        int n = 0;
        for (int i = 0; i < event.getPointerCount(); i++) {
            if (i == without || buttonOf(event.getPointerId(i)) >= 0 || keyOf(event.getPointerId(i)) != null) continue;
            x += event.getX(i);
            y += event.getY(i);
            n++;
        }
        if (n > 0) { lastX = x / n; lastY = y / n; }
        lastTime = event.getEventTime();
    }

    private float span(MotionEvent event) {
        int first = -1;
        for (int i = 0; i < event.getPointerCount(); i++) {
            if (buttonOf(event.getPointerId(i)) >= 0 || keyOf(event.getPointerId(i)) != null) continue;
            if (first < 0) first = i;
            else return (float) Math.hypot(event.getX(i) - event.getX(first), event.getY(i) - event.getY(first));
        }
        return 0;
    }

    /** The finger left on the pad after a pinch must not drag the pointer away. */
    private void endPinch(boolean cancelled) {
        if (two != PINCH) return;
        two = PINCHED;
        desktop.pinchEnd(cancelled);
    }

    /** Scroll or zoom? One still finger and one moving is a pinch too: half its way is also the middle's way. */
    private void decide(MotionEvent event) {
        double apart = Math.abs(span(event) - span) / 2, along = Math.hypot(lastX - pairX, lastY - pairY);
        if (Math.max(apart, along) < 6 * density) return;
        moved = true;
        if (tapDrag || apart < 0.8 * along) { two = SCROLL; return; }
        two = PINCH;
        span = span(event); // zoom from here, without a jump
        desktop.pinchBegin();
    }

    private void move(MotionEvent event) {
        float fromX = lastX, fromY = lastY;
        long from = lastTime;
        anchor(event, -1);
        float dx = lastX - fromX, dy = lastY - fromY;
        if (fingers == 2) {
            if (two == UNDECIDED) decide(event);
            else if (two == SCROLL) desktop.pointerScroll(-dx, -dy);
            else if (two == PINCH) {
                float soft = 24 * density; // fingers that start close together: less abrupt
                desktop.pinch((span(event) + soft) / (span + soft), dx, dy);
            }
            return;
        }
        if (two == PINCHED) return;
        travelX += dx;
        travelY += dy;
        if (!moved && Math.hypot(travelX, travelY) < 6 * density) return; // still a tap
        moved = true;
        if (fingers == 1) {
            // Slow = precise, fast = far: the pad is much smaller than the desktop.
            double speed = Math.hypot(dx, dy) / density / Math.max(1, lastTime - from);
            float gain = (float) Math.min(5, 1 + 2.5 * speed);
            desktop.pointerBy(dx * gain, dy * gain);
        }
    }

    private void lifted(long time) {
        boolean tap = !moved && time - downTime < TAP_MS;
        if (tapDrag) {
            tapDrag = false;
            desktopButton(LEFT, false);
            if (tap) { desktopButton(LEFT, true); desktopButton(LEFT, false); } // second tap: double click
            return;
        }
        if (!tap) return;
        if (closing) close.run();
        else if (mostFingers == 1) {
            desktopButton(LEFT, true);
            tapHeld = true;
            postDelayed(releaseTap, TAP_DRAG_MS);
        } else if (mostFingers == 2) {
            desktopButton(RIGHT, true);
            desktopButton(RIGHT, false);
        } else if (mostFingers == 3) desktop.toggleKeyboard();
        else close.run();
    }

    /** No button or key may stay pressed in the desktop when the pad goes away or loses its touches. */
    private void releaseAll() {
        endPinch(true);
        removeCallbacks(releaseTap);
        if (tapHeld || tapDrag) desktopButton(LEFT, false);
        tapHeld = tapDrag = false;
        for (int side = 0; side < 2; side++) if (buttonPointer[side] >= 0) {
            buttonPointer[side] = -1;
            desktopButton(side == 0 ? LEFT : RIGHT, false);
        }
        if (layout != null) for (PadLayout.Key key : layout.keys) if (key.pointer >= 0) release(key, true);
        desktop.unstickAll();
        fingers = 0;
        invalidate();
    }

    @Override protected void onVisibilityChanged(View changed, int visibility) {
        super.onVisibilityChanged(changed, visibility);
        if (visibility != VISIBLE && desktop != null) releaseAll();
    }
}
