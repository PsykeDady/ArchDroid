# Regressione runtime locale — 11 settembre 2026

Tablet: HONOR ROD2-W09. Comando: `./scripts/arch-test-local.sh`.
Questa è una sintesi della prova reale via ADB; non è la prova manuale senza ADB.

Esito finale: exit code host 0, `PASS-LOCAL-COMMAND-REGRESSION`.

Verifiche riuscite:

- rootfs ARM aarch64 e `/etc/arch-release`;
- passaggio di un argomento contenente spazi e virgolette senza alterazione;
- comando `exit 37`: ritorno 37 e sessione ERROR visibile;
- processo guest `sleep 120`: ACTIVE, arresto esplicito, ritorno del supervisore,
  INACTIVE;
- `/etc/os-release`: Arch Linux ARM; `uname -m`: aarch64;
- uname, id, df, free eseguiti;
- risoluzione DNS di archlinux.org;
- HTTPS: scaricato robots.txt, 149 byte;
- `pacman -Dk`: nessun errore database;
- `tree 2.1.0-1`, eseguito `tree --version`;
- `PASS: Arch bootable, commands, DNS, HTTPS, download, pacman and tree`.

Due problemi scoperti e corretti prima del PASS: TERM al solo PRoot lasciava
il guest attivo; dopo aver segnalato i tracee, PRoot poteva uscire prima del
successivo kill e produrre un falso fallimento. Le correzioni sono in
`tablet/arch-runtime`. I report delle sessioni rimangono nello storage privato
Termux e sono recuperabili con `scripts/arch-logs.sh`.

## Prova manuale senza USB

L'utente ha confermato di aver eseguito la procedura richiesta: scollegare USB,
aprire Termux, eseguire `arch-start`, provare `uname -m` e `tree --version`,
uscire con `exit`, eseguire `arch-self-test` e ricollegare USB.
L'agente ha usato ADB successivamente per recuperare i file già prodotti,
senza avviare queste sessioni locali.

Evidenze originali conservate in `docs/evidence/local-start/`:

- `session-hRTlIbzJ.txt`: shell `/bin/bash --noprofile --norc -i`, terminale
  `/dev/pts/0`, avvio alle 19:03:03 UTC, chiusura alle 19:03:22 UTC, exit 0.
- `local-test-20260911T190325Z.txt` e `local-test-20260911T190416Z.txt`:
  terminale `/dev/pts/0`, Arch Linux ARM aarch64, comandi Linux, DNS, download
  HTTPS di 149 byte, pacman e tree; entrambi terminano con PASS.
- `session-eHPApCik.txt` e `session-C5Leox9r.txt`: i due probe diagnostici
  terminano con exit 0.
- `session-riJ9s1Km.txt`: seconda shell interattiva, exit 130. Compatibile con
  interruzione SIGINT o con l'ultimo stato restituito da Bash; il log non
  determina la causa. Il successivo self-test è PASS. Nessun errore è cancellato.
- `doctor-after-reconnect.txt`: diagnostica SDK/NDK, ADB e Arch rieseguita dopo
  la riconnessione, exit host 0; runtime locale INACTIVE dopo le sessioni.

La disconnessione fisica è attestata dalla conferma dell'utente. Il terminale
e i report provano le esecuzioni, ma non certificano da soli l'assenza di ADB.
I comandi digitati dentro la shell non sono registrati: non attribuiamo loro
output aggiuntivi oltre alla conferma dell'utente e ai due self-test salvati.

Il requisito di avvio manuale autonomo è verificato. `arch-stop` resta coperto
dal test dispositivo descritto sopra; la procedura manuale più breve ha usato
`exit`. Non si certifica la persistenza durante riavvio Android o force-stop,
né si modifica la limitazione storica del post-hook mkinitcpio. Milestone 4
non avviata.
