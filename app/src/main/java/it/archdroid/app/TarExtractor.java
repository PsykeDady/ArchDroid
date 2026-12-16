package it.archdroid.app;

import java.io.EOFException;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.nio.file.attribute.PosixFilePermission;
import java.util.ArrayList;
import java.util.EnumSet;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.function.Predicate;

/**
 * Streaming ustar/pax/GNU tar extractor for an unprivileged app directory.
 * Ownership, devices and FIFOs are ignored (PRoot fakes root); entries may
 * never leave the destination, neither by name nor through an extracted symlink.
 */
final class TarExtractor {
    private final InputStream in;
    private final Path root;
    private final Predicate<String> skipContent;
    private final byte[] header = new byte[512];
    private final byte[] buffer = new byte[1 << 16];
    private final Set<String> symlinks = new HashSet<>();
    private final List<Object[]> directoryModes = new ArrayList<>();
    long files, directories, links, skipped;

    TarExtractor(InputStream in, Path root, Predicate<String> skipContent) {
        this.in = in;
        this.root = root;
        this.skipContent = skipContent;
    }

    void extract() throws IOException {
        Files.createDirectories(root);
        String paxPath = null, paxLink = null, gnuPath = null, gnuLink = null;
        long paxSize = -1;
        while (readHeader()) {
            int type = header[156] & 0xff;
            long size = number(124, 12);
            if (type == 'x' || type == 'g' || type == 'L' || type == 'K') {
                if (size > (1 << 20)) throw new IOException("Oversized tar metadata record");
                byte[] data = new byte[(int) size];
                readFully(data, data.length);
                skipPadding(size);
                if (type == 'L') gnuPath = cString(data, 0, data.length);
                else if (type == 'K') gnuLink = cString(data, 0, data.length);
                else if (type == 'x') {
                    int position = 0;
                    while (position < data.length) {
                        int space = position;
                        while (space < data.length && data[space] != ' ') space++;
                        if (space >= data.length) break;
                        int length = Integer.parseInt(new String(data, position, space - position, StandardCharsets.US_ASCII));
                        if (length <= 0 || position + length > data.length) throw new IOException("Corrupt pax record");
                        String record = new String(data, space + 1, length - (space - position) - 2, StandardCharsets.UTF_8);
                        int equals = record.indexOf('=');
                        if (equals > 0) {
                            String key = record.substring(0, equals), value = record.substring(equals + 1);
                            if (key.equals("path")) paxPath = value;
                            else if (key.equals("linkpath")) paxLink = value;
                            else if (key.equals("size")) paxSize = Long.parseLong(value);
                        }
                        position += length;
                    }
                }
                continue;
            }
            String name = paxPath != null ? paxPath : gnuPath != null ? gnuPath : headerName();
            String link = paxLink != null ? paxLink : gnuLink != null ? gnuLink : cString(header, 157, 100);
            if (paxSize >= 0) size = paxSize;
            paxPath = paxLink = gnuPath = gnuLink = null;
            paxSize = -1;
            int mode = (int) number(100, 8) & 0777;
            String relative = normalize(name);
            if (relative.isEmpty()) { skip(type, size); continue; }
            Path target = resolve(relative);
            switch (type) {
                case '5':
                    if (!Files.isDirectory(target, LinkOption.NOFOLLOW_LINKS)) {
                        Files.deleteIfExists(target);
                        Files.createDirectories(target);
                    }
                    directoryModes.add(new Object[] {target, mode});
                    directories++;
                    skip(type, size);
                    break;
                case '2':
                    prepare(target);
                    Files.createSymbolicLink(target, root.getFileSystem().getPath(link));
                    symlinks.add(relative);
                    links++;
                    skip(type, size);
                    break;
                case '1': {
                    prepare(target);
                    Path source = resolve(normalize(link));
                    if (Files.exists(source, LinkOption.NOFOLLOW_LINKS)) {
                        try { Files.createLink(target, source); }
                        catch (IOException | UnsupportedOperationException | SecurityException denied) {
                            Files.copy(source, target, StandardCopyOption.COPY_ATTRIBUTES, LinkOption.NOFOLLOW_LINKS);
                        }
                        links++;
                    } else skipped++; // link to content that was intentionally skipped
                    skip(type, size);
                    break;
                }
                case 0: case '0': case '7':
                    if (skipContent.test(relative)) { skipped++; skip('0', size); break; }
                    prepare(target);
                    try (OutputStream out = Files.newOutputStream(target)) {
                        long left = size;
                        while (left > 0) {
                            int count = in.read(buffer, 0, (int) Math.min(buffer.length, left));
                            if (count < 0) throw new EOFException("Truncated tar entry " + relative);
                            out.write(buffer, 0, count);
                            left -= count;
                        }
                    }
                    skipPadding(size);
                    chmod(target, mode | 0600);
                    files++;
                    break;
                default: // devices, FIFOs and unknown types cannot be created here
                    skipped++;
                    skip(type, size);
            }
        }
        for (int i = directoryModes.size() - 1; i >= 0; i--) {
            Object[] entry = directoryModes.get(i);
            chmod((Path) entry[0], (Integer) entry[1] | 0700);
        }
    }

    private void prepare(Path target) throws IOException {
        Files.createDirectories(target.getParent());
        if (Files.isDirectory(target, LinkOption.NOFOLLOW_LINKS)) throw new IOException("Entry replaces directory: " + target);
        Files.deleteIfExists(target);
    }

    private Path resolve(String relative) throws IOException {
        for (int slash = relative.indexOf('/'); slash > 0; slash = relative.indexOf('/', slash + 1))
            if (symlinks.contains(relative.substring(0, slash))) throw new IOException("Entry traverses symlink: " + relative);
        return root.resolve(relative);
    }

    private static String normalize(String name) throws IOException {
        StringBuilder result = new StringBuilder();
        for (String part : name.split("/")) {
            if (part.isEmpty() || part.equals(".")) continue;
            if (part.equals("..")) throw new IOException("Unsafe tar path: " + name);
            if (result.length() > 0) result.append('/');
            result.append(part);
        }
        return result.toString();
    }

    private static void chmod(Path path, int mode) throws IOException {
        Set<PosixFilePermission> set = EnumSet.noneOf(PosixFilePermission.class);
        PosixFilePermission[] bits = {
            PosixFilePermission.OTHERS_EXECUTE, PosixFilePermission.OTHERS_WRITE, PosixFilePermission.OTHERS_READ,
            PosixFilePermission.GROUP_EXECUTE, PosixFilePermission.GROUP_WRITE, PosixFilePermission.GROUP_READ,
            PosixFilePermission.OWNER_EXECUTE, PosixFilePermission.OWNER_WRITE, PosixFilePermission.OWNER_READ};
        for (int bit = 0; bit < 9; bit++) if ((mode & (1 << bit)) != 0) set.add(bits[bit]);
        Files.setPosixFilePermissions(path, set);
    }

    private void skip(int type, long size) throws IOException {
        if (type == '1' || type == '2' || type == '5' || size <= 0) return;
        long left = size;
        while (left > 0) {
            int count = in.read(buffer, 0, (int) Math.min(buffer.length, left));
            if (count < 0) throw new EOFException("Truncated tar archive");
            left -= count;
        }
        skipPadding(size);
    }

    private void skipPadding(long size) throws IOException {
        int padding = (int) ((512 - (size % 512)) % 512);
        if (padding > 0) readFully(buffer, padding);
    }

    /** @return false at the end-of-archive marker or a clean EOF. */
    private boolean readHeader() throws IOException {
        int offset = 0;
        while (offset < 512) {
            int count = in.read(header, offset, 512 - offset);
            if (count < 0) {
                if (offset == 0) return false;
                throw new EOFException("Truncated tar header");
            }
            offset += count;
        }
        for (byte value : header) if (value != 0) return true;
        return false;
    }

    private void readFully(byte[] target, int length) throws IOException {
        int offset = 0;
        while (offset < length) {
            int count = in.read(target, offset, length - offset);
            if (count < 0) throw new EOFException("Truncated tar archive");
            offset += count;
        }
    }

    private String headerName() {
        String name = cString(header, 0, 100);
        boolean ustar = header[257] == 'u' && header[258] == 's' && header[259] == 't' && header[260] == 'a' && header[261] == 'r' && header[262] == 0;
        String prefix = ustar ? cString(header, 345, 155) : "";
        return prefix.isEmpty() ? name : prefix + "/" + name;
    }

    private static String cString(byte[] data, int offset, int length) {
        int end = offset;
        while (end < offset + length && data[end] != 0) end++;
        return new String(data, offset, end - offset, StandardCharsets.UTF_8);
    }

    private long number(int offset, int length) throws IOException {
        if ((header[offset] & 0x80) != 0) { // GNU base-256
            long value = header[offset] & 0x7f;
            for (int i = 1; i < length; i++) value = (value << 8) | (header[offset + i] & 0xff);
            return value;
        }
        long value = 0;
        for (int i = offset; i < offset + length; i++) {
            int c = header[i] & 0xff;
            if (c == 0 || c == ' ') { if (value == 0 && c == ' ') continue; break; }
            if (c < '0' || c > '7') throw new IOException("Corrupt tar header number");
            value = (value << 3) | (c - '0');
        }
        return value;
    }
}
