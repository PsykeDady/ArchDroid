# Correzione geometria Plasma / Termux:X11

Data della verifica: 14 settembre 2026. Questa modifica riguarda soltanto la
baseline software di Plasma; non modifica Mesa, Turnip, Zink o alcuna variabile
di accelerazione GPU.

## Causa

`tablet/plasma-session` avviava il backend X11 annidato di KWin con parametri
fissi `--width=1600 --height=1000`. Quella era quindi la dimensione dell'output
Wayland e della finestra annidata di KWin, pur avendo Termux:X11 una superficie
molto piu' grande. Il rapporto di aree e' 4.96 Mpx / 1.60 Mpx = 3.10: questo
spiega il desktop che appariva vicino a un quarto della superficie disponibile.

Non era un problema di DPI, di scala Qt o dell'Activity Android:

| Livello | Risultato misurato |
| --- | --- |
| pannello Android fisico | 1920x3000, 400 dpi (circa 290 dpi) |
| Activity Termux:X11 in landscape | 3000x1920, fullscreen, scala Android 1.0 |
| root X11 `:1` | 3000x1652, 96 dpi (`xdpyinfo`, `xrandr`) |
| backend X11 di KWin | finestra 3000x1652 a coordinate 0,0 |
| output KWin/Wayland `X11-0` | 3000x1652@60, scala 1 (`kscreen-doctor -o`) |
| output logico Wayland | 3000x1652 (`wayland-info`) |

I 268 pixel rimanenti dell'Activity sono occupati dalla barra dei tasti extra
di Termux:X11 e non fanno parte del root X11. Anche la barra di stato Android
resta esterna alla superficie del desktop. Sono quindi attesi nella cattura
Android e non sono un crop di Plasma.

L'ambiente del processo KWin conferma `DISPLAY=:1`,
`WAYLAND_DISPLAY=wayland-plasma`, `QT_QUICK_BACKEND=software` e non contiene
un fattore `QT_SCALE_FACTOR`, `QT_FONT_DPI` o auto-scaling imposto. KScreen
riporta scala 1.

## Correzione applicata

Il solo cambiamento funzionale e' la geometria passata a KWin:

```sh
kwin_wayland --x11-display=:1 --socket=wayland-plasma \
  --width=3000 --height=1652 --no-lockscreen
```

Il controller conserva `LIBGL_ALWAYS_SOFTWARE=true`, `GALLIUM_DRIVER=softpipe`
e `QT_QUICK_BACKEND=software`: il renderer della baseline resta QPainter/
software. La scelta 3000x1652 usa tutto l'output realmente offerto da
Termux:X11 nell'orientamento corrente, senza inventare una risoluzione o una
scala diversa.

## Verifica e riproducibilita'

`scripts/display-geometry-doctor.sh` raccoglie in
`artifacts/display-geometry/<timestamp>-<pid>/` (escluso dal repository):

```sh
./scripts/display-geometry-doctor.sh
```

La raccolta `20260914T205712Z-112608` ha prodotto tutte le sonde con exit 0.
La cattura Android completa `artifacts/display-geometry/input-after.png`
(3000x1920) mostra Plasma esteso a tutta la superficie 3000x1652; la barra del
pannello attraversa l'intera larghezza. La Konsole ha ricevuto un tocco e ha
eseguito `echo ARCHDROID_GEOMETRY_INPUT_OK`, confermando anche la mappatura
pointer/tastiera sul display corretto. `wayland-info` annuncia un seat con
pointer, keyboard e touch.

Il normale ciclo e' stato poi ripetuto:

```sh
arch-plasma-stop
arch-plasma-start
./scripts/plasma-doctor.sh
./scripts/display-geometry-doctor.sh
```

KWin e Plasma sono tornati attivi con backend `KWin::X11WindowedBackend`,
compositing QPainter e output 3000x1652 scala 1. `arch-plasma-start`,
`arch-plasma-stop` e `arch-plasma-status` restano invariati.

## Prestazioni e limite residuo

La nuova superficie comporta circa 3.10 volte i pixel del precedente output
1600x1000. La sessione resta avviabile e interattiva nel test svolto, ma non e'
un benchmark: con QPainter/softpipe questa geometria puo' rendere animazioni e
ridimensionamenti piu' pesanti. Non e' stata ridotta arbitrariamente perche'
la richiesta era prima di tutto correggere l'uso della superficie reale. Una
futura scelta di risoluzione logica inferiore dovra' essere misurata e dovra'
continuare a riempire l'Activity Android.
