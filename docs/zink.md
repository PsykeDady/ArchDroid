# Milestone 7 — Zink hardware OpenGL

## Esito

**Risultato: D — OpenGL hardware rendering riuscito.**

La pipeline verificata nel guest Arch aarch64/PRoot e':

```text
OpenGL ES -> Zink (Mesa privata) -> Vulkan Turnip -> KGSL /dev/kgsl-3d0
-> Qualcomm Adreno 735
```

Il renderer che il processo OpenGL stesso riporta e':

```text
zink Vulkan 1.4(Turnip Adreno (TM) 735 (MESA_TURNIP))
```

Non e' una deduzione da presenza di file o da FPS. Il trace apre
`/dev/kgsl-3d0`, il loader seleziona l'ICD privato `libvulkan_freedreno.so` e
il probe GLES crea un pbuffer, cancella il buffer a `(32,128,223,255)` e legge
esattamente quel pixel con `glReadPixels`. Il probe ha exit 0. L'evidenza
completa e' in `artifacts/zink/20260915T185303Z-136668/` e il rendering in
`artifacts/zink-gl-probe/20260915T185320Z-136823/` (il doctor genera il probe
come raccolta separata).

Il confronto controllato e':

| Ambiente | Renderer riportato | Risultato |
| --- | --- | --- |
| Mesa Arch di sistema | `llvmpipe (LLVM 22.1.8, 128 bits)` | software |
| Prefix sperimentale | `zink Vulkan 1.4(Turnip Adreno (TM) 735 (MESA_TURNIP))` | hardware, render + readback |

## Build privata

La build della Milestone 6 e' stata estesa nello stesso prefix isolato, senza
sostituire Mesa Arch:

```sh
ARCHDROID_TURNIP_INSTALL_BUILD_DEPS=1 ./scripts/build-turnip-kgsl.sh
```

Input e checksum restano quelli documentati in
[turnip-kgsl.md](turnip-kgsl.md): Mesa 26.2.2,
SHA-256 `eeb29ca7e56cfaa8e8a79538dcf834e3b18e501c31bef5145e959ea437cc4216`,
senza patch downstream. Le opzioni aggiunte sono:

```text
-Dgallium-drivers=zink -Degl=enabled -Dglx=dri -Dopengl=true -Dgles2=enabled
```

Restano `-Dvulkan-drivers=freedreno -Dfreedreno-kmds=kgsl`, LLVM disabilitato,
GBM disabilitato e `-Dplatforms=x11`. `glx=dri` e' una dipendenza di EGL in
questa configurazione Meson; non rende disponibile il GLX di Termux:X11.
La configurazione effettiva contiene `gallium-drivers: [zink]` e
`freedreno-kmds: [kgsl]`.

Mesa raccomanda l'override esplicito del driver tramite
`MESA_LOADER_DRIVER_OVERRIDE=zink`; il launcher lo limita al processo
sperimentale. Vedi la [documentazione delle variabili Mesa](https://docs.mesa3d.org/envvars.html)
e la [documentazione Zink](https://docs.mesa3d.org/drivers/zink.html). Il
packaging Termux conferma che Mesa per Android abilita anche il KMD `kgsl`, ma
questo progetto continua a compilare una libreria glibc nativa nel guest, non
copia binari Bionic. [Ricetta Mesa Termux](https://github.com/termux/termux-packages/blob/master/packages/mesa/build.sh).

## Uso e diagnostica

```sh
./scripts/zink-run.sh <comando-nel-guest>
./scripts/zink-gl-probe.sh
./scripts/zink-doctor.sh
./scripts/zink-eglgears.sh es2gears_x11
```

`zink-run.sh` imposta solo per il processo: `LD_LIBRARY_PATH`,
`LIBGL_DRIVERS_PATH`, `VK_DRIVER_FILES`, `MESA_LOADER_DRIVER_OVERRIDE=zink`,
`GALLIUM_DRIVER=zink`, `DISPLAY=:1` e `XDG_RUNTIME_DIR=/tmp`. Imposta inoltre
`MESA_VK_WSI_DEBUG=sw`: e' il fallback WSI necessario per inizializzare EGL
X11 in questo stack senza DRI3. Non e' un'impostazione globale e non e' una
prova di rendering software: il renderer e il readback mostrati sopra sono
Zink/Turnip/Adreno. Il percorso di presentazione puo' pero' usare una copia
software, percio' non viene dichiarato accelerato.

`zink-doctor.sh` confronta llvmpipe e il candidate, raccoglie `eglinfo` su
surfaceless e X11, traccia `openat,ioctl` e compila/esegue il probe pbuffer.
Classifica D soltanto se trova sia renderer Adreno sia il pixel letto atteso.

## Presentazione X11

EGL X11 inizializza e riporta il renderer Zink/Turnip/Adreno, ma nel test
visibile `es2gears_x11` la finestra e' mappata con contenuto nero. Lo
screenshot `artifacts/zink-eglgears/20260915T184937Z-134992/screen.png`
documenta il comportamento. GLX fallisce prima con `DRI3 not available`.

Quindi il risultato non e' **E**: il rendering OpenGL hardware e' dimostrato,
mentre la presentazione EGL/OpenGL attraverso Termux:X11 non e' ancora
certificata. Non sono stati applicati workaround globali o modifiche a
Termux:X11; investigare quel bridge e' lavoro separato.

## Integrita' della baseline

Nessun file in `/usr`, ICD di sistema, variabile globale, avvio KWin o
`arch-plasma-start` e' stato modificato. Il prefix sperimentale resta
`/root/.local/archdroid-gpu/mesa-26.2.2-kgsl/` e viene usato esclusivamente dai
launcher sopra. KWin/Plasma restano fuori dallo scope di questa milestone e
devono continuare a usare QPainter software. Dopo gli esperimenti e' stato
eseguito il ciclo `arch-plasma-stop -> arch-plasma-start` tramite il dispatcher
Termux; il doctor finale riporta KWin attivo con
`KWin::X11WindowedBackend`, compositing `QPainter` e plasmashell attivo.
