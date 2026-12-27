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

    final class Local extends Binder { ArchService service() { return ArchService.this; } }

    private final Handler main = new Handler(Looper.getMainLooper());
    private final StringBuilder installLog = new StringBuilder();
    private ArchRuntime runtime;
    private PowerManager.WakeLock wakeLock;
    private volatile State state = State.IDLE;
    private volatile String phase = "";
    private volatile long done = -1, total = -1;
    private String failure;
    private volatile TerminalSession session;
    private Ui ui;
    /** Forwards terminal callbacks to the attached Activity, if any. */
    TerminalSessionClient delegate;
    private AudioBridge audio;
    private CameraBridge cameraFront, cameraBack;

    @Override public void onCreate() {
        super.onCreate();
        runtime = new ArchRuntime(this);
        audio = new AudioBridge(this, new java.io.File(runtime.rootfs, "tmp/archdroid-run"));
        audio.setMicrophone(microphone());
        cameraFront = new CameraBridge(this, new java.io.File(runtime.rootfs, "tmp/archdroid-run"), true);
        cameraBack = new CameraBridge(this, new java.io.File(runtime.rootfs, "tmp/archdroid-run"), false);
        NotificationChannel channel = new NotificationChannel("session", "Sessione Arch Linux", NotificationManager.IMPORTANCE_LOW);
        getSystemService(NotificationManager.class).createNotificationChannel(channel);
        wakeLock = getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "ArchDroid:install");
        startForeground(1, notification("Pronto"), ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE);
        // Protected system broadcast: no export flag needed. Sticky, so it fires at once.
        registerReceiver(batteryReceiver, new android.content.IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        main.postDelayed(batteryRefresh, BATTERY_REFRESH_MS);
        if (CpuStat.needed()) {
            CpuStat cpu = new CpuStat(runtime.fakeProc);
            cpuTimer = java.util.concurrent.Executors.newSingleThreadScheduledExecutor(r -> new Thread(r, "archdroid-cpu"));
            cpuTimer.scheduleWithFixedDelay(() -> {
                if (!linuxRunning()) return;
                try {
                    cpu.update();
                } catch (java.io.IOException | RuntimeException e) {
                    if (!cpuFailed) Logs.write(this, "android", "CPU usage for Linux: " + e);
                    cpuFailed = true;
                }
            }, 0, 1, java.util.concurrent.TimeUnit.SECONDS);
        }
        network = new NetStat(this, runtime);
        network.start();
    }

    private java.util.concurrent.ScheduledExecutorService cpuTimer; // CpuStat, every second while Linux runs
    private boolean cpuFailed;

    /** The desktop or a terminal: someone may read the live files. Any thread. */
    boolean linuxRunning() {
        TerminalSession shell = session;
        return desktop == Desktop.STARTING || desktop == Desktop.RUNNING || (shell != null && shell.isRunning());
    }

    private NetStat network;

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent != null && ACTION_STOP.equals(intent.getAction())) {
            if (state == State.INSTALLING) return START_NOT_STICKY; // never abandon a half-written rootfs silently
            closed();
            stopDesktop();
            stopSession();
            stopForeground(STOP_FOREGROUND_REMOVE);
            stopSelf();
        }
        return START_NOT_STICKY;
    }

    @Override public IBinder onBind(Intent intent) { return new Local(); }

    @Override public void onDestroy() {
        unregisterReceiver(batteryReceiver);
        main.removeCallbacks(batteryRefresh);
        if (cpuTimer != null) cpuTimer.shutdownNow();
        network.stop();
        stopDesktop();
        stopSession();
        super.onDestroy();
    }

    // ---- battery: Android state -> guest /tmp/archdroid-battery -> archdroid-upower -> Plasma ----

    private static final long BATTERY_REFRESH_MS = 30_000; // current/charge change without broadcasts
    private Intent lastBattery;
    private final android.content.BroadcastReceiver batteryReceiver = new android.content.BroadcastReceiver() {
        @Override public void onReceive(android.content.Context context, Intent intent) {
            lastBattery = intent;
            writeBattery();
        }
    };
    private final Runnable batteryRefresh = new Runnable() {
        @Override public void run() {
            writeBattery();
            main.postDelayed(this, BATTERY_REFRESH_MS);
        }
    };

    /** key=value lines read by archdroid-upower.c (see its parse()). */
    private void writeBattery() {
        Intent b = lastBattery;
        java.io.File tmp = new java.io.File(runtime.rootfs, "tmp");
        if (b == null || !tmp.isDirectory()) return;
        android.os.BatteryManager manager = getSystemService(android.os.BatteryManager.class);
        int level = b.getIntExtra(android.os.BatteryManager.EXTRA_LEVEL, -1), max = b.getIntExtra(android.os.BatteryManager.EXTRA_SCALE, 100);
        if (level < 0 || max <= 0) return;
        String status;
        switch (b.getIntExtra(android.os.BatteryManager.EXTRA_STATUS, 1)) {
            case android.os.BatteryManager.BATTERY_STATUS_CHARGING: status = "charging"; break;
            case android.os.BatteryManager.BATTERY_STATUS_DISCHARGING: status = "discharging"; break;
            case android.os.BatteryManager.BATTERY_STATUS_NOT_CHARGING: status = "not_charging"; break;
            case android.os.BatteryManager.BATTERY_STATUS_FULL: status = "full"; break;
            default: status = "unknown";
        }
        StringBuilder out = new StringBuilder();
        out.append("level=").append(String.format(java.util.Locale.ROOT, "%.1f", 100.0 * level / max)).append('\n');
        out.append("status=").append(status).append('\n');
        out.append("plugged=").append(b.getIntExtra(android.os.BatteryManager.EXTRA_PLUGGED, 0) != 0 ? 1 : 0).append('\n');
        out.append("present=").append(b.getBooleanExtra(android.os.BatteryManager.EXTRA_PRESENT, true) ? 1 : 0).append('\n');
        out.append("temperature=").append(b.getIntExtra(android.os.BatteryManager.EXTRA_TEMPERATURE, 0) / 10.0).append('\n');
        out.append("voltage=").append(b.getIntExtra(android.os.BatteryManager.EXTRA_VOLTAGE, 0) / 1000.0).append('\n');
        String technology = b.getStringExtra(android.os.BatteryManager.EXTRA_TECHNOLOGY);
        if (technology != null) out.append("technology=").append(technology.replace('\n', ' ')).append('\n');
        // Documented as µAh/µA, but some vendors (this HONOR: 9726, -324) report mAh/mA.
        // No device battery is under 100 mAh, and a running tablet draws more than 10 mA.
        long charge = manager.getIntProperty(android.os.BatteryManager.BATTERY_PROPERTY_CHARGE_COUNTER);
        if (charge > 0 && charge != Integer.MAX_VALUE) {
            if (charge < 100_000) charge *= 1000;
            out.append("charge_uah=").append(charge).append('\n');
        }
        long current = manager.getIntProperty(android.os.BatteryManager.BATTERY_PROPERTY_CURRENT_NOW);
        if (current != Integer.MIN_VALUE && current != 0) {
            if (Math.abs(current) < 10_000) current *= 1000;
            out.append("current_ua=").append(current).append('\n');
        }
        long toFull = manager.computeChargeTimeRemaining();
        if (toFull > 0) out.append("time_to_full_s=").append(toFull / 1000).append('\n');
        java.io.File file = new java.io.File(tmp, "archdroid-battery"), next = new java.io.File(tmp, "archdroid-battery.new");
        try {
            java.nio.file.Files.write(next.toPath(), out.toString().getBytes(java.nio.charset.StandardCharsets.US_ASCII));
            java.nio.file.Files.move(next.toPath(), file.toPath(), java.nio.file.StandardCopyOption.REPLACE_EXISTING, java.nio.file.StandardCopyOption.ATOMIC_MOVE);
        } catch (java.io.IOException e) {
            Logs.write(this, "android", "battery file: " + e.getMessage());
        }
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

    private volatile String extrasResult;

    /** Outcome of the last optional programs' installation, returned once (null = nothing to report). */
    String takeExtrasResult() {
        String result = extrasResult;
        extrasResult = null;
        return result;
    }

    /**
     * Starts the installation once (missing stages, then the optional programs in {@code extras},
     * ids of {@link ArchRuntime#EXTRAS}); progress is polled/observed through {@link Ui}.
     * Packages are upgraded meanwhile, so the desktop must not be running.
     */
    void install(java.util.Collection<String> extras) {
        if (state == State.INSTALLING || desktop == Desktop.STARTING || desktop == Desktop.RUNNING) return;
        if (runtime.desktopInstalled() && extras.isEmpty()) return;
        final java.util.List<String> wanted = new java.util.ArrayList<>(extras);
        final String desktopUser = user();
        extrasResult = null;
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
            try {
                java.util.List<String> failed = installer.install(wanted, desktopUser);
                if (!wanted.isEmpty()) {
                    StringBuilder text = new StringBuilder();
                    for (String id : wanted) text.append(failed.contains(id) ? "✗ " : "✓ ").append(ArchRuntime.extraTitle(id))
                        .append(failed.contains(id) ? ": non installato" : ": installato").append('\n');
                    if (!failed.isEmpty()) text.append("\nArch e il desktop non sono toccati. Riprova da Pannello di controllo > Programmi aggiuntivi; "
                        + "dettagli in Stato del sistema.");
                    extrasResult = text.toString().trim();
                }
            }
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

    // ---- desktop: guest session (archdroid-display + kwin_wayland + Plasma), shown by DisplayView ----

    private volatile Desktop desktop = Desktop.STOPPED;
    private volatile String desktopMessage = "";
    private Process plasma;
    private int generation;

    Desktop desktop() { return desktop; }
    String desktopMessage() { return desktopMessage; }
    /** Unix socket of the guest's archdroid-display (host path of /tmp/archdroid-run/display.sock). */
    java.io.File displaySocket() { return new java.io.File(runtime.rootfs, "tmp/archdroid-run/display.sock"); }
    boolean displayReady() { return displaySocket().exists(); }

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

    // ---- resuming: reopen the programs that were open when Android closed everything ----
    //
    // "desktop_open" = user of a desktop that nobody closed on purpose; set when Plasma is up,
    // removed by "Arresta tutto ed esci" and by a logout. "reopening" stays set until a reopened
    // desktop has lasted a while: if it is still there at the next start, that start reopens nothing.

    private static final long REOPENED_OK_MS = 60_000;
    private boolean resumeTried;

    private android.content.SharedPreferences preferences() { return getSharedPreferences("archdroid", MODE_PRIVATE); }

    boolean resumeEnabled() { return preferences().getBoolean("resume", true); }

    void setResume(boolean on) { preferences().edit().putBoolean("resume", on).apply(); }

    /** Desktop interrupted and not yet resumed: start it without asking. True once per app process. */
    boolean takeResume() {
        if (resumeTried || desktop != Desktop.STOPPED || !interrupted()) return false;
        resumeTried = true;
        return true;
    }

    private boolean interrupted() {
        String user = user();
        return resumeEnabled() && user != null && user.equals(preferences().getString("desktop_open", null));
    }

    /** The user closed the desktop: the next start is a fresh one. */
    private void closed() { preferences().edit().remove("desktop_open").remove("reopening").commit(); }

    /** Whether this start reopens the programs; commit(): a crash right after must find it written. */
    private boolean reopen() {
        if (!interrupted()) return false;
        boolean failed = preferences().getBoolean("reopening", false);
        if (failed) Logs.write(this, "android", "the last attempt to reopen programs did not end well: starting without them");
        preferences().edit().putBoolean("reopening", !failed).commit();
        return !failed;
    }

    synchronized void startDesktop() {
        if (desktop == Desktop.STARTING || desktop == Desktop.RUNNING) return;
        resumeTried = true;
        final int run = ++generation;
        final boolean reopen = reopen();
        DisplayView.resetLocks();
        desktopState(Desktop.STARTING, reopen ? "ripresa: poi si riaprono i programmi che avevi (fino a 2 minuti)" : "avvio di KWin e Plasma (fino a 2 minuti)");
        new Thread(() -> {
            try {
                runtime.prepareHost();
                runtime.installGuestAssets();
                java.io.File ready = new java.io.File(runtime.rootfs, "tmp/archdroid-run/ready");
                ready.delete();
                displaySocket().delete();
                Process session = runtime.startAs(user(), "/usr/bin/env", "ARCHDROID_SCALE=" + scale(), "ARCHDROID_RESTORE=" + (reopen ? 1 : 0), "/usr/bin/dbus-run-session", "--", "/bin/bash", "/usr/local/lib/archdroid/session.sh");
                synchronized (this) { plasma = session; }
                pump(session, "plasma");
                for (int n = 0; n < 360 && !ready.exists(); n++) {
                    if (!session.isAlive()) throw new java.io.IOException("La sessione Plasma è terminata (exit " + session.exitValue() + "), vedi plasma.log");
                    Thread.sleep(500);
                }
                if (!ready.exists()) throw new java.io.IOException("Plasma non è diventato pronto in 3 minuti, vedi plasma.log");
                desktopState(Desktop.RUNNING, "Plasma attivo");
                preferences().edit().putString("desktop_open", user()).commit();
                main.postDelayed(() -> { if (run == generation) preferences().edit().remove("reopening").apply(); }, REOPENED_OK_MS);
                audio.start();
                cameraFront.start();
                cameraBack.start();
                if (microphone() || cameraPermitted()) main.post(this::foregroundTypes);
                int code = session.waitFor();
                if (run == generation) { stopProcesses(); if (code == 0) closed(); desktopState(code == 0 ? Desktop.STOPPED : Desktop.FAILED, "sessione terminata, exit " + code); }
            } catch (Throwable problem) {
                if (run == generation) { stopProcesses(); desktopState(Desktop.FAILED, String.valueOf(problem.getMessage())); }
            }
        }, "archdroid-desktop").start();
    }

    /** Guest user for the desktop and the terminal, chosen on the login screen (null = never chosen). */
    String user() {
        String user = getSharedPreferences("archdroid", MODE_PRIVATE).getString("user", null);
        return user != null && runtime.users().contains(user) ? user : null;
    }

    void setUser(String user) {
        getSharedPreferences("archdroid", MODE_PRIVATE).edit().putString("user", user).apply();
        Logs.write(this, "android", "login user " + user);
    }

    // ---- sound ---------------------------------------------------------------------------

    /** Camera for Linux: on whenever CAMERA is granted; the Android camera opens only while a guest program uses it. */
    boolean cameraPermitted() { return checkSelfPermission(android.Manifest.permission.CAMERA) == android.content.pm.PackageManager.PERMISSION_GRANTED; }

    boolean microphonePermitted() { return checkSelfPermission(android.Manifest.permission.RECORD_AUDIO) == android.content.pm.PackageManager.PERMISSION_GRANTED; }

    /** The user's switch "Microfono per Linux" (off by default), effective only with RECORD_AUDIO. */
    boolean microphone() { return getSharedPreferences("archdroid", MODE_PRIVATE).getBoolean("microphone", false) && microphonePermitted(); }

    /** Call from the UI (app in foreground): Android lets a service start using the mic only then. */
    void setMicrophone(boolean on) {
        getSharedPreferences("archdroid", MODE_PRIVATE).edit().putBoolean("microphone", on).apply();
        Logs.write(this, "audio", "microphone " + (on ? "on" : "off"));
        foregroundTypes();
        audio.setMicrophone(microphone());
    }

    /**
     * The foreground service also declares the microphone type while the guest may record,
     * so recording continues when the app is in the background (Android 14+ requirement).
     */
    void foregroundTypes() {
        int types = ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE;
        if (microphone()) types |= ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE;
        if (cameraPermitted()) types |= ServiceInfo.FOREGROUND_SERVICE_TYPE_CAMERA;
        try {
            startForeground(1, notification(desktop == Desktop.RUNNING ? "Desktop Plasma attivo" : "Pronto"), types);
        } catch (RuntimeException e) { // e.g. not allowed while the app is in the background
            Logs.write(this, "audio", "foreground service type: " + e);
        }
    }

    /** Desktop scales offered in the panel, sent to KWin as the host's fractional scale. */
    static final String[] SCALES = {"1", "1.25", "1.5", "1.75", "2", "2.5", "3"};

    /**
     * Canonical form of a desktop scale ("2.5000" -> "2.5"), or null outside 1-3 (the range
     * session.sh and archdroid-display accept). Plasma's display settings may pick any step.
     */
    static String normalizeScale(String value) {
        try {
            java.math.BigDecimal scale = new java.math.BigDecimal(value.trim()).setScale(3, java.math.RoundingMode.HALF_UP);
            if (scale.compareTo(java.math.BigDecimal.ONE) < 0 || scale.compareTo(java.math.BigDecimal.valueOf(3)) > 0) return null;
            return scale.stripTrailingZeros().toPlainString();
        } catch (RuntimeException e) {
            return null;
        }
    }

    String scale() {
        String value = normalizeScale(getSharedPreferences("archdroid", MODE_PRIVATE).getString("scale", "2"));
        return value != null ? value : "2";
    }

    synchronized void setScale(String value) {
        String scale = normalizeScale(value);
        if (scale == null || scale.equals(scale())) return;
        getSharedPreferences("archdroid", MODE_PRIVATE).edit().putString("scale", scale).apply();
        Logs.write(this, "android", "desktop scale set to " + scale);
    }

    /**
     * Changes the scale of the running desktop without restarting it, through
     * archdroid-display's control socket. Blocking (call off the main thread);
     * false when no running desktop accepted it.
     */
    boolean applyScaleLive(String value) {
        if (desktop != Desktop.RUNNING) return false;
        java.io.File control = new java.io.File(displaySocket().getParentFile(), "control.sock");
        try (android.net.LocalSocket socket = new android.net.LocalSocket()) {
            socket.connect(new android.net.LocalSocketAddress(control.getPath(), android.net.LocalSocketAddress.Namespace.FILESYSTEM));
            socket.getOutputStream().write(("scale " + value + "\n").getBytes(java.nio.charset.StandardCharsets.US_ASCII));
            Logs.write(this, "display", "live scale " + value);
            return true;
        } catch (java.io.IOException e) {
            Logs.write(this, "display", "live scale failed: " + e.getMessage());
            return false;
        }
    }

    private synchronized void stopProcesses() {
        audio.stop();
        cameraFront.stop();
        cameraBack.stop();
        if (plasma != null) { plasma.destroy(); plasma = null; }
    }

    synchronized void stopDesktop() {
        if (desktop == Desktop.STOPPED && plasma == null) return;
        generation++;
        stopProcesses();
        desktopState(Desktop.STOPPED, "arrestato");
    }

    TerminalSession session() { return session; }

    /** Returns the running session or starts a login shell in the guest. */
    TerminalSession startSession() throws Exception {
        if (session != null && session.isRunning()) return session;
        runtime.prepareHost();
        List<String> command = runtime.commandAs("xterm-256color", user(), "/bin/bash", "-l");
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
