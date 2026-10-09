# ArchDroid — memoria operativa

Aggiornata: 2026-10-09. Questa nota serve a riprendere la **Milestone 9.2** in una nuova sessione.

## Obiettivo e limiti

Portare il backend KWin Anland in un prefix privato (`/root/.local/archdroid-kwin/`) fino al massimo livello verificabile A–I:

`build deps → KWin privato → backend/no-DRM → daemon Bionic → Activity → SCREEN_INFO → FD/buffer → primo frame`.

Non modificare la baseline `arch-plasma-start`; non installare KWin in `/usr`; non avviare Plasma sul backend sperimentale; nessun root Android, SELinux permissive, modifica kernel/bootloader, downgrade Qt/KDE o redesign del protocollo.

Baseline nota buona:

- Arch aarch64 in PRoot / Termux;
- Plasma 6 Wayland;
- KWin 6.7.5 con `KWin::X11WindowedBackend`;
- QPainter software e Termux:X11;
- GPU privata già dimostrata separatamente: Turnip/KGSL/Adreno 735 e Zink offscreen.

## Git

Punto di partenza richiesto della milestone: `cb88ec8` (`build: resolve private KWin CMake dependencies`).

Stato non committato al momento della nota:

- `scripts/build-kwin-android.sh` modificato;
- `patches/kwin-6.7.5-anland/0003-anland-eglbackend-api-6.7.5.patch` nuovo;
- `patches/kwin-6.7.5-anland/0004-anland-backend-api-6.7.5.patch` nuovo.

Non fare reset o checkout distruttivi: questi file sono il lavoro da preservare. Prima di qualsiasi nuova modifica, controllare `git diff --check`, revisionare, documentare e fare commit logici separati.

## Fonti congelate

- KWin upstream: `6.7.5`, tarball SHA-256 `6baa910b732d93c48c90f9c1cc685cc93d0b8de0cdf138c24192c045bc3a48e2`.
- Anland KWin packaging: `beea4c3d22f08100b1b3acda1bd502e87bb1a347`, tag `anland-5.13-debian-4_6.3.6-95`.
- Anland Termux: `b8568c1a5e0f1de46db288b3e05a2aba26c6f8c8`.
- Arch guest: KWin 6.7.5, Qt 6.11.2, Mesa 26.2.2.

## Patchset

1. `0001-anland-no-drm-6.7.5.patch`
   - porta i cinque hunk no-DRM: `ANLAND_NO_DRM_DEVICE`, guard EglDisplay, tranche dmabuf, syncobj DRM, null guard;
   - si applica.

2. `0002-anland-inputmethod-6.7.5.patch`
   - compatibilità `InputMethod::commitText`;
   - si applica.

3. `0003-anland-eglbackend-api-6.7.5.patch` (**nuova, non committata**)
   - `AbstractEglBackend` → `EglBackend`;
   - QRegion/infiniteRegion → `Region` / `Region::infinite()`;
   - `OutputLayer` primario e `compatibleOutputLayers()`;
   - firma `bool init()`, API `createContext()`;
   - si applica nel prepare script.

4. `0004-anland-backend-api-6.7.5.patch` (**nuova, non ancora applicata/validata sul tablet**)
   - `layer->addRepaint(infiniteRegion())` → `layer->addDeviceRepaint(Region::infinite())`;
   - `Pipe::fds[]` → `readEndpoint` / `writeEndpoint`;
   - `AbstractDataSource::requestData(..., qint32)` → `FileDescriptor`;
   - modifica meccanica KWin 6.3.6 → 6.7.5, da validare mediante build.

`build-kwin-android.sh` è già aggiornato per applicare 0003 e 0004. Controllare con:

```sh
rg -n '0003|0004|PATCH' scripts/build-kwin-android.sh
git diff -- scripts/build-kwin-android.sh patches/kwin-6.7.5-anland
```

## Build e gate corrente

CMake è riuscito con:

```sh
cmake -S /root/.local/archdroid-kwin/src \
  -B /root/.local/archdroid-kwin/build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/root/.local/archdroid-kwin \
  -DQt6WaylandGlobalPrivate_DIR=/usr/lib/cmake/Qt6WaylandGlobalPrivate \
  -DQt6Svg_DIR=/usr/lib/cmake/Qt6Svg
```

Pacchetti guest già installati per sbloccare CMake:

- `wayland-protocols 1.49-1`;
- `plasma-wayland-protocols 1.22.0-1`.

L’ultima build Ninja è terminata con `build.rc=1`, prima di produrre `/root/.local/archdroid-kwin/bin/kwin_wayland`.

Primo gruppo di errori reale, da risolvere con `0004`:

- `AnlandEglLayer::addRepaint` / `infiniteRegion` non esistono più;
- `Pipe::fds` non esiste più;
- `AbstractDataSource::requestData` prende ora `FileDescriptor`;
- la classe clipboard risultava astratta di conseguenza.

Dopo 0004, rigenerare sorgente e **avviare un solo Ninja**, quindi fermarsi e classificare il prossimo primo errore. Ogni ulteriore adattamento sorgente deve essere una patch separata `0005-...`, `0006-...`, con motivazione semantica.

## ADB: blocco specifico dell’ultima sessione

Il tablet è dichiarato dall’utente connesso e funzionante come:

```text
AFAGBB4C09003033    device
```

Dall’host utente, `adb devices` funziona.

L’ultima sessione Codex era sandboxata e **non vedeva il server ADB host**:

- binario: `/usr/bin/adb`, `37.0.0`;
- `ADB_SERVER_SOCKET` unset;
- `127.0.0.1:5037` non raggiungibile nel runtime Codex;
- nessun listener/processo ADB visibile nel namespace isolato;
- tentare di avviare un server privato falliva con `could not install *smartsocket* listener: Operation not permitted`;
- NON è stato eseguito `adb kill-server`.

L’utente ha espressamente autorizzato uso **fuori sandbox** del server ADB host esistente, soltanto per Milestone 9.2. Una nuova sessione deve prima verificare, senza avviare o uccidere server:

```sh
adb devices
adb -s AFAGBB4C09003033 shell 'echo CODEX_ADB_OK'
```

Proseguire soltanto se il secondo comando restituisce `CODEX_ADB_OK`. Se la nuova sessione è ancora sandboxata e non vede localhost host, il limite è dell’infrastruttura Codex, non USB/tablet. Non eseguire `adb kill-server`.

## Script e diagnostica esistenti

- `scripts/build-kwin-android.sh` — prepare, upload e build privata; da rendere robusto al lifecycle PRoot.
- `scripts/arch-exec.sh` — comando guest via Termux/PRoot.
- `scripts/kwin-android-doctor.sh` — da estendere con stati PASS/FAIL/NOT_TESTED per:
  `ARCH_RUNTIME`, `QT_DEPENDENCIES`, `PRIVATE_KWIN`, `ANLAND_BACKEND`, `NO_DRM_MODE`, `BIONIC_DAEMON`, `SOCKET`, `ANDROID_ACTIVITY`, `SCREEN_INFO`, `FD_PASSING`, `BUFFER`, `ANDROID_SURFACE`, `FRAME_PRESENTED`.
- `scripts/build-anland-bridge.sh`, `anland-bridge-start.sh`, `anland-bridge-stop.sh`, `anland-protocol-probe.sh` — daemon Bionic già costruibile e socket accessibile dal guest.
- `scripts/plasma-doctor.sh` — regression test baseline.

## PRoot/CMake osservazione

In una sessione precedente CMake/Ninja sotto PRoot apparivano talvolta in `tracing stop` durante build inviate in background. Non duplicare build. Controllare sempre:

```sh
./scripts/arch-exec.sh /bin/sh -lc '
  cat /root/.local/archdroid-kwin/build.rc 2>/dev/null || true
  ps -eo pid,ppid,stat,etime,pcpu,args | grep -E "[n]inja|[c]make" || true
  tail -n 80 /root/.local/archdroid-kwin/build.log 2>/dev/null || true
'
```

Prima di rilanciare, verificare che non esista Ninja/CMake relativo al prefix. Conservare log sotto il prefix; non committare artefatti pesanti.

## Sequenza al ripristino ADB

1. Verifica ADB e `CODEX_ADB_OK`.
2. Controlla stato Git e conferma/applica 0004 nel prepare script.
3. Esegui una sola build privata; risolvi il primo gate autorizzato alla volta.
4. Se build/install riescono: audit binario/plugin/`ldd`/RPATH/versione/prefix, aggiorna doctor.
5. Smoke test di solo KWin privato: verificare binario, backend Anland, no-DRM, socket, attesa `SCREEN_INFO`. Non Plasma.
6. Solo se KWin raggiunge il bridge/attesa `SCREEN_INFO`: Activity Android tecnica, poi handshake, FD, buffer e frame minimo.
7. Dopo esperimenti: `arch-plasma-stop` → `arch-plasma-start`, poi `scripts/plasma-doctor.sh`.
8. Documentare in `docs/kwin-android-port.md`; commit logici separati.

## Classificazione corrente

**A — build ancora bloccata.** Il build-system è configurato, ma KWin privato non è compilato/installato. Nessun risultato runtime Anland/Activity/SCREEN_INFO/FD/frame è ancora certificato.

## Milestone 9.2 — patch integrity and BackendOutput gate (2026-10-09)

- `0004` had a malformed first hunk range. GNU `patch` accepted only the repaint
  hunk and silently ignored the Pipe/clipboard tail. The range is corrected and
  `scripts/build-kwin-android.sh` now applies `0004` and later API-port patches
  atomically with `git apply --no-index --check`, then asserts repaint, Pipe
  endpoint and `FileDescriptor` source signatures in the final tree.
- `0005-anland-output-api-6.7.5.patch` ports the physical Anland output from
  `Output` to `BackendOutput`: `OutputModeline`, explicit output lifetime,
  `testPresentation()` and `present(layers, frame)` preserve the original
  consumer-paced frame completion. It deliberately adds no DPMS capability.
- The isolated target `anland_output.cpp.o` passes on device with Qt 6.11.2.
- The next first real gate is `anland_egl_backend.cpp.o`, requiring a separate
  `0006` port for remaining EGL-layer API changes: `Output::transformChanged`,
  device repaint calls, `FormatModifierMap`, and KWin 6.7 `RenderDevice`/EGL
  ownership. This is mechanical KWin API work, not an Anland protocol redesign.
- No private KWin install occurred; no system package, launcher, or stable
  Plasma baseline was modified. Classification remains **A**.
