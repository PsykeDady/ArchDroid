package it.archdroid.app;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.Insets;
import android.graphics.Typeface;
import android.os.Build;
import android.os.Bundle;
import android.os.IBinder;
import android.os.StatFs;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.view.inputmethod.InputMethodManager;
import android.widget.Button;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.PopupMenu;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;
import com.termux.terminal.TerminalSession;
import com.termux.terminal.TerminalSessionClient;
import com.termux.view.TerminalView;
import com.termux.view.TerminalViewClient;
import java.util.Locale;

/** Installer screen while the rootfs is missing, terminal screen afterwards. */
public final class MainActivity extends Activity implements ArchService.Ui, TerminalViewClient, TerminalSessionClient {
    private ArchService service;
    private String run;
    private boolean autoInstall, readyLogged, wantTerminal, wantPanel, desktopOpened;
    private TextView panelStatus;
    private LinearLayout root;
    private TextView status, log;
    private ProgressBar progress;
    private Button installButton;
    private ScrollView logScroll;
    private TerminalView terminal;
    private Button ctrlButton, altButton;
    private boolean ctrl, alt;
    private int textSize;

    private final ServiceConnection connection = new ServiceConnection() {
        @Override public void onServiceConnected(ComponentName name, IBinder binder) {
            service = ((ArchService.Local) binder).service();
            service.attach(MainActivity.this);
            service.delegate = MainActivity.this;
            render();
        }
        @Override public void onServiceDisconnected(ComponentName name) { service = null; }
    };

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        run = getIntent().getStringExtra("run_id");
        if (run == null) run = "manual-" + System.currentTimeMillis();
        autoInstall = getIntent().getBooleanExtra("auto_install", false);
        wantPanel = getIntent().getBooleanExtra("panel", false);
        Log.i(Logs.TAG, "START run=" + run + " versionCode=" + BuildConfig.VERSION_CODE);
        textSize = (int) TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, 15, getResources().getDisplayMetrics());
        root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(Color.BLACK);
        // targetSdk 35 is edge-to-edge: keep content clear of bars, cutout and keyboard.
        root.setOnApplyWindowInsetsListener((view, insets) -> {
            Insets i = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout() | WindowInsets.Type.ime());
            view.setPadding(i.left, i.top, i.right, i.bottom);
            return WindowInsets.CONSUMED;
        });
        setContentView(root);
        if (Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED)
            requestPermissions(new String[] {Manifest.permission.POST_NOTIFICATIONS}, 1);
        Intent intent = new Intent(this, ArchService.class);
        startForegroundService(intent);
        bindService(intent, connection, Context.BIND_AUTO_CREATE);
    }

    @Override protected void onDestroy() {
        if (service != null) { service.attach(null); service.delegate = null; }
        unbindService(connection);
        super.onDestroy();
    }

    // ---- screen selection ------------------------------------------------

    private void render() {
        if (service == null) return;
        if (!service.runtime().desktopInstalled() || service.state() == ArchService.State.INSTALLING) showInstaller();
        else if (wantTerminal) showTerminal();
        else showPanel();
    }

    @Override protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        // Launcher tap = go to the desktop; the notification opens the panel instead.
        wantPanel = intent.getBooleanExtra("panel", false);
        desktopOpened = false;
        if (!wantPanel) wantTerminal = false;
        render();
    }

    @Override public void onBackPressed() {
        if (wantTerminal) { wantTerminal = false; wantPanel = true; terminal = null; render(); }
        else super.onBackPressed();
    }

    // ---- control panel / desktop ----------------------------------------

    private void showPanel() {
        if (panelStatus == null) {
            root.removeAllViews();
            terminal = null;
            status = null;
            int pad = dp(20);
            TextView title = new TextView(this);
            title.setText("ArchDroid — KDE Plasma su Arch Linux ARM");
            title.setTextSize(24);
            title.setTextColor(Color.WHITE);
            title.setPadding(pad, pad, pad, dp(8));
            root.addView(title);
            panelStatus = new TextView(this);
            panelStatus.setTextSize(16);
            panelStatus.setTextColor(Color.LTGRAY);
            panelStatus.setPadding(pad, 0, pad, dp(12));
            root.addView(panelStatus);
            String[] labels = {"Apri desktop", "Riavvia desktop", "Arresta desktop", "Scala desktop", "Terminale", "Stato del sistema", "Arresta tutto ed esci"};
            for (String label : labels) {
                Button button = new Button(this);
                button.setText(label);
                button.setAllCaps(false);
                button.setOnClickListener(view -> {
                    switch (label) {
                        case "Apri desktop": desktopOpened = false; wantPanel = false; service.startDesktop(); desktopChanged(); break;
                        case "Riavvia desktop": service.stopDesktop(); desktopOpened = false; wantPanel = false; service.startDesktop(); break;
                        case "Arresta desktop": wantPanel = true; service.stopDesktop(); break;
                        case "Scala desktop": chooseScale(); break;
                        case "Terminale": wantTerminal = true; render(); break;
                        case "Stato del sistema": showStatus(); break;
                        default: quit();
                    }
                });
                LinearLayout.LayoutParams wrap = new LinearLayout.LayoutParams(dp(280), ViewGroup.LayoutParams.WRAP_CONTENT);
                wrap.leftMargin = pad;
                root.addView(button, wrap);
            }
            ready("panel");
        }
        if (!wantPanel && service.desktop() == ArchService.Desktop.STOPPED) service.startDesktop();
        desktopChanged();
    }

    /** Plasma has no display KCM here (no kscreen): the scale is chosen in the app. */
    private void chooseScale() {
        String[] values = ArchService.SCALES;
        int current = java.util.Arrays.asList(values).indexOf(service.scale());
        String[] labels = new String[values.length];
        for (int i = 0; i < values.length; i++) labels[i] = values[i].replace('.', ',') + "×";
        new android.app.AlertDialog.Builder(this)
            .setTitle("Scala del desktop (riavvia Plasma)")
            .setSingleChoiceItems(labels, current, (dialog, which) -> {
                dialog.dismiss();
                service.setScale(values[which]);
                service.stopDesktop(); desktopOpened = false; wantPanel = false; service.startDesktop();
            })
            .setNegativeButton("Annulla", null)
            .show();
    }

    @Override public void desktopChanged() {
        if (service == null || panelStatus == null) return;
        String text;
        if (service.x11Apk() == null) text = "Manca l'app Termux:X11 (com.termux.x11), usata come schermo. Installarla da github.com/termux/termux-x11/releases e riaprire ArchDroid.";
        else text = "Desktop: " + service.desktop() + " — " + service.desktopMessage();
        panelStatus.setText(text);
        if (!wantPanel && !desktopOpened && service.displayReady() && hasWindowFocus()) openDesktop();
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused) desktopChanged();
    }

    private void openDesktop() {
        desktopOpened = true;
        try {
            startActivity(new Intent().setClassName(ArchService.X11_PACKAGE, "com.termux.x11.MainActivity").addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        } catch (Exception error) {
            panelStatus.setText("Impossibile aprire Termux:X11: " + error);
        }
    }

    private void showInstaller() {
        if (status == null) {
            root.removeAllViews();
            terminal = null;
            panelStatus = null;
            int pad = dp(20);
            TextView title = new TextView(this);
            title.setText("ArchDroid — Arch Linux ARM su Android");
            title.setTextSize(24);
            title.setTextColor(Color.WHITE);
            title.setPadding(pad, pad, pad, dp(8));
            root.addView(title);
            status = new TextView(this);
            status.setTextSize(16);
            status.setTextColor(Color.LTGRAY);
            status.setPadding(pad, 0, pad, dp(8));
            root.addView(status);
            progress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
            progress.setMax(1000);
            progress.setPadding(pad, 0, pad, dp(8));
            root.addView(progress, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
            installButton = new Button(this);
            installButton.setOnClickListener(view -> { if (service != null) { service.install(); installChanged(); } });
            LinearLayout.LayoutParams wrap = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            wrap.leftMargin = pad;
            root.addView(installButton, wrap);
            log = new TextView(this);
            log.setTypeface(Typeface.MONOSPACE);
            log.setTextSize(12);
            log.setTextColor(Color.GREEN);
            log.setPadding(pad, dp(8), pad, pad);
            log.setTextIsSelectable(true);
            logScroll = new ScrollView(this);
            logScroll.addView(log);
            root.addView(logScroll, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
            ready("installer");
            if (autoInstall) { autoInstall = false; service.install(); }
        }
        installChanged();
    }

    @Override public void installChanged() {
        if (service == null) return;
        if (service.runtime().desktopInstalled() && service.state() != ArchService.State.INSTALLING) { render(); return; }
        if (status == null) { showInstaller(); return; }
        ArchService.State state = service.state();
        long done = service.done(), total = service.total();
        long free = new StatFs(getFilesDir().getPath()).getAvailableBytes() >> 20;
        if (state == ArchService.State.INSTALLING) {
            String text = service.phase();
            if (total > 0) text += String.format(Locale.ROOT, ": %d / %d MiB (%.1f%%)", done >> 20, total >> 20, 100.0 * done / total);
            status.setText(text.isEmpty() ? "Avvio installazione..." : text);
            progress.setIndeterminate(total <= 0);
            if (total > 0) progress.setProgress((int) (1000 * done / total));
        } else if (state == ArchService.State.FAILED) {
            status.setText("Installazione fallita: " + service.failure());
            progress.setIndeterminate(false);
            progress.setProgress(0);
        } else {
            status.setText((service.runtime().installed() ? "Arch Linux è installato; manca il desktop KDE Plasma. "
                : "Verranno installati Arch Linux ARM (download ~0,9 GB) e KDE Plasma 6.7.5. ")
                + "Plasma richiede lo snapshot di pacchetti in Android/data/it.archdroid.app/files/plasma-repo. "
                + "Spazio libero: " + free + " MiB. Si consiglia il Wi-Fi; richiede 15-25 minuti.");
            progress.setIndeterminate(false);
            progress.setProgress(0);
        }
        progress.setVisibility(state == ArchService.State.INSTALLING ? View.VISIBLE : View.INVISIBLE);
        installButton.setEnabled(state != ArchService.State.INSTALLING);
        installButton.setText(state == ArchService.State.FAILED ? "Riprova installazione" : "Installa");
        String text = service.installLog();
        if (!text.contentEquals(log.getText())) {
            log.setText(text);
            logScroll.post(() -> logScroll.fullScroll(View.FOCUS_DOWN));
        }
    }

    private void showTerminal() {
        if (terminal != null) return;
        TerminalSession session;
        try { session = service.startSession(); }
        catch (Exception error) {
            Log.e(Logs.TAG, "FAIL run=" + run, error);
            Logs.write(this, "runtime", "START FAILED " + error);
            new AlertDialog.Builder(this).setTitle("Avvio di Arch Linux fallito").setMessage(error.toString())
                .setPositiveButton("Chiudi", null).show();
            return;
        }
        root.removeAllViews();
        status = null;
        panelStatus = null;
        terminal = new TerminalView(this, null);
        terminal.setTerminalViewClient(this);
        terminal.setTextSize(textSize);
        terminal.setTypeface(Typeface.MONOSPACE);
        terminal.setFocusable(true);
        terminal.setFocusableInTouchMode(true);
        terminal.setKeepScreenOn(true);
        terminal.attachSession(session);
        root.addView(terminal, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        root.addView(extraKeys(), new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        terminal.requestFocus();
        ready("terminal");
    }

    private void ready(String screen) {
        if (readyLogged && screen.equals("installer")) return;
        readyLogged = true;
        Logs.write(this, "android", "READY run=" + run + " versionCode=" + BuildConfig.VERSION_CODE + " screen=" + screen
            + " android=" + Build.VERSION.RELEASE + "/API" + Build.VERSION.SDK_INT + " device=" + Build.MANUFACTURER + " " + Build.MODEL);
    }

    // ---- extra keys ------------------------------------------------------

    private View extraKeys() {
        LinearLayout row = new LinearLayout(this);
        row.setBackgroundColor(0xff202020);
        String[] labels = {"⋮", "ESC", "TAB", "CTRL", "ALT", "←", "↓", "↑", "→", "HOME", "END", "PGUP", "PGDN", "-", "/", "|", "~", "⌨"};
        int[] codes = {0, KeyEvent.KEYCODE_ESCAPE, KeyEvent.KEYCODE_TAB, 0, 0, KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_DOWN,
            KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_MOVE_HOME, KeyEvent.KEYCODE_MOVE_END,
            KeyEvent.KEYCODE_PAGE_UP, KeyEvent.KEYCODE_PAGE_DOWN, 0, 0, 0, 0, 0};
        for (int i = 0; i < labels.length; i++) {
            final String label = labels[i];
            final int code = codes[i];
            Button key = new Button(this, null, android.R.attr.borderlessButtonStyle);
            key.setText(label);
            key.setTextColor(Color.WHITE);
            key.setAllCaps(false);
            key.setMinWidth(dp(52));
            key.setMinimumWidth(dp(52));
            key.setFocusable(false);
            if (label.equals("CTRL")) ctrlButton = key;
            if (label.equals("ALT")) altButton = key;
            key.setOnClickListener(view -> {
                if (terminal == null) return;
                switch (label) {
                    case "CTRL": ctrl = !ctrl; modifiers(); break;
                    case "ALT": alt = !alt; modifiers(); break;
                    case "⌨": getSystemService(InputMethodManager.class).toggleSoftInput(InputMethodManager.SHOW_FORCED, 0); break;
                    case "⋮": menu(view); break;
                    default:
                        if (code != 0) {
                            int state = (ctrl ? KeyEvent.META_CTRL_ON : 0) | (alt ? KeyEvent.META_ALT_ON : 0);
                            terminal.handleKeyCode(code, state);
                        } else terminal.inputCodePoint(label.codePointAt(0), ctrl, alt);
                        ctrl = alt = false;
                        modifiers();
                }
            });
            row.addView(key, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, dp(44)));
        }
        HorizontalScrollView scroll = new HorizontalScrollView(this);
        scroll.setHorizontalScrollBarEnabled(false);
        scroll.addView(row);
        return scroll;
    }

    private void modifiers() {
        if (ctrlButton != null) ctrlButton.setTextColor(ctrl ? Color.CYAN : Color.WHITE);
        if (altButton != null) altButton.setTextColor(alt ? Color.CYAN : Color.WHITE);
    }

    private void menu(View anchor) {
        PopupMenu popup = new PopupMenu(this, anchor);
        popup.getMenu().add(0, 1, 0, "Incolla");
        popup.getMenu().add(0, 2, 0, "Stato del sistema");
        popup.getMenu().add(0, 3, 0, "Riavvia shell");
        popup.getMenu().add(0, 4, 0, "Arresta Arch Linux ed esci");
        popup.getMenu().add(0, 5, 0, "Reinstalla Arch Linux...");
        popup.setOnMenuItemClickListener(item -> {
            switch (item.getItemId()) {
                case 1: onPasteTextFromClipboard(terminal.getCurrentSession()); break;
                case 2: showStatus(); break;
                case 3: restartSession(); break;
                case 4: quit(); break;
                case 5:
                    new AlertDialog.Builder(this).setTitle("Reinstallare Arch Linux?")
                        .setMessage("Il rootfs attuale e TUTTI i dati al suo interno verranno eliminati definitivamente.")
                        .setNegativeButton("Annulla", null)
                        .setPositiveButton("Elimina e reinstalla", (dialog, which) -> {
                            service.stopDesktop();
                            service.stopSession();
                            service.runtime().marker.delete();
                            service.runtime().desktopMarker.delete();
                            terminal = null;
                            status = null;
                            render();
                        }).show();
                    break;
            }
            return true;
        });
        popup.show();
    }

    private void restartSession() {
        service.stopSession();
        terminal = null;
        render();
    }

    private void quit() {
        startService(new Intent(this, ArchService.class).setAction(ArchService.ACTION_STOP));
        finishAndRemoveTask();
    }

    private void showStatus() {
        TextView text = new TextView(this);
        text.setTypeface(Typeface.MONOSPACE);
        text.setTextIsSelectable(true);
        text.setPadding(dp(20), dp(12), dp(20), dp(12));
        text.setText("Raccolta diagnostica...");
        ScrollView scroll = new ScrollView(this);
        scroll.addView(text);
        new AlertDialog.Builder(this).setTitle("SYSTEM STATUS").setView(scroll).setPositiveButton("Chiudi", null).show();
        final ArchService target = service;
        new Thread(() -> {
            String report = Diagnostics.report(this, target);
            Logs.write(this, "android", "STATUS\n" + report);
            runOnUiThread(() -> text.setText(report));
        }, "archdroid-status").start();
    }

    @Override public void sessionFinished(int exitCode) {
        if (isFinishing() || isDestroyed()) return;
        new AlertDialog.Builder(this).setTitle("Shell terminata").setMessage("Exit code: " + exitCode)
            .setCancelable(false)
            .setPositiveButton("Riavvia", (dialog, which) -> restartSession())
            .setNegativeButton("Esci", (dialog, which) -> quit()).show();
    }

    private int dp(int value) { return (int) (value * getResources().getDisplayMetrics().density); }

    // ---- TerminalViewClient ---------------------------------------------

    @Override public float onScale(float scale) {
        if (scale < 0.9f || scale > 1.1f) {
            textSize = Math.max(dp(8), Math.min(dp(40), textSize + (scale > 1 ? dp(1) : -dp(1))));
            terminal.setTextSize(textSize);
            return 1.0f;
        }
        return scale;
    }
    @Override public void onSingleTapUp(MotionEvent event) {
        terminal.requestFocus();
        getSystemService(InputMethodManager.class).showSoftInput(terminal, 0);
    }
    @Override public boolean shouldBackButtonBeMappedToEscape() { return false; }
    @Override public boolean shouldEnforceCharBasedInput() { return true; }
    @Override public boolean shouldUseCtrlSpaceWorkaround() { return false; }
    @Override public boolean isTerminalViewSelected() { return true; }
    @Override public void copyModeChanged(boolean copyMode) { }
    @Override public boolean onKeyDown(int keyCode, KeyEvent event, TerminalSession session) { return false; }
    @Override public boolean onKeyUp(int keyCode, KeyEvent event) { return false; }
    @Override public boolean onLongPress(MotionEvent event) { return false; }
    @Override public boolean readControlKey() { return ctrl; }
    @Override public boolean readAltKey() { return alt; }
    @Override public boolean readShiftKey() { return false; }
    @Override public boolean readFnKey() { return false; }
    @Override public boolean onCodePoint(int codePoint, boolean ctrlDown, TerminalSession session) {
        if (ctrl || alt) root.post(() -> { ctrl = alt = false; modifiers(); });
        return false;
    }
    @Override public void onEmulatorSet() { }

    // ---- TerminalSessionClient (forwarded by ArchService) ----------------

    @Override public void onTextChanged(TerminalSession session) { if (terminal != null) terminal.onScreenUpdated(); }
    @Override public void onTitleChanged(TerminalSession session) { }
    @Override public void onSessionFinished(TerminalSession session) { }
    @Override public void onCopyTextToClipboard(TerminalSession session, String text) {
        getSystemService(ClipboardManager.class).setPrimaryClip(ClipData.newPlainText("ArchDroid", text));
    }
    @Override public void onPasteTextFromClipboard(TerminalSession session) {
        ClipData clip = getSystemService(ClipboardManager.class).getPrimaryClip();
        if (clip == null || clip.getItemCount() == 0 || session == null || session.getEmulator() == null) return;
        CharSequence text = clip.getItemAt(0).coerceToText(this);
        if (text != null && text.length() > 0) session.getEmulator().paste(text.toString());
    }
    @Override public void onBell(TerminalSession session) { }
    @Override public void onColorsChanged(TerminalSession session) { }
    @Override public void onTerminalCursorStateChange(boolean state) { }
    @Override public Integer getTerminalCursorStyle() { return null; }
    @Override public void logError(String tag, String message) { Log.e(Logs.TAG, tag + ": " + message); }
    @Override public void logWarn(String tag, String message) { Log.w(Logs.TAG, tag + ": " + message); }
    @Override public void logInfo(String tag, String message) { Log.i(Logs.TAG, tag + ": " + message); }
    @Override public void logDebug(String tag, String message) { }
    @Override public void logVerbose(String tag, String message) { }
    @Override public void logStackTraceWithMessage(String tag, String message, Exception error) { Log.e(Logs.TAG, tag + ": " + message, error); }
    @Override public void logStackTrace(String tag, Exception error) { Log.e(Logs.TAG, tag, error); }
}
