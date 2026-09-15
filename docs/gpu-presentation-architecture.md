# Milestone 8 — architettura di presentation GPU

## Decisione

**Raccomandazione: D — bridge Wayland/Android dedicato, usando l'architettura
Anland come riferimento da portare ad Arch glibc/PRoot.**

Stato della raccomandazione: **PLAUSIBLE per Arch**, con precedente
**CONFIRMED** per KWin/PRoot nelle distribuzioni Debian e Ubuntu. Non propone
l'uso di binari Debian/Termux dentro Arch: il daemon gira lato Termux/Bionic e
KWin resta una build glibc del guest, compilata con il backend Anland.

Questa scelta evita il gate noto EGL/X11, conserva Plasma 6 Wayland e non
richiede root, DRM/KMS, modifica SELinux o bootloader.

## Fatti locali già verificati

| Livello | Evidenza | Stato |
| --- | --- | --- |
| GPU device | `/dev/kgsl-3d0` aperto e ioctl riusciti | CONFIRMED |
| Vulkan | Turnip Mesa 26.2.2 privato enumera Adreno 735; `vkcube` XCB visibile | CONFIRMED |
| OpenGL | Zink sopra Turnip/Adreno esegue pbuffer e readback corretto | CONFIRMED |
| EGL/X11 Zink | 48 `eglSwapBuffers()` riusciti, finestra nera | CONFIRMED gate |
| EGL/X11 llvmpipe | medesimo visual 0x21/depth 24, rettangolo blu visibile | CONFIRMED |
| Baseline | KWin 6.7.5 `X11WindowedBackend`, Plasma 6, QPainter | CONFIRMED |

Mesa privata: release `26.2.2`, build `-Dfreedreno-kmds=kgsl`,
`-Dgallium-drivers=zink`, `-Dvulkan-drivers=freedreno`; KWin Arch ARM:
`6.7.5-1`. La baseline e il prefix GPU restano separati.

## Perché Vulkan XCB funziona e Zink/EGL X11 no

Sono due WSI diversi, non due varianti dello stesso `eglSwapBuffers`.

```mermaid
flowchart LR
  V[Turnip Vulkan: VkImage] --> WX[common WSI XCB/X11 swapchain]
  WX --> TX[Termux:X11] --> AS[Android Surface]
  Z[Zink GL/GLES: Vulkan image] --> E[EGL DRI2 X11 frontend]
  E --> S[swrast drawable / CPU X11 buffer]
  S --> TX
```

`vkcube` usa il primo ramo: Turnip crea una swapchain Vulkan e il common WSI
X11/XCB la presenta. La correzione mantenuta da Termux per questo ambiente
richiede che Turnip esporti un fd mappabile; Termux:X11 non offre un DRM/KMS
normale. La documentazione dei manutentori indica esplicitamente memoria
mappabile o `AHardwareBuffer` come interfaccia richiesta dal suo DRI3 parziale.

Zink usa invece EGL. Nei sorgenti locali Mesa 26.2.2,
`src/egl/drivers/dri2/platform_x11.c` crea la drawable software e invia buffer
CPU con `xcb_put_image` o `xcb_shm_put_image`; il fallback è visibile in
llvmpipe. Il contesto Zink renderizza però in una VkImage su KGSL. Il test ha
provato che EGL crea la window surface e ritorna successo da swap, ma non ha
provato né eseguito il trasferimento corretto VkImage→buffer CPU che quel ramo
EGL/X11 deve inviare. Ne deriva il frame nero.

Questa è un'inferenza dal codice e dalle prove, non l'affermazione che "manca
DRM" da sola: DRM/DRI3 è il motivo per cui il trasferimento zero-copy usuale
non è disponibile, mentre il bug/gate effettivo è l'assenza di un ponte
esplicito GPU→buffer presentabile nel ramo EGL/Zink scelto.

Il server annuncia DRI3 e Present, ma Mesa llvmpipe riceve `DRI3 error: Could
not get DRI3 device`; `/dev/dri/*` non è un render node GPU usabile. MIT-SHM
funziona. Termux:X11 e la sua DRI3 parziale sono documentati dai manutentori
come incompatibili con l'aspettativa DRM completa di molti driver.

## Architetture valutate

| Architecture | Technically viable | Root required | Complexity | Existing precedent | Expected performance | Main blocker |
| --- | --- | --- | --- | --- | --- | --- |
| A. Patch Mesa Zink/EGL/X11 | PLAUSIBLE | No | Alta | Turnip WSI Termux, non Zink/EGL glibc verificato | GPU render, copia/readback finale | serve implementare e mantenere VkImage→memfd/XShm o DRI3 Termux |
| B. KWin Vulkan diretto corrente | NOT VIABLE | No | Alta | Vulkan in KWin è usato da infrastrutture/DRM, non backend nested selezionabile qui | ignoto | KWin 6.7.5 non espone backend Vulkan compositor per `X11WindowedBackend`; quel backend passa da EGL/OpenGL |
| C. Wayland nativo + Termux:X11 | PLAUSIBLE | No | Alta | phosh-termux-gpu | GPU compositing, copia XShm finale | KWin non possiede il renderer/readback bridge wlroots |
| D. Wayland/Android Anland | PLAUSIBLE per Arch; CONFIRMED altrove | No | Alta | Anland Termux, KWin Debian/Ubuntu PRoot | GPU rendering/compositing; dipende dal bridge | port patch KWin e packaging a Arch; APK/daemon da verificare |
| E. Vulkan WSI layer / Bionic presenter | SPECULATIVE per Plasma | No | Alta | layer xMeM per WSI Vulkan | buona se fd/allocatore compatibili | non rende KWin 6.7 un compositor Vulkan; ABI e allocator Android specifici |
| F. VirGL/Venus | NOT VIABLE come soluzione del gate | No | Media | confronto soltanto | software/indiretto | Venus richiede virtio-gpu, non presente; non risolve la presentation KGSL |

### A — correggere Zink/EGL/X11

**PLAUSIBLE, non il percorso consigliato.** Il precedente Termux
`mesa-vulkan-icd-freedreno-dri3` usava patch WSI per `wsi_common_x11.c` e
Turnip KGSL; i manutentori hanno poi dichiarato upstream il supporto Turnip per
un fd mappabile. È un precedente per il ramo *Vulkan WSI*, non la prova che il
frontend EGL/Zink possa fare il readback necessario. Una patch privata dovrebbe
collegare l'immagine Vulkan a un buffer lineare esportabile oppure leggere GPU
in memoria host e inviarla con XShm. Quest'ultima è una soluzione di
presentation, non accelerazione zero-copy, ed è un lavoro Mesa specifico da
non avviare senza una proposta di patch circoscritta.

### B — KWin Vulkan

**NOT VIABLE nel KWin installato come esperimento successivo.** `kwin_wayland`
6.7.5 collega `libvulkan.so.1` e il pacchetto contiene API `KWin::VulkanDevice`
e `VulkanSwapchain`, ma le API importano dma-buf (`importDmabuf`) e non
costituiscono un backend Vulkan selezionabile per il backend X11 nested. I
moduli/opzioni installati non espongono `VulkanBackend` o un'opzione di
compositing Vulkan. Il backend DRM upstream presuppone DRM/KMS/GBM: non esiste
un percorso applicabile al display Android no-root.

### C — renderer Wayland con readback XShm

**PLAUSIBLE come concetto, ma non come patch piccola a KWin.**
`phosh-termux-gpu` è un precedente concreto: wlroots 0.19 viene modificato per
accettare Turnip KGSL senza DRM, comporre in una VkImage, eseguire
`vkCmdCopyImageToBuffer`, copiare verso un output shm e presentarlo con XShm.
Il rendering/compositing resta GPU; l'ultimo trasferimento GPU→CPU→X11 è il
costo inevitabile di Termux:X11 software. Il progetto richiede circa 16 patch
a wlroots ed è specifico a phoc, quindi non è riusabile direttamente da KWin.

### D — Wayland/Android Anland

**Percorso raccomandato.** Anland sostituisce la presentation X11 con una
Activity Android e un daemon Bionic in Termux. Il producer Wayland del guest
comunica attraverso un socket Unix; il daemon trasferisce fd e messaggi fra il
producer e il consumer Android. La documentazione dichiara KWin supportato sia
in PRoot Debian sia Ubuntu, fornisce pacchetti KWin separati e descrive il
backend Anland. Il bridge compatibile usa Binder solo per consegnare il fd al
consumer quando la firma/UID dell'APK non coincide con Termux.

```mermaid
flowchart TB
  P[Plasma clients] --> K[KWin Wayland glibc guest]
  K --> G[Turnip/KGSL: Adreno 735]
  K --> W[Anland Wayland backend: Unix socket + fd]
  W --> D[Anland daemon, Termux/Bionic]
  D --> A[Anland Android Activity / Surface]
  A --> SF[SurfaceFlinger]
```

Qui il componente Android possiede la Surface e il bridge dichiara esplicitamente
la semantica dei buffer/fd; non si tenta di fingere che Termux:X11 sia un
server DRM. Il costo è una variante KWin patchata e un componente Android,
non un'incompatibilità ABI: le librerie Bionic restano nel daemon Termux,
quelle glibc restano in Arch.

Anland non fornisce oggi un pacchetto Arch; le release esaminate sono
Anland 5.13.3, KWin nativo Termux 6.7.4 e KWin per Debian/Ubuntu PRoot 6.6.4.
Il port Arch deve quindi costruire il fork/patch KWin contro la sua versione
6.7.5 e non installare `.deb` binari in Arch.

### E — Trierarch, VirGL/Venus e componenti Bionic

Trierarch è un precedente Wayland/Plasma utile ma dichiara un compositore
custom e VirGL come accelerazione base; non documenta una soluzione
Turnip/KGSL/Arch equivalente a quella necessaria qui. È **SPECULATIVE** come
fonte di codice per questo gate.

`vulkan-wsi-layer` ha un'architettura WSI separata e richiede un allocatore
specifico per Wayland; è appropriato per ICD/Vulkan, non per trasformare KWin
6.7 nel compositor Vulkan che manca. Il suo uso da Bionic comporterebbe anche
un bridge ABI e un allocatore Android/KGSL da progettare.

## Prossimo esperimento minimo che può falsificare la scelta

Non compilare né avviare Plasma GPU. In un runtime **nuovo e isolato**:

1. auditare il sorgente/patch Anland KWin contro KWin 6.7.5 Arch e produrre
   una lista applicabile/non-applicabile, senza modificare `/usr`;
2. compilare soltanto il daemon Anland Bionic dal sorgente verificato e
   verificare l'handshake producer/consumer e il passaggio fd con un client
   Wayland minimo; nessun KWin;
3. se il bridge non può scambiare il buffer/fd tra APK, Termux e PRoot senza
   root, falsificare D e rivalutare C (readback XShm esplicito in un compositor
   dedicato).

Il criterio del punto 2 è una surface Android aggiornata dal client Wayland
minimo, con log del daemon e senza `DISPLAY=:1`. Non dimostra ancora GPU; prova
soltanto il layer di presentation che oggi manca. Solo dopo tale prova avrebbe
senso costruire una variante KWin sperimentale, mantenendo
`arch-plasma-start` intatto.

## Fonti e versioni studiate

* Sorgenti locali Mesa release 26.2.2, in particolare
  `src/egl/drivers/dri2/platform_x11.c`, `src/gallium/drivers/zink/` e
  `src/vulkan/wsi/`; build privata documentata in `docs/turnip-kgsl.md`.
* [Termux Mesa build recipe](https://github.com/termux/termux-packages/blob/master/packages/mesa/build.sh), consultata il 2026-09-15: piattaforme X11/Wayland, Zink, Turnip e KMD KGSL.
* [Termux issue #23003](https://github.com/termux/termux-packages/issues/23003): fd mappabile Turnip, modifier e xshmfence per Termux:X11.
* [Discussione Termux WSI/DRI3](https://github.com/termux/termux-packages/discussions/22451): DRI3 non completo, memoria mappabile/AHardwareBuffer e fence XCB.
* [Termux:X11 README](https://github.com/termux/termux-x11): server Android NDK e modello PRoot/shared tmp.
* [phosh-termux-gpu architecture](https://github.com/Azkali/phosh-termux-gpu/blob/main/docs/ARCHITECTURE.md), consultata il 2026-09-15: renderer Vulkan KGSL + readback shm/XShm, no-root.
* [Anland Termux README](https://github.com/lfdevs/anland-termux), [developer guide](https://github.com/lfdevs/anland-termux/blob/main/docs/developer-guide.md) e [release 5.13.3](https://github.com/lfdevs/anland-termux/releases): bridge fd Android/Termux e KWin PRoot supportato.
* [Trierarch discussion](https://github.com/Beauty114514/trierarch-app/discussions/15): compositore Wayland custom e VirGL come stato dichiarato.
* [KWin DRM backend overview](https://github.com/KDE/kwin/blob/master/src/backends/drm/overview.md): DRM/KMS/GBM del backend upstream non disponibile in questo guest.
