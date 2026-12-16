package it.archdroid.app;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Binder;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import com.termux.terminal.TerminalSession;
import com.termux.terminal.TerminalSessionClient;
import java.util.List;

/**
 * Foreground owner of the installer thread and of the terminal session, so
 * neither dies when the Activity is closed or recreated.
 */
public final class ArchService extends Service {
    static final String ACTION_STOP = "it.archdroid.app.STOP";
    enum State { IDLE, INSTALLING, FAILED }

    interface Ui {
        void installChanged();
        void sessionFinished(int exitCode);
        void desktopChanged();
    }
    enum Desktop { STOPPED, STARTING, RUNNING, FAILED }
    static final String X11_PACKAGE = "com.termux.x11";

    final class Local extends Binder { ArchService service() { return ArchService.this; } }

    private final Handler main = new Handler(Looper.getMainLooper());
    private final StringBuilder installLog = new StringBuilder();
    private ArchRuntime runtime;
    private PowerManager.WakeLock wakeLock;
    private volatile State state = State.IDLE;
    private volatile String phase = "";
    private volatile long done = -1, total = -1;
    private String failure;
    private TerminalSession session;
    private Ui ui;
    /** Forwards terminal callbacks to the attached Activity, if any. */
    TerminalSessionClient delegate;

    @Override public void onCreate() {
        super.onCreate();
        runtime = new ArchRuntime(this);
        NotificationChannel channel = new NotificationChannel("session", "Sessione Arch Linux", NotificationManager.IMPORTANCE_LOW);
        getSystemService(NotificationManager.class).createNotificationChannel(channel);
        wakeLock = getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "ArchDroid:install");
        startForeground(1, notification("Pronto"), ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE);
    }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent != null && ACTION_STOP.equals(intent.getAction())) {
            if (state == State.INSTALLING) return START_NOT_STICKY; // never abandon a half-written rootfs silently
            stopDesktop();
            stopSession();
            stopForeground(STOP_FOREGROUND_REMOVE);
            stopSelf();
        }
        return START_NOT_STICKY;
    }

    @Override public IBinder onBind(Intent intent) { return new Local(); }

    @Override public void onDestroy() {
        stopDesktop();
        stopSession();
        super.onDestroy();
    }

    private Notification notification(String text) {
        PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, MainActivity.class).putExtra("panel", true), PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        PendingIntent stop = PendingIntent.getService(this, 1, new Intent(this, ArchService.class).setAction(ACTION_STOP), PendingIntent.FLAG_IMMUTABLE);
        return new Notification.Builder(this, "session").setSmallIcon(android.R.drawable.ic_menu_manage)
            .setContentTitle("ArchDroid").setContentText(text).setContentIntent(open).setOngoing(true)
            .addAction(new Notification.Action.Builder(null, "Arresta", stop).build()).build();
    }

    private void notifyText(String text) {
        getSystemService(NotificationManager.class).notify(1, notification(text));
    }

    ArchRuntime runtime() { return runtime; }
    State state() { return state; }
    String phase() { return phase; }
    long done() { return done; }
    long total() { return total; }
    String failure() { return failure; }
    String installLog() { synchronized (installLog) { return installLog.toString(); } }
    void attach(Ui ui) { this.ui = ui; }

    /** Starts the installation once; progress is polled/observed through {@link Ui}. */
    void install() {
        if (state == State.INSTALLING || runtime.desktopInstalled()) return;
        state = State.INSTALLING;
        failure = null;
        synchronized (installLog) { installLog.setLength(0); }
        wakeLock.acquire(3 * 60 * 60 * 1000L);
        notifyText("Installazione di Arch Linux in corso");
        Installer installer = new Installer(this, runtime, new Installer.Listener() {
            @Override public void log(String line) {
                synchronized (installLog) {
                    installLog.append(line).append('\n');
                    if (installLog.length() > 60000) installLog.delete(0, installLog.length() - 40000);
                }
                changed();
            }
            @Override public void progress(String name, long current, long size) {
                phase = name; done = current; total = size;
                changed();
            }
        });
        new Thread(() -> {
            String error = null;
            try { installer.install(); }
            catch (Throwable problem) {
                error = problem.toString();
                Logs.write(this, "install", "ERRORE: " + android.util.Log.getStackTraceString(problem));
            }
            final String result = error;
            main.post(() -> {
                if (wakeLock.isHeld()) wakeLock.release();
                failure = result;
                state = result == null ? State.IDLE : State.FAILED;
                if (result != null) synchronized (installLog) { installLog.append("ERRORE: ").append(result).append('\n'); }
                notifyText(result == null ? "Arch Linux installato" : "Installazione fallita");
                if (ui != null) ui.installChanged();
            });
        }, "archdroid-install").start();
    }

    private void changed() { main.post(() -> { if (ui != null) ui.installChanged(); }); }

    // ---- desktop: Android-side X server (Termux:X11) + guest Plasma session ----

    private volatile Desktop desktop = Desktop.STOPPED;
    private volatile String desktopMessage = "";
    private volatile boolean displayReady;
    private Process xserver, plasma;
    private int generation;

    Desktop desktop() { return desktop; }
    String desktopMessage() { return desktopMessage; }
    /** True once the X socket exists, i.e. the Termux:X11 Activity has something to show. */
    boolean displayReady() { return displayReady; }

    String x11Apk() {
        try { return getPackageManager().getApplicationInfo(X11_PACKAGE, 0).sourceDir; }
        catch (android.content.pm.PackageManager.NameNotFoundException missing) { return null; }
    }

    private void desktopState(Desktop next, String message) {
        desktop = next;
        desktopMessage = message;
        Logs.write(this, "display", next + " " + message);
        main.post(() -> {
            notifyText(next == Desktop.RUNNING ? "Desktop Plasma attivo" : next == Desktop.STARTING ? "Avvio del desktop..." : next == Desktop.FAILED ? "Desktop: errore" : "Pronto");
            if (ui != null) ui.desktopChanged();
        });
    }

    private void pump(Process process, String component) {
        new Thread(() -> {
            try (java.io.BufferedReader reader = new java.io.BufferedReader(new java.io.InputStreamReader(process.getInputStream()))) {
                for (String line; (line = reader.readLine()) != null; ) Logs.write(this, component, line);
            } catch (java.io.IOException ignored) { }
        }, "archdroid-" + component).start();
    }

    synchronized void startDesktop() {
        if (desktop == Desktop.STARTING || desktop == Desktop.RUNNING) return;
        final int run = ++generation;
        displayReady = false;
        desktopState(Desktop.STARTING, "avvio del server X");
        new Thread(() -> {
            try {
                String apk = x11Apk();
                if (apk == null) throw new java.io.IOException("Termux:X11 (com.termux.x11) non è installato");
                runtime.prepareHost();
                runtime.installGuestAssets();
                java.io.File guestTmp = new java.io.File(runtime.rootfs, "tmp");
                java.io.File socket = new java.io.File(guestTmp, ".X11-unix/X1");
                java.io.File ready = new java.io.File(guestTmp, "archdroid-run/ready");
                ready.delete();
                socket.delete();
                new java.io.File(guestTmp, ".X1-lock").delete();
                // CmdEntryPoint runs the X server in this UID and hands the
                // rendering connection to the Termux:X11 Activity over Binder.
                ProcessBuilder builder = new ProcessBuilder("/system/bin/app_process", "-Xnoimage-dex2oat", "/",
                    "--nice-name=archdroid-x11", "com.termux.x11.CmdEntryPoint", ":1").redirectErrorStream(true).directory(runtime.files);
                builder.environment().remove("LD_LIBRARY_PATH");
                builder.environment().remove("LD_PRELOAD");
                builder.environment().put("CLASSPATH", apk);
                builder.environment().put("TMPDIR", guestTmp.getPath());
                // Guest /usr/share/X11/xkb is an absolute symlink, meaningless outside PRoot:
                // resolve it against the rootfs for the Android-side server.
                java.io.File xkb = new java.io.File(runtime.rootfs, "usr/share/X11/xkb");
                java.nio.file.Path xkbPath = xkb.toPath();
                if (java.nio.file.Files.isSymbolicLink(xkbPath)) {
                    String target = java.nio.file.Files.readSymbolicLink(xkbPath).toString();
                    xkb = target.startsWith("/") ? new java.io.File(runtime.rootfs, target.substring(1)) : new java.io.File(xkb.getParentFile(), target);
                }
                if (!new java.io.File(xkb, "rules").isDirectory()) throw new java.io.IOException("Dati XKB mancanti nel guest: " + xkb);
                builder.environment().put("XKB_CONFIG_ROOT", xkb.getPath());
                builder.environment().put("TERMUX_X11_DEBUG", "1");
                Process server = builder.start();
                synchronized (this) { xserver = server; }
                pump(server, "display");
                for (int n = 0; n < 150 && !socket.exists(); n++) {
                    if (!server.isAlive()) throw new java.io.IOException("Il server X è terminato (exit " + server.exitValue() + "), vedi display.log");
                    Thread.sleep(100);
                }
                if (!socket.exists()) throw new java.io.IOException("Il socket X11 non è comparso, vedi display.log");
                displayReady = true;
                desktopState(Desktop.STARTING, "avvio di KWin e Plasma (fino a 2 minuti)");
                Process session = runtime.start("/usr/bin/env", "ARCHDROID_SCALE=" + scale(), "ARCHDROID_SCALE_FORCE=" + (takeScaleChange() ? "1" : "0"), "/usr/bin/dbus-run-session", "--", "/bin/bash", "/usr/local/lib/archdroid/session.sh");
                synchronized (this) { plasma = session; }
                pump(session, "plasma");
                for (int n = 0; n < 240 && !ready.exists(); n++) {
                    if (!session.isAlive()) throw new java.io.IOException("La sessione Plasma è terminata (exit " + session.exitValue() + "), vedi plasma.log");
                    Thread.sleep(500);
                }
                if (!ready.exists()) throw new java.io.IOException("Plasma non è diventato pronto in 2 minuti, vedi plasma.log");
                desktopState(Desktop.RUNNING, "Plasma attivo");
                int code = session.waitFor();
                if (run == generation) { stopProcesses(); desktopState(code == 0 ? Desktop.STOPPED : Desktop.FAILED, "sessione terminata, exit " + code); }
            } catch (Throwable problem) {
                if (run == generation) { stopProcesses(); displayReady = false; desktopState(Desktop.FAILED, String.valueOf(problem.getMessage())); }
            }
        }, "archdroid-desktop").start();
    }

    /** KWin output scales offered in the panel; "1" is the verified baseline. */
    static final String[] SCALES = {"1", "1.25", "1.5", "1.75", "2"};

    String scale() {
        String value = getSharedPreferences("archdroid", MODE_PRIVATE).getString("scale", "1");
        return java.util.Arrays.asList(SCALES).contains(value) ? value : "1";
    }

    /** True once after the panel changed the scale: only then it overrides Plasma's own setting. */
    private boolean scaleChanged;

    private synchronized boolean takeScaleChange() { boolean changed = scaleChanged; scaleChanged = false; return changed; }

    synchronized void setScale(String value) {
        scaleChanged = true;
        getSharedPreferences("archdroid", MODE_PRIVATE).edit().putString("scale", value).apply();
        Logs.write(this, "android", "desktop scale set to " + value);
    }

    private synchronized void stopProcesses() {
        if (plasma != null) { plasma.destroy(); plasma = null; }
        if (xserver != null) { xserver.destroy(); xserver = null; }
    }

    synchronized void stopDesktop() {
        if (desktop == Desktop.STOPPED && xserver == null && plasma == null) return;
        generation++;
        stopProcesses();
        displayReady = false;
        desktopState(Desktop.STOPPED, "arrestato");
    }

    TerminalSession session() { return session; }

    /** Returns the running session or starts a login shell in the guest. */
    TerminalSession startSession() throws Exception {
        if (session != null && session.isRunning()) return session;
        runtime.prepareHost();
        List<String> command = runtime.command("xterm-256color", "/bin/bash", "-l");
        Logs.write(this, "runtime", "START command=" + command);
        session = new TerminalSession(runtime.proot, runtime.files.getPath(), command.toArray(new String[0]),
            runtime.hostEnvironment(), 5000, new TerminalSessionClient() {
                @Override public void onTextChanged(TerminalSession s) { if (delegate != null) delegate.onTextChanged(s); }
                @Override public void onTitleChanged(TerminalSession s) { if (delegate != null) delegate.onTitleChanged(s); }
                @Override public void onSessionFinished(TerminalSession s) {
                    int code = s.getExitStatus();
                    Logs.write(ArchService.this, "runtime", "EXIT code=" + code);
                    if (s != session) return;
                    notifyText("Shell terminata (exit " + code + ")");
                    if (ui != null) ui.sessionFinished(code);
                }
                @Override public void onCopyTextToClipboard(TerminalSession s, String text) { if (delegate != null) delegate.onCopyTextToClipboard(s, text); }
                @Override public void onPasteTextFromClipboard(TerminalSession s) { if (delegate != null) delegate.onPasteTextFromClipboard(s); }
                @Override public void onBell(TerminalSession s) { }
                @Override public void onColorsChanged(TerminalSession s) { if (delegate != null) delegate.onColorsChanged(s); }
                @Override public void onTerminalCursorStateChange(boolean enabled) { if (delegate != null) delegate.onTerminalCursorStateChange(enabled); }
                @Override public Integer getTerminalCursorStyle() { return null; }
                @Override public void logError(String tag, String message) { android.util.Log.e(Logs.TAG, tag + ": " + message); }
                @Override public void logWarn(String tag, String message) { android.util.Log.w(Logs.TAG, tag + ": " + message); }
                @Override public void logInfo(String tag, String message) { android.util.Log.i(Logs.TAG, tag + ": " + message); }
                @Override public void logDebug(String tag, String message) { }
                @Override public void logVerbose(String tag, String message) { }
                @Override public void logStackTraceWithMessage(String tag, String message, Exception error) { android.util.Log.e(Logs.TAG, tag + ": " + message, error); }
                @Override public void logStackTrace(String tag, Exception error) { android.util.Log.e(Logs.TAG, tag, error); }
            });
        notifyText("Shell Arch Linux attiva");
        return session;
    }

    void stopSession() {
        if (session != null && session.isRunning()) {
            Logs.write(this, "runtime", "STOP pid=" + session.getPid());
            session.finishIfRunning();
        }
        session = null;
    }
}
