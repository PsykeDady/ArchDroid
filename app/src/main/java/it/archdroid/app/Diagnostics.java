package it.archdroid.app;

import android.app.ActivityManager;
import android.content.Context;
import android.os.Build;
import android.os.StatFs;
import com.termux.terminal.TerminalSession;

/** Component-by-component status; each line states what was actually probed. */
final class Diagnostics {
    private Diagnostics() {}

    static String report(Context context, ArchService service) {
        ArchRuntime runtime = service.runtime();
        StringBuilder out = new StringBuilder();
        ActivityManager.MemoryInfo memory = new ActivityManager.MemoryInfo();
        context.getSystemService(ActivityManager.class).getMemoryInfo(memory);
        line(out, "Android", "OK  " + Build.VERSION.RELEASE + " / API " + Build.VERSION.SDK_INT + ", " + Build.MANUFACTURER + " " + Build.MODEL);
        line(out, "App", "OK  " + BuildConfig.VERSION_NAME + " (" + BuildConfig.VERSION_CODE + ")");
        line(out, "RAM libera", (memory.availMem >> 20) + " MiB");
        line(out, "Storage libero", (new StatFs(runtime.files.getPath()).getAvailableBytes() >> 20) + " MiB");
        line(out, "Linux rootfs", runtime.installed() ? "OK  " + runtime.rootfs : "NOT INSTALLED");
        try {
            runtime.prepareHost();
            line(out, "PRoot", "OK  " + runtime.proot);
        } catch (Exception error) {
            line(out, "PRoot", "ERROR " + error);
        }
        TerminalSession session = service.session();
        line(out, "Shell", session == null ? "NOT STARTED" : session.isRunning() ? "RUNNING pid=" + session.getPid() : "EXITED code=" + session.getExitStatus());
        if (runtime.installed()) {
            StringBuilder guest = new StringBuilder();
            try {
                int code = runtime.run(text -> guest.append("    ").append(text).append('\n'), "/bin/sh", "-c",
                    ". /etc/os-release; echo \"$PRETTY_NAME\"; uname -srm; id -u; pacman -Q pacman glibc; "
                    + "getent hosts archlinux.org >/dev/null && echo 'DNS OK' || echo 'DNS FAIL'");
                line(out, "Linux runtime", code == 0 ? "OK" : "ERROR exit=" + code);
            } catch (Exception error) {
                line(out, "Linux runtime", "ERROR " + error);
            }
            out.append(guest);
        } else line(out, "Linux runtime", "NOT STARTED");
        line(out, "Desktop packages", runtime.desktopInstalled() ? "OK" : "NOT INSTALLED");
        line(out, "Display bridge", service.x11Apk() == null ? "ERROR Termux:X11 missing" : service.displayReady() ? "OK  X11 :1 via Termux:X11" : "NOT STARTED");
        line(out, "KWin/Plasma", service.desktop() + " " + service.desktopMessage());
        line(out, "Renderer", "QPainter software (no GPU acceleration)");
        line(out, "Audio", "NOT PROVIDED");
        line(out, "Log", runtime.files + "/logs/{android,install,runtime,display,plasma}.log");
        return out.toString();
    }

    private static void line(StringBuilder out, String name, String value) {
        out.append(String.format("%-18s %s%n", name, value));
    }
}
