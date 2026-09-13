# Milestone 4 — display Linux minimale

Questa milestone aggiunge soltanto la catena grafica minima:

`Arch Linux ARM64 → client X11 → socket X11 condiviso → Termux:X11 → Android Surface`.

KDE Plasma, KWin, desktop environment, Turnip, Zink, VirGL, audio e
accelerazione GPU non fanno parte di questa modifica.

## Componenti riproducibili

Le versioni, gli URL e i checksum sono fissati in `display.lock.json`.
L'installazione usa la release ufficiale Termux:X11 `Nightly Release 20260910`,
basata sul commit `53f8437326dbbe26b3756480aece7f604d2c1900`:

* APK Android shared-UID `1.03.01-53f8437-10.09.26`, SHA-256
  `b4a45aeabfe3ca5fc9801f3f5aaeee193bd0d52c508a81497f8d0c496844db9b`;
* companion Termux `termux-x11-nightly 1.03.01-0`, SHA-256
  `953b68e62b51c46f7f48e2816da04e6afa5ddfe72da3de4ae59c7dd2bb65e868`;
* repository ufficiale Termux `x11-repo` e `xkeyboard-config`.

L'APK shared-UID è compatibile con la firma del Termux ufficiale già presente.
`scripts/display-setup.sh` verifica entrambi i checksum prima di installare.
Nel guest installa solo `xclock`, `xeyes`, `xterm`, gli strumenti X11 di
diagnostica, i font necessari e `mesa-utils`.

## Configurazione e uso

Termux:X11 ascolta su `DISPLAY=:1`. Il socket reale è
`$PREFIX/tmp/.X11-unix/X1`; PRoot binda l'intera `$PREFIX/tmp` del Termux a
`/tmp` nel guest. Il server viene avviato con l'ambiente Termux e
`libtermux-exec.so`, che traduce il percorso Android `/tmp` nel prefisso
Termux. Il guest riceve invece un ambiente pulito con `DISPLAY=:1`.

Sul PC:

```sh
./scripts/display-setup.sh
./scripts/display-doctor.sh
./scripts/display-cycle.sh
./scripts/doctor.sh
./scripts/arch-logs.sh
```

Direttamente sul tablet, aprire Termux e usare:

```sh
arch-gui-start
arch-gui-restart
arch-gui-status
arch-gui-doctor
arch-gui-stop
```

`arch-gui-start` avvia server, Activity Android e tre client dentro Arch:
`xclock`, `xeyes` e `xterm`. La sessione PRoot ha etichetta `gui`, quindi
`arch-gui-stop` arresta quella sessione senza terminare altre shell Arch.
Stato e log sono in `~/.local/state/archdroid/display/` nello storage privato
Termux. Non sono necessari PC o ADB per l'uso ordinario.

Il comando “Exit” dell'Activity Termux:X11 non equivale a un arresto completo
del runtime: Android può chiudere la superficie lasciando ancora vivo il server
o il listener astratto di `:1`. Per ripartire intenzionalmente da zero usare
`arch-gui-restart`; il controller arresta il processo X11 effettivo, attende la
sua uscita e ricrea socket, server, Activity e client. `arch-gui-start` resta
idempotente e tenta anche il recupero automatico da un listener orfano.

L'Activity e il server sono due parti distinte. La chiusura dell'Activity usa
l'azione ufficiale `com.termux.x11.ACTION_STOP`; server e client possono restare
attivi. Riaprire l'icona Termux:X11 riaggancia la Surface. `arch-gui-stop`
arresta anche server e client e rimuove esclusivamente il socket e il lock di
`:1`, dopo aver verificato i PID registrati.

## Renderer effettivo

Il baseline è intenzionalmente software:

```text
LIBGL_ALWAYS_SOFTWARE=true
GALLIUM_DRIVER=llvmpipe
OpenGL renderer string: llvmpipe (LLVM 22.1.8, 128 bits)
Accelerated: no
Mesa 26.2.2-arch1.1
```

`direct rendering: Yes` descrive il percorso GLX/Mesa e non prova uso della
GPU. Il dato decisivo è `Accelerated: no`: questa milestone usa la CPU. Non sono
configurati `-legacy-drawing`, `-force-bgra` o altri workaround preventivi.

## Risultati verificati

Il ciclo ADB ha verificato:

* server X e socket `:1` attivi;
* tre finestre create realmente da processi nel guest Arch;
* superficie Android visibile con `xclock`, `xeyes` e `xterm`;
* cambio risoluzione X11 da `3000x1652` a `1280x1024` e ritorno a quella nativa;
* chiusura e riapertura dell'Activity mantenendo server e client;
* stop e restart completi di server e client;
* renderer Mesa llvmpipe software.

La cattura visiva dell'ultimo restart automatico è
[visible-x11.png](evidence/milestone4/visible-x11.png). I dati
testuali sono in `docs/evidence/milestone4/`: albero finestre, dimensioni,
stati lifecycle, restart e output del ciclo. `SHA256SUMS` copre le evidenze.

ADB può iniettare eventi Android, ma su questa configurazione l'iniezione testo
non ha dimostrato in modo affidabile il focus di `xterm`. Touch/pointer e
tastiera richiedono quindi il controllo manuale descritto sotto; i processi e
la cattura schermo non vengono presentati come prova di input umano.

## Collaudo manuale sul tablet

1. In Termux eseguire `arch-gui-restart`.
2. In Termux:X11 muovere il puntatore con il touch e verificare che le pupille
   di `xeyes` seguano il movimento.
3. Toccare `xterm`, mostrare la tastiera con il tasto Android Indietro e digitare
   `printf 'M4_INPUT_OK\\n' | tee /tmp/archdroid-m4-input` seguito da Invio.
4. Ruotare il tablet e verificare che le finestre restino renderizzate.
5. Passare alla Home e riaprire Termux:X11: le finestre devono riapparire.
6. Tornare in Termux, eseguire `arch-gui-stop`, poi `arch-gui-start` e verificare
   la ricomparsa delle tre finestre.

Il file marker resta nella `/tmp` privata condivisa e può essere recuperato dal
PC insieme ai log. Questa verifica completa input e lifecycle fisico.

## Limiti

Termux e Termux:X11 restano soggetti al lifecycle Android: force-stop,
riavvio o gestione aggressiva della memoria possono terminare server e PRoot.
Non esiste systemd/PID 1 e l'utente root nel guest è virtualizzato da PRoot.
La Surface non rende il guest proprietario di device GPU Android. Questa
milestone non prova accelerazione, integrazione desktop, audio o persistenza al
boot.

## Chiusura — 13 settembre 2026

L'utente ha confermato avvio locale, touch/pointer e tastiera, autorizzando
la chiusura della milestone. Il marker opzionale non è stato recuperato:
l'evidenza dell'input è la conferma umana in conversazione, distinta dai log ADB.
Le prove automatiche coprono risoluzione X11 e lifecycle; non certificano
separatamente una rotazione fisica del tablet.

Il controller finale usa una connessione `xdpyinfo` per verificare il server:
la presenza del socket o del PID da sola non basta. I fallimenti locali hanno
mostrato un server ancora vivo con endpoint rimosso; l'ipotesi sulla visibilità
PID Android non è stata isolata sperimentalmente. Il recupero usa anche
`pkill termux-x11` (termina i server Termux:X11 dello stesso UID), oltre ai PID.
La directory shared-UID costituisce un controllo preliminare dell'APK;
il successo effettivo del display viene verificato con X11.
