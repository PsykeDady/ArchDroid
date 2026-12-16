# Anland Android buffer import decision

Date: 2026-10-23. Scope: Milestone 9.2 prototype output only.

## Measured contract

The Android consumer dequeues four `ANativeWindowBuffer` slots and duplicates
`handle->data[0]`. `run-as` inspection identifies every source and received
guest FD as `/dmabuf:qcom,system` (`exp_name=qcom,system`), 23,101,440 bytes.
The data packet has four FDs plus packed `buf_info`: 3000x1920, protocol
format 1, stride 12032, offset 0, modifier 0. The size exactly matches
`stride * height`. The FD is a QCOM dma-buf, not a Binder handle, ashmem or
memfd. Format/modifier are still consumer-side deductions from private Android
ABI, not queried gralloc metadata.

Ownership: Android owns the ANativeWindow allocation and source handles; it
duplicates FDs for its consumer lifetime. `SCM_RIGHTS` gives the relay and then
producer independent descriptors. `display_producer` owns its received FDs
until fallback; a renderer may duplicate them for mappings/imports and closes
them before fallback returns. The five hello FDs are consumer-created and
owned by the producer after receipt. No descriptor is valid after fallback.

Synchronization: selected-buffer index is written into the shared memfd, then
the producer writes the buffer-ready eventfd. The consumer waits on the
producer's dedicated fence socket before `ANativeWindow_queueBuffer`. For CPU
access, each selected mapping must use `DMA_BUF_IOCTL_SYNC(START|RW)` before
painting and `END|RW` before the render-done signal. This establishes cache
coherency; the queue/eventfd ordering establishes buffer ownership.

## Paths evaluated

| Path | Result | Decision |
| --- | --- | --- |
| A: EGL dma-buf | Current surfaceless Mesa displays do not advertise `EGL_EXT_image_dma_buf_import`; exact `eglCreateImageKHR` returns `EGL_BAD_PARAMETER`. | reject for current renderer |
| B: Vulkan external memory | Private Turnip/KGSL advertises dma-buf/fd/modifier extensions. The exact Android FD succeeds through create DRM-modifier image, import memory and bind image. | viable future zero-copy renderer; KWin Anland has no Vulkan render backend adapter |
| C: Bionic-side native import | Android can naturally use `EGL_ANDROID_image_native_buffer`, but that would not let glibc KWin render without a new Bionic renderer bridge. | unnecessary now |
| D: CPU mapped dma-buf | Guest successfully syncs/maps exact QCOM FDs. Opt-in Linux probe writes a gradient, signals normal frame completion, and Android screenshot visibly contains it. | **chosen prototype** |
| E: redesign | Not required by evidence. | reject |

## Chosen implementation

Add an Anland QPainter output layer. It maps the received QCOM buffers and
exposes the selected slot as `QImage` to KWin's existing QPainter scene. It
must use the exact eventfd/fence lifecycle above and report itself as CPU
fallback, not zero-copy GPU rendering. This keeps KWin glibc and Android
Bionic separate, does not fabricate DRM, and gives a direct future replacement
point for a Turnip/Vulkan layer.

Evidence: `scripts/anland-buffer-probe.sh`; with
`ANLAND_BUFFER_PROBE_PRESENT=1`, output includes
`CPU_PRESENT=OK buffer=0 pattern=linux-cpu-gradient`; screenshot
`artifacts/anland-cpu-present/20261023-linux-cpu-gradient.png` is the expected
guest-written gradient.
