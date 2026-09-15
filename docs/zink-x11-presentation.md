# Milestone 7a — presentation EGL/OpenGL su Termux:X11

## Esito

**Risultato: B — causa isolata, richiede una modifica esterna.**

Il rendering OpenGL Zink/Turnip/KGSL continua a funzionare, ma la copia del
contenuto di una EGL window surface verso Termux:X11 non funziona. Non e' stato
modificato KWin, Plasma, Mesa di sistema o il prefix GPU fuori dai processi di
test.

## Pipeline verificata

Il probe `scripts/zink-x11-present-probe.c` crea con Xlib una finestra X11
normale 900x620, seleziona il visual nativo richiesto da EGL, crea
`EGLWindowSurface` e un contesto GLES2, alterna blu e rosso per 48 frame e
chiama `glFinish`, `eglSwapBuffers` e `XSync` a ogni frame.

Con il prefix privato il log riporta:

```text
X_VISUAL=0x21 X_DEPTH=24 EGL_NATIVE_VISUAL_TYPE=4 EGL_BUFFER_SIZE=24
GL_RENDERER=zink Vulkan 1.4(Turnip Adreno (TM) 735 (MESA_TURNIP))
SWAP frame=0 ... SWAP frame=47
RESULT=0
```

La traccia della raccolta `artifacts/zink-x11-presentation/20260915T190146Z-138151/`
mostra l'apertura di `/dev/kgsl-3d0` e ioctl KGSL con esito 0. Non appaiono
fallback llvmpipe o lavapipe nel processo. EGL surface creation, native window,
context creation e `eglSwapBuffers` quindi non falliscono a livello API.

Lo screenshot Zink senza Plasma
`artifacts/zink-x11-no-sw/20260915T191212Z-140127/screen.png` e' tuttavia nero.
La prova non dipende da KWin: la sessione Plasma era arrestata e Termux:X11 era
attivo. Con Plasma attivo, una finestra X11 diretta puo' anche restare sotto la
superficie fullscreen del backend X11 nested; questo e' un effetto di stacking
separato, non la causa del frame nero diretto.

## Confronto controllato

Lo stesso eseguibile, lo stesso visual 0x21/depth 24 e lo stesso server X11,
eseguito con Mesa Arch di sistema, riporta llvmpipe e mostra visibilmente il
rettangolo blu. Screenshot:
`artifacts/zink-x11-baseline/20260915T191051Z-139987/screen.png`.

| Percorso | Renderer | Swap | Contenuto sul tablet |
| --- | --- | --- | --- |
| EGL/X11 Mesa di sistema | llvmpipe | 48/48 | blu visibile |
| EGL/X11 Mesa privata + Zink + Turnip KGSL | Adreno 735 | 48/48 | nero |
| Vulkan XCB + Turnip KGSL (Milestone 6) | Adreno 735 | riuscito | vkcube visibile |

Il server Termux:X11 espone 3000x1652, visual TrueColor 24 e 32 bit, pixmap
24/32 bit, MIT-SHM 1.2 (shared pixmaps), DRI3 e Present. Quindi non manca un
visual, alpha/depth compatibile, MIT-SHM o l'annuncio delle estensioni. Però
EGL Mesa per llvmpipe segnala `DRI3 error: Could not get DRI3 device`: il
server annuncia DRI3 ma non fornisce un device DRM usabile dal guest. Questo e'
coerente con l'assenza gia' nota di `/dev/dri/*` nel PRoot.

## Gate identificato

L'inferenza supportata dal confronto e' che il problema e' nel bridge aggiunto
tra l'immagine Vulkan di Zink e la window surface EGL/X11 DRI3-less. Vulkan
con XCB presenta direttamente e funziona; llvmpipe puo' aggiornare il buffer
software X11; Zink esegue GPU e swap senza errore ma quel contenuto non arriva
alla window surface. Non e' stata trovata un'opzione EGL, visual o WSI che
cambi il risultato: il test con e senza `MESA_VK_WSI_DEBUG=sw` produce lo
stesso frame nero. La variabile e' stata quindi rimossa da `zink-run.sh`.

La correzione richiede un componente esterno a questa milestone: supporto Mesa
per presentare correttamente Zink su questa EGL X11/software loader senza DRM,
o un bridge di presentation differente basato sul percorso Vulkan XCB che gia'
funziona. Non sono state applicate patch speculative a Mesa o Termux:X11.

## Riproduzione

Arrestare temporaneamente Plasma ma lasciare Termux:X11 avviato, poi:

```sh
./scripts/termux-local.sh arch-plasma-stop
./scripts/zink-x11-presentation.sh baseline
./scripts/zink-x11-presentation.sh zink
./scripts/termux-local.sh arch-plasma-start
```

Il primo comando crea l'evidenza llvmpipe visibile; il secondo raccoglie log,
trace e screenshot Zink. Il probe non modifica configurazioni persistenti.
`zink-run.sh` continua a usare soltanto il prefix Mesa privato e l'ICD Turnip
privato per il processo invocato.

## Baseline

Al termine della milestone viene ripristinata con `arch-plasma-start` e
verificata con `plasma-doctor.sh`: KWin deve restare
`KWin::X11WindowedBackend` con compositing **QPainter**.
