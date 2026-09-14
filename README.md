# ArchDroid

APK diagnostico minimale per HONOR ROD2-W09 / Android 16, senza root. Verifica il percorso Android Java → JNI → libreria NDK ARM64; non avvia ancora Linux o KDE.

## Toolchain locale

Prerequisiti host Linux x86_64: `python3`, `curl`, `tar`, `unzip`, `adb` (su Arch: `android-tools`).

```sh
./scripts/setup-toolchain.py
./scripts/doctor.sh
./scripts/dev-cycle.sh
```

Il setup presenta le licenze Android; `--accept-licenses` consente il setup non interattivo quando la loro accettazione è già autorizzata. Le versioni e i checksum di download sono in `toolchain.lock.json`. JDK e SDK/NDK vengono installati in `.toolchain/`, senza cambiare Java o SDK di sistema. Il Gradle wrapper verifica il checksum della distribuzione.

Componenti: JDK 17, Gradle 8.11.1, AGP 8.9.2, Android SDK/build-tools 35, NDK 27.0.12077973, CMake 3.22.1. Compile/target API 35 è una scelta intenzionale per questa milestone, eseguita su Android API 36. I binari nativi sono ARM64. `scripts/env.sh` imposta le variabili necessarie agli script; un'eventuale IDE deve usare lo stesso JDK/SDK.

Il primo build richiede rete per le dipendenze Google/Maven/Gradle. Nella sandbox dell'agente, Gradle richiede accesso ai socket locali e ADB richiede USB: eseguire il ciclo con i permessi host concessi. Non serve root sul tablet.

AGP ha inoltre installato SDK platform-tools 37.0.1. Questo pacchetto segue il canale Google corrente; platform/build-tools/NDK/CMake sono fissati. Il warning sul formato XML SDK 4 letto da AGP 8.9.2 è conservato nei log: non ha impedito configurazione, compilazione nativa o packaging.

## Ciclo di sviluppo

`dev-cycle.sh` compila, conserva l'APK, aggiorna l'app con `adb install -r`, arresta solo la precedente istanza dell'app diagnostica, avvia una nuova istanza con run ID univoco e controlla il log `READY`. Raccoglie logcat, diagnostica interna tramite `run-as`, stato pacchetto, PID e screenshot in `artifacts/<run-id>/`. Non cancella logcat o dati dell'app.

Con più dispositivi, impostare `ANDROID_SERIAL`. Le operazioni singole sono disponibili con `build.sh`, `install.sh`, `run.sh` e `logs.sh`.

Su questo HONOR `persist.log.tag=S` sopprime i messaggi informativi. Il ciclo imposta temporaneamente `log.tag.ArchDroid=I` e ripristina il valore precedente con un trap; non modifica il filtro globale. `run.sh` risveglia il display e chiede ad Android di chiudere il keyguard: non supera un eventuale PIN. L'app mantiene acceso lo schermo solo mentre è in primo piano. `READY` prova l'inizializzazione, non che il keyguard sia assente; lo screenshot va interpretato di conseguenza.

L'APK debug usa la chiave debug generata dalla toolchain: conservarla per futuri aggiornamenti con la stessa firma; non è una chiave di produzione. Nessun permesso runtime o rete è richiesto dall'app. I log distinguono il funzionamento JNI dai componenti Linux non ancora avviati.

La modifica dimostrativa e le evidenze dei due cicli sono documentate in `docs/dev-cycle-proof.md`.

La Milestone 3 Linux userspace è documentata in `docs/milestone-3-linux-userspace.md`. Il ciclo Termux + PRoot + Arch ARM64 è diagnosticabile con `./scripts/doctor.sh`, `./scripts/arch-doctor.sh` e `./scripts/arch-logs.sh`.

La Milestone 4 aggiunge il display X11 minimale con Termux:X11. Installazione,
ciclo automatico, renderer software e comandi locali `arch-gui-*` sono descritti
in [Display Linux minimale](docs/milestone-4-display.md).

Avvio locale verificato anche manualmente senza cavo: aprire Termux e digitare
`arch-start`. PC, ADB e Codex non servono per aprire la shell Arch.
Comandi locali e prova senza USB sono descritti in [Avvio locale](docs/tablet-local-start.md).

La cattura schermo è diagnostica opzionale: `screenshot-status.txt` distingue CAPTURED da UNAVAILABLE. Un PASS del ciclo certifica build/installazione/esecuzione/log/JNI, non il contenuto visivo del display.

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
