# Componenti di terze parti

Il codice di ArchDroid è GPL-3.0-or-later (vedi `LICENSE`). Restano sotto la propria licenza:

## Distribuiti dentro l'APK

| Componente | Licenza | Sorgente |
|---|---|---|
| PRoot 5.1.107.105 (Termux) | GPL-2.0-or-later | <https://github.com/termux/proot> |
| talloc 2.5.0 (Samba) | LGPL-3.0-or-later (pacchetto Termux: GPL-3.0) | <https://www.samba.org/ftp/talloc/> |
| libandroid-shmem 0.7 | BSD-3-Clause | <https://github.com/termux/libandroid-shmem> |
| terminal-view, terminal-emulator 0.118.3 (Termux) | termux-app è GPL-3.0-only; queste due librerie contengono codice Apache-2.0 | <https://github.com/termux/termux-app> |

talloc, libandroid-shmem e il loader di PRoot sono i pacchetti ufficiali di Termux, non modificati, fissati con SHA-256 in `scripts/fetch-proot.sh`. PRoot è compilato da `scripts/build-proot.sh` dai sorgenti di Termux (SHA-256 fissato) con le modifiche in `patches/proot/`, che seguono la licenza di PRoot.

`proton-shim.c`, incluso nell'APK come sorgente, deriva da `noexec.c` di [DroidDeck](https://github.com/Droid-Deck/DroidDeck) (GPL-3.0): dettagli nel `README.md`.

## Scaricati sul dispositivo, non distribuiti con ArchDroid

- Arch Linux ARM e i suoi pacchetti, KDE Plasma compreso.
- Mesa (MIT), compilata sul tablet dai sorgenti ufficiali. Le applichiamo una piccola correzione, contenuta in `gpu-setup.sh`.
- [box64](https://github.com/ptitSeb/box64) di ptitSeb (MIT), compilato sul tablet dalla nostra versione derivata [box64_ARMistizio](https://github.com/PsykeDady/box64_ARMistizio), che aggiunge alcune chiamate di sistema mancanti.
- Steam: software proprietario di Valve, scaricato dai server di Valve solo se l'utente lo sceglie e soggetto alle sue condizioni. ArchDroid non è affiliato a Valve.

## Patch

`patches/kwin-6.7.5-anland/` modifica KWin: vale la licenza di KWin (GPL-2.0-or-later).
