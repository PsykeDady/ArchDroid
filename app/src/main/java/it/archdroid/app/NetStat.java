package it.archdroid.app;

import android.content.Context;
import android.net.ConnectivityManager;
import android.net.LinkAddress;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.RouteInfo;
import android.net.TrafficStats;
import android.os.Build;
import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.NetworkInterface;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;

/**
 * Android's network for Linux, which may not read it from the kernel:
 *  - /proc/net/dev and /sys/class/net: live counters of the whole tablet, every second while Linux
 *    runs (AQtRunCat, monitors), in folders that ArchRuntime binds over the guest's;
 *  - /tmp/archdroid-network: the default network as key=value lines, for archdroid-network.c.
 */
final class NetStat {
    private static final String HEADER = "Inter-|   Receive                                                |  Transmit\n"
        + " face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed\n";

    private final ArchService service;
    private final ArchRuntime runtime;
    private final ConnectivityManager manager;
    private ScheduledExecutorService timer;
    private Network current;                 // callback thread only, with the two below
    private NetworkCapabilities capabilities;
    private LinkProperties link;
    private volatile String defaultInterface = "";
    private String written;
    private boolean failed;

    NetStat(ArchService service, ArchRuntime runtime) {
        this.service = service;
        this.runtime = runtime;
        manager = service.getSystemService(ConnectivityManager.class);
    }

    static boolean needed() { return !new File("/proc/net/dev").canRead(); }
    static File proc(ArchRuntime runtime) { return new File(runtime.fakeProc, "net"); }
    static File sys(ArchRuntime runtime) { return new File(runtime.fakeProc, "sys-net"); }

    /** Sources of the binds: they must exist before PRoot starts. */
    static void prepare(ArchRuntime runtime) throws IOException {
        for (File directory : new File[] {proc(runtime), sys(runtime)})
            if (!directory.isDirectory() && !directory.mkdirs()) throw new IOException("Cannot create " + directory);
        File dev = new File(proc(runtime), "dev");
        if (!dev.isFile()) Files.write(dev.toPath(), HEADER.getBytes(StandardCharsets.US_ASCII));
    }

    void start() {
        timer = Executors.newSingleThreadScheduledExecutor(r -> new Thread(r, "archdroid-network"));
        timer.execute(this::writeState); // offline until Android says otherwise
        manager.registerDefaultNetworkCallback(callback);
        if (needed()) timer.scheduleWithFixedDelay(() -> {
            if (!service.linuxRunning()) return;
            try {
                counters();
            } catch (IOException | RuntimeException e) {
                if (!failed) Logs.write(service, "android", "network counters for Linux: " + e);
                failed = true;
            }
        }, 1, 1, TimeUnit.SECONDS);
    }

    void stop() {
        manager.unregisterNetworkCallback(callback);
        timer.shutdownNow();
    }

    // ---- state ----

    private final ConnectivityManager.NetworkCallback callback = new ConnectivityManager.NetworkCallback() {
        @Override public void onAvailable(Network network) { later(() -> { current = network; capabilities = null; link = null; }); }
        @Override public void onCapabilitiesChanged(Network network, NetworkCapabilities value) {
            later(() -> { if (network.equals(current)) capabilities = value; });
        }
        @Override public void onLinkPropertiesChanged(Network network, LinkProperties value) {
            later(() -> { if (network.equals(current)) link = value; });
        }
        @Override public void onLost(Network network) {
            later(() -> { if (network.equals(current)) { current = null; capabilities = null; link = null; } });
        }
    };

    private void later(Runnable change) {
        try {
            timer.execute(() -> { change.run(); writeState(); });
        } catch (java.util.concurrent.RejectedExecutionException stopped) { }
    }

    private String state() {
        if (current == null) return "type=none\n";
        if (capabilities == null || link == null || link.getInterfaceName() == null) return null; // the rest is on its way
        NetworkCapabilities c = capabilities;
        // A VPN also carries the transport it runs on.
        String type = c.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) ? "wifi" : c.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET) ? "ethernet"
            : c.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR) ? "cellular" : "other";
        List<String> addresses = new ArrayList<>(), servers = new ArrayList<>();
        for (LinkAddress address : link.getLinkAddresses()) addresses.add(text(address.getAddress()) + "/" + address.getPrefixLength());
        for (InetAddress server : link.getDnsServers()) servers.add(text(server));
        String gateway4 = "", gateway6 = "";
        for (RouteInfo route : link.getRoutes()) {
            if (!route.isDefaultRoute() || route.getGateway() == null || route.getGateway().isAnyLocalAddress()) continue;
            if (route.getGateway() instanceof Inet4Address) gateway4 = text(route.getGateway());
            else gateway6 = text(route.getGateway());
        }
        int signal = c.getSignalStrength(); // dBm; usable range about -100..-50
        int strength = signal == NetworkCapabilities.SIGNAL_STRENGTH_UNSPECIFIED ? 100 : Math.max(1, Math.min(100, 2 * (signal + 100)));
        return "type=" + type + "\ninterface=" + link.getInterfaceName()
            + "\ninternet=" + (c.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED) ? 1 : 0)
            + "\nportal=" + (c.hasCapability(NetworkCapabilities.NET_CAPABILITY_CAPTIVE_PORTAL) ? 1 : 0)
            + "\nmetered=" + (c.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED) ? 0 : 1)
            + "\nstrength=" + strength + "\nbitrate=" + c.getLinkDownstreamBandwidthKbps() + "\nmtu=" + link.getMtu()
            + "\naddresses=" + String.join(",", addresses) + "\ngateway4=" + gateway4 + "\ngateway6=" + gateway6
            + "\ndns=" + String.join(",", servers) + "\n";
    }

    private static String text(InetAddress address) {
        String value = address.getHostAddress();
        int scope = value.indexOf('%');
        return scope < 0 ? value : value.substring(0, scope);
    }

    private void writeState() {
        String next = state();
        defaultInterface = link == null || link.getInterfaceName() == null ? "" : link.getInterfaceName();
        File tmp = new File(runtime.rootfs, "tmp");
        if (next == null || next.equals(written) || !tmp.isDirectory()) return;
        File file = new File(tmp, "archdroid-network"), fresh = new File(tmp, "archdroid-network.new");
        try {
            Files.write(fresh.toPath(), next.getBytes(StandardCharsets.UTF_8));
            Files.move(fresh.toPath(), file.toPath(), StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE);
            written = next;
        } catch (IOException e) {
            Logs.write(service, "android", "network file: " + e.getMessage());
        }
    }

    // ---- counters ----

    private static boolean physical(String name) { return name.matches("(s?wlan|eth|usb|rndis|rmnet|ccmni).*"); }

    private long bytes(String name, boolean received) {
        if (Build.VERSION.SDK_INT >= 31) return Math.max(0, received ? TrafficStats.getRxBytes(name) : TrafficStats.getTxBytes(name));
        if (!name.equals(defaultInterface)) return 0;
        return Math.max(0, received ? TrafficStats.getTotalRxBytes() : TrafficStats.getTotalTxBytes());
    }

    private void counters() throws IOException {
        List<NetworkInterface> all = Collections.list(NetworkInterface.getNetworkInterfaces());
        StringBuilder dev = new StringBuilder(HEADER);
        List<String> names = new ArrayList<>();
        for (NetworkInterface item : all) {
            String name = item.getName();
            if (name.startsWith("dummy") || !item.isUp()) continue;
            long rx = bytes(name, true), tx = bytes(name, false);
            dev.append(String.format(java.util.Locale.ROOT, "%6s: %d 0 0 0 0 0 0 0 %d 0 0 0 0 0 0 0\n", name, rx, tx));
            names.add(name);
            File directory = new File(sys(runtime), name), statistics = new File(directory, "statistics");
            if (!statistics.isDirectory()) {
                if (!statistics.mkdirs()) throw new IOException("Cannot create " + statistics);
                if (physical(name)) new File(directory, "device").mkdir(); // how programs tell a real card
                replace(new File(directory, "operstate"), "up\n");
                replace(new File(directory, "carrier"), "1\n");
                replace(new File(directory, "mtu"), item.getMTU() + "\n");
            }
            replace(new File(statistics, "rx_bytes"), rx + "\n");
            replace(new File(statistics, "tx_bytes"), tx + "\n");
        }
        replace(new File(proc(runtime), "dev"), dev.toString());
        String[] known = sys(runtime).list();
        if (known != null) for (String name : known) if (!names.contains(name)) ArchRuntime.deleteTree(new File(sys(runtime), name));
    }

    /** In place, with one write: monitors may keep the file open (see CpuStat). */
    private static void replace(File target, String content) throws IOException {
        byte[] data = content.getBytes(StandardCharsets.US_ASCII);
        try (RandomAccessFile file = new RandomAccessFile(target, "rw")) {
            file.write(data);
            if (file.length() != data.length) file.setLength(data.length);
        }
    }
}
