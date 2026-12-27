package it.archdroid.app;

import android.os.SystemClock;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;

/**
 * Live /proc/stat and /proc/uptime for Linux (htop, Plasma's monitors, AQtRunCat). Android hides the
 * real ones from apps but not each core's idle time (cpuidle, microseconds since boot): the rest
 * of the time the core was busy. ArchRuntime binds the files written here over the guest's /proc.
 *
 * The kernel adds idle time only when a core leaves idle, so a sample may be late; everything is
 * therefore computed from the absolute counters, and "busy" waits instead of going backwards.
 * User and system time cannot be told apart: all of it is reported as user time.
 */
final class CpuStat {
    private static final File CPUS = new File("/sys/devices/system/cpu");

    private final File directory;
    private File[][] idleFiles;   // [core][idle state]
    private long[] busy, away;    // clock ticks (1/100 s): reported as busy; spent offline
    private long lastTotal = -1;

    CpuStat(File directory) { this.directory = directory; }

    static boolean needed() { return !new File("/proc/stat").canRead(); }

    private static String read(File file) throws IOException {
        return new String(Files.readAllBytes(file.toPath()), StandardCharsets.US_ASCII).trim();
    }

    private void findCores() throws IOException {
        File[] cores = CPUS.listFiles((dir, name) -> name.matches("cpu[0-9]+"));
        if (cores == null || cores.length == 0) throw new IOException("no cores in " + CPUS);
        Arrays.sort(cores, (a, b) -> Integer.parseInt(a.getName().substring(3)) - Integer.parseInt(b.getName().substring(3)));
        File[][] found = new File[cores.length][];
        for (int c = 0; c < cores.length; c++) {
            File[] states = new File(cores[c], "cpuidle").listFiles((dir, name) -> name.startsWith("state"));
            if (states == null || states.length == 0) throw new IOException("no idle time for " + cores[c].getName());
            found[c] = new File[states.length];
            for (int s = 0; s < states.length; s++) found[c][s] = new File(states[s], "time");
        }
        busy = new long[cores.length];
        away = new long[cores.length];
        idleFiles = found;
    }

    /** Kernel list format: "0-3,5". */
    static boolean[] parseOnline(String list, int cores) {
        boolean[] online = new boolean[cores];
        for (String part : list.split(",")) {
            String[] ends = part.trim().split("-");
            int from = Integer.parseInt(ends[0]), to = Integer.parseInt(ends[ends.length - 1]);
            for (int c = from; c <= to && c < cores; c++) online[c] = true;
        }
        return online;
    }

    void update() throws IOException {
        if (idleFiles == null) findCores();
        boolean[] online = parseOnline(read(new File(CPUS, "online")), idleFiles.length);
        StringBuilder lines = new StringBuilder();
        long allBusy = 0, allIdle = 0;
        // uptimeMillis stops while the tablet sleeps, like the idle counters.
        long total = SystemClock.uptimeMillis() / 10, step = lastTotal < 0 ? 0 : total - lastTotal;
        for (int c = 0; c < idleFiles.length; c++) {
            if (!online[c]) { away[c] += step; continue; } // no idle time either: not busy
            long idleMicros = 0;
            for (File state : idleFiles[c]) idleMicros += Long.parseLong(read(state));
            long present = total - away[c];
            busy[c] = Math.min(present, Math.max(busy[c], present - idleMicros / 10_000));
            long idle = present - busy[c];
            lines.append("cpu").append(c).append(' ').append(busy[c]).append(" 0 0 ").append(idle).append(" 0 0 0 0 0 0\n");
            allBusy += busy[c];
            allIdle += idle;
        }
        lastTotal = total;
        long uptime = SystemClock.elapsedRealtime();
        replace("stat", "cpu  " + allBusy + " 0 0 " + allIdle + " 0 0 0 0 0 0\n" + lines
            + "intr 1\nctxt 1\nbtime " + (System.currentTimeMillis() - uptime) / 1000
            + "\nprocesses 1\nprocs_running 1\nprocs_blocked 0\nsoftirq 1 0 0 0 0 0 0 0 0 0 0\n");
        replace("uptime", seconds(uptime / 10) + " " + seconds(allIdle) + "\n");
    }

    private static String seconds(long ticks) { return ticks / 100 + "." + ticks % 100 / 10 + ticks % 10; }

    /**
     * In place, with one write: top (procps) keeps /proc/stat open and rereads it, so a new file
     * put in its place would never be seen.
     */
    private void replace(String name, String content) throws IOException {
        byte[] data = content.getBytes(StandardCharsets.US_ASCII);
        try (java.io.RandomAccessFile file = new java.io.RandomAccessFile(new File(directory, name), "rw")) {
            file.write(data);
            if (file.length() != data.length) file.setLength(data.length); // shorter: a core went offline
        }
    }
}
