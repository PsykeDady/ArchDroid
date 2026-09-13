# Android Linux Desktop Environment — Requirements

## 1. Obiettivo

Voglio trasformare un tablet Android ARM64 in un ambiente Linux desktop il più possibile completo e utilizzabile come un mini-PC.

Il desktop desiderato è preferibilmente:

- Arch Linux ARM64 come userspace Linux;
- KDE Plasma 6 come desktop environment;
- Wayland se tecnicamente praticabile;
- accelerazione hardware quando possibile;
- audio;
- tastiera e mouse;
- accesso allo storage Android;
- networking;
- possibilità di installare normalmente software Linux.

Il progetto deve funzionare **senza root Android**, almeno come requisito iniziale.

Non assumere però a priori che l'architettura sopra descritta sia necessariamente quella corretta: analizza il dispositivo e le soluzioni disponibili e proponi/implementa l'approccio tecnicamente migliore.

---

# 2. Ambiente di sviluppo

La macchina host è un PC con **Arch Linux**.

Il tablet Android sarà collegato al PC tramite USB con:

- Developer Options abilitate;
- USB Debugging abilitato;
- autorizzazione ADB concessa al PC.

Hai il permesso di utilizzare `adb` per:

- identificare il dispositivo;
- interrogare Android;
- leggere proprietà hardware/software;
- leggere log;
- eseguire shell command non distruttivi;
- installare e aggiornare APK debug sviluppati nell'ambito di questo progetto;
- avviare e arrestare l'app;
- trasferire file necessari al progetto;
- raccogliere informazioni diagnostiche;
- analizzare crash e comportamenti anomali.

Non effettuare operazioni distruttive sul dispositivo, factory reset, modifica delle partizioni, sblocco bootloader o rooting senza esplicita autorizzazione.

---

# 3. Prima fase obbligatoria: Device Discovery

**Non iniziare immediatamente a implementare l'applicazione.**

La prima attività deve essere analizzare il tablet collegato tramite ADB.

Verifica almeno:

```bash
adb devices -l
adb shell getprop
adb shell uname -a
adb shell cat /proc/cpuinfo
adb shell cat /proc/meminfo
adb shell df -h
```

Determina:

- produttore e modello;
- versione Android;
- API level;
- ABI/architettura CPU;
- SoC;
- GPU;
- RAM disponibile;
- storage;
- SELinux status;
- caratteristiche grafiche;
- supporto OpenGL ES;
- supporto Vulkan;
- eventuali limitazioni specifiche del produttore;
- capacità utili disponibili tramite ADB.

Quando utile, utilizza anche:

```bash
adb shell dumpsys SurfaceFlinger
adb shell dumpsys display
adb shell dumpsys gpu
adb shell dumpsys meminfo
```

Non assumere caratteristiche hardware che possono essere rilevate direttamente dal dispositivo.

Documenta i risultati in:

```text
docs/device-analysis.md
```

---

# 4. Ricerca preliminare

Prima di progettare l'architettura definitiva, studia implementazioni esistenti che affrontano problemi simili.

In particolare considera almeno:

- Trierarch;
- Anland / Anland Termux;
- Termux;
- Termux:X11;
- proot / proot-distro;
- Arch Linux ARM;
- KDE Plasma su Android/proot;
- Wayland/XWayland su Android;
- VirGL;
- Turnip/Mesa/Zink quando compatibili con l'hardware rilevato.

Non copiare automaticamente l'architettura di uno di questi progetti.

Usali come riferimento per capire:

1. come eseguono Linux senza root;
2. come gestiscono il display;
3. come collegano Android a Wayland/X11;
4. come gestiscono GPU e accelerazione;
5. come gestiscono input;
6. come gestiscono audio;
7. come espongono filesystem/storage;
8. quali componenti sono patchati;
9. quali problemi noti esistono con KDE Plasma/KWin.

Controlla licenze e compatibilità prima di riutilizzare codice.

---

# 5. Esperimenti precedenti

Sono già stati effettuati tentativi con **Anland** e **Trierarch**.

## Anland

Plasma arrivava all'avvio di KWin ma falliva ripetutamente con:

```text
kwin_backend_anland: failed to connect to display daemon at "/tmp/anland/display_daemon.sock"
```

È stato inoltre scoperto che Plasma Wayland in Termux Native richiede una versione modificata di LayerShellQt.

Il pacchetto:

```text
layer-shell-qt_6.7.4-1_aarch64.deb
```

non era installabile nell'ambiente Termux corrente perché richiedeva:

```text
qt6-qtbase
qt6-qtdeclarative
libwayland
```

e i primi due pacchetti non erano disponibili nei repository configurati.

Non assumere che questo sia necessariamente il problema fondamentale di Anland: è semplicemente lo stato dell'esperimento precedente.

## Trierarch

Trierarch è stato installato e avviato, ma sul tablet produce attualmente una **schermata nera**.

Se Trierarch è ancora installato e ADB consente di osservarne il comportamento, può essere interessante raccogliere `logcat`, processi, crash e altre informazioni diagnostiche.

Questi tentativi possono essere studiati come materiale diagnostico, ma il nuovo progetto non deve dipendere necessariamente da essi.

---

# 6. Architettura desiderata

L'obiettivo concettuale è arrivare a qualcosa equivalente a:

```text
Android
   │
   └── nostra applicazione / runtime
          │
          ├── Linux userspace
          │      └── Arch Linux ARM64
          │
          ├── Display bridge
          │      ├── Wayland preferibilmente
          │      └── X11/XWayland se necessario
          │
          ├── GPU / rendering
          │
          ├── Audio
          │
          ├── Input
          │
          ├── Filesystem integration
          │
          └── KDE Plasma 6
```

Questa è una rappresentazione concettuale, non un'architettura obbligatoria.

Se durante la ricerca emerge una soluzione migliore, documentala e adottala.

---

# 7. Strategia incrementale

Il progetto deve essere sviluppato per milestone verificabili.

Non tentare di far partire Plasma come primo test.

## Milestone 1 — Android ↔ PC

Verificare che il ciclo:

```text
build
→ install
→ launch
→ collect logs
→ analyze
```

funzioni completamente dal PC Arch.

---

## Milestone 2 — Applicazione Android minimale

Creare una semplice applicazione Android che:

- venga compilata dal PC;
- venga installata tramite ADB;
- venga avviata automaticamente;
- produca log diagnostici leggibili tramite `adb logcat`.

---

## Milestone 3 — Linux userspace

Il sistema finale deve avviarsi e arrestarsi manualmente dal tablet senza PC,
ADB o Codex. Termux deve offrire `arch-start` (shell Arch interattiva),
`arch-stop`, `arch-status` e `arch-doctor`. Verificare un avvio locale reale
senza ADB; conservare ADB come strumento di sviluppo e diagnostica.
Un launcher/widget è opzionale; l'avvio automatico al boot non è richiesto.

Avviare un ambiente Linux ARM64 minimale senza root.

Verificare almeno:

```bash
uname -a
cat /etc/os-release
id
```

e networking.

---

## Milestone 4 — Rendering minimale

Prima di KDE, mostrare qualcosa di estremamente semplice.

Per esempio:

- superficie Wayland;
- applicazione X11;
- semplice client EGL/OpenGL;
- altra primitive grafica appropriata all'architettura scelta.

Implementazione scelta: Termux:X11 su `DISPLAY=:1`, `/tmp` condivisa con il
guest PRoot e client Arch `xclock`, `xeyes`, `xterm`. Il baseline forza Mesa
llvmpipe software e non abilita ancora alcun percorso GPU. I comandi locali
sono `arch-gui-start`, `arch-gui-stop`, `arch-gui-status` e
`arch-gui-doctor`; `arch-gui-restart` esegue un riavvio completo e gestito.
PC e ADB servono per installazione e diagnostica, non per
l'avvio normale.

Lo scopo è isolare il display stack dal desktop environment.

---

## Milestone 5 — GPU

Determinare il renderer realmente utilizzato.

Distinguere chiaramente tra:

```text
hardware acceleration
```

e:

```text
software rendering / llvmpipe
```

Produrre diagnostica tramite strumenti appropriati (`glxinfo`, `eglinfo`, `vulkaninfo`, ecc.) quando disponibili.

---

## Milestone 6 — Desktop minimale

Prima di Plasma completo, verificare che possano funzionare:

- compositor/window manager;
- terminale grafico;
- applicazioni Qt.

---

## Milestone 7 — KDE Plasma

Solo dopo che display e rendering sono funzionanti, avviare Plasma.

Analizzare separatamente:

- KWin;
- plasmashell;
- LayerShellQt;
- Qt Wayland;
- DBus;
- eventuali dipendenze da systemd;
- XWayland.

---

## Milestone 8 — Integrazione

Aggiungere progressivamente:

- audio;
- clipboard;
- storage Android;
- tastiera;
- mouse;
- touch;
- networking;
- scaling/DPI;
- rotazione;
- eventuale tastiera virtuale.

---

# 8. Debug autonomo tramite ADB

Uno degli obiettivi principali del progetto è consentirti di eseguire autonomamente il ciclo di debugging.

Quando qualcosa fallisce:

```text
esegui
   ↓
raccogli log
   ↓
identifica causa
   ↓
modifica
   ↓
ricompila
   ↓
installa
   ↓
riprova
```

Utilizza quando opportuno:

```bash
adb logcat
adb shell
adb shell ps -A
adb shell dumpsys
adb shell am
adb shell pm
```

e i log prodotti internamente dall'applicazione/Linux environment.

Non fermarti al primo errore chiedendo all'utente di copiare manualmente il log se puoi recuperarlo direttamente tramite ADB.

---

# 9. Diagnostica integrata

Progettare fin dall'inizio il software pensando alla diagnostica.

Idealmente l'app dovrebbe poter mostrare qualcosa simile a:

```text
SYSTEM STATUS

Android             OK
Linux rootfs        OK
Linux runtime       OK

Display bridge      OK
Wayland socket      OK

GPU                 OK
Renderer            Mesa ...
Acceleration        Hardware

Audio               OK

D-Bus               OK
KWin                ERROR
Plasma              NOT STARTED
```

Ogni componente importante dovrebbe avere:

- stato;
- log;
- exit code;
- possibilità di restart quando sensato.

---

# 10. Logging

Separare possibilmente i log per componente:

```text
logs/
    android.log
    runtime.log
    display.log
    gpu.log
    audio.log
    dbus.log
    kwin.log
    plasma.log
```

Quando un processo termina, registrarne almeno:

```text
command
PID
exit code
stdout
stderr
timestamp
```

L'obiettivo è evitare una generica "schermata nera" senza sapere quale componente sia fallito.

---

# 11. Script di sviluppo

Predisporre script semplici dal PC Arch, ad esempio:

```text
scripts/
    doctor.sh
    build.sh
    install.sh
    run.sh
    logs.sh
    test.sh
```

e possibilmente:

```bash
./scripts/dev-cycle.sh
```

che automatizzi:

```text
build
→ adb install/update
→ launch
→ collect logs
```

---

# 12. Principi

Durante lo sviluppo:

- preferisci soluzioni riproducibili;
- evita hack non documentati;
- non mascherare errori;
- non utilizzare `--force` sui package manager senza una ragione documentata;
- non confondere warning con root cause;
- verifica ogni livello dello stack separatamente;
- usa ADB per ottenere dati reali dal dispositivo;
- mantieni modifiche piccole e testabili;
- crea commit Git significativi dopo milestone funzionanti.

Se trovi un workaround necessario, documenta:

```text
problema
causa
workaround
conseguenze
possibile soluzione definitiva
```

---

# 13. Sicurezza del dispositivo

Il tablet deve rimanere utilizzabile come dispositivo Android.

Non:

- modificare partizioni;
- flashare immagini;
- sbloccare il bootloader;
- installare recovery;
- effettuare factory reset;
- eseguire rooting;
- cancellare dati personali;
- modificare componenti Android di sistema;

senza esplicita autorizzazione.

Considera inizialmente il tablet come un normale dispositivo Android **non-rooted**.

---

# 14. Primo incarico

Inizia esclusivamente dalla fase di discovery.

1. Verifica la connessione ADB.
2. Identifica completamente tablet, Android, CPU, GPU e capacità grafiche.
3. Controlla se Trierarch/Anland installati possono fornire informazioni diagnostiche utili.
4. Verifica gli strumenti disponibili sul PC Arch.
5. Studia lo stato attuale delle principali soluzioni open-source pertinenti.
6. Produci:

```text
docs/device-analysis.md
docs/architecture-options.md
```

In `architecture-options.md` confronta almeno:

```text
A. applicazione Android custom + Linux runtime + Wayland
B. evoluzione/fork di Trierarch
C. Termux/proot + Termux:X11
D. altre soluzioni emerse durante la ricerca
```

Per ogni opzione indica:

- fattibilità;
- complessità;
- prestazioni attese;
- accelerazione GPU;
- compatibilità KDE Plasma;
- dipendenze;
- componenti da sviluppare;
- rischi;
- vantaggi/svantaggi.

Infine raccomanda un'architettura.

**Non iniziare ancora l'implementazione completa di KDE/Plasma.**

Prima voglio conoscere il dispositivo reale e avere una decisione architetturale basata sui risultati della discovery.
