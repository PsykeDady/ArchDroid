# ArchDroid — memoria operativa per AI

Aggiornata: 2026-10-10. Leggere integralmente prima di agire.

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

- Checkpoint corrente: `f4aa949 build: tolerate unavailable udev monitor in PRoot`. Non fare push.
- `0001`: no-DRM; non richiedere `/dev/dri`.
- `0002`: InputMethod.
- `0003`: primo port EGL 6.7.
- `0004`: repaint/Pipe/clipboard `FileDescriptor`. Il range hunk era errato e GNU patch applicava solo repaint. Ora `git apply --no-index --check` + assert verificano repaint, endpoint Pipe e FileDescriptor.
- `0005`: `AnlandOutput → BackendOutput`, `OutputModeline`, ownership `unref`, `testPresentation`/`present`. Nessun DPMS.

Lo script applica 0004/0005 atomicamente e verifica il tree. Rendere anche 0001–0003 fail-fast prima del risultato finale.

## Milestone corrente

**Milestone 9.2 — port KWin Anland/API 6.7.5.** Il tree patched è riproducibile con:

```sh
ANLAND_KWIN_SOURCE=/tmp/archdroid-kwin-anland-source \
ARCHDROID_KWIN_PREPARE_ONLY=1 ./scripts/build-kwin-android.sh
```

`anland_output.cpp.o` ha compilato sul device. Primo gate: `anland_egl_backend.cpp.o`, con `Output::transformChanged`, repaint, `FormatModifierMap` e ownership EGL `RenderDevice`.

`RenderDevice` possiede `DrmDevice`+`EglDisplay`; accetta un device nullo, ma verificare rigorosamente che EGL/no-DRM non richieda o dereferenzi DRM. Non creare stub/fake DRM. Se DRM risulta obbligatorio, fermarsi come stop condition architetturale.

Il livello storico iniziale era **A**; lo stato verificato corrente è riportato
nel checkpoint runtime seguente.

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

## Prossimo prompt/milestone

Ripresa consigliata: verificare ADB, avviare separatamente daemon e KWin
privato come nel checkpoint C, poi costruire/installare il consumer Android
tecnico compatibile Anland. Il primo criterio successivo è `SCREEN_INFO`
Android → daemon → KWin; non dichiarare D/E sulla sola presenza del socket.

## Ultimo prompt ricevuto (verbatim)

> Salva un file di MEMORY.md, deve contenere testo OTTIMIZZATO PER LA RIPRESA DI CONTESTO DELLE AI
>
> Questo file deve contenere:
> - storia del progetto
> - le istruzioni a cui attenersi (no push git, attendere sempre istruzioni anche dopo aver letto la MEMORY, leggere i requisiti etc...)
> - la milestone corrente
> - l ultimo prompt che ti ho dato
> - l istruzione di aggiornare il MEMORY ogni volta che si fa un passo in piu
> - il prossimo prompt da dare a quale milestone corrispondera
