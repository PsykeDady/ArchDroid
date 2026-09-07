# Opzioni architetturali

Valutazione del 7 settembre 2026. Base hardware: [discovery ADB](device-analysis.md). Le prestazioni indicate sono aspettative tecniche, non misure sul tablet. Le fonti sono upstream consultati in questa sessione; i branch mobili andranno fissati a commit e gli artefatti a checksum prima dell'implementazione.

## Raccomandazione

Adottare **C: Termux + PRoot + Arch Linux ARM aarch64 + Termux:X11 come prima base verificabile**, con un piccolo controller diagnostico del progetto e script riproducibili. Tenere il display sostituibile. Validare successivamente **Anland Termux come backend Wayland** in un ambiente separato, prima con un client/compositor minimale e poi KWin.

Questa scelta preserva userspace Arch, pacman e l'assenza di root, riducendo il numero di componenti nuovi da collaudare insieme. Non certifica ancora Plasma 6 sul tablet. Se il set Arch corrente non consente una sessione Plasma X11 coerente, usare un WM minimale per le milestone 4–6 e passare alla prova KWin Wayland; non forzare pacchetti obsoleti in un aggiornamento parziale.

Un'app autonoma resta una possibile evoluzione dopo aver validato runtime e display. Non raccomando di sviluppare subito un protocollo grafico/compositor Android nuovo, né di assumere Trierarch come base finché la sua compatibilità KWin non è dimostrata.

## Confronto

| Opzione | Fattibilità e complessità | Prestazioni / GPU attese | KDE Plasma | Dipendenze e sviluppo | Vantaggi, svantaggi e rischi |
| --- | --- | --- | --- | --- | --- |
| A. App custom + runtime Linux + Wayland | Fattibile in principio; complessità molto alta | Potenzialmente buone con buffer condivisi; software semplice ma costoso a 3K; GPU da integrare | Richiede backend nested o dedicato, protocolli e test Qt/KWin | PRoot, rootfs, JNI/NDK, compositor/bridge, Mesa, DBus; sviluppare lifecycle, input, audio, storage e diagnostica | Controllo completo e UX unica; massimo costo di manutenzione, rischi buffer/fence/ABI |
| B. Fork/evoluzione Trierarch | Base già vicina all'obiettivo; complessità medio-alta | VirGL è una strada prevista upstream; prestazioni e renderer sul tablet ignoti | Arch + Plasma Wayland sono il focus, ma upstream segnala crash KWin dopo aggiornamenti KDE | Stack APK/runtime/compositor esistente; sviluppare diagnosi, riproduzione e correzioni versionate | Integrazione già avviata; si eredita accoppiamento con KDE rolling e una schermata nera storica non riprodotta |
| C. Termux/PRoot + Termux:X11 | Più favorevole per prove incrementali; complessità media | CPU ARM64 senza emulazione ISA, overhead PRoot; llvmpipe base, Turnip/Zink o VirGL da collaudare | Qt/X11 agevole da isolare; Plasma X11 dipende dai pacchetti scelti; KWin nested è un esperimento separato | Termux, PRoot, rootfs ARM64, APK e companion X11, Mesa, DBus/audio; sviluppare launcher, log e manifest versioni | Componenti separabili e fallback grafico; più app/processi, X11 e gestione sessione manuale |
| D1. Termux/PRoot + Anland Termux | Promettente per Wayland; complessità medio-alta | Percorso Freedreno/Turnip interessante su Adreno; nessuna prova locale | Upstream dichiara KWin su Termux native, Debian 13 e Ubuntu 26.04; Arch non è nella matrice pubblicata | APK, daemon/bridge, compositor e pacchetti grafici patchati; integrare socket, firme, versioni e logging | Wayland senza riscrivere tutto; repository/pacchetti strettamente accoppiati e manutenzione del port Arch |
| D2. tawc | Alternativa da valutare, complessità alta per adattarla al desktop completo | Upstream usa stack grafico Android via libhybris modificato; espone GLES/Vulkan, non desktop GL | Nessuna convalida di Plasma completo ricavata dalla fonte consultata | tawcroot, Smithay, libhybris fork, XWayland; sviluppare sessione desktop e diagnosi | App Linux integrate con Android; runtime diverso da PRoot, ulteriore rischio ABI e compatibilità |
| D3. PRoot + VNC/software | Fattibile come ripiego diagnostico; complessità bassa-media | Copie/encoding e rendering software; peggiore interattività attesa | Desktop possibile con sessione compatibile; Wayland richiede un compositor headless appropriato | Server VNC, client Android e runtime; script/input/clipboard/audio separati | Display disaccoppiato; non soddisfa bene obiettivi GPU e integrazione |

Le righe sono una valutazione progettuale basata sulle fonti seguenti, non una graduatoria di benchmark.

## Cosa insegnano gli upstream

**Trierarch.** Combina rootfs Arch aarch64, runtime di tipo PRoot e compositor Wayland custom in un'app. Il README segnala esplicitamente instabilità di KWin dovuta ad aggiornamenti KDE. L'autore descrive VirGL nella discussione architetturale. È quindi una base utile da studiare, ma la sua esistenza non dimostra che il KDE corrente funzioni sul nostro dispositivo. [Repository](https://github.com/Beauty114514/trierarch-app), [spiegazione dell'autore](https://github.com/Beauty114514/trierarch-app/discussions/15).

Il sottoprogetto audio documenta la build Android di PulseAudio: è un riferimento per separare il server audio Android dal client Linux. [Trierarch audio](https://github.com/Beauty114514/trierarch-app/blob/main/trierarch-audio/README.md).

**Anland / Anland Termux.** Anland upstream è il protocollo/bridge; il port Termux aggiunge il percorso senza root. Il daemon inoltra messaggi e file descriptor tra produttore Wayland e app Android. Il trasporto standard richiede UID/firme coerenti; quello compatible usa un bridge e Binder. L'app gestisce input, clipboard e audio. Per PRoot la directory temporanea deve essere condivisa. Quindi il socket `/tmp/anland/display_daemon.sock` è una dipendenza da verificare prima di attribuire il fallimento a KWin. [Anland](https://github.com/superturtlee/anland), [architettura del port](https://github.com/lfdevs/anland-termux/blob/main/docs/developer-guide.md).

Il port pubblica una matrice Termux native/Debian/Ubuntu e una guida che mantiene versioni specifiche di Mesa, compositor, XWayland e LayerShellQt. Il precedente `.deb` non risolto non va forzato: occorre un set coerente di Qt e repository per la stessa piattaforma. Termux usa pacchetti Android/bionic; il rootfs Arch usa glibc: non sono intercambiabili. [Matrice](https://github.com/lfdevs/anland-termux), [guida e pinning](https://github.com/lfdevs/anland-termux/blob/main/docs/user-guide.md).

**Termux e PRoot.** Termux fornisce ambiente e pacchetti Android. PRoot emula operazioni di filesystem tramite ptrace senza privilegi; non fornisce un kernel Linux diverso. Il root apparente non è root Android. Non pianificare systemd come PID 1, mount privilegiati o Docker daemon nel guest; usare supervisione esplicita dei processi. La versione corrente di proot-distro documenta immagini OCI e tarball: non assumere che vecchi tutorial basati su alias e plugin descrivano il CLI installato. [Termux](https://github.com/termux/termux-app), [PRoot](https://proot-me.github.io/), [proot-distro](https://github.com/termux/proot-distro).

**Termux:X11.** Richiede app Android e componente server/launcher. Il README documenta PRoot con `--shared-tmp`, log dedicati, input touch e DPI, oltre a workaround `-legacy-drawing` e `-force-bgra` per sintomi specifici. Non applicarli in anticipo. La chiusura dell'Activity e quella del server sono operazioni distinte, da rappresentare nella diagnostica. [Documentazione](https://github.com/termux/termux-x11).

**Arch Linux ARM.** La pagina Generic AArch64 fornisce il riferimento per il userspace. Qui interessa estrarre il rootfs in storage privato, non seguire istruzioni per partizionamento/boot. Pacman installerà software ARM64 disponibile nei repository; software solo x86_64 richiederebbe un progetto di emulazione distinto. [Arch Linux ARM](https://archlinuxarm.org/platforms/armv8/generic).

**tawc.** Usa tawcroot e un compositor Smithay, con libhybris modificato per caricare driver Android dal mondo glibc; include XWayland. La fonte dichiara GLES/Vulkan ma assenza di desktop GL. È interessante per app singole, senza prova sufficiente per sceglierlo come base KDE completa. [Repository e limiti](https://github.com/wmww/tawc).

## Rendering: scelta condizionata a misure

1. **Software come controllo:** un client minimale visibile e renderer identificato; llvmpipe deve apparire esplicitamente come software. Partire a risoluzione ridotta per separare correttezza e carico.
2. **Turnip/KGSL + Zink:** candidato prioritario per Adreno 735. La documentazione Freedreno rimanda al database dei chip per la compatibilità puntuale: non basta leggere genericamente “Adreno supportata”. Occorre verificare chip ID e build scelta, backend KGSL, permessi app, ICD glibc e presentazione sul display bridge. [Freedreno](https://docs.mesa3d.org/drivers/freedreno.html).
3. **Zink:** traduce OpenGL in Vulkan; le capacità dipendono dalle feature del driver sottostante. Il Vulkan Qualcomm enumerato via Android non diventa automaticamente un ICD utilizzabile nel rootfs glibc. [Zink](https://docs.mesa3d.org/drivers/zink.html).
4. **VirGL:** alternativa con server renderer sul lato Android e client Mesa nel guest. Il percorso Android necessita dell'integrazione appropriata; la documentazione generale descrive principalmente il caso VM, non prova il funzionamento rootless. Verificare anche il renderer del server: il solo nome `virgl` lato client non garantisce GPU fisica. [VirGL](https://docs.mesa3d.org/drivers/virgl.html).

Non usare la presenza di `/dev/dri` per assumere accesso DRM/KMS al display Android. Wayland è un protocollo: non elimina la necessità di un backend che presenti su una Surface Android. XWayland serve le applicazioni X11 dentro un compositor Wayland; non è il bridge Android da solo.

## Sessione e integrazioni proposte

Per C: rootfs nello storage privato Termux, display server Termux:X11 e `/tmp` condivisa, rete tramite stack Android. Audio tramite server PulseAudio sul lato Android e connessione locale autenticata; storage tramite directory esplicitamente concesse, lasciando rootfs e binari fuori dallo storage condiviso. Input e clipboard passano dal bridge grafico. Queste sono scelte da implementare e testare, non capacità già misurate.

Per una futura A/B: stessa separazione logica dentro l'APK, con servizio che supervisiona runtime, display e audio, adattatore storage Android e lifecycle Surface/rotazione. L'app non dovrà accedere ai dati privati di Termux presumendo che ADB o un package name le conferiscano tale accesso: il controller deve usare un'interfaccia esplicita, oppure restare negli script eseguiti nel contesto Termux.

Per Plasma: testare separatamente DBus di sessione, KWin, client Qt, Qt Wayland, LayerShellQt, plasmashell e XWayland. Verificare dipendenze logind/systemd del percorso scelto. Salvare command, PID, timestamp, stdout/stderr ed exit code di ogni processo; stato socket e stato processo devono restare distinti.

## Licenze prima del riuso

Nessun codice upstream è stato copiato. Il controllo preliminare rileva GPLv3 nei repository Trierarch, Anland Termux, Termux:X11 e proot-distro; Termux app specifica GPLv3-only. PRoot pubblica GPLv2 nel proprio COPYING: prima di combinarne codice verificare header e clausola “or later” della revisione concreta. Non assumere compatibilità di linking sulla sola base del nome GPL. [Termux LICENSE](https://github.com/termux/termux-app/blob/master/LICENSE.md), [PRoot COPYING](https://github.com/proot-me/proot/blob/master/COPYING).

tawc dichiara MIT per codice fuori `deps/`, GPLv3 per l'insieme con dipendenze vendorizzate. Mesa usa prevalentemente licenze permissive ma richiede controllo per file/componenti. Per Qt/KDE, Wayland, PulseAudio e le dipendenze native servirà un inventario delle licenze sulle versioni effettivamente distribuite, inclusi sorgenti delle modifiche e notice. Un rootfs ha licenze per pacchetto, non un'unica licenza Arch. [tawc licensing](https://github.com/wmww/tawc#licensing), [Mesa licensing](https://docs.mesa3d.org/license.html).

## Criteri per il prossimo passo

| Milestone | Evidenza richiesta prima di avanzare |
| --- | --- |
| 1–2 | Toolchain fissata; APK minimale compilato, installato, avviato e log recuperati dal PC |
| 3 | Userspace ARM64: uname, os-release, id, DNS e HTTPS riusciti; exit code registrati |
| 4 | Client semplice visibile, ridimensionamento e input funzionanti |
| 5 | glxinfo/eglinfo/vulkaninfo nello stesso ambiente del client; renderer e percorso hardware/software espliciti |
| 6 | WM/compositor minimale, terminale e app Qt; stop/restart pulito |
| 7 | DBus → KWin → Qt/LayerShellQt → plasmashell; log per componente e set versioni coerente |
| 8 | Audio, clipboard, storage, periferiche, touch, DPI, rotazione e sospensione verificati singolarmente |

Per promuovere Anland a backend principale richiedere prima un client Wayland visibile, renderer hardware verificato e restart/rotazione affidabili sul ROD2-W09; quindi KWin e Qt. Se Arch richiede un port esteso delle patch, usare una rootfs Debian separata come controllo diagnostico, senza cambiare silenziosamente la distribuzione obiettivo.

La prima fase si chiude con questa raccomandazione. Nessuna implementazione completa di KDE/Plasma è stata iniziata.
