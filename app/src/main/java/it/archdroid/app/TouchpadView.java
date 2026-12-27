package it.archdroid.app;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.MotionEvent;
import android.view.View;

/**
 * On-screen touchpad next to the desktop (MainActivity.placeTouchpad). One finger moves the
 * pointer, tap = click, tap and drag again = drag, two fingers = right click / scroll, three = soft
 * keyboard. The two buttons at the bottom can be held while another finger moves the pointer.
 */
final class TouchpadView extends View {
    private static final int LEFT = 0x110, RIGHT = 0x111;
    private static final long TAP_MS = 300, TAP_DRAG_MS = 180;

    private final DisplayView desktop;
    private final Runnable close;
    private final float density;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final int[] buttonPointer = {-1, -1}; // pointer id holding the left / right button
    private final Runnable releaseTap = () -> { tapHeld = false; desktopButton(LEFT, false); };
    private boolean tapHeld;    // the click of a tap, kept pressed for a moment: it may become a drag
    private boolean tapDrag;    // finger back in time: the left button stays pressed until it lifts
    private boolean moved, closing;
    private int fingers, mostFingers;
    private long downTime, lastTime;
    private float lastX, lastY, travelX, travelY;

    TouchpadView(Context context, DisplayView desktop, Runnable close) {
        super(context);
        this.desktop = desktop;
        this.close = close;
        density = getResources().getDisplayMetrics().density;
        setContentDescription("Touchpad");
    }

    private void desktopButton(int code, boolean down) { desktop.pointerButton(code, down); }

    private float bottom() { return getHeight() - getPaddingBottom(); }

    private float buttonsTop() { return bottom() - Math.min(72 * density, bottom() / 3); }

    @Override protected void onDraw(Canvas canvas) {
        float w = getWidth(), h = bottom(), top = buttonsTop();
        canvas.drawColor(0xff14181c);
        for (int i = 0; i < 2; i++) if (buttonPointer[i] >= 0) {
            paint.setColor(0xff2b5f86);
            canvas.drawRect(i == 0 ? 0 : w / 2, top, i == 0 ? w / 2 : w, h, paint);
        }
        paint.setColor(0xff3a4148);
        paint.setStrokeWidth(density);
        canvas.drawRect(0, 0, w > getHeight() ? w : 2 * density, w > getHeight() ? 2 * density : h, paint); // edge towards the desktop
        canvas.drawLine(0, top, w, top, paint);
        canvas.drawLine(w / 2, top, w / 2, h, paint);
        paint.setColor(0xff8a949e);
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTextSize(13 * density);
        canvas.drawText("sinistro", w / 4, (top + h) / 2 + 5 * density, paint);
        canvas.drawText("destro", w * 3 / 4, (top + h) / 2 + 5 * density, paint);
        paint.setTextSize(24 * density);
        canvas.drawText("×", w - 24 * density, 32 * density, paint);
    }

    @Override public boolean onTouchEvent(MotionEvent event) {
        int action = event.getActionMasked(), index = event.getActionIndex();
        switch (action) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN: {
                float x = event.getX(index), y = event.getY(index);
                if (y >= buttonsTop()) {
                    int side = x < getWidth() / 2f ? 0 : 1;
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
                    closing = x > getWidth() - 48 * density && y < 48 * density;
                    if (tapHeld) { removeCallbacks(releaseTap); tapHeld = false; tapDrag = true; }
                }
                mostFingers = Math.max(mostFingers, fingers);
                anchor(event, -1);
                break;
            }
            case MotionEvent.ACTION_MOVE:
                if (fingers > 0) move(event);
                break;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP: {
                int side = buttonOf(event.getPointerId(index));
                if (side >= 0) {
                    buttonPointer[side] = -1;
                    desktopButton(side == 0 ? LEFT : RIGHT, false);
                    invalidate();
                } else if (fingers > 0) {
                    if (--fingers == 0) lifted(event.getEventTime());
                    else anchor(event, index);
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
            if (i == without || buttonOf(event.getPointerId(i)) >= 0) continue;
            x += event.getX(i);
            y += event.getY(i);
            n++;
        }
        if (n > 0) { lastX = x / n; lastY = y / n; }
        lastTime = event.getEventTime();
    }

    private void move(MotionEvent event) {
        float fromX = lastX, fromY = lastY;
        long from = lastTime;
        anchor(event, -1);
        float dx = lastX - fromX, dy = lastY - fromY;
        travelX += dx;
        travelY += dy;
        if (!moved && Math.hypot(travelX, travelY) < 6 * density) return; // still a tap
        moved = true;
        if (fingers == 1) {
            // Slow = precise, fast = far: the pad is much smaller than the desktop.
            double speed = Math.hypot(dx, dy) / density / Math.max(1, lastTime - from);
            float gain = (float) Math.min(5, 1 + 2.5 * speed);
            desktop.pointerBy(dx * gain, dy * gain);
        } else if (fingers == 2) {
            desktop.pointerScroll(-dx, -dy);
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

    /** No button may stay pressed in the desktop when the pad goes away or loses its touches. */
    private void releaseAll() {
        removeCallbacks(releaseTap);
        if (tapHeld || tapDrag) desktopButton(LEFT, false);
        tapHeld = tapDrag = false;
        for (int side = 0; side < 2; side++) if (buttonPointer[side] >= 0) {
            buttonPointer[side] = -1;
            desktopButton(side == 0 ? LEFT : RIGHT, false);
        }
        fingers = 0;
        invalidate();
    }

    @Override protected void onVisibilityChanged(View changed, int visibility) {
        super.onVisibilityChanged(changed, visibility);
        if (visibility != VISIBLE && desktop != null) releaseAll();
    }
}
