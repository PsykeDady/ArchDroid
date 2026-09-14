# Milestone 5 — diagnostica GPU (nota storica)

Il risultato definitivo e corrente della milestone è documentato in
[gpu-progress.md](gpu-progress.md): KGSL è accessibile, ma l'ICD Turnip non
enumera un physical device Vulkan nel guest PRoot. Zink e KWin GPU non sono
stati tentati; Plasma resta su QPainter software.

Le informazioni sottostanti descrivono la ricognizione precedente
all'installazione isolata di `vulkan-freedreno` e non rappresentano più lo
stato dell'ICD Vulkan del guest.

Il 13 settembre 2026 il renderer del guest Arch è stato identificato con
`glxinfo -B` ed `eglinfo -B`. Il comando ripetibile dal PC è:

```sh
./scripts/gpu-doctor.sh
```

Richiede il display già avviato con `arch-gui-start`. Salva ogni probe e il
relativo exit code in `artifacts/gpu/`. Non modifica i driver o il launcher.

| Probe | Risultato |
| --- | --- |
| GLX con policy software del launcher | llvmpipe LLVM 22.1.8, Accelerated: no, exit 0 |
| GLX con selezione predefinita del guest | stesso llvmpipe, exit 0 |
| EGL X11, surfaceless e device | renderer llvmpipe, Mesa 26.2.2 |
| EGL esplorazione di tutte le piattaforme | exit 2: piattaforme non disponibili; XDG_RUNTIME_DIR non impostata per Wayland |
| Vulkan Android | Adreno 735, driver Qualcomm; enumerazione riuscita |
| Vulkan guest | vulkaninfo non installato, exit 127; nessun renderer Vulkan guest certificato |
| Device DRM del guest | accesso negato; inventario exit 2 conservato |

La policy `LIBGL_ALWAYS_SOFTWARE=true GALLIUM_DRIVER=llvmpipe` vale per
il baseline del launcher. Il probe separato senza queste variabili conferma
che la selezione attuale resta software. `direct rendering: Yes` non significa
accelerazione GPU. EGL restituisce informazioni utili per le piattaforme
supportate anche quando il probe complessivo fallisce su altre piattaforme.

Le evidenze sono in `docs/evidence/milestone5/`. Il criterio dei requisiti
(determinare il renderer e distinguere hardware/software con strumenti
appropriati quando disponibili) è soddisfatto: OpenGL Linux è software.
Non è stata ottenuta né dichiarata accelerazione hardware del guest.
L'enumerazione Vulkan Android non prova compatibilità del driver Android
con i programmi glibc del guest. Non sono stati installati Turnip/Zink/VirGL.

Riferimenti primari: [variabili Mesa](https://docs.mesa3d.org/envvars.html)
e [EGL Mesa](https://docs.mesa3d.org/egl.html).
