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
    /**
     * Revision of desktop-setup.sh's package set, stored in {@link #desktopMarker}. Raising it
     * makes existing installs rerun the desktop stage (2 = kscreen, 3 = powerdevil, 4 = sudo, 5 = pipewire + plasma-pa, 6 = camera + Turnip GPU, 7 = inetutils).
     */
    static final String DESKTOP_SETUP = "7";

    boolean desktopInstalled() {
        if (!installed() || !new File(rootfs, "usr/bin/kwin_wayland").exists()) return false;
        try {
            return new String(Files.readAllBytes(desktopMarker.toPath()), StandardCharsets.US_ASCII).trim().equals(DESKTOP_SETUP);
        } catch (IOException e) {
            return false;
        }
    }

    /** Optional programs: {id, title, description}. Installed by guest script ID-setup.sh, which leaves extras/ID. */
    static final String[][] EXTRAS = {
        {"box64", "Compatibilità x86 (box64)", "Esegue programmi Linux per PC x86-64. Compilato sul tablet: alcuni minuti"},
        {"steam", "Steam ARM64 (sperimentale)", "Client ufficiale di Valve per ARM64, non supportato da Valve. Circa 2 GB più i giochi"},
    };

    static String extraTitle(String id) {
        for (String[] extra : EXTRAS) if (extra[0].equals(id)) return extra[1];
        return id;
    }

    boolean extraInstalled(String id) { return new File(rootfs, "usr/local/lib/archdroid/extras/" + id).isFile(); }

    /** Installed by an older ID-setup.sh: its "version=" or "revision=" is no longer what the marker says. */
    boolean extraOutdated(String id) {
        if (!extraInstalled(id)) return false;
        try (BufferedReader script = new BufferedReader(new InputStreamReader(context.getAssets().open("guest/" + id + "-setup.sh"), StandardCharsets.UTF_8))) {
            String installed = new String(Files.readAllBytes(new File(rootfs, "usr/local/lib/archdroid/extras/" + id).toPath()), StandardCharsets.UTF_8).trim();
            for (String line; (line = script.readLine()) != null; )
                if (line.matches("(version|revision)=\\S+")) return !line.substring(line.indexOf('=') + 1).equals(installed);
        } catch (IOException ignored) { }
        return false;
    }

    /** The desktop was installed before: a missing marker means an update of its components. */
    boolean desktopPresent() { return installed() && desktopMarker.isFile() && new File(rootfs, "usr/bin/kwin_wayland").exists(); }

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
        if (NetStat.needed()) NetStat.prepare(this);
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

    /** Full argv (argv[0] included) running {@code guest} as root inside the rootfs with a clean environment. */
    List<String> command(String term, String... guest) { return commandAs(term, null, guest); }

    /**
     * As {@link #command(String, String...)}, as guest user {@code user} (null or "root" = root).
     * PRoot fakes root (-0) and emulates setuid(), so setpriv switches the identity programs
     * see; files stay owned by the Android app's uid, which PRoot reports as the current user.
     */
    List<String> commandAs(String term, String user, String... guest) {
        boolean root = user == null || user.equals("root");
        String home = root ? "/root" : "/home/" + user, name = root ? "root" : user;
        List<String> a = new ArrayList<>(Arrays.asList(proot, "--kill-on-exit", "--link2symlink", "--sysvipc", "-0",
            "-r", rootfs.getPath(), "-b", "/dev", "-b", "/proc", "-b", "/sys",
            "-b", "/dev/urandom:/dev/random",
            "-b", "/proc/self/fd:/dev/fd", "-b", "/proc/self/fd/0:/dev/stdin",
            "-b", "/proc/self/fd/1:/dev/stdout", "-b", "/proc/self/fd/2:/dev/stderr",
            "-b", new File(rootfs, "tmp") + ":/dev/shm"));
        for (String file : new String[] {"loadavg", "stat", "uptime", "version", "vmstat"})
            if (!new File("/proc/" + file).canRead()) { a.add("-b"); a.add(new File(fakeProc, file) + ":/proc/" + file); }
        // Folders, not files: /proc/net is a link into each process, and interfaces come and go.
        if (NetStat.needed())
            a.addAll(Arrays.asList("-b", NetStat.proc(this) + ":/proc/net", "-b", NetStat.sys(this) + ":/sys/class/net"));
        // Android's kernel always says "localhost" and only root may change it: PRoot answers uname()
        // with the name in the guest's /etc/hostname (read at every start; the rest stays real).
        String host = hostName();
        if (!host.isEmpty()) {
            android.system.StructUtsname u = android.system.Os.uname();
            a.addAll(Arrays.asList("-k", "\\" + String.join("\\", u.sysname, host, u.release, u.version, u.machine, "localdomain", "-1") + "\\",
                "-b", new File(rootfs, "etc/hostname") + ":/proc/sys/kernel/hostname"));
        }
        if (shared != null && (shared.isDirectory() || shared.mkdirs())) { a.add("-b"); a.add(shared + ":/mnt/android"); }
        a.addAll(Arrays.asList("-w", home));
        if (!root) a.addAll(Arrays.asList("/usr/bin/setpriv", "--reuid=" + user, "--regid=users", "--init-groups"));
        a.addAll(Arrays.asList("/usr/bin/env", "-i", "HOME=" + home, "USER=" + name, "LOGNAME=" + name,
            "PATH=/usr/local/sbin:/usr/local/bin:/usr/bin", "TERM=" + term, "COLORTERM=truecolor",
            "LANG=C.UTF-8", "ARCHDROID_LOCALE=" + tabletLocale(), "TMPDIR=/tmp", "SHELL=/bin/bash"));
        a.addAll(Arrays.asList(guest));
        return a;
    }

    /** First line of the guest's /etc/hostname, or empty if missing or not a valid host name. */
    private String hostName() {
        try {
            for (String line : Files.readAllLines(new File(rootfs, "etc/hostname").toPath(), StandardCharsets.UTF_8)) {
                line = line.trim();
                if (line.isEmpty() || line.startsWith("#")) continue;
                return line.matches("[A-Za-z0-9]([A-Za-z0-9.-]{0,62}[A-Za-z0-9])?") ? line : "";
            }
        } catch (IOException | RuntimeException ignored) { }
        return "";
    }

    /** Tablet language as a glibc locale name (archdroid-locale.sh checks that it exists), or empty. */
    private static String tabletLocale() {
        java.util.Locale l = java.util.Locale.getDefault();
        String name = l.getLanguage() + "_" + l.getCountry();
        return name.matches("[a-z]{2,3}_[A-Z]{2}") ? name + ".UTF-8" : "";
    }

    /** Valid names for new guest users (what useradd accepts, minus the corner cases). */
    static boolean validUserName(String name) { return name.matches("[a-z_][a-z0-9_-]{0,31}") && !name.equals("root"); }

    /** Login-capable guest users: root first, then regular accounts (uid 1000-59999) from /etc/passwd. */
    List<String> users() {
        List<String> users = new ArrayList<>();
        users.add("root");
        try {
            for (String line : Files.readAllLines(new File(rootfs, "etc/passwd").toPath(), StandardCharsets.UTF_8)) {
                String[] f = line.split(":", -1);
                if (f.length < 7) continue;
                try {
                    int uid = Integer.parseInt(f[2]);
                    if (uid >= 1000 && uid < 60000 && !f[6].endsWith("nologin") && !f[6].endsWith("false")) users.add(f[0]);
                } catch (NumberFormatException ignored) { }
            }
        } catch (IOException ignored) { }
        return users;
    }

    /**
     * Creates an administrator (wheel, sudo) through user-add.sh. The password goes through a
     * private file in the guest's /tmp, not the command line; the script deletes it.
     */
    int addUser(String name, String password, Consumer<String> output) throws IOException, InterruptedException {
        installGuestAssets();
        File secret = new File(rootfs, "tmp/archdroid-new-password");
        Files.deleteIfExists(secret.toPath());
        Files.write(secret.toPath(), password.getBytes(StandardCharsets.UTF_8));
        secret.setReadable(false, false); secret.setReadable(true, true);
        try {
            return run(output, "/bin/bash", "/usr/local/lib/archdroid/user-add.sh", name, "/tmp/archdroid-new-password");
        } finally {
            Files.deleteIfExists(secret.toPath());
        }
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
    Process start(String... guest) throws IOException { return startAs(null, guest); }

    /** As {@link #start(String...)}, as guest user {@code user} (null = root). */
    Process startAs(String user, String... guest) throws IOException {
        prepareHost();
        ProcessBuilder builder = new ProcessBuilder(commandAs("dumb", user, guest)).redirectErrorStream(true).directory(files);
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
