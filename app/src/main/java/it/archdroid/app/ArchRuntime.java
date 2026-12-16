package it.archdroid.app;

import android.content.Context;
import java.io.BufferedReader;
import java.io.File;
import java.io.IOException;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.function.Consumer;

/** Private paths and the PRoot command line used for every guest process. */
final class ArchRuntime {
    final File files, rootfs, marker, desktopMarker, tmp, hostLib, fakeProc, shared;
    private final Context context;
    final String nativeDir, proot;

    ArchRuntime(Context context) {
        this.context = context;
        files = context.getFilesDir();
        rootfs = new File(files, "rootfs");
        marker = new File(files, "rootfs.installed");
        desktopMarker = new File(files, "desktop.installed");
        tmp = new File(files, "proot-tmp");
        hostLib = new File(files, "host-lib");
        fakeProc = new File(files, "fake-proc");
        shared = context.getExternalFilesDir(null);
        nativeDir = context.getApplicationInfo().nativeLibraryDir;
        proot = nativeDir + "/libproot.so";
    }

    boolean installed() { return marker.isFile() && new File(rootfs, "usr/bin/bash").exists(); }
    boolean desktopInstalled() { return installed() && desktopMarker.isFile() && new File(rootfs, "usr/bin/kwin_wayland").exists(); }

    /** Copies the guest-side scripts shipped in the APK; rerun at every start so updates apply. */
    void installGuestAssets() throws IOException {
        File target = new File(rootfs, "usr/local/lib/archdroid");
        if (!target.isDirectory() && !target.mkdirs()) throw new IOException("Cannot create " + target);
        String[] names = context.getAssets().list("guest");
        if (names == null) return;
        for (String name : names) {
            try (java.io.InputStream in = context.getAssets().open("guest/" + name)) {
                Files.copy(in, new File(target, name).toPath(), java.nio.file.StandardCopyOption.REPLACE_EXISTING);
            }
        }
    }

    /** Idempotent; nativeLibraryDir changes on every APK update, so links are refreshed. */
    void prepareHost() throws IOException {
        for (File directory : new File[] {tmp, hostLib, fakeProc})
            if (!directory.isDirectory() && !directory.mkdirs()) throw new IOException("Cannot create " + directory);
        if (!new File(proot).canExecute()) throw new IOException("PRoot missing or not executable: " + proot);
        // proot NEEDs the versioned soname, which an APK cannot ship directly.
        Path link = new File(hostLib, "libtalloc.so.2").toPath();
        Path target = new File(nativeDir, "libtalloc.so").toPath();
        if (!Files.isSymbolicLink(link) || !Files.readSymbolicLink(link).equals(target)) {
            Files.deleteIfExists(link);
            Files.createSymbolicLink(link, target);
        }
        // Android hides these from apps; tools such as top/htop/free need them.
        fake("loadavg", "0.12 0.07 0.02 2/165 765\n");
        fake("uptime", "124.08 932.80\n");
        fake("version", "Linux version 6.1.0-archdroid (proot@archdroid) #1 SMP PREEMPT\n");
        fake("vmstat", "nr_free_pages 1\nnr_inactive_anon 1\nnr_active_anon 1\npgpgin 1\npgpgout 1\npswpin 0\npswpout 0\n");
        fake("stat", "cpu  1 0 1 1 0 0 0 0 0 0\ncpu0 1 0 1 1 0 0 0 0 0 0\nintr 1\nctxt 1\nbtime 0\nprocesses 1\nprocs_running 1\nprocs_blocked 0\nsoftirq 1 0 0 0 0 0 0 0 0 0 0\n");
    }

    private void fake(String name, String content) throws IOException {
        File file = new File(fakeProc, name);
        if (!file.isFile()) Files.write(file.toPath(), content.getBytes(StandardCharsets.UTF_8));
    }

    String[] hostEnvironment() {
        return new String[] {
            "LD_LIBRARY_PATH=" + hostLib + ":" + nativeDir,
            "PROOT_LOADER=" + nativeDir + "/libproot-loader.so",
            "PROOT_TMP_DIR=" + tmp,
            "PATH=/system/bin",
            "HOME=" + files,
            "TMPDIR=" + tmp,
            "ANDROID_ROOT=/system", "ANDROID_DATA=/data",
        };
    }

    /** Full argv (argv[0] included) running {@code guest} inside the rootfs with a clean environment. */
    List<String> command(String term, String... guest) {
        List<String> a = new ArrayList<>(Arrays.asList(proot, "--kill-on-exit", "--link2symlink", "--sysvipc", "-0",
            "-r", rootfs.getPath(), "-b", "/dev", "-b", "/proc", "-b", "/sys",
            "-b", "/dev/urandom:/dev/random",
            "-b", "/proc/self/fd:/dev/fd", "-b", "/proc/self/fd/0:/dev/stdin",
            "-b", "/proc/self/fd/1:/dev/stdout", "-b", "/proc/self/fd/2:/dev/stderr",
            "-b", new File(rootfs, "tmp") + ":/dev/shm"));
        for (String name : new String[] {"loadavg", "stat", "uptime", "version", "vmstat"})
            if (!new File("/proc/" + name).canRead()) { a.add("-b"); a.add(new File(fakeProc, name) + ":/proc/" + name); }
        if (shared != null && (shared.isDirectory() || shared.mkdirs())) { a.add("-b"); a.add(shared + ":/mnt/android"); }
        // Plasma 6.7.5 package snapshot in app-private storage (files pushed via adb into the
        // shared folder are owned by the shell user and unreadable by the app).
        File repo = new File(files, "plasma-repo");
        if (repo.isDirectory()) { a.add("-b"); a.add(repo + ":/mnt/plasma-repo"); }
        a.addAll(Arrays.asList("-w", "/root", "/usr/bin/env", "-i", "HOME=/root", "USER=root", "LOGNAME=root",
            "PATH=/usr/local/sbin:/usr/local/bin:/usr/bin", "TERM=" + term, "COLORTERM=truecolor",
            "LANG=C.UTF-8", "TMPDIR=/tmp"));
        a.addAll(Arrays.asList(guest));
        return a;
    }

    /** Runs a guest command without a terminal; every merged stdout/stderr line goes to {@code output}. */
    int run(Consumer<String> output, String... guest) throws IOException, InterruptedException {
        Process process = start(guest);
        try (BufferedReader reader = new BufferedReader(new InputStreamReader(process.getInputStream(), StandardCharsets.UTF_8))) {
            for (String line; (line = reader.readLine()) != null; ) output.accept(line);
        }
        return process.waitFor();
    }

    /** Starts a guest process without a terminal; stderr is merged into stdout, stdin is closed. */
    Process start(String... guest) throws IOException {
        prepareHost();
        ProcessBuilder builder = new ProcessBuilder(command("dumb", guest)).redirectErrorStream(true).directory(files);
        builder.environment().clear();
        for (String entry : hostEnvironment()) {
            int equals = entry.indexOf('=');
            builder.environment().put(entry.substring(0, equals), entry.substring(equals + 1));
        }
        Process process = builder.start();
        process.getOutputStream().close();
        return process;
    }

    /** Recursive delete that never follows symlinks and survives read-only directories. */
    static void deleteTree(File file) throws IOException {
        Path path = file.toPath();
        if (!Files.exists(path, LinkOption.NOFOLLOW_LINKS)) return;
        if (Files.isDirectory(path, LinkOption.NOFOLLOW_LINKS)) {
            file.setReadable(true, true); file.setWritable(true, true); file.setExecutable(true, true);
            File[] children = file.listFiles();
            if (children == null) throw new IOException("Cannot list " + file);
            for (File child : children) deleteTree(child);
        }
        Files.delete(path);
    }
}
