# ArchDroid — AI operational memory

Updated 2026-12-22. Rules: `AGENTS.md` (no Git writes by agents, ever).
After reading: wait for explicit operator instructions; do not resume builds/ADB on your own.
Shell: zsh on host; use `export ANDROID_SERIAL=AFAGBB4C09003033` + bash scripts (`device.sh` needs bash).

## Project

Arch Linux ARM64 on non-rooted Android tablet HONOR ROD2-W09 (Android 16/API 36,
arm64, ADB serial `AFAGBB4C09003033`, 3000x1920). Spec: `requirements.md — Android Linux Desktop Environment.md`.
Three tracks:

1. **Standalone APK `it.archdroid.app`** — installs Arch + official Plasma 6.8 on-device (no PC, no Termux:X11); opening app shows Plasma. WORKING (verified 2026-12-17).
2. **Termux baseline** — Termux + PRoot + Termux:X11 + system KWin (X11 windowed, QPainter) → Plasma 6. Stable; must stay intact.
3. **Anland KWin port (Milestone 9.2)** — experimental GPU/dma-buf presentation. Paused at level D.

## Track 1: APK (`app/`)

Docs: `docs/apk-launcher.md`. Build `./scripts/build.sh` → `app/build/outputs/apk/debug/app-debug.apk`.
Device check: `./scripts/dev-cycle.sh` (force-stops app = kills desktop/shell). Guest probe: `./scripts/app-doctor.sh ['guest cmd']` (run-as; env `APP_DOCTOR_ROOT=0`, `APP_DOCTOR_BINDS`, `APP_DOCTOR_PRE`).
Operator requirement (2026-12-16): install must work on-device with NO PC, only official ALARM repos (no snapshots, no third-party archives).

- `app/src/main/java/it/archdroid/app/`
  - `MainActivity` screens: installer / login (desktop not STARTING/RUNNING: pick guest user, "Nuovo utente…", panel hint as callout under users) / panel (intro callout; menuRow items Scala, Audio e fotocamera, Terminale, Stato, Esci — start/stop/switch user live on login screen by operator choice; Back → desktop or login) / desktop (`DisplayView` full screen, immersive) / terminal. Back on desktop → panel. Extras: `run_id`, `auto_install`, `panel`.
  - UI style (operator approved 2026-12-18): code-only views, helpers in MainActivity (`column` centered ≤720dp scroll, `heading`, `label`, `callout(text,color)`, `button(text,primary)`, `menuRow`; Arch blue `COLOR_ACCENT`). Installer/terminal/dialogs not restyled yet. `onKeyUp(int,KeyEvent)` (TerminalViewClient) also overrides Activity's: must call super or Back key breaks.
  - `DisplayView` SurfaceView: connects to `rootfs/tmp/archdroid-run/display.sock`, maps frame file, `lockHardwareCanvas`, acks; input: touch, mouse (ptr), keys (scan code or keycode→evdev table), 3-finger tap = soft keyboard (`TYPE_NULL`); 2 fingers landing <250 ms apart = withdrawn from Plasma (touch cancel): tap → `ptr button 273` right click, drag → `ptr axis` natural scroll (no pinch-zoom by design; not device-tested). Gesture help card on login screen (`gestureHelp`). Physical keys handled in `dispatchKeyEventPreIme` (bypass IME: it ate Backspace as deleteSurroundingText on a dummy buffer and held letters while composing). Soft keyboard: `GuestInput` maps commit/composing/delete → key taps via virtual KCM (US positions; chars without a key dropped).
  - `ArchService` foreground: installer thread, `TerminalSession`, desktop = `dbus-run-session session.sh` as pref `user` (`user()`, null until login; terminal uses it too) (wait `rootfs/tmp/archdroid-run/ready`). Scale pref (any 1–3, default 2, menu `SCALES`); `applyScaleLive` → `control.sock` (no restart); `DisplayView` gets host `scale S` → `setScale`.
  - `Installer` rootfs (HTTP→MD5→gzip→`TarExtractor`, `provision.sh`, `files/rootfs.installed`) then `desktop-setup.sh`. `files/desktop.installed` holds `ArchRuntime.DESKTOP_SETUP` (now "4" = +sudo); bump it when the package set changes → existing installs rerun desktop stage.
  - `ArchRuntime` paths + PRoot argv/env (binds external files dir → `/mnt/android`). `commandAs/startAs(user)`: PRoot `-0` + `setpriv --reuid=U --regid=users --init-groups` (PRoot fake_id0 emulates setuid; files owned by app uid are reported as current fake uid). `users()` parses rootfs `etc/passwd` (root + uid 1000–59999). `addUser` → `user-add.sh NAME /tmp/archdroid-new-password` (useradd -m -g users -G wheel,video,audio,sys,lp,storage,scanner,games,network,disk,input if present; chpasswd; sudoers.d wheel).
  - `Diagnostics`, `Logs` (`files/logs/{android,install,runtime,display,plasma}.log`, logcat tag `ArchDroid`).
- Guest assets `app/src/main/assets/guest/` → `/usr/local/lib/archdroid/` (recopied each start):
  - `desktop-setup.sh`: `pacman -Syyu --needed` official Plasma set (kwin, plasma-workspace, plasma-desktop, kscreen, powerdevil, upower, sudo, konsole, breeze, xorg-xwayland, wayland-utils, wayland-protocols, gcc, dolphin, kate, fonts); restores `pacman.conf.archdroid-orig` if old `[archdroid-plasma]` snapshot present; writes `/etc/sudoers.d/10-archdroid-wheel`; runs `build-native.sh`; requires kwin ≥ 6.8.
  - `build-native.sh`: rebuilds on source sha change → `archdroid-display` (wayland-scanner on wayland-protocols XMLs; `-lwayland-server -lxkbcommon -lm`, no pkg-config in guest), `udmabuf-shim.so`, `kwin-hooks.so`, `archdroid-upower` (glib include paths hardcoded), `udev-nested.so`.
  - `session.sh`: archdroid-display (`ARCHDROID_SCALE`, socket `/tmp/archdroid-run/display.sock`, Wayland `archdroid-host`) → `kwin_wayland --wayland-display=archdroid-host --socket=wayland-0 --scale --xwayland` with `LD_PRELOAD=udmabuf-shim.so:kwin-hooks.so:udev-nested.so` (env `ARCHDROID_CONTROL_SOCKET`, `ARCHDROID_SCALE_FILE=/tmp/archdroid-run/scale`) → kactivitymanagerd, plasmashell (`QT_QUICK_BACKEND=software`).
  - `archdroid-display.c`: minimal host compositor; app protocol text lines (`size/ack/touch/ptr/key/scale` ↔ `frame SEQ W H FILE`, `scale S`), new frame file per size, flow control by ack, idle frame callbacks 250 ms without app. `control.sock`: one-shot `scale S` lines; `set_scale` (1–3, /120) → preferred_scale + configure, writes scale file, tells app.
  - `session.sh` also: system bus + `archdroid-upower`, powerdevil (battery).
  - `kwin-hooks.c` (kwin only, inherited by Xwayland): (1) `wl_proxy_marshal_array_flags`: `glFinish()` before every `wl_surface.commit` (KWin nested endFrame only glFlush; threaded llvmpipe on memfd = no implicit sync → torn frames). (2) wraps `kde_output_configuration_v2` impl table (scale op 4, apply op 5) → `scale S` to control.sock; hooks `wl_resource_instance_of` (qtwaylandscanner `fromResource` checks impl ptr; without it KWin segfaults); (3) rewrites `kde_output_device_v2.scale` event (op 4) with scale file, resends scale+done (op 3) after apply. All interposition verified via GOT relocs in guest libwayland.
- PRoot: `scripts/fetch-proot.sh` pins Termux debs by SHA-256 → `app/src/main/jniLibs/arm64-v8a/lib{proot,proot-loader,talloc,android-shmem}.so` (gitignored, auto-fetched by build).
- Gradle: AGP 8.9.2, compile/target 35, minSdk 30, JDK 17 in `.toolchain/` (`scripts/env.sh`). Terminal libs: JitPack `com.github.termux.termux-app:terminal-{view,emulator}:v0.118.3`. No own native code in APK.

Do not reverse:
- KWin ≥ 6.8 has no QPainter; GPU-less path = KWin software render device (llvmpipe, `EGL_MESA_device_software`), enabled only if `/dev/udmabuf` opens (root-only on tablet) → `udmabuf-shim.c` fakes it (memfd, char 10:125, `UDMABUF_CREATE`→dup memfd). llvmpipe imports dma-buf via lseek+mmap (works on memfd).
- x11-windowed backend needs a DRI3 device (Termux:X11 has none) → KWin nested Wayland backend on `archdroid-display`. KWin requires host globals: wl_compositor≥4, wl_subcompositor, xdg_wm_base, wp_viewporter, wp_single_pixel_buffer_manager_v1, wl_seat, zwp_pointer_constraints_v1, wp_presentation; render device from linux-dmabuf v4 feedback main device (= 10:125). Scale only via host wp_fractional_scale (nested KWin ignores Plasma scale). KWin presents black single-pixel toplevel + layer subsurfaces (viewport src/dst); cursor via wl_pointer.set_cursor (ignored).
- dma-buf formats advertised: ABGR8888/XBGR8888 linear only (memory RGBA = Android ARGB_8888 Bitmap, no swizzle).
- adb-pushed files in `/sdcard/Android/data/<pkg>` are `2000:2000 0600`, unreadable by app → stream via `run-as` into private storage.
- targetSdk ≥ 29 ⇒ exec only from `nativeLibraryDir`; hence `useLegacyPackaging true`, `PROOT_LOADER`, lib*.so naming. `files/host-lib/libtalloc.so.2` symlink refreshed each start.
- Skip `boot/`, `usr/lib/firmware/`, `usr/lib/modules/`; provisioning removes `linux-aarch64`, `linux-firmware*`, `mkinitcpio*`.
- pacman.conf: `DisableSandbox*` on, `CheckSpace` off. `--link2symlink`. Rootfs URL HTTP-only (`usesCleartextTraffic`), MD5-checked. Always `pacman -Syy` (mirror redirector served a stale db → 404).
- app-doctor.sh must `cd /data/data/<pkg>/files` (link2symlink absolute paths).

Verified 2026-12-17 (tablet): `pm clear` + app *Installa* → ~35 min → `ARCHDROID_DESKTOP_OK` → Plasma 6.8.4 full screen in app ~15 s later; touch opens Kickoff; KWin OpenGL ES 3.2 llvmpipe (LLVM 23.1.7). Old LLVM 22 SIGILL (SVE implied by MCPU cortex-x4, kernel lacks `sve`) not seen with LLVM 23; fallback idea: bind `/proc/cpuinfo` without `CPU part`.
NOT verified: FPS, rotation, keyboards (soft/hardware), apps (Konsole/Dolphin/Kate), Xwayland apps, mouse cursor (not drawn), long background run, interrupted download. Possible glitch: small blue rectangle near Kickoff "Favorites".
Snapshot tooling (push-plasma-snapshot.sh, build-kscreen.sh, packaging/kscreen, artifacts/plasma-extra) deleted 2026-12-17; Termux:X11 not needed. Test helpers: `diagnostics/display-test-client.c` (stand-in for the app on the display socket), `diagnostics/llvmpipe-udmabuf-probe.c`.

### Work 2026-12-17 (operator's 3 points)
- Glitches (while moving windows): fixed by kwin-hooks glFinish-before-commit; operator confirmed ("mi sembra funzioni tutto"). Fallback if issues return: `LP_NUM_THREADS=0` for kwin.
- Scale via kscreen: VERIFIED on tablet with `kscreen-doctor output.WL-0.scale.1.5` → host 1.5, KWin 2000x1280, app pref saved, kscreen shows correct scale; restored to 2. App-panel live path (`applyScaleLive`) built, not device-tested. Not tested: System Settings GUI (confirm/revert dialog).
- Battery: DONE + verified (tray icon, popup "Charging 100%"). Chain: `ArchService.writeBattery` (ACTION_BATTERY_CHANGED + 30 s refresh; mAh/mA→µ heuristics, HONOR bug) → `rootfs/tmp/archdroid-battery` → `archdroid-upower.c` (GDBus, interfaces loaded from upower's own XML with DTD entities stripped; polls 5 s by mtime+inode) on private system bus `archdroid-system-bus.conf` (`/run/dbus/system_bus_socket`, no activation) → Solid. Battery applet only instantiated when `org.kde.Solid.PowerManagement` exists → session runs `/usr/lib/org_kde_powerdevil`; `$HOME/.config/powerdevilrc` seeded once (no dim/DPMS/suspend, BatteryCriticalAction=0). sysfs power_supply = Permission denied (verified).
- Known cosmetic: brightness applet shown in tray (powerdevil) but no controllable backlight; "Power Profile not available" (no power-profiles-daemon).

### Work 2026-12-17 evening (operator feedback after free use)
Reported: some keys dead (Backspace) on HONOR Smart Keyboard (BT, US layout, scan codes standard); typing lag (letters appear much later); wants a non-root admin user picked in the app before entering; audio/camera = analysis only.
- Done: IME bypass + GuestInput; login screen + user creation; session/terminal as user; sudo (DESKTOP_SETUP 4). Operator installed fresh (~16:30), created `psyke`, desktop runs as uid 1001 (dbus confirms).
- Verified on tablet: user-add.sh end-to-end (temp user: groups OK, chpasswd OK, `sudo -S id` → root); injected `input keyevent DEL` and `input text` reach Kickoff search immediately (soft path). Hardware keyboard (preIme path) VERIFIED by operator: Backspace works, no typing lag. Rootfs also has ALARM default user `alarm` (shown on login screen; operator: keep it).
- PRoot does not emulate setgroups → sudo said "may not run sudo"; fix `Set group_source dynamic` in /etc/sudo.conf (desktop-setup.sh + user-add.sh; applied by hand on tablet, new APK built not installed). `setpriv` fails in app-doctor ("keep process capabilities") but works in the app; use `runuser -u U` in app-doctor.
- sudo VERIFIED by operator (installing packages). Earlier "wrong password" = pam_faillock (deny 3, 10 min; also my `wrongpass` tests counted) → `faillock --user U --reset`. New-user dialog warns about it. Operator had uncommented %wheel in /etc/sudoers by hand (sudoers.d rule already present).
- Logout froze app: session ended fine (plasma-shutdown → kwin exit 0 → STOPPED) but desktop view kept last frame. Fix: `MainActivity.desktopChanged` → render() (login screen) when STOPPED/FAILED with desktop view. VERIFIED: real logout via `org.kde.Shutdown.logout` → login screen. APK installed.
- Test trick: session bus address from `/proc/<plasmashell>/environ` (run-as), then app-doctor `DBUS_SESSION_BUS_ADDRESS=... runuser -u U -- qdbus6 ...`.
- Android permissions do NOT unlock /dev/snd or /dev/video* (system:audio / system:camera 0660, SELinux enforcing, platform.xml maps no gid to CAMERA/RECORD_AUDIO; checked read-only). They only enable the Java APIs → bridge design.
- Audio bridge: VERIFIED on tablet (operator heard sounds; Android AudioTrack started/paused, wpctl defaults "Android"/"Microfono Android"). `assets/guest/archdroid-audio.conf` (→ `/etc/pipewire/pipewire.conf.d/50-archdroid.conf`) = module-access `access.socket` unrestricted (+ `module.access=false` disables default legacy one) + 2 `module-pipe-tunnel`: sink "Android" → FIFO `/tmp/archdroid-run/audio-out` (S16LE 48k stereo; sink not a driver → paced by Dummy-Driver; drops when full; node.latency 512/48000 keeps writes ≤ PIPE_BUF), source "Microfono Android" ← `audio-in` (mono, timer driver). session.sh starts pipewire, wireplumber, pipewire-pulse. `AudioBridge.java`: poll/read FIFO → AudioTrack (pause after 1 s idle; reopen on POLLHUP/EOF/inode change); AudioRecord → non-blocking writes, only with pref `microphone` + RECORD_AUDIO; FGS type `microphone` via `foregroundTypes()`. Panel "Audio e fotocamera" = guided permission dialog. Mic path NOT device-tested. DESKTOP_SETUP 5 (+pipewire, pipewire-pulse, wireplumber, plasma-pa).
- PRoot quirks fixed in `udev-nested.c` (preloaded in whole session): (1) fake udev monitor now wraps ALL 12 `udev_monitor_*` and resolves real ones via `dlopen("libudev.so.1", RTLD_NOLOAD)` when RTLD_NEXT is NULL (libudev dlopen'd RTLD_LOCAL by SPA ALSA plugin / Chromium → wireplumber segfault at NULL). (2) `openat` of `/proc/PID/root` ENOENT → EACCES: PipeWire's Flatpak check otherwise marks every client `pipewire.sec.flatpak` and wireplumber gives R-X only (nothing linked, clients hang).
- Browsers: `assets/guest/archdroid-env.sh` → `/etc/profile.d/archdroid.sh` (sourced by session.sh, exported to D-Bus activation): `MOZ_SHM_NO_SEALS=1` (Firefox IPC shm seal check fails under PRoot: "Shared memory PlatformHandle is not safe to map"), MOZ_DISABLE_*_SANDBOX, `QTWEBENGINE_DISABLE_SANDBOX=1`, appends `--no-sandbox` to `~/.config/chromium-flags.conf`. VERIFIED in Plasma: Firefox (fresh profile) and Chromium render example.org. Operator's Firefox profile (created during crashes) exits silently → advise new profile. `vivaldi-snapshot` (AUR) installed x86-64 binary on aarch64 → cannot run. Firefox+Chromium+strace installed by me in guest. /dev/shm only bound in app (not app-doctor: use `APP_DOCTOR_BINDS='-b $PWD/rootfs/tmp:/dev/shm'`).

### GPU (in APK since DESKTOP_SETUP=6, VERIFIED on tablet via setup rerun)
- `assets/guest/gpu-setup.sh` (called non-fatally by desktop-setup.sh): downloads official `archive.mesa3d.org/mesa-26.3.2.tar.xz`, pinned sha256 (= Arch PKGBUILD), builds Turnip `-Dfreedreno-kmds=kgsl` → `/usr/local` (~5 min), stamp `/usr/local/lib/archdroid/turnip-kgsl.version`. Skips without `/dev/kgsl-3d0`. Build deps in desktop-setup.sh package list.
- Why: ALARM `vulkan-freedreno` is msm/virtio only (no KGSL). `/dev/kgsl-3d0` is world-rw on Android.
- `MESA_VK_WSI_DEBUG=sw` global (archdroid-env.sh + D-Bus activation env): default WSI SIGBUSes in `wsi_create_buffer_blit_context`.
- OpenGL on GPU: `GALLIUM_DRIVER=zink` (opt-in, not global; KWin stays llvmpipe). MESA_LOADER_DRIVER_OVERRIDE does nothing here.
- Perf: vkmark headless ~400, wayland ~58 (present-path cap); es2gears llvmpipe≈zink → bottleneck = KWin CPU compositing (99% CPU) + archdroid-display copies. vkmark auto winsys fails (probes display.so): use `--winsys wayland`.
- Next: KWin on GPU (needs GPU-allocated buffers importable by Turnip-KGSL; fake udmabuf memfd won't import), fewer frame copies.

### KWin child env (VERIFIED)
- Plasma 6 global shortcuts are run by KWin → children inherited kwin's LD_PRELOAD (kwin-hooks crashed vkmark) and lacked MOZ_* env. Fix: session.sh sources archdroid-env.sh before kwin; kwin-hooks constructor sets LD_PRELOAD=$ARCHDROID_CHILD_PRELOAD (udev-nested only); `$lib/kwin-bin/Xwayland` wrapper (first in kwin PATH) restores full preload for Xwayland.

### Camera (VERIFIED capture on tablet)
- App `CameraBridge.java`: polls `/tmp/archdroid-run/camera-state`; when "on" (+CAMERA perm) opens Camera2 (front preferred) 1280x720 YUV → I420 ("ADCF"+u32 size+frame) into FIFO `camera-in`; 180° turn only (portrait not rotated). FGS type camera added.
- Guest `archdroid-camera.c` (build-native.sh, started in session.sh after PipeWire): PipeWire `Video/Source` "Fotocamera Android" node, driver 30 fps, writes state on/off on stream start/stop. `gst-plugin-pipewire` in packages → GStreamer device monitor (Kamoso) sees it. Verified: gst-device-monitor lists it, pipewiresrc captured real frames. Kamoso preview VERIFIED 2026-12-18 (332 frames rendered) after 2 fixes: (1) node sets `SPA_META_Header` pts (CLOCK_MONOTONIC) + seq — without it all buffers share one timestamp and synced sinks drop everything after the first (black) frames; (2) Kamoso viewfinder = `qml6glsink`, fails under `QT_QUICK_BACKEND=software` ("failed to retrieve wrapped context") → session.sh writes `$lib/app-bin/kamoso` wrapper (unsets it) and prepends `$lib/app-bin` to PATH (also exported to D-Bus activation env). Pattern for other GL-sink apps. Two nodes since 2026-12-18: `archdroid-camera-{front,back}` ("Fotocamera frontale/posteriore"), one guest process each (env `ARCHDROID_CAMERA_NAME/DESCRIPTION/FIFO/STATE`, files `camera-<id>-{in,state}`, log `camera-<id>.log`), two `CameraBridge(ctx, runDir, front)` in ArchService (app log `logs/camera-<id>.log`). VERIFIED: both stream real frames, also simultaneously.
- Permission UI in "Audio e fotocamera" dialog (REQUEST_CAMERA=3).

### Keys
- DisplayView.dispatchKeyEventPreIme now sends ALL dispatched key events (not only non-virtual) to guest: IME swallowed Ctrl+key release from virtual/injected devices → endless repeat. Soft keyboard still via GuestInput.

### Language (2026-12-22; installed, session env VERIFIED it_IT in plasmashell/kwin/kded6)
- Cause: `LANG=C.UTF-8` forced by session.sh + `commandAs`; plasma-localerc never read (startplasma unused), gettext ignores LANGUAGE under C.
- `archdroid-locale.sh` prints exports: tablet language (`ARCHDROID_LOCALE` from `ArchRuntime.tabletLocale`) < `/etc/locale.conf` (C ignored) < `~/.config/locale.conf` < `~/.config/plasma-localerc`; invalid values skipped; `--generate` (session.sh only) builds missing locale. Log `/tmp/archdroid-run/locale.log`. Terminal gets it through archdroid-env.sh. Changes apply at next session.
- Start archdroid-display BEFORE locale is set; kwin-hooks parses numbers with `uselocale(C)` (Italian "," decimals would break scale).
- Tested in guest: resolver, generation on bound copies, kwin-hooks compile. Operator's `/etc/locale.conf` has typo `it_UT` (ignored by resolver).

### Hostname (2026-12-22; built, NOT installed; mechanism tested by hand in PRoot)
- Android kernel always reports `localhost` (sethostname needs root). `ArchRuntime.commandAs` reads guest `/etc/hostname` at each start → PRoot `-k '\sysname\HOST\release\version\machine\localdomain\-1\'` (Termux PRoot utsname form, real kernel values) + bind on `/proc/sys/kernel/hostname`. No measurable syscall slowdown (5 interleaved runs).
- `hostnamectl` cannot work (no systemd): edit `/etc/hostname`, restart desktop/terminal. `hostname` command = `inetutils` (DESKTOP_SETUP 7).

### Live /proc/stat + uptime (2026-12-26; PROPOSED, NOT implemented)
- Problem: `ArchRuntime.prepareHost` → `fake()` writes static `files/fake-proc/{stat,uptime,loadavg,vmstat,version}` once (never overwrites), bound by `commandAs` → guest CPU monitors get no delta (AQtRunCat: no CPU %, runner ignores load; its `backendipc`/`plasmoidclient` tests fail on this), uptime always 2 min.
- Source, VERIFIED from guest (same app uid): `/sys/devices/system/cpu/cpuN/cpuidle/state*/time` (µs, cumulative, sum of states = core idle time) readable on all 8 cores, ~5–15 ms per full read. Known load pinned to cpu6 → 100% in 8/8 1 s samples. `/proc/stat` bind target is owned by the app uid.
- Plan: periodic writer (1 s, background thread, only while desktop/terminal session runs) in `ArchService`, next to `writeBattery`; format in USER_HZ=100:
  - per core `idle = Σtime/10000`, `busy = uptimeMillis/10 − idle`. Use `SystemClock.uptimeMillis` (CLOCK_MONOTONIC), NOT elapsedRealtime: boottime includes suspend (831417 s vs 326090 s here).
  - Kernel adds idle time only when a core LEAVES idle → raw 1 s per-core values range about −30..100%. Compute from absolute counters (self-correcting, survives app restart); never emit a decreasing `busy` or `idle` (hold last value until it catches up). Do not sum clamped deltas: overcounts busy.
  - Put all busy in `user` (user/system split unavailable), other fields 0; `cpu` line = sum of `cpuN`. Keep the existing intr/ctxt/... lines; `btime` = (currentTimeMillis − elapsedRealtime)/1000.
  - Hotplug: check `cpu/online`; offline cores accrue no idle and would look 100% busy.
  - `uptime` = elapsedRealtime/1000 + summed idle seconds.
  - Write temp file + rename in `fake-proc` (no torn reads). PRoot binds by path, so new opens should see the new file: NOT tested; if not, overwrite in place with one write.
  - Skip when the real `/proc/stat` is readable (same test as `commandAs`); keep static files as fallback if cpuidle is unreadable.
- To verify after install: `/proc/stat` changes between reads in guest; `top`/plasma-systemmonitor/AQtRunCat react to a pinned busy loop; writer's CPU/battery cost.
- Not solvable this way (permission denied in guest): `/proc/net/dev`, `/proc/diskstats`, `/sys/class/{net,thermal,hwmon}`, `/proc/pressure`. loadavg/vmstat stay fake.
- Install kills the running desktop: build from a PC or save work first.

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
