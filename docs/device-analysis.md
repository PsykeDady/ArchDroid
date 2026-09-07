# Discovery del tablet

Rilevazione: 7 settembre 2026, tramite ADB USB. Ambito: esclusivamente discovery, come richiesto nella sezione 14 dei requisiti. Nessuna installazione, modifica di impostazioni Android o avvio di KDE effettuati.

## Dispositivo effettivamente rilevato

| Voce | Risultato | Evidenza |
| --- | --- | --- |
| Produttore / modello | HONOR ROD2-W09, prodotto ROD2-W09SEEA | `adb devices -l`, `getprop` |
| Android | 16, API 36; MagicOS 10.0 dichiarato nelle proprietà | `ro.build.version.*`, `msc.config.magic.version` |
| Patch sicurezza dichiarata | 2026-05-01 | `ro.build.version.security_patch` |
| SoC | Qualcomm/QTI SM8635, piattaforma pineapple | `ro.soc.*`, `ro.board.platform` |
| CPU | 8 core ARM64; 3 con part ID 0xd80, 4 con 0xd81, 1 con 0xd82 | `/proc/cpuinfo` |
| ABI Android | solo `arm64-v8a`; ABI 32 bit vuota | `ro.product.cpu.abilist*` |
| Kernel | `6.1.128-android14-11-g58deda01e47b-ab14263620`, aarch64 | `uname -a` |
| Pagine memoria | 4096 byte | `getconf PAGE_SIZE` |
| GPU | Adreno 735 | SurfaceFlinger e `/sys/class/kgsl/kgsl-3d0/gpu_model` |
| OpenGL ES effettivo di SurfaceFlinger | 3.2, Qualcomm V@0762.46, data driver 23 gennaio 2026 | `dumpsys SurfaceFlinger`, riga `GLES:` |
| Vulkan Android | GPU Adreno 735, driver Qualcomm, API dispositivo 1.3.128 | `cmd gpu vkjson`: `apiVersion=4206720` nel dispositivo |
| Vulkan dichiarato dal package manager | 1.3.0, livello 1 e compute | `pm list features`: 4206592 |
| RAM vista dal kernel | 11.04 GiB (11 580 684 KiB), circa 3.29 GiB disponibili al campionamento | `/proc/meminfo` |
| Swap | circa 12 GiB; non equivale a RAM fisica aggiuntiva | `/proc/meminfo` |
| Storage `/data` | 219 GiB totali, 53 usati, 166 disponibili, valori arrotondati da `df` | `df -h` |
| Display | 1920×3000; modalità 60/90/120/144 Hz; densità logica 400 dpi | `dumpsys display`, `wm size`, `wm density` |
| Sicurezza | SELinux Enforcing; shell UID 2000, contesto `u:r:shell:s0` | `getenforce`, `id` |

Il nome commerciale non è stato dedotto dal solo codice modello. I dati sopra identificano l'hardware senza dipendere da una scheda commerciale. La stringa android14 nel kernel non contraddice Android 16: identifica la linea del kernel.

Il JSON Vulkan distingue la versione dell'istanza (1.4.0, valore 4210688) da quella del dispositivo (1.3.128). Non attribuire Vulkan 1.4 alla GPU sulla base della prima. La diagnostica ha enumerato il driver; non è stato eseguito un benchmark né un rendering Linux.

## Capacità e limiti rilevati

Sono presenti `/dev/kgsl-3d0`, `/dev/dri/card0` e `/dev/dri/renderD128`, con permessi DAC `0666`. Il nodo KGSL ha contesto SELinux `gpu_device`, i nodi DRM `graphics_device`. Questo rende interessante una prova Turnip/KGSL, ma non dimostra che un'app possa aprire i nodi e completare gli ioctl necessari: la verifica deve avvenire nello stesso UID e contesto del futuro runtime.

SurfaceFlinger usa realmente il driver Adreno GLES; l'accelerazione del desktop Linux è **NON VERIFICATA**. `vulkaninfo` non è disponibile nella shell, ma `cmd gpu vkjson` funziona e il risultato è JSON valido. `dumpsys gpu` da solo non prova l'esecuzione di un carico Vulkan.

Android dichiara USB host, Bluetooth, Wi-Fi, touch multitocco, stylus HONOR, audio output, low-latency e pro audio. Non sono stati collaudati periferiche fisiche, latenza audio, clipboard, rete del futuro userspace o accesso allo storage da un'app Linux.

MagicOS espone servizi/politiche di gestione processi e risparmio energetico (`sys.iaware.*`, servizi power). Non sono stati osservati kill del runtime Linux. Le letture `settings_enable_monitor_phantom_procs` e `max_phantom_processes` restituiscono `null`: significa assenza di override leggibile, non assenza di limiti. Serviranno prove foreground/background e schermo spento, senza disattivazioni globali preventive.

ADB consente shell, proprietà, package listing, processi, logcat, dumpsys e diagnostica Vulkan. Non conferisce root né accesso automatico ai dati privati delle app. Un futuro APK debug dovrà esporre log tramite logcat e, dove disponibile, `run-as`; la capacità di installazione/avvio non è ancora stata collaudata con un APK del progetto.

## Tentativi Anland / Trierarch

Sono presenti i profili 0 e 128. Sono stati controllati i pacchetti del profilo principale, i pacchetti del profilo 128 anche con `-u`, e i nomi contenenti `termux`, `trier` o `anland`. Nessuna corrispondenza. Nessuna corrispondenza anche in `ps -A` e negli ultimi 3000 messaggi logcat filtrati per Trierarch, Anland, KWin, plasmashell e display_daemon.

Conclusione: le installazioni con i nomi attesi non risultano disponibili nella discovery; non è possibile riprodurne la schermata nera in questo stato. Questo non esclude un fork con application ID diverso o log storici già ruotati. Gli errori nei requisiti restano testimonianza del tentativo precedente, non errori riprodotti oggi.

In Anland, il socket mancante può dipendere da daemon non avviato, directory `/tmp` non condivisa, percorso errato o trasporto/UID incompatibile. L'errore di connessione non identifica da solo un guasto LayerShellQt; sono livelli distinti. La [guida sviluppatore Anland Termux](https://github.com/lfdevs/anland-termux/blob/main/docs/developer-guide.md) documenta il daemon, il socket e i trasporti standard/compatible.

## PC Arch

| Componente | Stato rilevato |
| --- | --- |
| Sistema | Arch Linux x86_64, kernel 7.2.3-zen1-3-zen |
| ADB | android-tools 37.0.0-5; connessione USB autorizzata |
| Java | predefinito OpenJDK 26.0.2.1; presenti anche directory JDK 8 e 11 |
| Gradle | 9.7.1, `gradle --version` riuscito fuori sandbox |
| Toolchain host | CMake 4.4.3, Clang 22.1.8, GCC 16.2.1, Git 2.55.0 |
| Altri comandi | curl, wget, python3, javac disponibili |
| Android SDK | `/opt/android-sdk` contiene soltanto `platform-tools` |
| SDK / NDK mancanti | nessun sdkmanager/avdmanager nel PATH; platforms, build-tools e NDK non rilevati nel percorso SDK; Ninja non installato |
| Variabili SDK | ANDROID_HOME, ANDROID_SDK_ROOT, JAVA_HOME non valorizzate nel controllo |

Il ciclo build → install → launch non è ancora pronto: occorreranno SDK, build-tools, eventuale NDK, e un JDK scelto in base all'Android Gradle Plugin effettivamente adottato. Non assumere compatibilità del futuro progetto con Gradle/JDK globali; usare un wrapper e versioni fissate.

ADB nella sandbox non può accedere a USB/socket; l'esecuzione autorizzata fuori sandbox funziona. Anche il primo errore Gradle di caricamento della libreria nativa scompare fuori sandbox: non è stato classificato come guasto dell'installazione host.

## Evidenze locali e riproducibilità

In `docs/evidence/` sono salvati `getprop.txt`, `system.txt` (uname, cpuinfo, meminfo, df, SELinux, id, feature), `surfaceflinger.txt`, `display.txt`, `gpu.txt`, `vulkan.json`, elenchi pacchetti/processi e il filtro logcat. I dump possono contenere identificativi e nomi di app: la directory è esclusa da Git; i documenti contengono i risultati pertinenti.

Comandi principali ripetibili, con un solo dispositivo collegato:

```sh
adb devices -l
adb shell getprop
adb shell uname -a
adb shell cat /proc/cpuinfo
adb shell cat /proc/meminfo
adb shell df -h
adb shell getenforce
adb shell dumpsys SurfaceFlinger
adb shell dumpsys display
adb shell dumpsys gpu
adb shell cmd gpu vkjson
adb shell pm list users
adb shell pm list packages --user 0
adb shell pm list packages --user 128
adb shell ps -A
```

La discovery è completata. Le milestone applicative e la prova GPU Linux restano intenzionalmente da eseguire dopo la decisione architetturale. La directory iniziale non era un repository Git; nessun commit creato in questa fase documentale.
