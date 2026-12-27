#!/usr/bin/env python3
"""ArchDroid optional component: downloads Valve's ARM64 Linux Steam client, only from Valve.

  steam-client.py runtime         (root) libraries the client needs and Arch does not have
  steam-client.py client          the client's own programs, into the current user's
                                  ~/.local/share/Steam; at its first start the client
                                  downloads the rest itself (about 670 MB)

Every file is checked against the SHA-256 in Valve's manifest. Interrupted downloads resume.
"""
import hashlib
import os
import re
import shutil
import stat
import subprocess
import sys
import tarfile
import zipfile

CDN = ("https://client-update.steamstatic.com", "https://client-update.akamai.steamstatic.com")
# Valve publishes the native ARM64 client on the Steam Deck channels (unsupported by Valve).
CHANNEL = "steamdeck_stable"
MANIFEST = f"steam_client_{CHANNEL}_linuxarm64"
# Enough to start; the client then checks and fetches every package of the manifest anyway.
BOOTSTRAP = ("bins", "bins_sdk", "codecs", "sdl3", "resource")
RUNTIME = "https://repo.steampowered.com/steamrt3c/images"
RUNTIME_LATEST = "latest-steam-client-general-availability.txt"
RUNTIME_FILE = "com.valvesoftware.SteamRuntime.Platform-arm64-steamrt3c-runtime.tar.gz"
RUNTIME_LIBS = "/usr/local/lib/archdroid/steamrt"


def say(text):
    print("Steam: " + text, flush=True)


def fail(text):
    sys.exit("ERROR: Steam: " + text)


def curl(url, *args, capture=False):
    command = ["curl", "-fsSL", "--retry", "5", "--retry-delay", "5", "--connect-timeout", "30",
               "--speed-limit", "4096", "--speed-time", "60", *args, url]
    return subprocess.run(command, stdout=subprocess.PIPE if capture else None)


def text(url):
    result = curl(url, capture=True)
    return result.stdout.decode() if result.returncode == 0 else None


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as file:
        while block := file.read(1 << 20):
            digest.update(block)
    return digest.hexdigest()


def download(urls, path, expected):
    """Resumes a partial file; a complete file with the wrong checksum is fetched once more."""
    if os.path.exists(path) and sha256(path) == expected:
        return
    for url in urls:
        for resume in (True, False):
            if not resume and os.path.exists(path):
                os.remove(path)
            if curl(url, "-C", "-", "-o", path).returncode == 0 and sha256(path) == expected:
                return
    fail(f"cannot download {os.path.basename(path)} (network, or checksum mismatch)")


def client_packages(manifest):
    """(name, file, size, sha256) of the native ARM64 packages needed to start."""
    version = re.search(r'"version"\s+"(\d+)"', manifest)
    packages = []
    for name, body in re.findall(r'\n\t"([^"]+)"\s*\n\t\{(.*?)\n\t\}', manifest, re.S):
        if name not in [f"{part}_linuxarm64_linuxarm64" for part in BOOTSTRAP]:
            continue
        fields = dict(re.findall(r'"([^"]+)"\s+"([^"]*)"', body))
        file, digest = fields.get("file", ""), fields.get("sha2", "")
        if not re.fullmatch(r"[A-Za-z0-9._-]+", file) or not re.fullmatch(r"[0-9a-f]{64}", digest):
            fail(f"unexpected manifest entry {name}")
        packages.append((name, file, int(fields.get("size", 0)), digest))
    if not version or not any(name == "bins_linuxarm64_linuxarm64" for name, *_ in packages):
        fail("Valve's manifest has no native ARM64 client any more")
    return version.group(1), packages


def inside(root, name):
    path = os.path.normpath(os.path.join(root, name))
    if not path.startswith(root + os.sep):
        fail(f"unsafe path in archive: {name}")
    return path


def unpack_zip(archive, root):
    """Valve's zips mix "\\" and "/" and store links as Unix symlink entries: unzip gets both wrong."""
    with zipfile.ZipFile(archive) as package:
        for entry in package.infolist():
            name = entry.filename.replace("\\", "/")
            path = inside(root, name.rstrip("/"))
            if name.endswith("/"):
                os.makedirs(path, exist_ok=True)
                continue
            os.makedirs(os.path.dirname(path), exist_ok=True)
            if os.path.lexists(path):
                os.remove(path)
            if stat.S_ISLNK(entry.external_attr >> 16):
                target = package.read(entry).decode()
                inside(root, os.path.join(os.path.dirname(name), target))
                os.symlink(target, path)
                continue
            with package.open(entry) as source, open(path, "wb") as target:
                shutil.copyfileobj(source, target, 1 << 20)
            # The archives carry no execute bits.
            if name.startswith(("steamrtarm64/", "linuxarm64/")):
                os.chmod(path, 0o755)


def install_client():
    home = os.path.expanduser("~")
    root = os.path.join(home, ".local/share/Steam")
    package = os.path.join(root, "package")
    parts = os.path.join(package, "archdroid-download")
    os.makedirs(parts, exist_ok=True)
    manifest = cdn = None
    for cdn in CDN:
        manifest = text(f"{cdn}/{MANIFEST}")
        if manifest:
            break
    if not manifest:
        fail("Valve's servers do not answer")
    version, packages = client_packages(manifest)
    total = sum(size for _, _, size, _ in packages) >> 20
    say(f"client {version}, {total} MB in {len(packages)} packages")
    done = 0
    for number, (name, file, size, digest) in enumerate(packages, 1):
        say(f"{number}/{len(packages)} {name} ({done >> 20} of {total} MB)")
        path = os.path.join(parts, file)
        download([f"{host}/{file}" for host in (cdn, *CDN)], path, digest)
        done += size
    say("unpacking")
    for _, file, _, _ in packages:
        unpack_zip(os.path.join(parts, file), root)
    # Must match -clientbeta (steam launcher), or the client restarts forever.
    with open(os.path.join(package, "beta"), "w") as file:
        file.write(CHANNEL + "\n")
    os.makedirs(os.path.join(root, "logs"), exist_ok=True)
    links = os.path.join(home, ".steam")
    os.makedirs(links, exist_ok=True)
    for name, target in {"root": "", "steam": "", "sdkarm64": "linuxarm64", "bin64": "steamrtarm64",
                         "binarm64": "steamrtarm64"}.items():
        link = os.path.join(links, name)
        if os.path.islink(link):
            os.remove(link)
        elif os.path.lexists(link):
            fail(f"{link} exists and is not a link: move it away and retry")
        os.symlink(os.path.join(root, target).rstrip("/"), link)
    shutil.rmtree(parts)
    with open(os.path.join(package, "archdroid-client"), "w") as file:
        file.write(version + "\n")
    say("client installed")


def install_runtime():
    release = (text(f"{RUNTIME}/{RUNTIME_LATEST}") or "").strip()
    if not release:
        fail("Valve's runtime server does not answer")
    if not re.fullmatch(r"[0-9a-z]+(\.[0-9a-z]+)+", release): # e.g. 3c.0.20261110.268876
        fail(f"unexpected runtime version {release[:40]!r}")
    stamp = os.path.join(RUNTIME_LIBS, ".version")
    if os.path.exists(stamp) and open(stamp).read().strip() == release:
        say(f"runtime libraries {release} already installed")
        return
    sums = text(f"{RUNTIME}/{release}/SHA256SUMS") or ""
    digest = re.search(rf"^([0-9a-f]{{64}}) [ *]{re.escape(RUNTIME_FILE)}$", sums, re.M)
    if not digest:
        fail("no checksum for the runtime libraries")
    work = "/var/tmp/archdroid-steamrt"
    os.makedirs(work, exist_ok=True)
    archive = os.path.join(work, release + ".tar.gz")
    say(f"downloading Valve's runtime libraries {release}")
    download([f"{RUNTIME}/{release}/{RUNTIME_FILE}"], archive, digest.group(1))
    # Only libraries Arch lacks (GTK 2, ...): older copies of the others, glibc above all, must
    # not shadow the system's, and LD_LIBRARY_PATH comes before the system folders.
    fresh = RUNTIME_LIBS + ".new"
    shutil.rmtree(fresh, ignore_errors=True)
    os.makedirs(fresh)
    pattern = re.compile(r"(?:\./)?(?:files/|usr/)?lib/aarch64-linux-gnu/([^/]+\.so(?:\.[^/]*)?)")
    links = {}
    with tarfile.open(archive) as bundle:
        for member in bundle:
            match = pattern.fullmatch(member.name)
            if not match or os.path.exists("/usr/lib/" + match.group(1)):
                continue
            name = match.group(1)
            if member.issym():
                links[name] = os.path.basename(member.linkname)
            elif member.isfile():
                with bundle.extractfile(member) as source, open(os.path.join(fresh, name), "wb") as target:
                    shutil.copyfileobj(source, target, 1 << 20)
    for name, target in links.items():
        os.symlink(target, os.path.join(fresh, name))
    # The bundle has no soname links; ldconfig -n makes them for this folder only.
    subprocess.run(["ldconfig", "-n", fresh], check=True)
    kept, dropped = set(), set()
    for name in os.listdir(fresh):
        path = os.path.join(fresh, name)
        if os.path.islink(path):
            target = os.path.realpath(path)
            if not os.path.exists(path) or os.path.exists("/usr/lib/" + name):
                os.remove(path)
                dropped.add(target)
            else:
                kept.add(target)
    for path in dropped - kept: # other builds of libraries Arch has (glib, GTK 3, libstdc++)
        if os.path.exists(path):
            os.remove(path)
    if not os.path.exists(os.path.join(fresh, "libgtk-x11-2.0.so.0")):
        fail("GTK 2 is missing from Valve's runtime")
    with open(os.path.join(fresh, ".version"), "w") as file:
        file.write(release + "\n")
    shutil.rmtree(RUNTIME_LIBS, ignore_errors=True)
    os.rename(fresh, RUNTIME_LIBS)
    shutil.rmtree(work)
    say("runtime libraries installed")


if __name__ == "__main__":
    actions = {"runtime": install_runtime, "client": install_client}
    if len(sys.argv) != 2 or sys.argv[1] not in actions:
        sys.exit(__doc__)
    actions[sys.argv[1]]()
