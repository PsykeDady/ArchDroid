# ArchDroid: environment for every guest login (session.sh copies it to /etc/profile.d/).
# PRoot has no seccomp filters or namespaces for browser sandboxes, and Firefox's check of
# the seals on its IPC shared memory fails there ("Shared memory PlatformHandle is not safe
# to map", content processes crash). Verified: Firefox and Chromium render with these.
export MOZ_SHM_NO_SEALS=1
export MOZ_DISABLE_CONTENT_SANDBOX=1 MOZ_DISABLE_GMP_SANDBOX=1 MOZ_DISABLE_RDD_SANDBOX=1
export MOZ_DISABLE_SOCKET_PROCESS_SANDBOX=1 MOZ_DISABLE_UTILITY_SANDBOX=1
export QTWEBENGINE_DISABLE_SANDBOX=1
# Electron programs (VS Code, ...): without this they die with a breakpoint trap at start.
export ELECTRON_DISABLE_SANDBOX=1
# Chromium (Arch launcher) reads its flags from this file; add --no-sandbox once.
if [ -n "${HOME:-}" ] && [ -w "$HOME" ]; then
    mkdir -p "$HOME/.config"
    grep -qx -- --no-sandbox "$HOME/.config/chromium-flags.conf" 2>/dev/null ||
        echo --no-sandbox >>"$HOME/.config/chromium-flags.conf"
fi
# Vulkan on the Adreno (Turnip, gpu-setup.sh): Mesa's direct-to-window presentation crashes
# here (SIGBUS in its blit setup); presenting through shared memory works (vkcube, vkmark).
export MESA_VK_WSI_DEBUG=sw
# Language: the app starts everything with LANG=C.UTF-8; replace it with the user's choice.
if [ "${LANG:-C.UTF-8}" = C.UTF-8 ] && [ -r /usr/local/lib/archdroid/archdroid-locale.sh ]; then
    eval "$(bash /usr/local/lib/archdroid/archdroid-locale.sh 2>/dev/null)"
fi
