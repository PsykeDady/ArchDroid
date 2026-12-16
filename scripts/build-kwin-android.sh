#!/usr/bin/env bash
# Prepare and build the frozen Anland KWin port only in its private prefix.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
KWIN_VERSION=6.7.5
ANLAND_KWIN_COMMIT=beea4c3d22f08100b1b3acda1bd502e87bb1a347
WORK="${TMPDIR:-/tmp}/archdroid-kwin-${KWIN_VERSION}-anland-review"
PATCH_SOURCE="${ANLAND_KWIN_SOURCE:-${TMPDIR:-/tmp}/archdroid-kwin-anland}"
TARBALL="${TMPDIR:-/tmp}/kwin-${KWIN_VERSION}.tar.xz"
URL="https://download.kde.org/stable/plasma/${KWIN_VERSION}/kwin-${KWIN_VERSION}.tar.xz"
NO_DRM_PATCH="$ROOT/patches/kwin-6.7.5-anland/0001-anland-no-drm-6.7.5.patch"
INPUTMETHOD_PATCH="$ROOT/patches/kwin-6.7.5-anland/0002-anland-inputmethod-6.7.5.patch"
EGLBACKEND_PATCH="$ROOT/patches/kwin-6.7.5-anland/0003-anland-eglbackend-api-6.7.5.patch"
BACKEND_API_PATCH="$ROOT/patches/kwin-6.7.5-anland/0004-anland-backend-api-6.7.5.patch"
OUTPUT_API_PATCH="$ROOT/patches/kwin-6.7.5-anland/0005-anland-output-api-6.7.5.patch"
EGL_6_PATCH="$ROOT/patches/kwin-6.7.5-anland/0006-anland-egl-backend-api-6.7.5.patch"
MINIMAL_QML_EFFECTS_PATCH="$ROOT/patches/kwin-6.7.5-anland/0007-anland-minimal-qml-effects-6.7.5.patch"
GPU_MANAGER_PATCH="$ROOT/patches/kwin-6.7.5-anland/0008-gpumanager-no-udev-monitor-6.7.5.patch"
GPU_MANAGER_NOTIFIER_PATCH="$ROOT/patches/kwin-6.7.5-anland/0009-gpumanager-optional-notifier-6.7.5.patch"
COMPOSITOR_NULL_DRM_PATCH="$ROOT/patches/kwin-6.7.5-anland/0010-compositor-null-drm-gpu-info-6.7.5.patch"
BUFFER_IMPORT_GUARD_PATCH="$ROOT/patches/kwin-6.7.5-anland/0011-anland-failed-buffer-import-6.7.5.patch"
QPAINTER_CPU_FALLBACK_PATCH="$ROOT/patches/kwin-6.7.5-anland/0012-anland-qpainter-cpu-fallback-6.7.5.patch"
PREFIX=/root/.local/archdroid-kwin

apply_port_patch() {
  local patch_file=$1
  local patch_name
  patch_name=$(basename "$patch_file")
  echo "Applying $patch_name"
  patch --batch --verbose -d "$WORK" -p1 < "$patch_file"
}

apply_strict_port_patch() {
  local patch_file=$1
  # GNU patch accepted a malformed range in the original 0004 and silently
  # ignored its trailing hunks. git apply checks every hunk before mutation and
  # has no fuzzy matching, so API-port patches are all-or-nothing operations.
  echo "Checking $(basename "$patch_file")"
  git -C "$WORK" apply --no-index --check --verbose "$patch_file"
  echo "Applying $(basename "$patch_file")"
  git -C "$WORK" apply --no-index --verbose "$patch_file"
}

require_final_source() {
  local pattern=$1
  local source_file=$2
  if ! rg -F --quiet "$pattern" "$WORK/$source_file"; then
    echo "PATCH_INTEGRITY_FAILURE: expected '$pattern' in $source_file" >&2
    exit 1
  fi
}

verify_backend_api_port() {
  local backend=src/backends/anland/anland_backend.cpp
  require_final_source 'layer->addDeviceRepaint(Region::infinite());' "$backend"
  require_final_source 'source->requestData(mimeType, std::move(pipe->writeEndpoint));' "$backend"
  require_final_source 'return std::move(pipe->readEndpoint);' "$backend"
  require_final_source 'void requestData(const QString &mimeType, FileDescriptor fd) override' "$backend"
  if rg -F --quiet 'pipe->fds[' "$WORK/$backend" || rg -F --quiet 'qint32 rawFd' "$WORK/$backend"; then
    echo 'PATCH_INTEGRITY_FAILURE: obsolete Pipe/clipboard API remains in Anland backend' >&2
    exit 1
  fi
}

verify_output_api_port() {
  require_final_source 'class AnlandOutput : public BackendOutput' src/backends/anland/anland_output.h
  require_final_source 'bool testPresentation(const std::shared_ptr<OutputFrame> &frame) override;' src/backends/anland/anland_output.h
  require_final_source 'bool present(const QList<OutputLayer *> &layersToUpdate, const std::shared_ptr<OutputFrame> &frame) override;' src/backends/anland/anland_output.h
  require_final_source 'std::unique_ptr<EglBackend> createOpenGLBackend() override;' src/backends/anland/anland_backend.h
  require_final_source 'QList<BackendOutput *> outputs() const override;' src/backends/anland/anland_backend.h
  require_final_source 'std::map<BackendOutput *, std::unique_ptr<AnlandEglLayer>> m_outputs;' src/backends/anland/anland_egl_backend.h
}

verify_egl_backend_port() {
  local backend=src/backends/anland/anland_egl_backend.cpp
  local owner=src/backends/anland/anland_backend.cpp
  require_final_source 'BackendOutput::transformChanged' "$backend"
  require_final_source 'addDeviceRepaint(Region::infinite())' "$backend"
  require_final_source 'FormatModifierMap AnlandEglLayer::supportedDrmFormats() const' "$backend"
  require_final_source 'setRenderDevice(m_backend->renderDevice());' "$backend"
  require_final_source 'm_renderDevice = std::make_unique<RenderDevice>' "$owner"
  require_final_source 'if (!m_device || !*m_vulkanInstance)' src/core/renderdevice.cpp
  if rg -F --quiet 'addRepaint(' "$WORK/$backend" || rg -F --quiet '&Output::transformChanged' "$WORK/$backend"; then
    echo 'PATCH_INTEGRITY_FAILURE: obsolete output-layer API remains in Anland EGL backend' >&2
    exit 1
  fi
}

test -d "$PATCH_SOURCE/.git" || { echo "set ANLAND_KWIN_SOURCE to a checkout at $ANLAND_KWIN_COMMIT" >&2; exit 2; }
test "$(git -C "$PATCH_SOURCE" rev-parse HEAD)" = "$ANLAND_KWIN_COMMIT" || { echo 'wrong Anland KWin revision' >&2; exit 2; }
test -f "$TARBALL" || curl -fL -o "$TARBALL" "$URL"
echo "6baa910b732d93c48c90f9c1cc685cc93d0b8de0cdf138c24192c045bc3a48e2  $TARBALL" | sha256sum -c -
rm -rf "$WORK"; mkdir -p "$WORK"; tar -C "$WORK" --strip-components=1 -xf "$TARBALL"
upstream_patch_status=0
patch --batch -d "$WORK" -p1 < "$PATCH_SOURCE/debian/patches/Add-support-for-Anland-display-daemon.patch" || upstream_patch_status=$?
mapfile -t rejected_hunks < <(rg --files "$WORK" -g '*.rej')
if [[ $upstream_patch_status -ne 1 || ${#rejected_hunks[@]} -ne 1 || ${rejected_hunks[0]} != "$WORK/src/inputmethod.cpp.rej" ]] \
  || ! rg -F --quiet 'commitText' "$WORK/src/inputmethod.cpp.rej"; then
  echo 'PATCH_INTEGRITY_FAILURE: unexpected Anland upstream patch rejection' >&2
  exit 1
fi
require_final_source 'class KWIN_EXPORT AnlandBackend : public OutputBackend' src/backends/anland/anland_backend.h
require_final_source 'parser.addOption(anlandOption);' src/main_wayland.cpp
echo 'Expected upstream InputMethod reject identified; 0002 supplies its 6.7 port.'
apply_strict_port_patch "$NO_DRM_PATCH"
apply_strict_port_patch "$INPUTMETHOD_PATCH"
apply_strict_port_patch "$EGLBACKEND_PATCH"
apply_strict_port_patch "$BACKEND_API_PATCH"
verify_backend_api_port
apply_strict_port_patch "$OUTPUT_API_PATCH"
verify_output_api_port
apply_strict_port_patch "$EGL_6_PATCH"
verify_egl_backend_port
apply_strict_port_patch "$MINIMAL_QML_EFFECTS_PATCH"
apply_strict_port_patch "$GPU_MANAGER_PATCH"
apply_strict_port_patch "$GPU_MANAGER_NOTIFIER_PATCH"
require_final_source 'if (m_udevMonitor) {' src/core/gpumanager.cpp
apply_strict_port_patch "$COMPOSITOR_NULL_DRM_PATCH"
require_final_source 'if (const auto drmDevice = backend->drmDevice()) {' src/compositor.cpp
require_final_source 'm_currentIndex = get_selected_idx(m_display);' src/backends/anland/anland_egl_backend.cpp
# The frozen Anland source has the selected-index assignment at this exact
# position. The second hunk is an insertion; validate its anchor before and
# its adjacency after applying the complete patch.
if [[ $(sed -n '193p' "$WORK/src/backends/anland/anland_egl_backend.cpp") != '    m_currentIndex = get_selected_idx(m_display);' ]]; then
  echo 'PATCH_INTEGRITY_FAILURE: selected-index insertion anchor moved' >&2
  exit 1
fi
echo "Checking $(basename "$BUFFER_IMPORT_GUARD_PATCH")"
git -C "$WORK" apply --no-index --check --unidiff-zero "$BUFFER_IMPORT_GUARD_PATCH"
echo "Applying $(basename "$BUFFER_IMPORT_GUARD_PATCH")"
git -C "$WORK" apply --no-index --unidiff-zero "$BUFFER_IMPORT_GUARD_PATCH"
require_final_source 'could not import Android dmabufs; leaving rendering inhibited' src/backends/anland/anland_backend.cpp
require_final_source 'no imported Android render target for buffer' src/backends/anland/anland_egl_backend.cpp
if ! rg -U -F --quiet $'m_currentIndex = get_selected_idx(m_display);\n    if (m_currentIndex < 0' "$WORK/src/backends/anland/anland_egl_backend.cpp"; then
  echo 'PATCH_INTEGRITY_FAILURE: Android render target guard is not adjacent to the selected index' >&2
  exit 1
fi
apply_strict_port_patch "$QPAINTER_CPU_FALLBACK_PATCH"
require_final_source 'anland_qpainter_backend.cpp' src/backends/anland/CMakeLists.txt
require_final_source 'createQPainterBackend() override;' src/backends/anland/anland_backend.h
require_final_source 'DMA_BUF_IOCTL_SYNC' src/backends/anland/anland_qpainter_backend.cpp
echo "Prepared $WORK with the private no-DRM port."
if [[ ${ARCHDROID_KWIN_PREPARE_ONLY:-0} == 1 ]]; then
  exit 0
fi

source "$ROOT/scripts/termux-shell.sh"
ARCHIVE=/tmp/archdroid-kwin-6.7.5-anland.tar.gz
tar -C "$(dirname "$WORK")" -czf "$ARCHIVE" "$(basename "$WORK")"
adb push "$ARCHIVE" /data/local/tmp/archdroid-kwin-6.7.5-anland.tar.gz >/dev/null
termux_sh "set -eu; rm -rf files/home/arch-rootfs/root/.local/archdroid-kwin/src files/home/arch-rootfs/root/.local/archdroid-kwin/build; mkdir -p files/home/arch-rootfs/root/.local/archdroid-kwin; tar -C files/home/arch-rootfs/root/.local/archdroid-kwin -xzf /data/local/tmp/archdroid-kwin-6.7.5-anland.tar.gz; mv files/home/arch-rootfs/root/.local/archdroid-kwin/$(basename "$WORK") files/home/arch-rootfs/root/.local/archdroid-kwin/src"
# The experimental compositor does not need Plasma's configuration KCMs.  Their
# QML metadata depends on KDecoration metadata that the frozen guest package
# does not export to Qt 6.11's registrar; keep the private runtime minimal.
arch_exec "cmake -S $PREFIX/src -B $PREFIX/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$PREFIX -DQt6WaylandGlobalPrivate_DIR=/usr/lib/cmake/Qt6WaylandGlobalPrivate -DQt6Svg_DIR=/usr/lib/cmake/Qt6Svg -DKWIN_BUILD_KCMS=OFF -DKWIN_BUILD_QML_EFFECTS=OFF >$PREFIX/configure.log 2>&1"
arch_exec "ninja -C $PREFIX/build kwin_wayland >$PREFIX/build.log 2>&1"
"$ROOT/scripts/install-kwin-android-runtime.sh"
echo "Built and installed private KWin under $PREFIX"
