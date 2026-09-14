# Milestone 6 — Turnip Vulkan con KGSL

## Esito

**Risultato: D — Vulkan hardware rendering riuscito.**

Il guest Arch aarch64/PRoot enumera e usa l'Adreno 735 attraverso una build
Turnip privata:

```text
Arch glibc guest -> Vulkan loader -> libvulkan_freedreno.so privato
-> KGSL /dev/kgsl-3d0 -> Qualcomm Adreno 735
```

`vulkaninfo` identifica `Turnip Adreno (TM) 735`, vendor `0x5143`, device
`0x43030b00`, tipo `INTEGRATED_GPU`, API Vulkan `1.4.354` e driver `turnip Mesa
driver`. La traccia apre `/dev/kgsl-3d0` in lettura/scrittura e mostra gli ioctl
KGSL necessari con esito 0. Il precedente ICD Arch tentava DRM; questo ICD non
ha aperto `/dev/dri`.

`vkcube --wsi xcb --c 480` ha selezionato lo stesso device, creato il device
Vulkan e concluso con exit 0. La cattura Android
`artifacts/turnip-kgsl-vkcube/20260914T215538Z-116442/screen.png` mostra il
cubo LunarG nella finestra X11 di Termux:X11. Rendering e presentazione XCB
hanno quindi entrambi funzionato nel test limitato.

Non sono stati configurati Zink, `MESA_LOADER_DRIVER_OVERRIDE=zink`, KWin
OpenGL o Plasma GPU.

## Decisione ABI

Una libreria Mesa compilata per Termux/Bionic non e' copiabile in Arch glibc:
loader, libc e dipendenze ABI sono diversi. Il percorso scelto e' una build
nativa glibc nel guest, non una copia di binari Termux. `ldd` sul risultato
mostra `/usr/lib/ld-linux-aarch64.so.1`, `libc.so.6`, `libstdc++.so.6` e le
altre dipendenze Arch del guest.

KGSL e' un device kernel: Turnip lo apre ed emette ioctl dal processo glibc.
Il packaging Termux conferma `-Dfreedreno-kmds=msm,kgsl`; non ne sono stati
usati binari o patch Bionic. Phosh Termux GPU documenta inoltre una build Mesa
`main` in un guest Fedora PRoot con `-Dfreedreno-kmds=kgsl`, che ha motivato il
test diretto nel guest.

Trierarch e Anland sono stati consultati come implementazioni architetturali.
Trierarch usa un runtime/compositor propri; Anland documenta bundle driver e
variabili di sessione differenti. Nessun loro binario, patch o variabile di
override e' stato importato. In particolare non sono state introdotte
`MESA_LOADER_DRIVER_OVERRIDE`, `TURNIP_KMD` o `FD_FORCE_KGSL`.

## Build riproducibile e isolata

```sh
ARCHDROID_TURNIP_INSTALL_BUILD_DEPS=1 ./scripts/build-turnip-kgsl.sh
```

Lo script scarica dal [release archive Mesa ufficiale](https://archive.mesa3d.org/)
`mesa-26.2.2.tar.xz`, verifica SHA-256
`eeb29ca7e56cfaa8e8a79538dcf834e3b18e501c31bef5145e959ea437cc4216` e non
applica patch. Versione, URL e checksum sono l'identita' riproducibile
dell'input release.

Compilatore: GCC Arch `16.1.1`; Meson `1.12.0`; Ninja `1.13.2`. Le dipendenze
di build nel guest sono `base-devel`, `meson`, `ninja`, `python-mako`,
`python-packaging`, `python-yaml` e `vulkan-headers`. PRoot puo' omettere hard
link nell'estrazione: lo script ripara solo i due alias dichiarati identici dal
pacchetto Automake e verifica `pacman -Qk`.

Opzioni Meson rilevanti:

```text
-Dplatforms=x11 -Dgallium-drivers= -Dvulkan-drivers=freedreno
-Dfreedreno-kmds=kgsl -Dllvm=disabled -Dshared-llvm=disabled
-Dglvnd=disabled -Degl=disabled -Dglx=disabled -Dopengl=false
-Dgles1=disabled -Dgles2=disabled -Dgbm=disabled -Dbuild-tests=false
```

La configurazione dichiara `freedreno-kmds: [kgsl]`,
`vulkan-drivers: [freedreno]`, `gallium-drivers: []` e
`MESA_SYSTEM_HAS_KMS_DRM=0`. L'ICD e' confinato nel rootfs privato:

```text
/root/.local/archdroid-gpu/mesa-26.2.2-kgsl/
  lib/libvulkan_freedreno.so
  share/vulkan/icd.d/freedreno_icd.aarch64.json
```

Il JSON usa il percorso privato della libreria. I test lo selezionano con
`VK_DRIVER_FILES` e aggiungono il solo prefisso a `LD_LIBRARY_PATH`; non
modificano `/usr`, gli ICD di sistema o l'ambiente Plasma.

## Diagnostica e prove

```sh
./scripts/turnip-kgsl-doctor.sh
./scripts/turnip-kgsl-vkcube.sh
```

Il doctor raccoglie Android/KGSL, ICD, `vulkaninfo`, `strace` su `openat,ioctl`
e logcat SELinux in `artifacts/turnip-kgsl/<timestamp>-<pid>/`. La raccolta
decisiva `20260914T215429Z-116153` ha tutti i probe con exit 0 e nessun denial
SELinux su `/dev/kgsl-3d0`. I denial `setattr` su `/proc` e `/sys` sono limiti
noti PRoot e non hanno impedito l'enumerazione.

`turnip-kgsl-vkcube.sh` e' limitato a 480 frame e salva log e screenshot in
`artifacts/turnip-kgsl-vkcube/`. Il log riporta sia
`Found compatible device '/dev/kgsl-3d0'` sia `Selected GPU 0: Turnip Adreno
(TM) 735`; non coinvolge lavapipe o llvmpipe.

## Baseline e limiti

Dopo la prova sono stati ripetuti `arch-plasma-stop`, `arch-plasma-start` e
`plasma-doctor.sh`. KWin resta `KWin::X11WindowedBackend` con compositing
**QPainter**. La baseline non dipende dal prefisso sperimentale.

Questo non certifica Zink, OpenGL, KWin GPU, Plasma GPU, stabilita' a lungo
termine o prestazioni. Il WSI XCB e' stato provato solo con vkcube.

## Fonti studiate

* [Mesa upstream](https://gitlab.freedesktop.org/mesa/mesa) e archivio release.
* [Termux packages/mesa](https://github.com/termux/termux-packages/blob/master/packages/mesa/build.sh).
* [Discussione Termux sul WSI](https://github.com/termux/termux-packages/discussions/22451).
* [Phosh Termux GPU](https://github.com/Azkali/phosh-termux-gpu).
* [Trierarch](https://github.com/Beauty114514/trierarch-app) e
  [Anland](https://github.com/lfdevs/anland-termux), consultati senza riuso di
  artefatti.
