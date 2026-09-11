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
