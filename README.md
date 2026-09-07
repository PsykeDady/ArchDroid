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

## Ciclo di sviluppo

`dev-cycle.sh` compila, conserva l'APK, aggiorna l'app con `adb install -r`, arresta solo la precedente istanza dell'app diagnostica, avvia una nuova istanza con run ID univoco e controlla il log `READY`. Raccoglie logcat, diagnostica interna tramite `run-as`, stato pacchetto, PID e screenshot in `artifacts/<run-id>/`. Non cancella logcat o dati dell'app.

Con più dispositivi, impostare `ANDROID_SERIAL`. Le operazioni singole sono disponibili con `build.sh`, `install.sh`, `run.sh` e `logs.sh`.

L'APK debug usa la chiave debug generata dalla toolchain: conservarla per futuri aggiornamenti con la stessa firma; non è una chiave di produzione. Nessun permesso runtime o rete è richiesto dall'app. I log distinguono il funzionamento JNI dai componenti Linux non ancora avviati.

La modifica dimostrativa e le evidenze dei due cicli sono documentate in `docs/dev-cycle-proof.md`.
