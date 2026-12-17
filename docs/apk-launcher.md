# APK ArchDroid — Arch Linux + KDE Plasma

Stato: **verificato sul tablet HONOR ROD2-W09 (Android 16/API 36) il 2026-12-17**:
installazione da zero solo dall'app (nessun PC, nessun'altra app), poi aprendo
l'app si vede KDE Plasma 6.8.4 dei repository ufficiali Arch Linux ARM (screenshot
`artifacts/apk-launcher/desktop-plasma-68.png`, `desktop-plasma-68-kickoff.png`).
Nessun root, nessuna dipendenza da Termux o Termux:X11.

## Uso

```sh
./scripts/build.sh        # scarica PRoot fissato + compila
./scripts/install.sh      # adb install -r
./scripts/dev-cycle.sh    # build → install → avvio → log → verifica
./scripts/app-doctor.sh   # probe del guest via run-as (opzionale: comando guest)
```

Primo avvio: *Installa* → rootfs (~2 min, rete) → desktop (`pacman -Syyu` dei
pacchetti Plasma ufficiali + compilazione degli helper nativi; ~30 min in totale
il 2026-12-17). Avvii successivi: Plasma pronto in ~15 s, mostrato dentro l'app.
Indietro = pannello di controllo (desktop, terminale, scala, stato, arresto);
tocco con tre dita = tastiera Android.

## Architettura desktop

```
MainActivity
 └─ DisplayView (SurfaceView) ── socket Unix rootfs/tmp/archdroid-run/display.sock
       ▲ "frame SEQ W H FILE", "scale S"                           ▼ size/ack/touch/ptr/key/scale
ArchService (uid app) ── batteria Android → rootfs/tmp/archdroid-battery (key=value)
 └─ proot … dbus-run-session /usr/local/lib/archdroid/session.sh
      ├─ archdroid-display        compositor ospite (libwayland-server), socket Wayland archdroid-host,
      │                           control.sock ("scale S"), file /tmp/archdroid-run/scale
      ├─ kwin_wayland --wayland-display=archdroid-host --socket=wayland-0 --scale S --xwayland
      │     LD_PRELOAD udmabuf-shim.so: render device software (llvmpipe, OpenGL ES 3.2)
      │                kwin-hooks.so: glFinish prima di ogni commit; scala kscreen → control.sock
      ├─ dbus-daemon (bus di sistema privato, archdroid-system-bus.conf)
      │     └─ archdroid-upower   org.freedesktop.UPower dal file batteria
      ├─ org_kde_powerdevil       (serve al plasmoide batteria; azioni idle/critiche disattivate)
      ├─ kactivitymanagerd
      └─ plasmashell  → file ready in /tmp/archdroid-run quando org.kde.plasmashell è sul bus
```

Sorgenti guest in `app/src/main/assets/guest/` (copiati a ogni avvio in
`/usr/local/lib/archdroid/`, compilati da `build-native.sh` solo se cambiati):
`archdroid-display.c`, `udmabuf-shim.c`, `kwin-hooks.c`, `archdroid-upower.c`,
`udev-nested.c`, `archdroid-system-bus.conf`, `session.sh`, `desktop-setup.sh`.
Log: `files/logs/{display,plasma,install}.log`, guest
`/tmp/archdroid-run/{display,kwin,plasmashell,build,upower,system-bus,powerdevil}.log`.
`files/desktop.installed` contiene `ArchRuntime.DESKTOP_SETUP`: alzarlo quando cambia
l'elenco pacchetti fa rieseguire la fase desktop alle installazioni esistenti.

## Perché funziona KWin 6.8 senza GPU

KWin 6.8 compone solo in OpenGL su un *render device*. Ne ha uno software
(Mesa llvmpipe via `EGL_MESA_device_software`, `GpuManager`/`RenderDevice::createSoftwareDevice`),
attivato solo se `/dev/udmabuf` si apre; su Android è root-only. KWin e llvmpipe
usano udmabuf solo per trasformare un memfd sigillato in "dma-buf" poi mappato in
CPU; llvmpipe importa i dma-buf con `lseek`+`mmap`, che funziona sul memfd.
`udmabuf-shim.c` (LD_PRELOAD su kwin) finge il nodo (memfd segnaposto, `fstat` →
char 10:125, `UDMABUF_CREATE` → dup del memfd, `DMA_BUF_IOCTL_SYNC` → 0).

Il backend X11-windowed di KWin 6.8 vuole un device DRI3 (Termux:X11 non ne ha):
si usa il backend Wayland annidato. `archdroid-display` offre i global richiesti
(`wl_compositor` ≥4, subcompositor, xdg_wm_base, viewporter, single-pixel-buffer,
wl_seat, pointer-constraints, presentation) più `linux-dmabuf` v4 con main device
10:125 (KWin lo associa al device software) e `fractional-scale` per la scala.
KWin presenta con un toplevel nero (single-pixel) e sottosuperfici-layer con i
buffer memfd: il compositor ospite compone l'area danneggiata nel file condiviso.
Controllo di flusso: il frame successivo si scrive solo dopo `ack`; le frame
callback di KWin partono all'ack (senza app collegata: ogni 250 ms).

## Scelte e workaround

| Problema | Workaround | Conseguenze |
| --- | --- | --- |
| Rootfs solo via HTTP | `usesCleartextTraffic` + MD5 | MD5 rileva corruzione, non manomissione; pacchetti firmati |
| Mirror con database vecchio (404) | sempre `pacman -Syy`, 3 tentativi | — |
| Kernel/firmware inutili | non estratti; `linux-aarch64`, `linux-firmware*`, `mkinitcpio*` rimossi | rootfs ~775 MB |
| pacman sandbox/CheckSpace in PRoot | `DisableSandbox*`, `CheckSpace` off | — |
| Hardlink negati | copia in estrazione, `--link2symlink` | — |
| `/proc/{stat,loadavg,…}` nascosti | bind di file statici | valori finti |
| `/etc/machine-id` vuoto | rigenerato con `dbus-uuidgen` | — |
| Hook systemd/dbus in pacman | falliscono in PRoot (atteso) | "error: command failed" nel log install |
| Frame incompleti (glitch muovendo finestre) | KWin fa solo `glFlush` e conta sulla sync implicita dma-buf, assente sui memfd; `kwin-hooks.so` chiama `glFinish` prima di ogni `wl_surface.commit` | KWin attende la fine del raster llvmpipe |
| Scala | `ARCHDROID_SCALE` (pannello *Scala desktop*, default 2, applicata dal vivo) → fractional-scale. Da Impostazioni → Schermo: KWin annidato ignora la scala; `kwin-hooks.so` intercetta `kde_output_configuration_v2.scale/apply` (e `wl_resource_instance_of`), la manda a `control.sock`, riscrive l'evento `kde_output_device_v2.scale` | l'app salva la scala scelta in Plasma |
| Batteria | `upowerd` impossibile (niente udev, sysfs negato): bus di sistema privato + `archdroid-upower` + powerdevil | HONOR riporta mAh/mA invece di µAh/µA: l'app converte (soglie 100000/10000) |
| Tastiera soft | `TYPE_NULL`: l'IME manda tasti, mappati keycode→evdev (layout us) | niente composizione/accenti da IME |

## Verifiche eseguite (2026-12-17)

- `pm clear` + *Installa* dall'app: rootfs, `pacman -Syyu`, build helper,
  `ARCHDROID_DESKTOP_OK` (kwin 6.8.4-2, plasma-workspace 6.8.4-1, qt6-base 6.12.1-2,
  mesa 26.3.2-1), poi Plasma visibile nell'app (~15 s dopo l'installazione).
- KWin: `supportInformation` = OpenGL ES 3.2, llvmpipe (LLVM 23.1.7); senza shim
  "Compositing is not active".
- Touch: tocco sul pulsante del menu → Kickoff aperto.
- Scala via `kscreen-doctor output.WL-0.scale.1.5`: host, KWin (2000x1280), preferenza app e
  valore mostrato da kscreen aggiornati; ritorno a 2.
- Batteria: `upower -d` e `solid-hardware6` nel guest, icona e popup "Power & Battery" in Plasma.

## Limiti noti / non verificato

- Rendering e composizione software; FPS non misurati; nessuna GPU/audio.
- Nessun cursore disegnato per mouse fisici (il cursore di KWin va all'host, che lo ignora).
- Possibile artefatto grafico: rettangolo blu vicino a "Favorites" in Kickoff (non analizzato).
- Non collaudati: rotazione, tastiera fisica e soft in Plasma, applicazioni
  (Konsole/Dolphin/Kate), Xwayland, uso prolungato in background, download interrotto.
- APK firmato con chiave debug; `minSdk 30`, solo `arm64-v8a`.
