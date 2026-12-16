# ArchDroid — AI operational memory

Updated 2026-12-16. Rules: `AGENTS.md` (no Git writes by agents, ever).
After reading: wait for explicit operator instructions; do not resume builds/ADB on your own.
Shell: zsh on host; use `export ANDROID_SERIAL=AFAGBB4C09003033` + bash scripts (`device.sh` needs bash).

## Project

Arch Linux ARM64 on non-rooted Android tablet HONOR ROD2-W09 (Android 16/API 36,
arm64, ADB serial `AFAGBB4C09003033`, 3000x1920). Spec: `requirements.md — Android Linux Desktop Environment.md`.
Three tracks:

1. **Standalone APK `it.archdroid.app`** — installs Arch + Plasma 6.7.5; opening app shows Plasma. WORKING (verified 2026-12-16).
2. **Termux baseline** — Termux + PRoot + Termux:X11 + system KWin (X11 windowed, QPainter) → Plasma 6. Stable; must stay intact. Its pacman cache is the APK's Plasma snapshot source.
3. **Anland KWin port (Milestone 9.2)** — experimental GPU/dma-buf presentation. Paused at level D.

## Track 1: APK (`app/`)

Docs: `docs/apk-launcher.md`. Build `./scripts/build.sh` → `app/build/outputs/apk/debug/app-debug.apk`.
Device check: `./scripts/dev-cycle.sh` (force-stops app = kills desktop/shell). Guest probe: `./scripts/app-doctor.sh ['guest cmd']` (run-as; no `/mnt/*` binds).
Snapshot: `./scripts/push-plasma-snapshot.sh [hostdir]` → app `files/plasma-repo` (guest `/mnt/plasma-repo`).

- `app/src/main/java/it/archdroid/app/`
  - `MainActivity` installer / control panel / `TerminalView`. Launch without extras auto-starts desktop and opens `com.termux.x11/.MainActivity`. Extras: `run_id`, `auto_install`, `panel` (bool).
  - `ArchService` foreground (specialUse): installer thread, `TerminalSession`, desktop state machine (`startDesktop`: X server → wait `rootfs/tmp/.X11-unix/X1` → `dbus-run-session session.sh` → wait `rootfs/tmp/archdroid-run/ready`).
  - `Installer` rootfs (HTTP→MD5→gzip→`TarExtractor`, `provision.sh`, marker `files/rootfs.installed`) then desktop (`desktop-setup.sh`, marker `files/desktop.installed`).
  - `ArchRuntime` paths + PRoot argv/env; binds external files dir → `/mnt/android`, `files/plasma-repo` → `/mnt/plasma-repo`.
  - `Diagnostics`, `Logs` (`files/logs/{android,install,runtime,display,plasma}.log`, logcat tag `ArchDroid`).
- Guest assets `app/src/main/assets/guest/` → `/usr/local/lib/archdroid/`: `session.sh` (KWin nested in X :1, size = X root, `ARCHDROID_SCALE` default 1, `KWIN_COMPOSE=Q`, udev shim LD_PRELOAD, logs `/tmp/archdroid-run/*.log`), `desktop-setup.sh`, `udev-nested.c`.
- X server: `app_process … com.termux.x11.CmdEntryPoint :1` with `CLASSPATH` = Termux:X11 base.apk, runs in app UID; Termux:X11 Activity connects cross-UID (verified). Requires `com.termux.x11` installed + manifest `<queries>`.
- PRoot: `scripts/fetch-proot.sh` pins Termux debs by SHA-256 → `app/src/main/jniLibs/arm64-v8a/lib{proot,proot-loader,talloc,android-shmem}.so` (gitignored, auto-fetched by build).
- Gradle: AGP 8.9.2, compile/target 35, minSdk 30, JDK 17 in `.toolchain/` (`scripts/env.sh`). Terminal libs: JitPack `com.github.termux.termux-app:terminal-{view,emulator}:v0.118.3`. No own native code.

Do not reverse:
- **KWin ≥ 6.8 cannot display here**: QPainter removed from X11-windowed/Wayland/virtual backends; needs DRM/dma-buf render device (`/dev/udmabuf` root-only) → SIGSEGV in `X11WindowedOutput`. Desktop = frozen Plasma 6.7.5 snapshot (kwin/plasma 6.7.5-1, qt6-base 6.11.2-3, 1085 pkgs, 2.3 GB) as sole repo `[archdroid-plasma]` (`SigLevel = Required DatabaseNever`); rolling repos saved in `/etc/pacman.conf.archdroid-orig`. Never `-Syu` against rolling repos. `repo-add -n -p` (cache holds duplicate versions).
- adb-pushed files in `/sdcard/Android/data/<pkg>` are `2000:2000 0600`, unreadable by app → always stream via `run-as` into private storage.
- targetSdk ≥ 29 ⇒ exec only from `nativeLibraryDir`; hence `useLegacyPackaging true`, `PROOT_LOADER`, lib*.so naming. `files/host-lib/libtalloc.so.2` symlink refreshed each start.
- `XKB_CONFIG_ROOT` = rootfs `usr/share/xkeyboard-config-2` symlink resolved on host side. Empty `/etc/machine-id` regenerated.
- Skip `boot/`, `usr/lib/firmware/`, `usr/lib/modules/`; provisioning removes `linux-aarch64`, `linux-firmware*`, `mkinitcpio*`.
- pacman.conf: `DisableSandbox*` on, `CheckSpace` off. `--link2symlink`. Rootfs URL HTTP-only (`usesCleartextTraffic`), MD5-checked.

Verified on device (2026-12-16): rootfs install, desktop install from snapshot (~18 min, `ARCHDROID_DESKTOP_OK`), app open → Plasma full-screen (X root 1920x2732 portrait, scale 1), touch/click opens Kickoff, cold restart OK, `dev-cycle.sh` PASS (`screen=panel`); earlier: shell, pacman, DNS/HTTPS, APK update keeps rootfs.
NOT verified: apps (Konsole/Dolphin/Kate), offline rootfs archive, interrupted download, long background run, hardware keyboard.
Scale/display KCM: snapshot lacks kscreen ⇒ rebuilt: `packaging/kscreen/PKGBUILD` (Arch 6.7.5-1 + aarch64, pkgrel 1.1, no kimageformats) via `scripts/build-kscreen.sh` (makepkg in guest as fake uid 1000, `APP_DOCTOR_ROOT=0`) → `artifacts/plasma-extra/*.pkg.tar.xz` (unsigned, gitignored) → app `files/plasma-repo/extra/` → `desktop-setup.sh` `pacman -U`. Installed + verified on tablet (Display Configuration opens; kscreen-doctor scale change applied/saved).
KWin 6.7.5 IGNORES `--scale`; scale = `/root/.config/kwinoutputconfig.json` (else DPI guess = 1). session.sh seeds it from app pref if missing; overwrites only when `ARCHDROID_SCALE_FORCE=1` (set once by panel "Scala desktop", `ArchService.setScale`). Otherwise Plasma settings win.
Rotation: `assets/guest/archdroid-fit.c` (built by session.sh when source changes; log `/tmp/archdroid-run/fit.log`) resizes KWin window to X root; KWin resizes output. Verified by operator.
app-doctor.sh: must `cd /data/data/<pkg>/files` (link2symlink stores absolute `/data/data/...` paths; `/data/user/0` breaks exec of hardlinked files); binds `files/plasma-repo` → `/mnt/plasma-repo`.
Known UX gaps: Termux:X11 default trackpad input mode; software rendering ~1–2 FPS idle; snapshot not bundled.

### Fresh install (clear app data wipes rootfs AND `files/plasma-repo` + `extra/`)
1. Termux:X11 installed. 2. `./scripts/install.sh` (if needed). 3. `./scripts/push-plasma-snapshot.sh` (works before first app start; source = Termux baseline pacman cache, read-only; also pushes `artifacts/plasma-extra/`). 4. Open app → Installa (rootfs via network ~2 min, desktop ~18 min). Without step 3 the desktop stage fails with exit 20; push, then retry.
After clear data: scale pref lost → seeded 1 (change in Plasma Display Configuration or panel).
Not yet tested end-to-end: fresh install including kscreen via `desktop-setup.sh` `pacman -U`.

### Operator testing (from 2026-12-16)
Operator will wipe app data, redo full install, and try creating a normal guest user. Note: app always runs PRoot `-0` (guest root); session/terminal have no non-root user support yet. Ask for results first next session.

## Track 2: Termux baseline

- Tablet-side controllers: `tablet/arch-runtime` (`arch-start|stop|status|doctor`), `tablet/arch-gui-runtime`, `tablet/arch-wayland`, `tablet/arch-plasma`, `tablet/plasma-session`.
- Host scripts: `scripts/arch-*.sh`, `display-*.sh`, `plasma-*.sh`, `wayland-*.sh`, `gpu-doctor.sh`, `doctor.sh`; helper `scripts/termux-shell.sh` (`termux_sh`, `arch_exec`).
- Rootfs: `/data/data/com.termux/files/home/arch-rootfs`. Docs: `docs/milestone-*.md`, `docs/plasma-progress.md`, `docs/tablet-local-start.md`.
- Never modify guest `/usr`, system KWin or baseline launchers; never start Plasma on the experimental backend.

## Track 3: Anland KWin 6.7.5 port

Goal: private KWin in `/root/.local/archdroid-kwin/` (guest) with Anland backend: glibc KWin ↔ Bionic daemon ↔ Android Activity via Unix socket, SCM_RIGHTS, dma-buf, fences.
Docs: `docs/kwin-android-port.md`, `docs/anland-buffer-import-decision.md`, `docs/gpu-presentation-architecture.md`.

- Frozen inputs: KWin 6.7.5 tarball SHA-256 `6baa910b732d93c48c90f9c1cc685cc93d0b8de0cdf138c24192c045bc3a48e2`; Anland KWin `beea4c3d22f08100b1b3acda1bd502e87bb1a347`; Anland Termux consumer `b8568c1a5e0f1de46db288b3e05a2aba26c6f8c8` (`com.anland.termux`); guest Qt 6.11.2.
- Patches `patches/kwin-6.7.5-anland/0001–0012`; applied atomically with asserts by `scripts/build-kwin-android.sh`
  (`ANLAND_KWIN_SOURCE=/tmp/archdroid-kwin-anland-source ARCHDROID_KWIN_PREPARE_ONLY=1` = prepare only). Abort on any unexpected reject; no partial apply.
  0001 no-DRM · 0002 InputMethod · 0003 EGL port · 0004 repaint/Pipe/FileDescriptor · 0005 BackendOutput · 0008/0009 optional udev monitor · 0010 null DrmDevice in crash info · 0011 failed dma-buf import keeps render loop inhibited · 0012 QPainter CPU fallback (mmap dma-buf, `DMA_BUF_IOCTL_SYNC` RW per frame).
- Build uses `-DKWIN_BUILD_KCMS=OFF` on purpose (vanilla `qmltyperegistrar` failure with Qt 6.11.2). Do not build KCMs.
- Scripts: `build-anland-{bridge,consumer}.sh`, `anland-bridge-{start,stop,doctor}.sh`, `anland-consumer-start.sh`, `anland-{protocol,buffer,vulkan-import}-probe.{c,sh}`, `install-kwin-android-runtime.sh`, `kwin-android-doctor.sh`; `diagnostics/anland-egl-import.gdb`.

State (levels A–I; **D verified**, E–I not):
- D: `SCREEN_INFO 3000x1920 fmt=1` Android → daemon → KWin; KWin passes `AnlandBackend::initialize()`.
- EGL path blocked: `eglCreateImage` → `EGL_BAD_PARAMETER`; guest EGL (system Mesa and private Zink/Turnip) advertises no `EGL_EXT_image_dma_buf_import`. Architectural stop for EGL; llvmpipe SIGILLs (SVE JIT).
- Buffers are real QCOM dma-bufs (4 FDs, 23101440 B, stride 12032, ABGR8888, modifier 0); guest mmap + sync work; Turnip Vulkan import of the FD works (probe).
- CPU path proven outside KWin: `ANLAND_BUFFER_PROBE_PRESENT=1 scripts/anland-buffer-probe.sh` shows gradient in Activity.
- 0012 compiled, linked, installed privately; `KWIN_COMPOSE=Q` run connects as producer, then times out with black screen.
- Next gate: run KWin persistently, check `/proc/<pid>/maps` for `/dmabuf:qcom,system` to prove mapping/frame lifecycle.
- Experimental daemon/bridge/Activity were stopped on 2026-10-24 (not re-checked since).

Constraints: no fake/stub DRM; no Android root, SELinux permissive, kernel/bootloader patches, Qt/KDE/Mesa downgrades or protocol redesign. Guest runs as root only; no normal Linux user yet.

## Known issues

- **Host NVMe read errors** (2026-12-16, kernel: `critical medium error, dev nvme0n1, sector 1813893888`): `artifacts/rootfs/ArchLinuxARM-aarch64-latest.tar.gz` is unreadable (EIO). Operator informed; file left in place.
- Old diagnostic app `it.archdroid.diagnostics` still installed on tablet (obsolete; operator may `adb uninstall` it).
- `docs/dev-cycle-proof.md` is historical (old package name).
- Tablet logcat: `persist.log.tag=S`; scripts set `log.tag.ArchDroid=I` temporarily.
