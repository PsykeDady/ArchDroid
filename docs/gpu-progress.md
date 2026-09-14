# Milestone 5 — GPU acceleration

## Esito

**Risultato raggiunto: 2. KGSL accessible but Turnip unavailable/failing.**

Questa conclusione riguarda esclusivamente l'ICD `vulkan-freedreno` ufficiale
Arch ARM testato qui. La successiva build privata esplicitamente KGSL ha
superato quel limite; lo stato corrente e le prove sono in
[turnip-kgsl.md](turnip-kgsl.md).

Non è stato ottenuto Vulkan hardware nel guest; di conseguenza non sono stati
tentati Zink né KWin/Plasma accelerati. La baseline `arch-plasma-start` rimane
invariata: KWin 6.7.5 Wayland annidato su Termux:X11, compositing QPainter
software, Plasma e Konsole visibili.

## Pipeline effettiva e candidata

```text
Effettiva:  Arch Mesa -> llvmpipe -> GLX/EGL -> Termux:X11
             KWin -> QPainter software -> X11 windowed backend -> Termux:X11

Candidata: Adreno 735 -> KGSL -> Turnip -> Vulkan -> Zink -> KWin/Qt/Plasma
```

Android enumera correttamente `Adreno (TM) 735`, Qualcomm Adreno Vulkan Driver,
SM8635/pineapple e `/dev/kgsl-3d0`. Queste informazioni Android non sono una
prova della disponibilità di un driver Vulkan compatibile nel guest glibc.

## Ricognizione del 14 settembre 2026

| Componente | Evidenza | Esito |
| --- | --- | --- |
| Mesa guest | `mesa 1:26.2.2-1`, `mesa-utils 9.0.0-7` | installato |
| GLX predefinito e baseline | Mesa `llvmpipe (LLVM 22.1.8, 128 bits)`, `Accelerated: no` | software |
| EGL X11/surfaceless/device | Mesa llvmpipe; il probe aggregato restituisce 2 perché GBM/Wayland non sono disponibili | software |
| KWin | `KWin::X11WindowedBackend`, `Compositing Type: QPainter` | software |
| KGSL DAC/SELinux | node `crw-rw-rw-`, Termux/PRoot può aprirlo | accessibile |
| KGSL ioctl | `KGSL DEVICE_GETPROPERTY: OK`, chip `0x43030b00`, MMU attiva | accessibile |
| DRM | Android espone `card0` e `renderD128`, ma il guest non accede a `/dev/dri` | non utilizzabile |
| loader Vulkan guest | `vulkan-icd-loader 1.4.357.0-1` | installato |
| ICD Turnip | `vulkan-freedreno 1:26.2.2-1`, `freedreno_icd.json`, `libvulkan_freedreno.so` | caricato |
| device Vulkan guest | `vkEnumeratePhysicalDevices` → `ERROR_INITIALIZATION_FAILED` | nessun device |

Non sono stati rilevati denial SELinux nominativi per il processo Turnip in
logcat. La prova decisiva è invece la traccia: l’ICD cerca `/dev/dri`, riceve
`EACCES` con l’esposizione completa di `/dev`, oppure `ENOENT` nel test
KGSL-only. Non compare nessuna `openat` su `/dev/kgsl-3d0` da Turnip. Il probe
KGSL separato prova che node e ioctl base funzionano, ma l’ICD Arch ARM
installato non seleziona quel backend in questa configurazione.

## Esperimento isolato Turnip

L’unica aggiunta al guest è stata l’installazione reversibile di pacchetti
ufficiali Arch ARM:

```text
vulkan-freedreno 1:26.2.2-1
vulkan-mesa-implicit-layers 1:26.2.2-1
vulkan-tools 1.4.357.0-1
strace 7.2-1
```

`vulkan-freedreno` non sostituisce `mesa` e non confligge con altri pacchetti.
L’ICD dichiara API 1.4.354 e `library_path: libvulkan_freedreno.so`.
Non sono state applicate patch o build custom. Il test isolato usa PRoot con
soli `/dev/kgsl-3d0`, `/proc`, `/sys` e `/tmp` bindati:

```sh
./scripts/turnip-kgsl-test.sh
ARCHDROID_TURNIP_STRACE=1 ./scripts/turnip-kgsl-test.sh
```

Il loader e Turnip creano l’istanza, ma non enumerano dispositivi. Questo è
riproducibile sia con `/dev` completo sia con la variante KGSL-only. Non esiste
quindi evidenza per dichiarare Vulkan software o hardware nel guest: il loader
non ha un physical device.

Per annullare l’esperimento, senza toccare Mesa o Plasma:

```sh
./scripts/arch-exec.sh pacman -Rns vulkan-freedreno vulkan-mesa-implicit-layers vulkan-tools strace
```

La rimozione non è stata eseguita, così ICD e tracce restano ispezionabili; la
baseline Plasma è stata verificata dopo l’installazione e resta software.

## Diagnostica e riproduzione

```sh
./scripts/kgsl-probe.sh
./scripts/turnip-kgsl-test.sh
./scripts/gpu-doctor.sh
./scripts/plasma-doctor.sh
```

`gpu-doctor.sh` crea una directory datata in `artifacts/gpu/` e separa Android,
KGSL, GLX/EGL, ICD/loader Vulkan, Turnip e KWin. Non scrive `GPU acceleration:
YES`: riporta esplicitamente l’assenza di physical device e che Zink/KWin GPU
non sono stati tentati. L’ultima raccolta completa è
`artifacts/gpu/20260914T204508Z-111116/`.

Il checkpoint precedente agli esperimenti è il tag Git
`milestone4-baseline-541314d` sul commit `541314d`.

## Stop condition e alternative

Il gate Turnip/Vulkan fallisce: non si passa a Zink e non viene creato
`arch-plasma-gpu-start`. La configurazione software rimane l’unico launcher
supportato.

Alternative plausibili, non eseguite in questa milestone:

1. una build Turnip/Mesa esplicitamente destinata a Android KGSL, con sorgente,
   opzioni e ABI verificabili, da testare prima fuori da Plasma;
2. un accesso DRM render node con policy Android compatibile, che richiederebbe
   cambiamenti Android non autorizzati oppure root;
3. integrazione con il driver Vulkan vendor Android attraverso un runtime
   compatibile con le sue librerie Bionic, che non è garantita da PRoot/glibc.

Nessuna di queste è stata assunta automaticamente. Root, bootloader, SELinux,
partizioni Android e configurazioni Zink/KWin non sono state modificati.

Riferimenti: [Mesa environment variables](https://docs.mesa3d.org/envvars.html),
[Mesa EGL](https://docs.mesa3d.org/egl.html),
[Vulkan loader](https://vulkan.lunarg.com/doc/view/latest/linux/loader_interface.html).
