# Milestone 6 — Wayland minimale annidato

Obiettivo finale: Arch ARM64, Plasma 6 e Wayland senza root Android.
Questa prova verifica Weston e client Wayland dentro Arch, prima di KWin.

Catena: Qt/terminale Wayland → Weston (GL softpipe CPU) → backend X11 →
Termux:X11 → Surface Android. X11 resta il trasporto di presentazione;
il protocollo dei client dentro Weston è Wayland.

## Comandi

```sh
./scripts/wayland-setup.sh
./scripts/wayland-doctor.sh
```

Dal tablet in Termux:

```sh
arch-wayland-start
arch-wayland-status
arch-wayland-stop
```

L'avvio usa il server Termux:X11 esistente e chiude i tre client dimostrativi
M4 per dare spazio a Weston. Il rootfs resta lo stesso. La sessione PRoot è
etichettata `wayland`: lo stop mirato conserva il server X11 e le shell Arch.
Per tornare alla prova M4: `arch-wayland-stop`, poi `arch-gui-start`.
Non usare contemporaneamente `arch-gui-restart`, che riavvia il display esterno.

`XDG_RUNTIME_DIR=/tmp/archdroid-wayland` è privata, modo 0700, nella /tmp
Termux condivisa con PRoot. Il socket scelto è `wayland-arch`. I log di Weston,
terminale e Qt sono nella stessa directory. Designer è una piccola applicazione
dimostrativa Qt Widgets già fornita dal pacchetto qt6-tools; si forza
`QT_QPA_PLATFORM=wayland` e si conserva `WAYLAND_DEBUG=1` come prova del protocollo.

Origine: repository firmati Arch Linux ARM già configurati, pacchetti
weston, wayland-utils, qt6-wayland, qt6-tools. Il setup riusa il database
sincronizzato del rootfs e non esegue aggiornamenti parziali con `pacman -Sy`.
Versioni effettive da conservare con il doctor; repository rolling e cache
pacchetti non equivalgono a un archivio immutabile.

Riferimenti ufficiali:
[Weston backend e renderer](https://wayland.pages.freedesktop.org/weston/toc/running-weston.html),
[Qt Wayland](https://doc.qt.io/qt-6/wayland-and-qt.html).

Stato: in collaudo. Non costituisce una validazione di KWin/Plasma Wayland,
di GPU hardware o di audio.

## Risultati e problemi osservati

Weston 15.0.1-3, Qt base 6.11.2-3, Qt Wayland/tools 6.11.2-1,
wayland-utils 1.3.0-1. `wayland-info` risponde sul socket `wayland-arch`;
Qt Designer produce attach/commit di wl_surface. La finestra X11 esterna
è `Weston Compositor - screen0`, 1600×1000. Rendering e input fisici sono
ancora da confermare: la cattura Android tentata era nera/non valida.

Pixman con backend X11 fallisce allocando segmenti SHM. GL con llvmpipe
inizializza ma termina con exit 132 (SIGILL); la stessa prova con softpipe
sopravvive al timeout e il launcher resta attivo con terminale e Qt.
Pertanto questa sessione usa GL **software softpipe**, non Pixman né GPU.
La causa interna del SIGILL non è stata localizzata con un debugger.

L'estrazione PRoot ha lasciato mancanti sei alias hard link. Anche Android
nativo ha negato la creazione degli hard link; il setup ne crea copie con
contenuto e permessi originali. `pacman -Qk libdeflate qt6-base qt6-tools`
riporta zero file mancanti; non è una certificazione di identità degli inode.
L'hook udev hwdb ha fallito con Bad address e i reload systemd sono saltati:
non si dichiara riuscito ogni hook, e non si avviano servizi systemd.

## Verifica manuale pendente

In Termux digitare `arch-wayland-start`, aprire Termux:X11 e verificare il
desktop Weston e Designer. Chiudere il dialogo iniziale di Designer se copre
il terminale; spostare una finestra, scrivere `echo M6_OK` nel terminale Weston,
e verificare stop/start dai comandi locali. Questa conferma è necessaria
prima di chiudere la milestone e iniziare KWin/Plasma.
