# Plasma Wayland su Android — baseline sperimentale

Verificata sul tablet HONOR ROD2-W09 il 14 settembre 2026: Plasma con sfondo,
pannello e Konsole visibili. Il comando `echo ARCHDROID_WAYLAND_INPUT_OK`,
iniettato con input Android, è stato eseguito nella Konsole e verificato nello
screenshot. Non equivale ancora a una sessione KDE completa pronta all'uso.

## Percorso e renderer misurati

Arch Linux ARM64 / PRoot → KWin Wayland (`KWin::X11WindowedBackend`) → X11 :1
→ Termux:X11 → Android Surface. Socket guest: `wayland-plasma`, in
`/tmp/archdroid-plasma`; /tmp è condivisa con la tmp privata Termux.
Il rootfs rimane nello storage privato Termux.

`qdbus6 org.kde.KWin /KWin supportInformation`, eseguito nella sessione, riporta:

```text
KWin version: 6.7.5
Qt Version: 6.11.2
Operation Mode: Wayland
Name: KWin::X11WindowedBackend
Geometry: 0,0,1600x1000
Compositing is active
Compositing Type: QPainter
```

Il compositore effettivo è **QPainter software**, non accelerato. Qt Quick usa
`QT_QUICK_BACKEND=software`. Le variabili `LIBGL_ALWAYS_SOFTWARE=true` e
`GALLIUM_DRIVER=softpipe` limitano eventuali client Mesa; non dimostrano che KWin
usi softpipe. Il vecchio probe GLX/llvmpipe di M4 è distinto. Nessuna configurazione
Turnip, Zink, VirGL, audio o GPU è stata aggiunta.

## Uso autonomo dal tablet

Aprire Termux, digitare:

```sh
arch-plasma-start
arch-plasma-status
arch-plasma-stop
```

`arch-plasma-start` avvia X11, arresta solo i demo X11 e la sessione Weston,
poi avvia una nuova sessione Plasma con bus privato. Attende un rapporto di
prontezza (fino a 90 secondi); `READY` certifica la sonda, non il display fisico.
`arch-kwin-start` è la variante con KWin e Konsole senza plasmashell.
`arch-plasma-stop` ferma la sessione Linux; `arch-gui-stop` ferma anche X11.
Non usare Spegni/Riavvia dal menu KDE: Android resta il sistema ospitante.

Gli script sul tablet non richiedono PC, ADB o rete per avviare la sessione già
installata. In questa fase l'avvio è stato collaudato tramite RUN_COMMAND del
servizio Termux: l'esecuzione è locale nel contesto applicativo, ma non viene
presentata come una nuova prova manuale con USB fisicamente scollegata.

## Riproduzione dal PC

Prerequisiti: runtime e display M3–M6 già installati. Baseline pacchetti:
kwin/plasma-workspace/plasma-desktop 6.7.5-1, konsole 26.08.1-1.
Il repository Arch ARM è rolling: `plasma-setup.sh` usa un aggiornamento coerente
`pacman -Syu`, salva il log, ripristina gli alias, compila lo shim e installa i
controller. Non è uno snapshot immutabile dei repository.

```sh
./scripts/plasma-setup.sh
./scripts/setup-local-dispatch.sh
./scripts/android-process-policy.sh apply
./scripts/termux-local.sh arch-plasma-start
./scripts/plasma-doctor.sh
./scripts/plasma-logs.sh
./scripts/doctor.sh
```

Con i pacchetti già presenti, per aggiornare solo questa implementazione:

```sh
./scripts/plasma-repair-aliases.sh
./scripts/kwin-compat-build.sh
./scripts/plasma-install-local.sh
```

Aprire Termux se Android impedisce l'avvio del servizio dal background.
`termux-local.sh` invia solo i controller consentiti al servizio RUN_COMMAND.
L'intent accettato non dimostra il completamento: usare doctor. Il contesto
verificato è `untrusted_app_27`, mentre un avvio diretto tramite run-as eredita
`runas_app`; non avviare il server X11 direttamente con run-as.
Il setup salva termux.properties e abilita allow-external-apps; restano i controlli
UID/permesso Android di RUN_COMMAND. Per annullare, ripristinare il backup delle
proprietà e ricaricare le impostazioni Termux.

## Correzioni motivate dalle prove

- KWin terminava con SIGSEGV in `KWin::UdevMonitor::fd()`, chiamata dal costruttore
  GpuManager. Il monitor udev restituiva NULL. `diagnostics/udev-nested.c` mantiene
  udev reale quando disponibile e fornisce un eventfd inattivo solo come fallback.
  Questo shim è esclusivamente per il backend annidato: non dà accesso a device
  o hotplug reali, e non deve essere riutilizzato come base DRM hardware.
- Qt falliva il salvataggio con Permission denied/Disk full pur con spazio libero.
  Lo shim rifiuta O_TMPFILE con EOPNOTSUPP per attivare il fallback Qt a file
  temporanei nominati. È precaricato solo nel guest Plasma, non nel runtime Termux.
- Plasma abortiva perché ActivityManager non era avviato: ora parte esplicitamente
  sullo stesso bus e viene attesa la registrazione. Konsole avvia esplicitamente
  `/bin/bash -l`. L'ambiente Wayland è propagato ai servizi D-Bus attivati.
- Le sonde D-Bus da un'altra istanza PRoot ricevono NoReply, anche usando
  RUN_COMMAND. La causa precisa di autenticazione non è certificata. Il collector
  ora gira nella stessa sessione, aggiorna ogni 10 secondi `health.log` e misura
  il renderer. Doctor verifica un roundtrip Wayland e rifiuta rapporti oltre 30 s.
- Android aveva `max_phantom_processes=32` e 32 processi logcat registrati nella
  lista phantom. Il giorno prima erano stati osservati oltre 6700 zombie logcat
  figli dell'app Termux. Non è stata identificata la causa del logger anomalo.
  Un riavvio Termux ripulisce l'accumulo; con il monitor disabilitato la sessione
  ha superato i test successivi di permanenza e riavvio. L'associazione con il
  limite è sostenuta dal confronto prima/dopo, non da un log di kill nominativo.

## Impostazione Android e ripristino

`settings_enable_monitor_phantom_procs=false` è una modifica globale e persistente
delle opzioni sviluppatore, applicata una tantum per il test; non un comando da
eseguire a ogni avvio. Valore precedente sul tablet: `null` (assente).
`android-process-policy.sh` conserva il valore precedente per seriale in
`artifacts/android-policy/` e supporta `status`, `apply`, `restore`.
Per questo dispositivo il ripristino corrisponde a:

```sh
adb shell settings delete global settings_enable_monitor_phantom_procs
```

Non è una garanzia contro le politiche HONOR: exit-info documenta anche la
terminazione notturna da PowerGenie e processi vuoti eliminati dal sistema.
Il blocco schermo e lo spegnimento del display restano gestiti da Android.
Nessun boot automatico, root o modifica SELinux.

## Installazione e limiti aperti

La transazione Plasma ha installato i pacchetti, ma è terminata con exit 255
nell'hook mkinitcpio. `pacman -Dk` passa e non c'è db.lck; non è certificato il
successo degli hook kernel/systemd/udev in PRoot. Il kernel Android non cambia.
`plasma-repair-aliases.sh` ripristina con copie i 2 alias Perl, 8 GCC e ld mancanti;
`pacman -Qk perl gcc binutils` ora riporta zero file mancanti. I target GCC/Perl
sono stati verificati negli archivi; ld.bfd coincide col checksum atteso di ld
nel metadata pacman. Non è una verifica globale di tutti i pacchetti.

La sessione avvia direttamente KWin, Konsole, ActivityManager e plasmashell, non
startplasma-wayland con systemd. Sono ancora incompleti o non collaudati:
servizi della sessione completa, power management, portali documenti/FUSE,
integrazione device, audio/PipeWire, accelerazione GPU, uso prolungato e input
fisico. Il desktop è per ora 1600×1000 entro il display Android, con aree nere.
Le precedenti baseline X11 e Weston e i relativi comandi sono conservati.

## Evidenze locali

`artifacts/plasma/` (esclusa da Git per log e schermate del dispositivo):
`input-ok.png`, `doctor-active.txt`, `kwin-support.txt`, log installazione
`setup-20260913T174144Z.log`. Log guest correnti in `/tmp/archdroid-plasma/`;
log avvio persistente in `~/.local/state/archdroid/plasma/session.log` di Termux.
Stop produce `INACTIVE` e codice 1; riavvio completo X11 + Plasma torna a codice 0.
Il normale ciclo `arch-plasma-stop` → `arch-plasma-start`, lasciando X11 attivo,
è stato ripetuto il 14 settembre e ha restituito codice 0, pannello e Konsole
visibili (`plasma-only-restart.png`). Un restart *completo* del server X11 dopo
`arch-gui-stop` può lasciare un processo X11 orfano e un'Activity nera su questo
firmware. Aprire Termux (o riavviare il suo processo dall'impostazione Android)
quindi eseguire `arch-plasma-start` ripristina il server; il riavvio pulito è
stato verificato in `clean-restart.png`. È un limite aperto del lifecycle
Termux:X11/Android, non un esito di successo da mascherare.
La verifica visiva include pannello, sfondo, Konsole e output del test tastiera.
Il controllo di regressione `arch-doctor.sh` è passato (comandi guest, DNS,
HTTPS, pacman e tree), con rapporto in `artifacts/plasma/arch-regression.txt`.
La sua vecchia riga Runtime/arch-status può indicare INACTIVE per una sessione
locale non osservabile correttamente dal contesto run-as: per Plasma fare
riferimento a `plasma-doctor.sh`, che verifica protocollo e rapporto interno.
La raccolta completa del 14 settembre è in `artifacts/plasma/20260914T181349Z/`;
`plasma-logs.sh` crea nuove raccolte datate senza sovrascrivere le precedenti.

Fonti: [RUN_COMMAND ufficiale](https://github.com/termux/termux-app/wiki/RUN_COMMAND-Intent),
[Termux e limiti Android](https://github.com/termux/termux-app),
[analisi dei processi phantom del maintainer Termux](https://github.com/agnostic-apollo/Android-Docs/blob/master/en/docs/apps/processes/phantom-cached-and-empty-processes.md),
[codice KWin](https://github.com/KDE/kwin),
[fallback temporanei Qt](https://github.com/qt/qtbase/blob/dev/src/corelib/io/qtemporaryfile.cpp).
