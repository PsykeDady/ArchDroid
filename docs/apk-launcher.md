# APK ArchDroid — Arch Linux + KDE Plasma

Stato: **verificato sul tablet HONOR ROD2-W09 (Android 16/API 36) il 2026-12-16**:
aprendo l'app si vede il desktop KDE Plasma 6.7.5 (screenshot
`artifacts/apk-launcher/desktop-plasma-675.png`, `desktop-plasma-launcher.png`).
Nessun root. Dipendenze sul tablet: app **Termux:X11** (`com.termux.x11`) per la
superficie di visualizzazione; Termux non serve a runtime.

## Uso

```sh
./scripts/build.sh                 # scarica PRoot fissato + compila
./scripts/install.sh               # adb install -r
./scripts/push-plasma-snapshot.sh  # snapshot pacchetti Plasma 6.7.5 → storage privato app
./scripts/dev-cycle.sh             # build → install → avvio → log → verifica
./scripts/app-doctor.sh            # probe del guest via run-as (opzionale: comando guest)
```

Primo avvio: *Installa* → rootfs (~2 min, rete) → desktop dallo snapshot
(~18 min: indicizzazione 1085 pacchetti + installazione). Avvii successivi:
l'app avvia X server, KWin e Plasma (~10 s) e porta in primo piano Termux:X11.
La notifica del servizio riapre il pannello (desktop, terminale, stato, arresto).

## Architettura desktop

```
ArchService (uid app)
 ├─ app_process com.termux.x11.CmdEntryPoint :1   (classi dall'APK Termux:X11, uid app)
 │    └─ socket rootfs/tmp/.X11-unix/X1  ←→  Activity com.termux.x11 (cross-UID, verificato)
 └─ proot … dbus-run-session /usr/local/lib/archdroid/session.sh
      ├─ kwin_wayland --x11-display=:1 --width/--height = root X, --scale 1, KWIN_COMPOSE=Q
      ├─ kactivitymanagerd
      └─ plasmashell  → file ready in /tmp/archdroid-run quando org.kde.plasmashell è sul bus
```

Script guest in `app/src/main/assets/guest/` (copiati in `/usr/local/lib/archdroid/`):
`session.sh`, `desktop-setup.sh`, `udev-nested.c` (shim LD_PRELOAD compilato nel guest).
Log: `files/logs/{display,plasma,install}.log`, guest `/tmp/archdroid-run/{kwin,plasmashell}.log`.

## Perché uno snapshot Plasma 6.7.5

KWin 6.8 (repo Arch Linux ARM attuali) ha rimosso il compositing QPainter dai
backend X11-windowed/Wayland/virtual: richiede un render device DRM/dma-buf che
un'app non root non ha (`/dev/udmabuf` è root-only). Con 6.8.4 `kwin_wayland`
va in SIGSEGV in `X11WindowedOutput` (`renderDevice()` nullo). L'unico percorso
software verificato è KWin 6.7.5. Lo snapshot sono i pacchetti firmati ALARM
della cache pacman del guest Termux verificato (kwin/plasma 6.7.5-1, qt6-base
6.11.2-3, konsole 26.08.1-1; 1085 pacchetti, 2,3 GB), indicizzati come repo locale
`[archdroid-plasma]` (`SigLevel = Required DatabaseNever`, unico repo).

Conseguenze: sistema **congelato** (repo rolling salvati in
`/etc/pacman.conf.archdroid-orig`; riattivarli e fare `-Syu` porta KWin 6.8 e
rompe il desktop). Lo snapshot va in `files/plasma-repo` (privato, montato come
`/mnt/plasma-repo`): i file messi con adb in `/sdcard/Android/data/…` restano
`2000:2000 0600` e l'app non li legge.

## Scelte e workaround

| Problema | Workaround | Conseguenze |
| --- | --- | --- |
| Rootfs solo via HTTP | `usesCleartextTraffic` + MD5 | MD5 rileva corruzione, non manomissione; pacchetti firmati |
| Kernel/firmware inutili | non estratti; `linux-aarch64`, `linux-firmware*`, `mkinitcpio*` rimossi | rootfs ~775 MB |
| pacman sandbox/CheckSpace in PRoot | `DisableSandbox*`, `CheckSpace` off | — |
| Hardlink negati | copia in estrazione, `--link2symlink` | — |
| `/proc/{stat,loadavg,…}` nascosti | bind di file statici | valori finti |
| XKB in X server | `XKB_CONFIG_ROOT` = symlink risolto nel rootfs | richiede `xkeyboard-config` nel guest |
| `/etc/machine-id` vuoto | rigenerato con `dbus-uuidgen` | — |
| Hook systemd in pacman | falliscono in PRoot (atteso) | warning nel log install |

## Verifiche eseguite (2026-12-16)

- Rootfs da rete: MD5 `23eec86365b24f7913c403e8f4e8719b` OK, `ARCHDROID_PROVISION_OK`.
- Desktop: `ARCHDROID_DESKTOP_OK`, `pacman -Dk` pulito, versioni come baseline.
- Apertura app → Plasma visibile a schermo intero (root X 1920x2732 verticale, scale 1);
  tocco/clic funzionano (menu applicazioni aperto); KWin senza crash.
- Shell, pacman, DNS/HTTPS, aggiornamento APK con rootfs preservato (versione solo-terminale).

## Limiti noti / non verificato

- Input Termux:X11 in modalità trackpad di default (il tocco muove il puntatore);
  modalità touch diretto da impostare nelle preferenze di Termux:X11.
- Rotazione: la finestra KWin ha dimensione fissa all'avvio; dopo una rotazione
  usare *Riavvia desktop*. Scala 1 su 1920 px: UI piccola (`ARCHDROID_SCALE`
  nel guest, non esposto in UI).
- Rendering software (~1–2 FPS a riposo); nessuna GPU/audio.
- Snapshot non distribuito con l'APK (2,3 GB): serve `push-plasma-snapshot.sh`
  dalla baseline Termux o una directory host di pacchetti.
- Non collaudati: installazione offline del rootfs, download interrotto, uso
  prolungato in background, tastiera fisica, applicazioni Konsole/Dolphin/Kate.
- APK firmato con chiave debug; `minSdk 30`, solo `arm64-v8a`.
