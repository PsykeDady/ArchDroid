# Avvio locale — integrazione Milestone 3

**Stato del collaudo:** comandi installati sul tablet; regressione ADB passata
con `PASS-LOCAL-COMMAND-REGRESSION`. Verificati argomenti con spazi e virgolette,
exit code 37 propagato e registrato, ACTIVE → stop → INACTIVE, comandi guest,
DNS, HTTPS, download, pacman e tree. Le righe `ERROR ... exit=37` sono prove
negative intenzionali conservate nella cronologia. Passati anche `bash -n`,
`git diff --check` e compilazione APK (`BUILD SUCCESSFUL`, 37 task).
**Prova manuale senza USB completata:** l'utente ha confermato l'esecuzione
della procedura; dopo la riconnessione sono stati recuperati due report locali
PASS e il log della shell interattiva conclusa con exit 0. Dettagli e limiti
dell'evidenza in [resoconto dei test](local-runtime-test.md).

Il sistema finale deve avviarsi manualmente dal tablet, senza PC, ADB o Codex.
ADB serve per installazione durante lo sviluppo, test remoti e raccolta log.
Non è previsto un avvio automatico al boot Android.

## Uso sul tablet

Aprire Termux e digitare `arch-start`. Si apre Bash interattiva nel rootfs
Arch Linux ARM, con prompt `Arch[~]#`. Provare `cat /etc/os-release`, `uname -m`
e `pacman -Q tree`. `exit` chiude la sessione e torna a Termux.

Da Termux sono disponibili:

| Comando | Effetto |
| --- | --- |
| `arch-start` | Shell Arch in primo piano, tastiera e terminale locali |
| `arch-start COMANDO ARG...` | Esegue un comando Arch e restituisce il suo exit code |
| `arch-stop` | Da un'altra sessione Termux, termina tutte le sessioni locali gestite |
| `arch-status` | Rootfs presente, sessioni attive, errori storici e interruzioni senza exit code |
| `arch-doctor` | Avvio guest, comandi Linux, DNS, HTTPS/download, pacman e tree |
| `arch-self-test` | Salva la diagnostica locale in un report privato sul tablet |

Il runtime è `tablet/arch-runtime`, installato in `$PREFIX/bin/arch-runtime`
con link ai comandi elencati. Usa percorsi assoluti privati, indipendenti dalla
directory corrente, e rimuove LD_PRELOAD Termux prima del loader glibc del guest.
PRoot `--kill-on-exit` termina i discendenti quando finisce il comando principale.
Il collaudo ha rilevato che TERM al solo PRoot non basta: `arch-stop` segnala
anche i processi che `/proc/PID/status` identifica come tracee di quell'istanza
PRoot, verificata con PID e tempo di creazione. Gestisce la terminazione
asincrona senza segnalare errore se PRoot è già uscito. Non termina altri
processi Termux in base al solo nome.
Non è un servizio systemd: ogni `arch-start` è una sessione distinta nello stesso
rootfs. Non eseguire aggiornamenti pacman concorrenti.

`arch-status` controlla PID e tempo di creazione da `/proc/PID/stat`, evitando
di attribuire un PID riutilizzato a una vecchia sessione. Un supervisore registra
timestamp, comando, PID ed exit code in `~/.local/state/archdroid/session-*`.
Se Android uccide anche il supervisore non si inventa un exit code: compare
`INTERRUPTED`. Gli errori storici restano visibili anche se un nuovo avvio riesce.
Il terminale interattivo mostra stdout/stderr; non registra automaticamente tutto
quello che l'utente digita. `arch-self-test` conserva l'output diagnostico.

## Installazione e diagnostica dal PC

```sh
./scripts/arch-install-local.sh
./scripts/arch-test-local.sh
./scripts/doctor.sh
./scripts/arch-logs.sh
```

L'installazione aggiorna soltanto il controller e i suoi link; conserva rootfs e
dati. Gli script ADB precedenti restano disponibili. Il vecchio
`scripts/arch-start.sh` è un keepalive diagnostico remoto, distinto dalla shell
locale: la presenza del suo PID non prova una shell interattiva.

## Prova richiesta senza ADB

1. Installare i comandi, quindi scollegare USB e non usare ADB wireless.
2. Aprire Termux manualmente; digitare `arch-start`.
3. Nel prompt Arch eseguire `cat /etc/os-release`, `uname -m`, `tree --version`.
4. Aprire un'altra sessione Termux: `arch-status` deve mostrare ACTIVE.
5. Eseguire `arch-stop` da quella sessione; verificare il ritorno della prima a Termux.
6. Da Termux eseguire `arch-self-test`, poi riavviare con `arch-start` e uscire con `exit`.
7. Ricollegare USB per recuperare il report con `scripts/arch-logs.sh`.

Il test automatizzato via ADB controlla lo stesso codice ma **non sostituisce**
questa prova manuale. Un report registra il terminale e i risultati; da solo non
dimostra che nessun comando sia stato iniettato via ADB. Serve anche conferma
della procedura fisica eseguita sul tablet.

## Launcher opzionale

Termux:Widget è un'estensione sensata per una futura scorciatoia: esegue script
in `~/.shortcuts/` in una sessione terminale Termux. Uno script con shebang
`/data/data/com.termux/files/usr/bin/bash` ed
`exec /data/data/com.termux/files/usr/bin/arch-start` è sufficiente come launcher.
L'APK Widget deve provenire da una sorgente con firma compatibile con Termux.
Non è necessario per i comandi locali e non è installato da questa modifica.
[Documentazione upstream](https://github.com/termux/termux-widget).

## Controllo del lavoro precedente

Sono stati corretti la cancellazione incondizionata del rootfs al setup,
la generazione errata del metadata (DNS al posto del checksum), il keyring
`archlinux` usato al posto di `archlinuxarm` e gli errori ignorati con `|| true`.
I probe remoti ora falliscono al primo comando obbligatorio fallito.
Il doctor integrato seleziona prima un dispositivo autorizzato, evitando di
scambiare ADB assente per Termux non installato.

Il precedente `pacman -Syu` ha aggiornato i pacchetti ma è stato terminato durante
mkinitcpio. `pacman -Dk` verifica il database, **non** il successo di tutti gli
hook né l'integrità di ogni file: la precedente dichiarazione di aggiornamento
completamente riuscito era troppo ampia. L'initramfs del guest non avvia Android.
Il setup completo da zero e l'aggiornamento rolling richiedono una verifica
distinta; questa modifica preserva il rootfs esistente.

Il DNS attualmente configurato (`192.168.1.1`) è specifico della rete usata:
cambiando rete può essere necessario aggiornare `/etc/resolv.conf` nel guest.
La rootfs conservata sul PC ha SHA256
`42a4eeaa038994ffd31fa173256ef2f0ef511358eeb41b9ea1f8626391b9b319`.
L'URL `latest` è mobile e il MD5 su HTTP verifica corruzioni, non autenticità;
conservare l'archivio per riprodurre esattamente questa installazione.

Milestone 4 non avviata.
