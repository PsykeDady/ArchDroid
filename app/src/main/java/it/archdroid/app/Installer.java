package it.archdroid.app;

import android.content.Context;
import android.os.StatFs;
import java.io.BufferedInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Collection;
import java.util.List;
import java.util.Locale;
import java.util.zip.GZIPInputStream;

/**
 * Downloads (or reads a side-loaded copy of) the official Arch Linux ARM
 * rootfs, extracts it while hashing, then configures it for PRoot.
 * The install marker is written only after every mandatory step succeeded.
 */
final class Installer {
    static final String ARCHIVE = "ArchLinuxARM-aarch64-latest.tar.gz";
    static final String URL_BASE = "http://os.archlinuxarm.org/os/";
    static final long REQUIRED_BYTES = 4L << 30;

    interface Listener {
        void log(String line);
        /** @param total -1 when unknown */
        void progress(String phase, long done, long total);
    }

    private final Context context;
    private final ArchRuntime runtime;
    private final Listener listener;

    Installer(Context context, ArchRuntime runtime, Listener listener) {
        this.context = context;
        this.runtime = runtime;
        this.listener = listener;
    }

    private void log(String line) {
        Logs.write(context, "install", line);
        listener.log(line);
    }

    /**
     * Runs whichever stages are still missing: rootfs, Plasma desktop, then the optional
     * programs in {@code extras}. A failed optional program does not fail the installation.
     * @param user desktop user (null = none yet), passed to the optional programs' scripts
     * @return ids of the optional programs that could not be installed
     */
    List<String> install(Collection<String> extras, String user) throws Exception {
        if (!runtime.installed()) installRootfs();
        if (!runtime.desktopInstalled()) installDesktop();
        List<String> failed = new ArrayList<>();
        for (String[] extra : ArchRuntime.EXTRAS) {
            String id = extra[0];
            if (!extras.contains(id) || runtime.extraInstalled(id) && !runtime.extraOutdated(id)) continue;
            listener.progress("Installazione di " + extra[1], -1, -1);
            log("Installazione di " + extra[1] + "...");
            int result;
            try {
                runtime.installGuestAssets();
                result = runtime.run(this::log, "/bin/bash", "/usr/local/lib/archdroid/" + id + "-setup.sh", user == null ? "" : user);
            } catch (IOException problem) {
                log(problem.toString());
                result = -1;
            }
            if (result == 0 && runtime.extraInstalled(id) && !runtime.extraOutdated(id)) log(extra[1] + ": installato");
            else {
                log("ERRORE: " + extra[1] + " non installato, exit " + result);
                failed.add(id);
            }
        }
        return failed;
    }

    private void installDesktop() throws Exception {
        listener.progress("Installazione del desktop KDE Plasma dai repository ufficiali (15-25 minuti)", -1, -1);
        Files.deleteIfExists(runtime.desktopMarker.toPath());
        runtime.installGuestAssets();
        log("Installazione di KDE Plasma nel guest...");
        int result = runtime.run(this::log, "/bin/bash", "/usr/local/lib/archdroid/desktop-setup.sh");
        if (result != 0) throw new IOException("Installazione del desktop fallita, exit " + result);
        Files.write(runtime.desktopMarker.toPath(), (ArchRuntime.DESKTOP_SETUP + "\n").getBytes(StandardCharsets.US_ASCII));
        log("Desktop Plasma installato");
    }

    private void installRootfs() throws Exception {
        runtime.prepareHost();
        long free = new StatFs(runtime.files.getPath()).getAvailableBytes();
        log("Spazio libero: " + (free >> 20) + " MiB");
        if (free < REQUIRED_BYTES) throw new IOException("Servono almeno 4 GiB liberi nello storage dell'app");
        Files.deleteIfExists(runtime.marker.toPath());
        if (runtime.rootfs.exists()) {
            log("Rimozione di un rootfs precedente o incompleto...");
            listener.progress("Pulizia", -1, -1);
            ArchRuntime.deleteTree(runtime.rootfs);
        }
        File local = runtime.shared == null ? null : new File(runtime.shared, ARCHIVE);
        String expected;
        InputStream raw;
        long total;
        HttpURLConnection connection = null;
        if (local != null && local.isFile()) {
            log("Sorgente locale: " + local);
            File sum = new File(local.getPath() + ".md5");
            expected = sum.isFile() ? firstToken(new String(Files.readAllBytes(sum.toPath()), StandardCharsets.US_ASCII)) : null;
            if (expected == null) log("ATTENZIONE: nessun file .md5 accanto all'archivio locale; integrità NON verificata");
            raw = new FileInputStream(local);
            total = local.length();
        } else {
            log("Sorgente: " + URL_BASE + ARCHIVE);
            HttpURLConnection md5 = open(URL_BASE + ARCHIVE + ".md5");
            try (InputStream in = md5.getInputStream()) {
                expected = firstToken(new String(readAll(in, 4096), StandardCharsets.US_ASCII));
            } finally { md5.disconnect(); }
            if (expected == null || !expected.matches("[0-9a-f]{32}")) throw new IOException("MD5 pubblicato non valido");
            connection = open(URL_BASE + ARCHIVE);
            raw = connection.getInputStream();
            total = connection.getContentLengthLong();
        }
        log("MD5 atteso: " + expected + ", dimensione: " + total + " byte");
        MessageDigest digest = MessageDigest.getInstance("MD5");
        long[] counter = {0, 0};
        final long size = total;
        InputStream counted = new InputStream() {
            @Override public int read() throws IOException {
                byte[] one = new byte[1];
                return read(one, 0, 1) < 0 ? -1 : one[0] & 0xff;
            }
            @Override public int read(byte[] buffer, int offset, int length) throws IOException {
                int count = raw.read(buffer, offset, length);
                if (count > 0) {
                    digest.update(buffer, offset, count);
                    counter[0] += count;
                    if (counter[0] - counter[1] >= (4 << 20)) { counter[1] = counter[0]; listener.progress("Download ed estrazione", counter[0], size); }
                }
                return count;
            }
        };
        TarExtractor extractor;
        try {
            InputStream buffered = new BufferedInputStream(counted, 1 << 20);
            extractor = new TarExtractor(new GZIPInputStream(buffered, 1 << 16), runtime.rootfs.toPath(), Installer::useless);
            extractor.extract();
            byte[] drain = new byte[1 << 16];
            while (buffered.read(drain) >= 0) { /* hash the bytes after the tar end marker */ }
        } finally {
            raw.close();
            if (connection != null) connection.disconnect();
        }
        if (size > 0 && counter[0] != size) throw new IOException("Download incompleto: " + counter[0] + "/" + size);
        String actual = hex(digest.digest());
        if (expected != null && !expected.equals(actual)) throw new IOException("MD5 errato: atteso " + expected + ", ottenuto " + actual);
        log("Estratti " + extractor.files + " file, " + extractor.directories + " directory, " + extractor.links
            + " link; ignorati " + extractor.skipped + " (kernel/firmware/device). MD5 " + actual + (expected == null ? " (non verificato)" : " OK"));
        listener.progress("Configurazione", -1, -1);
        configure();
        log("Inizializzazione keyring pacman (può richiedere alcuni minuti)...");
        int result = runtime.run(this::log, "/bin/sh", "/usr/local/lib/archdroid/provision.sh");
        if (result != 0) throw new IOException("Provisioning del guest fallito, exit " + result);
        Files.write(runtime.marker.toPath(), (actual + "\n").getBytes(StandardCharsets.US_ASCII));
        log("Rootfs Arch Linux installato");
    }

    /** Kernel, modules and firmware are dead weight under PRoot (Android kernel stays in charge). */
    static boolean useless(String path) {
        return path.startsWith("boot/") || path.startsWith("usr/lib/firmware/") || path.startsWith("usr/lib/modules/");
    }

    private void configure() throws IOException {
        Path root = runtime.rootfs.toPath();
        // The stock resolv.conf is a symlink to the systemd-resolved stub, which never runs here.
        write(root.resolve("etc/resolv.conf"), "nameserver 1.1.1.1\nnameserver 8.8.8.8\n");
        write(root.resolve("etc/hosts"), "127.0.0.1 localhost\n::1 localhost\n");
        Path pacman = root.resolve("etc/pacman.conf");
        String conf = new String(Files.readAllBytes(pacman), StandardCharsets.UTF_8);
        // Landlock/seccomp sandboxing and mount-table probing do not work under PRoot.
        conf = conf.replaceAll("(?m)^#\\s*(DisableSandbox\\w*)\\s*$", "$1").replaceAll("(?m)^(CheckSpace)\\s*$", "#$1");
        if (!conf.contains("\nDisableSandbox")) conf = conf.replaceFirst("(?m)^\\[options\\]\\s*$", "[options]\nDisableSandbox");
        write(pacman, conf);
        Files.createDirectories(root.resolve("usr/local/lib/archdroid"));
        write(root.resolve("usr/local/lib/archdroid/provision.sh"), String.join("\n",
            "#!/bin/sh",
            "# ArchDroid first-boot provisioning; safe to rerun.",
            "set -eu",
            "pacman-key --init",
            "pacman-key --populate archlinuxarm",
            "# Kernel/firmware/initramfs packages cannot work under PRoot and their hooks break upgrades.",
            "useless=$(pacman -Qq | grep -E '^(linux-aarch64|linux-firmware.*|mkinitcpio.*|firmware-raspberrypi|raspberrypi-bootloader.*)$' || true)",
            "if [ -n \"$useless\" ]; then pacman -Rdd --noconfirm $useless; fi",
            "pacman -Dk",
            "echo ARCHDROID_PROVISION_OK", ""));
        write(root.resolve("etc/profile.d/archdroid.sh"), String.join("\n",
            "# ArchDroid: interactive defaults for the PRoot guest.",
            "[ -n \"${BASH_VERSION:-}\" ] && PS1='[\\u@archdroid \\W]\\$ '",
            "alias ls='ls --color=auto'", ""));
        Files.createDirectories(root.resolve("tmp"));
        Files.createDirectories(root.resolve("mnt/android"));
    }

    private static void write(Path path, String content) throws IOException {
        if (Files.exists(path, LinkOption.NOFOLLOW_LINKS)) Files.delete(path);
        Files.write(path, content.getBytes(StandardCharsets.UTF_8));
    }

    private static HttpURLConnection open(String address) throws IOException {
        for (int redirects = 0; redirects < 6; redirects++) {
            HttpURLConnection connection = (HttpURLConnection) new URL(address).openConnection();
            connection.setConnectTimeout(30000);
            connection.setReadTimeout(60000);
            connection.setInstanceFollowRedirects(false);
            connection.setRequestProperty("Accept-Encoding", "identity");
            int code = connection.getResponseCode();
            if (code >= 300 && code < 400) {
                String location = connection.getHeaderField("Location");
                connection.disconnect();
                if (location == null) throw new IOException("Redirect senza Location");
                address = new URL(new URL(address), location).toString();
                continue;
            }
            if (code != 200) { connection.disconnect(); throw new IOException("HTTP " + code + " per " + address); }
            return connection;
        }
        throw new IOException("Troppi redirect");
    }

    private static byte[] readAll(InputStream in, int limit) throws IOException {
        byte[] data = new byte[limit];
        int length = 0;
        for (int count; length < limit && (count = in.read(data, length, limit - length)) > 0; ) length += count;
        return java.util.Arrays.copyOf(data, length);
    }

    private static String firstToken(String text) {
        String[] parts = text.trim().split("\\s+");
        return parts.length == 0 || parts[0].isEmpty() ? null : parts[0].toLowerCase(Locale.ROOT);
    }

    private static String hex(byte[] data) {
        StringBuilder result = new StringBuilder();
        for (byte value : data) result.append(String.format(Locale.ROOT, "%02x", value));
        return result.toString();
    }
}
