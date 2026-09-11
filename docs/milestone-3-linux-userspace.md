# Milestone 3 — Linux userspace

Integrazione: [avvio manuale dal tablet e revisione dei limiti](tablet-local-start.md).
I risultati originari di questa pagina sono storici. L'avvio locale senza ADB è
ora verificato separatamente nel [resoconto dei test](local-runtime-test.md).
Il test del database pacman non certifica il completamento di mkinitcpio.

Milestone 3 prepara un userspace Arch Linux ARM64 sul tablet senza root Android. Il percorso è:

`PC Arch → ADB → Termux (UID applicativo) → PRoot → Arch Linux ARM64`.

Non sono state configurate GUI, KDE, KWin, Termux:X11, Turnip, Zink, VirGL o accelerazione GPU.

## Stato verificato

Il tablet collegato è HONOR ROD2-W09 (aarch64, Android API 36). Termux è installato nel suo APK arm64 ufficiale; PRoot è `5.1.107.92`. Il rootfs proviene dall'archivio ufficiale Arch Linux ARM:

```text
URL:  http://os.archlinuxarm.org/os/ArchLinuxARM-aarch64-latest.tar.gz
MD5:  23eec86365b24f7913c403e8f4e8719b
```

Il rootfs è estratto in `/data/data/com.termux/files/home/arch-rootfs`, quindi nello storage privato di Termux. L'archivio e il relativo `.md5` sono conservati localmente in `artifacts/rootfs/` (ignorato da Git); `arch-setup.sh` ripete download, verifica ed estrazione.

Il guest risponde correttamente a:

* `uname -a` (kernel Android 6.1.128, macchina aarch64);
* `/etc/os-release` (Arch Linux ARM);
* `uname -m` (`aarch64`);
* `id` (root virtuale PRoot, UID Android sottostante);
* `df -h` e `free -h`;
* DNS (`getent hosts archlinux.org`), HTTPS e download di `robots.txt`;
* `pacman -Dk` (`No database errors have been found!`);
* esecuzione del pacchetto repository `tree` (`2.1.0-1`).

Il database pacman è stato aggiornato e `pacman -Dk` passa. La transazione è stata interrotta durante il post-hook `mkinitcpio`, dopo errori di autodetect dei device in PRoot: non si certifica il completamento di tutti gli hook. Il kernel in esecuzione resta quello Android: installare `linux-aarch64` nel guest non sostituisce il kernel del tablet.

## Comandi riproducibili

```sh
./scripts/arch-setup.sh       # scarica/verifica/installa il rootfs
./scripts/arch-start.sh       # avvia il processo PRoot persistente
./scripts/arch-exec.sh uname -a
./scripts/arch-doctor.sh      # probe completo
./scripts/arch-logs.sh        # log runtime e pacman
./scripts/arch-stop.sh        # termina il processo persistente
./scripts/doctor.sh            # toolchain + ADB + userspace Arch
```

`arch-doctor.sh` distingue `Runtime: ACTIVE` da `Runtime: INACTIVE (on-demand exec still available)`. Le esecuzioni on-demand sono indipendenti dal processo persistente e consentono di diagnosticare un runtime terminato. Gli script usano esclusivamente lo storage privato Termux per rootfs, binari e `/tmp`; `/storage/emulated/0` non viene usato.

## Superfici e limitazioni osservate

PRoot presenta `/dev`, `/proc` e `/sys` bindati, e `/tmp` è bindato a `files/usr/tmp`. Il guest vede il filesystem Android sottostante e la rete del processo Termux, ma non dispone di un namespace di rete separato.

* `id` mostra `uid=0(root)` virtuale con i gruppi Android del processo: non è root Android.
* systemd non è PID 1; il ciclo usa `/bin/sh` e un processo PRoot supervisionato da Termux.
* mount, capability, device ioctl e parte della semantica del kernel sono limitati da PRoot, Android e SELinux.
* `/dev/kgsl-3d0` è enumerabile (`crw-rw-rw-`), mentre `/dev/dri/card0` e `/dev/dri/renderD128` risultano `Permission denied` al processo Termux.
* `/storage/emulated/0` risulta `Permission denied`; `/sdcard` è solo il symlink Android.
* il processo può essere terminato dal lifecycle Android, dal force-stop di Termux o dalla gestione energetica; `arch-doctor.sh` rileva il PID persistente e gli errori di avvio.

La GPU è stata solo osservata. Nessun tentativo di configurazione Turnip/Zink/VirGL è incluso.

## Evidenze

Le catture operative sono salvate in `docs/evidence/milestone3/` quando generate localmente. I log sul tablet sono leggibili con `./scripts/arch-logs.sh`. Il comando integrato `./scripts/doctor.sh` ha riportato toolchain SDK/NDK, dispositivo ADB autorizzato, Termux, PRoot, rootfs, probe Arch, rete, pacman, namespace e device.
