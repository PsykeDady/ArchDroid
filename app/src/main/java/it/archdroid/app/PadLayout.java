package it.archdroid.app;

import java.util.ArrayList;
import java.util.List;

/**
 * Where everything goes on the on-screen touchpad, in dp; no Android classes. Tall strip (tablet in
 * landscape): keys on top, pad, mouse buttons at the bottom, like a real touchpad. Wide strip
 * (portrait) with keys: mouse buttons one above the other on the left, pad, keys on the right.
 */
final class PadLayout {
    static final int NORMAL = 0, MODIFIER = 1, TILDE = 2, LOCK = 3;
    private static final float ROW = 46, SMALLEST = 32;

    static class Box {
        float left, top, right, bottom;
        boolean contains(float x, float y) { return x >= left && x < right && y >= top && y < bottom; }
        float width() { return right - left; }
        float height() { return bottom - top; }
    }

    static final class Key extends Box {
        final String label, small;
        final int code, kind;
        int pointer = -1, usedBefore; // touch state (TouchpadView)
        long downTime;
        Boolean stickyBefore;
        Key(String label, String small, int code, int kind) { this.label = label; this.small = small; this.code = code; this.kind = kind; }
    }

    final Box pad = new Box(), leftButton = new Box(), rightButton = new Box();
    final List<Key> keys = new ArrayList<>();

    PadLayout(float w, float h, boolean meta, boolean lock, boolean number) {
        boolean any = meta || lock || number;
        List<Key[]> rows = new ArrayList<>();
        if (meta) { rows.add(new Key[] {esc(), win(), tilde()}); rows.add(new Key[] {ctrl(), alt(), print()}); }
        if (lock) rows.add(locks());
        if (number) { rows.add(new Key[] {ins(), home(), pageUp()}); rows.add(new Key[] {del(), end(), pageDown()}); }
        if (any && w >= h) {
            float buttons = w * 0.14f, columns = number ? 7 : 3, side = w * (number ? 0.48f : 0.27f), x = w - side;
            place(rows, x, 0, side * 3 / columns, h);
            if (number) numpad(x + side * 3 / columns, 0, side * 4 / columns, h, !lock);
            set(leftButton, 0, 0, buttons, h / 2);
            set(rightButton, 0, h / 2, buttons, h / 2);
            set(pad, buttons, 0, x - buttons, h);
            return;
        }
        int count = rows.size() + (number ? 5 : 0);
        float band = Math.min(count * ROW, h * 0.6f), row = any ? band / count : 0, buttons = Math.min(72, any ? h / 4 : h / 3);
        place(rows, 0, 0, w, rows.size() * row);
        if (number) numpad(0, rows.size() * row, w, 5 * row, !lock);
        set(pad, 0, band, w, h - band - buttons);
        set(leftButton, 0, h - buttons, w / 2, buttons);
        set(rightButton, w / 2, h - buttons, w / 2, buttons);
    }

    /** False when some key is too small for a finger. */
    boolean comfortable() {
        for (Key key : keys) if (key.width() < SMALLEST || key.height() < SMALLEST) return false;
        return true;
    }

    private static Key key(String label, int code) { return new Key(label, null, code, NORMAL); }
    private static Key esc() { return key("ESC", 1); }
    private static Key win() { return key("WIN", 125); }
    private static Key tilde() { return new Key("~", null, 41, TILDE); }
    private static Key ctrl() { return new Key("CTRL", null, 29, MODIFIER); }
    private static Key alt() { return new Key("ALT", null, 56, MODIFIER); }
    private static Key print() { return key("STAMPA", 99); }
    private static Key ins() { return key("INS", 110); }
    private static Key del() { return key("DEL", 111); }
    private static Key home() { return key("HOME", 102); }
    private static Key end() { return key("END", 107); }
    private static Key pageUp() { return key("PAG↑", 104); }
    private static Key pageDown() { return key("PAG↓", 109); }
    private static Key num() { return new Key("NUM", "lock", 69, LOCK); }
    private static Key[] locks() { return new Key[] {new Key("CAPS", "lock", 58, LOCK), num(), new Key("SCROLL", "lock", 70, LOCK)}; }

    private static void set(Box box, float x, float y, float w, float h) { box.left = x; box.top = y; box.right = x + w; box.bottom = y + h; }

    private void add(Key key, float x, float y, float w, float h) { set(key, x, y, w, h); keys.add(key); }

    private void place(List<Key[]> rows, float x, float y, float w, float h) {
        float row = rows.isEmpty() ? 0 : h / rows.size();
        for (int r = 0; r < rows.size(); r++) {
            Key[] line = rows.get(r);
            for (int i = 0; i < line.length; i++) add(line[i], x + i * w / line.length, y + r * row, w / line.length, row);
        }
    }

    /** A real numeric keypad: digits with Num Lock on, the small labels with it off. */
    private void numpad(float x, float y, float w, float h, boolean withNumLock) {
        float c = w / 4, r = h / 5;
        add(withNumLock ? num() : key("=", 117), x, y, c, r);
        add(key("/", 98), x + c, y, c, r);
        add(key("*", 55), x + 2 * c, y, c, r);
        add(key("-", 74), x + 3 * c, y, c, r);
        String[] small = {"home", "↑", "pag↑", "←", "", "→", "end", "↓", "pag↓"};
        int[] codes = {71, 72, 73, 75, 76, 77, 79, 80, 81};
        String digits = "789456123";
        for (int i = 0; i < 9; i++)
            add(new Key(digits.substring(i, i + 1), small[i], codes[i], NORMAL), x + i % 3 * c, y + (1 + i / 3) * r, c, r);
        add(new Key("0", "ins", 82, NORMAL), x, y + 4 * r, 2 * c, r);
        add(new Key(".", "del", 83, NORMAL), x + 2 * c, y + 4 * r, c, r);
        add(key("+", 78), x + 3 * c, y + r, c, 2 * r);
        add(key("↵", 96), x + 3 * c, y + 3 * r, c, 2 * r);
    }
}
