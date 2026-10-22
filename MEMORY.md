# ArchDroid — memoria operativa per AI

Aggiornata: 2026-10-22. Leggere integralmente prima di agire.

## Regole permanenti

1. Dopo questa lettura, attendere sempre istruzioni esplicite dell'utente: non riprendere autonomamente build, ADB, patch o commit.
2. Prima di ogni attività leggere `requirements.md`, documentazione pertinente (specialmente `docs/kwin-android-port.md`), script, evidenze, `git status`, HEAD e diff. Preservare il worktree.
3. Mai fare `git push` senza ordine esplicito. Mai reset/check-out distruttivi o rimozioni ampie.
4. Aggiornare questo file e la documentazione pertinente ogni volta che si ottiene un passo in più, prima del report/checkpoint: includere comando, evidenza, livello A–I e gate successivo.
5. Patch KWin: applicabilità verificata, applicazione atomica, assert post-patch; abort se manca una trasformazione obbligatoria. Nessuna applicazione parziale silenziosa.
6. Non modificare `/usr`, KWin di sistema, launcher baseline; non avviare Plasma sul backend sperimentale. Vietati root Android, SELinux permissive, patch kernel/bootloader, downgrade Qt/KDE/Mesa e redesign del protocollo.
7. Root solo per sviluppo/provisioning; non creare ancora l'utente Linux normale.

## Storia del progetto

ArchDroid esegue Arch Linux/Plasma 6 in PRoot su Termux Android. La baseline stabile è Plasma 6 Wayland con KWin di sistema, `X11WindowedBackend`, QPainter e Termux:X11; deve restare intatta.

La Milestone 9.2 porta il backend Anland dal KWin 6.3.6 congelato a KWin 6.7.5 in `/root/.local/archdroid-kwin/`. Anland collega KWin glibc a daemon Bionic e Activity Android tramite socket Unix, SCM_RIGHTS, dma-buf e fence; KWin non carica librerie Bionic.

Input congelati: KWin 6.7.5 SHA-256 `6baa910b732d93c48c90f9c1cc685cc93d0b8de0cdf138c24192c045bc3a48e2`; Anland KWin `beea4c3d22f08100b1b3acda1bd502e87bb1a347`; Qt guest 6.11.2; ADB `AFAGBB4C09003033`.

Il failure `qmltyperegistrar` è vanilla KWin/KDecoration + Qt 6.11.2, non Anland. La build privata usa intenzionalmente `-DKWIN_BUILD_KCMS=OFF`: non riesaminare o compilare KCM.

## Checkpoint e patchset

- Checkpoint corrente salvato in HEAD `b4e0971` (`docs: identify Anland EGL
  dma-buf import gate`), dopo `62c27c8 build: reach Anland screen-info
  handshake with Android consumer`. Il livello D è salvato: il probe ha
  osservato `SCREEN_INFO 3000x1920 fmt=1` end-to-end e il KWin privato ha
  superato `AnlandBackend::initialize()`. Il gate E resta architetturale:
  `EGL_BAD_PARAMETER` (`0x300c`) e nessuna estensione EGL dma-buf annunciata
  dal guest, quindi non è dimostrato alcun import/frame. Da questo checkpoint
  i processi sperimentali sono fermi e il socket isolato è assente. Worktree
  pulito; non fare push.
- `0001`: no-DRM; non richiedere `/dev/dri`.
- `0002`: InputMethod.
- `0003`: primo port EGL 6.7.
- `0004`: repaint/Pipe/clipboard `FileDescriptor`. Il range hunk era errato e GNU patch applicava solo repaint. Ora `git apply --no-index --check` + assert verificano repaint, endpoint Pipe e FileDescriptor.
- `0005`: `AnlandOutput → BackendOutput`, `OutputModeline`, ownership `unref`, `testPresentation`/`present`. Nessun DPMS.
- `0008`: corretto il range dell'hunk che rende opzionale il monitor udev; prima `git apply` lo rifiutava come patch corrotta.
- `0010`: `Compositor::collectCrashInformation()` non dereferenzia `DrmDevice` nullo per i metadati PCI.
- `0011`: l'import Android dma-buf fallito mantiene il render loop inibito; `doBeginFrame()` non dereferenzia un target mancante.

Lo script audita l'unico reject upstream atteso (`InputMethod`), abortisce
su altri reject e non trasferisce tree parziali al device. Verifica e applica
0001–0010 con `git apply --check`; 0011 usa
`--unidiff-zero` solo per un inserimento ancorato alla riga 193 del sorgente
congelato, verificata prima e dopo. Il tarball KWin è controllato con SHA-256.
Il comando `ANLAND_KWIN_SOURCE=/tmp/archdroid-kwin-anland-source
ARCHDROID_KWIN_PREPARE_ONLY=1 ./scripts/build-kwin-android.sh` termina con
`Prepared ...` e tutte le assert sorgente passano (2026-10-22).

## Milestone corrente

**Milestone 9.2 — runtime KWin Anland/API 6.7.5.** Il tree patched è riproducibile con:

```sh
ANLAND_KWIN_SOURCE=/tmp/archdroid-kwin-anland-source \
ARCHDROID_KWIN_PREPARE_ONLY=1 ./scripts/build-kwin-android.sh
```

Gli object Anland/EGL e la libreria KWin privata compilano. `RenderDevice`
possiede `DrmDevice`+`EglDisplay` e accetta un device nullo; `0010` ha chiuso
un dereference DRM residuo nel solo reporting GPU. Non creare stub/fake DRM.
Se il rendering richiede davvero DRM, fermarsi come stop condition architetturale.

Il livello storico iniziale era **A**; lo stato corrente è nel checkpoint
2026-10-22 qui sotto.

## Checkpoint runtime 2026-10-10

Il runtime privato indipendente è verificato a livello **B** con commit
`54338fb`: il RUNPATH di `kwin_wayland` e `libkwin` punta al prefix privato e
il test con build tree rinominato passa. `0008`/`0009`, commit `f4aa949`,
rendono il monitor libudev opzionale in PRoot senza simulare DRM. L'object
`gpumanager.cpp.o` e la nuova `libkwin.so.6.7.5` sono stati compilati e
reinstallati. KWin `--anland` con `ANLAND_NO_DRM_DEVICE=1` non crasha più in
GpuManager e il daemon Bionic registra `producer connected`: livello **C**.
Il prossimo gate è la handshake consumer Android/`SCREEN_INFO`; nessun frame,
buffer FD o Activity è ancora verificato. I processi sperimentali KWin/daemon
sono stati fermati il 2026-10-10; la baseline non è stata toccata.

## Checkpoint runtime 2026-10-22

**Livello D verificato: `SCREEN_INFO` Android → daemon → KWin.** ADB vede
`AFAGBB4C09003033`. `scripts/build-anland-consumer.sh` compila la variante
Android `compatibleDebug` di Anland Termux al commit congelato
`b8568c1a5e0f1de46db288b3e05a2aba26c6f8c8` con AGP 9.2.1, Gradle
9.8.1, SDK 36 e NDK 29; APK SHA-256
`acd105fb0f56fdc02eafa1203efbdb93a118df3a6fc93727e70b11edab0126f7`.
Installata come `com.anland.termux`; `scripts/anland-consumer-start.sh` avvia
il ponte Binder compatible sotto Termux e l'Activity. Il daemon separato
registra `consumer connected, 5 fds` e `screen info 3000x1920 fmt=1`.
`./scripts/anland-protocol-probe.sh` riporta
`ANLAND_PRODUCER_HANDSHAKE=OK width=3000 height=1920 format=1 refresh=120000`.
KWin privato supera `AnlandBackend::initialize()` (richiede schermo non nullo)
e arriva a `Compositor::attemptOpenGLCompositing()`: prova distinta del
passaggio di `SCREEN_INFO` fino a KWin. Il daemon registra anche
`fds delivered to producer`, ma **non** è ancora provato l'import dma-buf,
un frame o la presentation: non dichiarare E.

Con il consumer collegato, il primo crash KWin era il dereference del
`DrmDevice` nullo in `collectCrashInformation` (GDB). `0010` è compilato,
linkato e installato nel prefix privato. Il renderer llvmpipe successivo dà
SIGILL su `index z3.s` (JIT SVE); `GALLIUM_DRIVER=softpipe` e la Mesa privata
Zink/Turnip arrivavano a SIGSEGV in `RenderTarget::transformedSize()` dopo
che `importBuffers()` veniva ignorato. `0011` è compilato, linkato, installato:
entrambi i test softpipe/Zink durano 20 s e terminano con `timeout` 124,
senza quel SIGSEGV. Ciò dimostra la gestione del fallimento, non un frame.

Diagnosi successiva: GDB su `EglDisplay::importDmaBufAsImage()` con
`diagnostics/anland-egl-import.gdb` ha misurato `eglGetError()=0x300c`
(`EGL_BAD_PARAMETER`). Input: un piano, 3000x1920, ABGR8888
`0x34324241`, modifier 0, fd 41, offset 0, pitch 12032. `eglinfo` non
annuncia `EGL_EXT_image_dma_buf_import` né `_modifiers` sul display
surfaceless Mesa di sistema o su quello privato Zink/Turnip; neanche il
device display software di sistema li annuncia. Il target
`EGL_LINUX_DMA_BUF_EXT` richiede quell'estensione (specifica Khronos).
Questo è uno **stop condition architetturale del percorso EGL corrente**:
nessun import EGLImage supportato è dimostrato, non è prova che DRM sia
universalmente obbligatorio. Non fingere un device DRM né dichiarare E.

L'ultimo test consumer/probe è passato. L'Activity, il ponte compatible e il
daemon sperimentali sono stati fermati il 2026-10-22; il socket isolato è
stato rimosso dallo script di stop. L'APK installato e il KWin nel prefix
privato restano disponibili. La baseline Plasma/Termux:X11 non è stata
modificata né avviata su Anland.

## Prossimo prompt/milestone

Ripresa dal livello **D** solo dopo una scelta architetturale fondata:
identificare un reale import EGL/Vulkan utilizzabile dal guest senza DRM
finto e senza mescolare glibc/Bionic, oppure rivalutare esplicitamente il
bridge. Il gate **E** richiede un import valido e un frame completato
osservabile, non la sola consegna dei cinque FD. Avviare daemon, ponte e
Activity separatamente; usare solo KWin e Mesa privati.

## Ultimo prompt ricevuto (verbatim)

> credo che l ultima volta stessi compilando delle cose, ti avevo deto tipo stoppa C. Riprendi il lavoro
