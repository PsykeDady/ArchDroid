# Milestone 9 — Anland/KWin port boundary

**Status: B — bridge build succeeded; KWin port is gated before compilation.**  This document starts from `8eff966`; the installed recovery baseline remains KWin 6.7.5, `KWin::X11WindowedBackend`, QPainter and Termux:X11.

## Frozen inputs

| Component | Version / immutable revision |
| --- | --- |
| Arch KWin, Plasma Workspace/Desktop, LayerShellQt | 6.7.5-1 |
| Qt base / Qt Wayland | 6.11.2-3 / 6.11.2-1 |
| Wayland / Mesa | 1.26.0-1 / 26.2.2-1 |
| private Turnip Mesa | 26.2.2, KGSL build from Milestone 6 |
| Anland Termux | tag 5.13.3, `b8568c1a5e0f1de46db288b3e05a2aba26c6f8c8` |
| Anland KWin packaging | tag `anland-5.13-debian-4_6.3.6-95`, `beea4c3d22f08100b1b3acda1bd502e87bb1a347` |
| KWin source reviewed | official `kwin-6.7.5.tar.xz`, SHA-256 `6baa910b732d93c48c90f9c1cc685cc93d0b8de0cdf138c24192c045bc3a48e2` |

The Anland KWin patch was written for 6.3.6, not for 6.7.5. A dry run imports every new Anland backend source and all `main_wayland.cpp` hunks; only the optional `InputMethod::commitText` hunk rejects. The required no-DRM patch fails where 6.7 moved `platformsupport/scenes/opengl/abstract_egl_backend.cpp`. This is a source-porting gate, not a glibc/Bionic ABI failure.

## Patch inventory

| Area / patch | Classification | Why |
| --- | --- | --- |
| Anland backend, EGL backend, output, display producer, protocol and socket utilities | **REQUIRED** | Native KWin output and daemon protocol. |
| `main_wayland` `--anland` and `ANLAND_SOCKET` | **REQUIRED** | Selects the experimental backend. |
| `ANLAND_NO_DRM_DEVICE`, EglDisplay, dmabuf feedback and Wayland-server null guards | **REQUIRED** | Guest has KGSL but no usable `/dev/dri` render device. Must be ported to KWin 6.7 APIs. |
| backend input and `InputMethod::commitText` | **PROBABLY REQUIRED** for usable desktop; deferred | Not needed for producer handshake or first frame. |
| QPA no-DRM software fallback | **PROBABLY REQUIRED** | Relevant only while bringing up a no-DRM KWin; not evaluated yet. |
| reconnect hardening | **OPTIONAL** now | Lifecycle work is explicitly out of scope. |
| screencast memfd fallback | **UNRELATED** | No screencast target. |
| PipeWire audio and camera | **UNRELATED** | Audio/camera are out of scope and can be removed from the minimal CMake target. |

## KWin 6.7.5 no-DRM mapping

| Anland/KWin 6.3.6 | KWin 6.7.5 | Purpose | Port status |
| --- | --- | --- | --- |
| `anland_backend.cpp::initialize` | same function | Honor `ANLAND_NO_DRM_DEVICE`; skip only render-node opening. | Ported |
| `anland_backend.h` state/accessor | same class | Retain explicit no-DRM state. | Ported |
| `egldisplay.cpp::devIdForFileName` | same function | Empty render-node path means no DRM `dev_t`, not an open failure. | Ported |
| `AbstractEglBackend::initWayland` | `EglBackend::initWayland` in `src/opengl/eglbackend.cpp` | Avoid null scanout-device dereference; publish EGL formats as a device-id-zero dma-buf tranche. | Ported |
| `WaylandServer::setRenderBackend` | same function | Do not create a DRM syncobj protocol global when no `DrmDevice` exists. | Ported |

The patch is [0001-anland-no-drm-6.7.5.patch](/home/psykedady/Sviluppo/ArchDroid/patches/kwin-6.7.5-anland/0001-anland-no-drm-6.7.5.patch). It does **not** select EGL platform/device, allocate Android buffers, import dma-bufs, create native fences, or present a frame. Those remain responsibilities of the Anland EGL backend and bridge after this compile-only milestone.

## InputMethod compatibility patch

`0002-anland-inputmethod-6.7.5.patch` is deliberately separate. The Anland patch exposes `InputMethod::commitText()` so Android committed text uses KWin's existing `commitString()` routing. In KWin 6.3.6 the implementation hunk was anchored after the older `keysymReceived()` signature; KWin 6.7.5 added the modifiers argument and moved that code. The routing API itself remains `commitString(quint32, const QString &)`. The minimal port adds only the missing implementation before that function; the public declaration was already applied cleanly by the frozen Anland patch.

Future requirement, not implemented: after provisioning stabilizes, Android onboarding must ask for and validate a Linux username, create the normal Arch account and home directory, configure ownership/groups/environment, and run Plasma as that user. Root remains limited to provisioning and administration.

## Milestone 9.1c build evidence

**Classification: A — build fails: new gate identified.** `scripts/build-kwin-android.sh` staged the fully patched source under `/root/.local/archdroid-kwin/src` and invoked CMake with prefix `/root/.local/archdroid-kwin`. CMake identified GCC 16.1.1, Ninja, OpenGL and Wayland, then stopped before generating `build.ninja`:

```
Qt6WaylandClient could not be found because dependency
Qt6WaylandGlobalPrivate could not be found.
```

This is a missing Qt private-development component in the guest build environment. It is neither a KWin 6.7 API incompatibility nor an error in patches `0001`/`0002`; no compiler, linker, install, runtime audit or smoke test was reached. Per the stop condition, no dependency was installed and no additional Anland/KWin patch was added.

`scripts/kwin-android-doctor.sh` reports the Arch baseline separately from the experimental prefix, the frozen no-DRM marker, bridge/socket state, Activity package state, and that `SCREEN_INFO` is intentionally absent. It does not treat a source tree or failed configure as a working runtime.

## Build dependency follow-up

The initial Qt failure was a CMake lookup issue, not an absent package: Arch ARM `qt6-wayland 6.11.2-1` owns `Qt6WaylandGlobalPrivateConfig.cmake`. The private build now passes its official directory explicitly. The next configure gate was resolved by installing official guest packages `wayland-protocols 1.49-1` and `plasma-wayland-protocols 1.22.0-1`; no Qt/KDE replacement or downgrade was made. CMake then completed and generated Ninja files in the private prefix. Compilation is intentionally isolated there.

## ABI and IPC boundary

```mermaid
flowchart LR
  K[KWin / Arch glibc\nprivate prefix] -->|AF_UNIX SOCK_STREAM\npacked control/data + SCM_RIGHTS| D[Anland relay daemon\nTermux / Bionic]
  D -->|same UNIX socket, compatible bridge Binder FD| A[Anland Android Activity]
  A -->|ANativeWindow buffers\ndma-buf + acquire/release fences| S[Android SurfaceFlinger]
```

The daemon only relays. The control handshake is producer hello (2), consumer hello (1), screen info (7), then FD pickup (9)/ready (10). The Android consumer sends five descriptors: buffer-ready, render fence, data socket, shared-memory selected-buffer index, and audio socket. It sends up to eight Android `ANativeWindow` dma-buf descriptors and `buf_info` metadata over the data socket. Input travels in the reverse data channel.

This keeps glibc and Bionic separate: no Bionic library is loaded by KWin. The concrete Android consumer obtains the primary buffer FD from an opaque `ANativeWindowBuffer` native handle, then passes it through `SCM_RIGHTS`; it is therefore Android-version fragile and needs an isolated Activity. `AHardwareBuffer` is not the primary display transport in this implementation. No root, SELinux change, bootloader change or DRM render node is assumed.

## Evidence and reproducibility

`scripts/build-anland-bridge.sh` clones the frozen GPL-3.0-or-later Anland source and cross-builds only `termux/anland/anland.c` with NDK 27 API 30. It produced an arm64 Bionic daemon (SHA-256 `a11781aa1b89a0982a90f91c37429cd4138e22cd7add184a5d4a634943df80f8`). `scripts/anland-bridge-start.sh` installs it only as `anland-archdroid-daemon` under Termux private storage and opens an isolated socket. The device reported `arm64-v8a`, SELinux `Enforcing`, daemon PID 9411 and a listening socket.

`scripts/anland-protocol-probe.sh` is a new GPL producer-hello probe compiled inside the Arch guest. It reaches the relay over the guest's `/tmp` bind mount. It correctly waits for `SCREEN_INFO`: no Activity/consumer was installed or started, so a full handshake or FD transfer cannot honestly be claimed. An attempted source-only compatible APK build did not finish within 60 seconds with host Gradle 9.7.1; Anland pins Gradle 9.6.0 and NDK 29.0.14206865 while this workstation has NDK 27.0.12077973. No APK was installed.

## Private KWin build gate

`scripts/build-kwin-android.sh` reproducibly stages KWin 6.7.5 and reports the two port points. It deliberately does not install or replace `/usr/bin/kwin_wayland`. The next minimum falsifiable task is a narrow 6.7 port of the five no-DRM hunks and a CMake target stripped to the display-only backend; only then build it under `/root/.local/archdroid-kwin/` and run the existing producer probe through KWin.

The baseline was rechecked after the daemon experiment: KWin Wayland ACTIVE, `KWin::X11WindowedBackend`, QPainter, plasmashell ACTIVE, `RESULT=0`.

## Milestone 9.2 incremental port evidence

`0004-anland-backend-api-6.7.5.patch` originally had an invalid hunk range.
GNU patch returned success after applying only repaint, leaving the old Pipe and
clipboard APIs. The private build script now uses atomic `git apply --check`
for API-port patches and validates their expected final-source signatures.

`0005-anland-output-api-6.7.5.patch` maps Anland's KWin 6.3.6 `Output` to
KWin 6.7.5 `BackendOutput`, following the modern Virtual backend contract.
The isolated `anland_output.cpp.o` compiled successfully in the existing
private Ninja tree. The following isolated EGL-layer compile exposed the next
distinct gate: remaining Output signal/repaint names, `FormatModifierMap`, and
the new `RenderDevice`-based EGL ownership. It is pending a separate `0006`.

## Milestone 9.2 EGL ownership port

`0006-anland-egl-backend-api-6.7.5.patch` completes that distinct EGL port:
it uses `BackendOutput::transformChanged`, `addDeviceRepaint()`, and EGL's
`FormatModifierMap`. KWin 6.7 requires an `EglBackend` to be associated with a
`RenderDevice`; Anland transfers the surfaceless `EglDisplay` to one.

In explicit `ANLAND_NO_DRM_DEVICE` mode the RenderDevice's DRM member is
intentionally null. The localized core guard skips only Vulkan's DRM-id-based
selection, while retaining real EGL context, import-format and lifetime
ownership. It creates no fake node, fd, allocator, GBM device or scanout
capability. All patches 0001–0006 now undergo `git apply --check` before an
atomic application and source assertions.

The source-integrity command passed on 2026-10-10:

```sh
ANLAND_KWIN_SOURCE=/tmp/archdroid-kwin-anland-source \
  ARCHDROID_KWIN_PREPARE_ONLY=1 ./scripts/build-kwin-android.sh
```

ADB enumerated no device in this session. Therefore the isolated device object
build and incremental `kwin_wayland` build could not be run; certification
remains **A**.

Sources: [Anland source and developer material](https://github.com/lfdevs/anland-termux), [KWin 6.7.5 release](https://download.kde.org/stable/plasma/6.7.5/), [Termux GPU packaging](https://github.com/termux/termux-packages/blob/master/packages/mesa/build.sh).
