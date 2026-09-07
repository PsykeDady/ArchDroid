# Prova del ciclo autonomo Android

7 settembre 2026, PC Arch x86_64 e HONOR ROD2-W09 Android 16 / API 36 collegato via USB. Package: `it.archdroid.diagnostics`.

## Esito

Due versioni diverse dell'APK sono state compilate, installate con `adb install -r`, avviate e verificate tramite logcat e log privati recuperati con `run-as`, senza copiare manualmente log dal tablet.

| Controllo | Prima versione | Seconda versione |
| --- | --- | --- |
| Run ID | `20260907T185701Z-11369` | `20260907T185837Z-11844` |
| Versione | 0.1 / versionCode 1 | 0.2 / versionCode 2 |
| Revisione applicativa | cycle-1 | cycle-2 |
| Build | SUCCESS; la compilazione iniziale completa precedente ha eseguito 37 task | SUCCESS; 13 task rieseguiti, inclusa compilazione Java |
| Installazione | Success | Success, aggiornamento senza cancellare dati |
| PID osservato | 31637 | 31983 |
| JNI/NDK | NDK_OK, aarch64, pageSize=4096 | NDK_OK, aarch64, pageSize=4096 |
| Check automatico | PASS | PASS |

Log reali:

```text
09-07 20:57:18.025 31637 31637 I ArchDroid: READY run=20260907T185701Z-11369 revision=cycle-1 versionCode=1
09-07 20:58:57.990 31983 31983 I ArchDroid: READY run=20260907T185837Z-11844 revision=cycle-2 versionCode=2
```

SHA-256 degli APK conservati:

```text
cycle-1: 5a7df31a15b3dcbc64046fffb9d40dff5a5e22e07ec0493dca7442b5b89d0898
cycle-2: bbd58435642ccb33bd8843ea2a47f7883d6af35283490f0a4a52ecc04a5c5065
```

La modifica aggiunge la misura tramite `StatFs` dello spazio disponibile nell'area privata dell'app, incrementa versione e revisione, e mantiene acceso lo schermo quando l'app è in primo piano. Valore misurato nella seconda esecuzione: **178357256192 byte**. I log della versione 0.1 sono ancora presenti nel file privato dopo l'aggiornamento.

## SDK / NDK

Toolchain installata in `.toolchain/`: JDK Temurin 17.0.20.1+1, Gradle wrapper 8.11.1, AGP 8.9.2, platform Android 35, build-tools 35.0.0, NDK 27.0.12077973 e CMake 3.22.1. Platform-tools 37.0.1 è stato installato automaticamente da AGP; la macchina aveva già ADB 37.0.0. Il NDK è stato usato realmente per compilare e collegare `libdiagnostics.so` ARM64, caricata via JNI sul tablet.

Checksum JDK/Gradle confrontati con metadata Adoptium e checksum Gradle; command-line tools confrontati con SHA-256 pubblicato da Google. URL immutabili e hash sono salvati in `toolchain.lock.json`; il wrapper verifica anche il proprio download. Il setup locale è riutilizzabile con `scripts/setup-toolchain.py`; non sostituisce i JDK di sistema. Platform-tools segue il pacchetto Google corrente e non è bloccato come gli altri componenti SDK.

Riferimenti: [SDK manager](https://developer.android.com/tools/sdkmanager), [command-line tools](https://developer.android.com/studio), [compatibilità AGP 8.9](https://developer.android.com/build/releases/agp-8-9-0-release-notes), [Gradle 8.11.1](https://docs.gradle.org/8.11.1/release-notes.html).

## Diagnosi e correzioni durante il lavoro

- I download incompleti dovuti alla connessione precedente sono stati ripresi e verificati con checksum.
- La sandbox impedisce i socket locali Gradle e l'accesso USB ADB; le operazioni sono state completate con le autorizzazioni host.
- Primo avvio: app e JNI funzionanti, confermati dal log privato, ma logcat privo dei messaggi INFO. `persist.log.tag=S` era presente. Il ciclo abilita solo `log.tag.ArchDroid=I` e lo ripristina al termine: i messaggi INFO sono quindi comparsi. Non sono stati promossi falsamente a errori né cambiati filtri globali.
- Il primo tentativo `20260907T185154Z-10410` non è conteggiato come PASS: oltre all'assenza di log INFO, la modifica dello script mentre la shell lo stava leggendo ha provocato un errore di percorso. Lo script è stato poi eseguito integralmente senza modificarlo durante i cicli.
- Lo screenshot della prima versione era nero (display spento); quello iniziale della seconda mostrava il keyguard. Questo non è stato interpretato come prova dell'interfaccia dell'app. Sono stati aggiunti risveglio del display e richiesta Android di dismiss del keyguard, senza bypass di credenziali.
- Nel controllo aggiuntivo `20260907T190444Z-12445`, `screencap` ha restituito testo di errore pur con exit code zero: il verificatore ha respinto correttamente la cattura. Aggiunti attesa dopo il risveglio e retry limitato della cattura. Anche il controllo `20260907T190905Z-12946` ha confermato READY/JNI ma fallito la cattura. Il controllo del ciclo richiesto (build/install/launch/log) è stato quindi separato dalla diagnostica screenshot opzionale, che resta esplicitamente UNAVAILABLE.
- Il warning XML SDK 4/3 di AGP è conservato nei log: i task SDK, CMake, compilazione e packaging sono riusciti. Non è stato nascosto né confuso con un errore di build.

## Come ripetere

```sh
./scripts/doctor.sh
./scripts/dev-cycle.sh
```

Ogni ciclo crea `artifacts/<run-id>/` con APK e SHA-256, metadata/firma APK, `cycle.log`, `logcat.txt`, `android.log`, `package.txt`, PID e screenshot. Questa directory e la toolchain sono escluse da Git. Non viene cancellato logcat.

Il verificatore confronta run ID, versionCode dell'APK e del pacchetto installato, risposta JNI ARM64, presenza del processo e log persistente. La cattura PNG ha uno stato separato in `screenshot-status.txt`: un errore screencap è riportato come UNAVAILABLE, non come verifica visiva riuscita. Una prova negativa con run ID inesistente è stata respinta correttamente. La verifica del formato PNG non certifica il contenuto visivo; gli screenshot sono stati anche ispezionati separatamente.

Il ciclo è autonomo dato un dispositivo ADB autorizzato e i permessi host di esecuzione. Non può autorizzare da solo un nuovo dispositivo o superare un PIN. Nessun root, flash, modifica di partizioni o installazione KDE è stato effettuato.

## Verifica finale degli script e del display

Il ciclo conclusivo `20260907T190958Z-13323` è terminato con PASS, versione 0.2 / code 2, PID 2675 e JNI aarch64. Lo screenshot `artifacts/20260907T190958Z-13323/screen.png` è stato ispezionato: mostra effettivamente ArchDroid Diagnostics, cycle-2, il run ID corretto, spazio privato disponibile e NDK_OK. La schermata è quindi confermata in questa esecuzione; le catture precedenti non valide restano documentate. Il controllo automatico continua correttamente a distinguere inizializzazione e disponibilità della cattura. Nessuna richiesta di intervento sul tablet è stata necessaria per il ciclo richiesto.

Primo commit funzionante: `25c039c`. Il commit successivo contiene la revisione 0.2, gli adattamenti del ciclo e questo rapporto.
