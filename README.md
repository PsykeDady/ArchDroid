# ArchDroid

> [!NOTE]
> **Questo progetto è vibe coded.** Il codice è scritto in gran parte da agenti AI, guidati e provati su un tablet reale da PsykeDady. Usalo sapendolo: può contenere errori e non ha avuto una revisione indipendente.

Arch Linux ARM64 su tablet Android senza root (HONOR ROD2-W09 / Android 16).

**APK autonomo `it.archdroid.app`**: installa sul tablet, senza PC, il rootfs ufficiale
Arch Linux ARM tramite PRoot e KDE Plasma (6.8 o successivo) dai repository ufficiali; aprendo
l'app si vede il desktop Plasma. Include un terminale e, a scelta, box64 (programmi Linux x86)
e il client Steam ARM64 (sperimentale). Termux e Termux:X11 non servono.
Compilazione, uso, architettura e limiti: [docs/apk-launcher.md](docs/apk-launcher.md).
Domande frequenti (le stesse del Manuale nell'app): [manuale.md](app/src/main/assets/manuale.md).
Il percorso storico Termux + Termux:X11 è descritto più sotto.

## Toolchain locale

Prerequisiti host Linux x86_64: `python3`, `curl`, `tar`, `unzip`, `adb` (su Arch: `android-tools`).

```sh
./scripts/setup-toolchain.py
./scripts/doctor.sh
./scripts/dev-cycle.sh
```

Il setup presenta le licenze Android; `--accept-licenses` consente il setup non interattivo quando la loro accettazione è già autorizzata. Le versioni e i checksum di download sono in `toolchain.lock.json`. JDK e SDK/NDK vengono installati in `.toolchain/`, senza cambiare Java o SDK di sistema. Il Gradle wrapper verifica il checksum della distribuzione.

Componenti: JDK 17, Gradle 8.11.1, AGP 8.9.2, Android SDK/build-tools 35. Compile/target API 35, eseguita su Android API 36. L'app non compila più codice nativo proprio (NDK/CMake servono solo agli script Anland); i binari PRoot ARM64 sono scaricati da `scripts/fetch-proot.sh`. `scripts/env.sh` imposta le variabili necessarie agli script; un'eventuale IDE deve usare lo stesso JDK/SDK.

Il primo build richiede rete per le dipendenze Google/Maven/Gradle. Nella sandbox dell'agente, Gradle richiede accesso ai socket locali e ADB richiede USB: eseguire il ciclo con i permessi host concessi. Non serve root sul tablet.

AGP ha inoltre installato SDK platform-tools 37.0.1. Questo pacchetto segue il canale Google corrente; platform/build-tools/NDK/CMake sono fissati. Il warning sul formato XML SDK 4 letto da AGP 8.9.2 è conservato nei log: non ha impedito configurazione, compilazione nativa o packaging.

## Ciclo di sviluppo

`dev-cycle.sh` compila, conserva l'APK, aggiorna l'app con `adb install -r`, arresta la precedente istanza dell'app (**inclusa la shell Arch in corso**), avvia una nuova istanza con run ID univoco e controlla il log `READY`. Raccoglie logcat, diagnostica interna tramite `run-as`, stato pacchetto, PID e screenshot in `artifacts/<run-id>/`. Non cancella logcat o dati dell'app.

Con più dispositivi, impostare `ANDROID_SERIAL`. Le operazioni singole sono disponibili con `build.sh`, `install.sh`, `run.sh` e `logs.sh`.

Su questo HONOR `persist.log.tag=S` sopprime i messaggi informativi. Il ciclo imposta temporaneamente `log.tag.ArchDroid=I` e ripristina il valore precedente con un trap; non modifica il filtro globale. `run.sh` risveglia il display e chiede ad Android di chiudere il keyguard: non supera un eventuale PIN. L'app mantiene acceso lo schermo solo mentre è in primo piano. `READY` prova l'inizializzazione, non che il keyguard sia assente; lo screenshot va interpretato di conseguenza.

L'APK debug usa la chiave debug generata dalla toolchain: conservarla per futuri aggiornamenti con la stessa firma; non è una chiave di produzione. L'app usa rete (download rootfs e guest), notifiche e un foreground service.

La modifica dimostrativa e le evidenze dei due cicli sono documentate in `docs/dev-cycle-proof.md`.

La Milestone 3 Linux userspace è documentata in `docs/milestone-3-linux-userspace.md`. Il ciclo Termux + PRoot + Arch ARM64 è diagnosticabile con `./scripts/doctor.sh`, `./scripts/arch-doctor.sh` e `./scripts/arch-logs.sh`.

La Milestone 4 aggiunge il display X11 minimale con Termux:X11. Installazione,
ciclo automatico, renderer software e comandi locali `arch-gui-*` sono descritti
in [Display Linux minimale](docs/milestone-4-display.md).

Avvio locale verificato anche manualmente senza cavo: aprire Termux e digitare
`arch-start`. PC, ADB e Codex non servono per aprire la shell Arch.
Comandi locali e prova senza USB sono descritti in [Avvio locale](docs/tablet-local-start.md).

La cattura schermo è diagnostica opzionale: `screenshot-status.txt` distingue CAPTURED da UNAVAILABLE. Un PASS del ciclo certifica build/installazione/esecuzione/log, non il contenuto visivo del display.

La [diagnostica GPU della Milestone 5](docs/milestone-5-gpu.md) si esegue con
`./scripts/gpu-doctor.sh`: distingue OpenGL/EGL del guest da Vulkan Android.
Il renderer Linux rilevato è llvmpipe software anche senza forzatura.

La [Milestone 6 Wayland minimale](docs/milestone-6-wayland.md) è in collaudo:
`arch-wayland-start` avvia Weston con Qt Wayland; `arch-wayland-stop` torna
al solo server X11. La diagnostica remota è `./scripts/wayland-doctor.sh`.

## Plasma Wayland sperimentale

Plasma e Konsole sono ora visualizzabili sul tablet con KWin Wayland annidato
in Termux:X11. Il compositore misurato è **QPainter software**. Da Termux:
`arch-plasma-start`, `arch-plasma-status`, `arch-plasma-stop`.
Dal PC: `./scripts/plasma-doctor.sh`. Preparazione, evidenze e limiti della
sessione sono in [docs/plasma-progress.md](docs/plasma-progress.md).

## Milestone 5 — GPU

Il probe ha raggiunto **KGSL accessibile, ma Turnip Vulkan non inizializza un
physical device nel guest**. Zink e KWin GPU non sono stati tentati; Plasma
resta su QPainter software. Dettagli, stop condition e comandi riproducibili:
[docs/gpu-progress.md](docs/gpu-progress.md). Eseguire `./scripts/gpu-doctor.sh`
per una raccolta separata di Android, KGSL, GL/EGL, Vulkan e KWin.

## Crediti: DroidDeck

[DroidDeck](https://github.com/Droid-Deck/DroidDeck) (GPL-3.0) porta Steam su Android con un'architettura simile. ArchDroid non lo include, ma ne riprende **un file** e diverse conoscenze.

**Codice ripreso:** `tools/linuxfs/preload/noexec.c`, commit [`af96a3d`](https://github.com/Droid-Deck/DroidDeck/blob/af96a3d2f5c09c948a547042c814636b4a397ada/tools/linuxfs/preload/noexec.c), autori: i contributori di DroidDeck. È il nostro `proton-shim.c`, con l'aggiunta di un commento e della funzione `sigaction()`. Permette a Proton di caricare i programmi Windows, che altrimenti Android blocca.

**Idee riprese in PRoot, con codice riscritto da noi** (`patches/proot/`, sulla versione 5.1.107.105 di Termux): fermare solo gli `ioctl` che PRoot modifica davvero (loro patch `0013`) e trovare subito il processo fermato (loro patch `0001`). Entrambe derivano a loro volta da WinNative. Le altre loro patch per PRoot non le usiamo: alcune sono già coperte dalla versione più recente di Termux.

**Altre conoscenze, con codice nostro:** dalla sua documentazione e dai suoi script abbiamo imparato come far partire il client Steam ARM64 di Valve sotto PRoot:

| Cosa | Dove lo usiamo |
|---|---|
| Canale `steamdeck_*` con l'opzione `-steamdeck`, e codice di uscita 42 come richiesta di riavvio | `steam-launch.sh`, `steam-client.py` |
| `STEAM_STEAMRT_RECURSION_GUARD=1`, perché il container di Valve non può partire su Android | `steam-launch.sh` |
| Nascondere al client il tracer di PRoot (`TracerPid`); la nostra implementazione è scritta da zero | `steam-shim.c` |
| `get_robust_list`, che Android nega alle app: il client va in crash senza una risposta ricavata da glibc; anche qui codice nostro | `steam-shim.c` |
| Proton funziona anche avviato direttamente, senza il container di Valve | `steam-run.sh`, `steam-shim.c` |
| Quali pacchetti del manifest servono e i percorsi con `\` negli archivi | `steam-client.py` |

I file sono in `app/src/main/assets/guest/`. Se riprenderemo altro codice o patch, saranno elencati qui con file, autore e commit di origine.

## Licenza

ArchDroid è software libero, distribuito secondo la GNU General Public License versione 3 o, a scelta, qualsiasi versione successiva (`GPL-3.0-or-later`). Il testo completo è in [LICENSE](LICENSE); i componenti di terze parti sono elencati in [THIRD_PARTY.md](THIRD_PARTY.md).

Copyright (C) 2026 PsykeDady. Il programma è fornito senza alcuna garanzia.
