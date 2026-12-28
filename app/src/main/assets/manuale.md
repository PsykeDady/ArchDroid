# Manuale di ArchDroid

Le domande più comuni. I comandi si scrivono in Konsole (dentro Plasma) o nel Terminale dell'app. Per copiarli, tieni premuto sul testo.

## VS Code, Chromium o un'app simile non si apre

Browser come Chromium e programmi basati su Electron (VS Code, Discord e molti altri) si isolano con una "sandbox" che su Android senza root non può funzionare: si chiudono appena partono, spesso senza spiegare perché.

ArchDroid la disattiva già per Firefox, Chromium, VS Code e in generale per le app Electron. Se hai appena aggiornato ArchDroid, esci da Plasma e rientra.

Se un altro programma di questo tipo non si apre, provalo così, mettendo il suo nome al posto di `programma`:

```
programma --no-sandbox
```

Se funziona, rendilo permanente: tasto destro sulla voce nel menu, Modifica applicazione, e aggiungi `--no-sandbox` agli argomenti.

Attenzione: senza sandbox una pagina web malevola ha meno barriere. Tieni aggiornati i browser ed evita siti di cui non ti fidi.

## Vedo l'errore "drmGetDevices2() has not found any devices"

È innocuo: il programma cerca la scheda grafica nel modo dei PC, che qui non esiste, e prosegue senza. Se non si apre, la causa è un'altra: di solito la sandbox, vedi sopra.

## Firefox si chiude senza dire nulla

Può essere un profilo rovinato da un crash. Apri la gestione profili e creane uno nuovo:

```
firefox -P
```

## "Exec format error", o un programma installato non parte

Forse è per PC (x86-64), mentre il tablet è ARM64 (aarch64). Controlla con:

```
file /percorso/del/programma
```

Cerca prima la versione ARM64 o aarch64. Se non c'è, installa box64 da Pannello di controllo, Programmi aggiuntivi, e avvialo così:

```
box64 /percorso/del/programma
```

Con AUR, controlla che il pacchetto supporti aarch64: alcuni installano comunque la versione per PC.

## Flatpak, Snap, Docker o systemctl non funzionano

È un limite di Android senza root: mancano i contenitori e systemd. Installa i programmi con pacman o da AUR.

## Come installo e aggiorno i programmi?

```
sudo pacman -Syu nome-pacchetto
```

Per aggiornare tutto:

```
sudo pacman -Syu
```

Evita `pacman -Sy` senza la `u`: può lasciare il sistema aggiornato a metà.

## Come cambio lingua?

Impostazioni di sistema, Regione e lingua, poi esci da Plasma e rientra. Se non scegli nulla, vale la lingua del tablet.

Alcuni programmi hanno la traduzione a parte. Per Firefox in italiano:

```
sudo pacman -S firefox-i18n-it
```

## Come cambio il nome del dispositivo?

Dalle Impostazioni di sistema non si può, perché serve systemd. Usa questo comando, poi esci da Plasma e rientra:

```
echo NuovoNome | sudo tee /etc/hostname
```

## Testi e finestre sono troppo piccoli o grandi

Pannello di controllo, Scala desktop.

## Come faccio clic destro e scorro con le dita?

Tocco con due dita: clic destro. Trascinamento con due dita: scorrimento. Dita che si allontanano o si avvicinano: zoom, nei programmi che lo prevedono.

## Come seleziono il testo con le dita?

Tieni premuto un dito finché il tablet vibra, poi trascina senza alzarlo: è come trascinare con il tasto sinistro del mouse. Se lo alzi senza muoverlo si apre il menu del clic destro.

## Come uso il touchpad sullo schermo?

Tocco con quattro dita sul desktop per aprirlo o chiuderlo, senza riavviare nulla; si chiude anche con la × in alto. Sta a destra in orizzontale e in basso in verticale. La dimensione si cambia in Pannello di controllo, Touchpad.
Un dito muove il puntatore, un tocco fa clic, due dita fanno clic destro o scorrono; allontanandole o avvicinandole si ingrandisce o rimpicciolisce, nei programmi che lo prevedono (negli altri: CTRL e scorrimento). Per trascinare: tocca e poi trascina subito, oppure tieni premuto il pulsante "sinistro" con un altro dito.

## Posso avere ESC, CTRL, STAMPA o il tastierino numerico sul touchpad?

Sì: Pannello di controllo, Touchpad, tasti aggiuntivi. STAMPA apre Spectacle per catturare lo schermo. Un tocco su CTRL o ALT vale per il tasto o clic successivo, un secondo tocco li blocca, un terzo li libera. Se il tastierino sposta il cursore invece di scrivere cifre, accendi Num Lock. La funzione attiva di ogni tasto è quella luminosa. Se i tasti sono troppo piccoli, aumenta la dimensione del touchpad.

## Se riavvio il tablet ritrovo i programmi aperti?

Sì: riapri ArchDroid e il desktop riparte da solo, con i programmi e le finestre di prima. Il lavoro non salvato si perde, e così comandi, compilazioni e download in corso. Se esci da Plasma o arresti tutto, invece, riparti dall'accesso. Si spegne in Pannello di controllo, Ripresa automatica.

## Perché da Plasma non posso cambiare rete Wi-Fi?

La rete la gestisce Android: Plasma ne mostra solo lo stato e il traffico, che è quello di tutto il tablet. Per cambiare rete usa le impostazioni di Android.

## Il desktop è lento

Controlla Pannello di controllo, Prestazioni e batteria: il risparmio energetico del tablet rallenta Linux.

## Microfono o fotocamera non funzionano

Serve il permesso di Android: Pannello di controllo, Audio e fotocamera.

## Posso giocare con Steam?

Il client ARM64 si installa da Programmi aggiuntivi, ma è sperimentale e Valve non lo supporta. Il primo avvio scarica ed estrae molti file: può durare più di 10 minuti. Non chiudere la finestrella "Updating Steam", altrimenti ricomincia da capo. I giochi per Windows passano da Proton, che Steam scarica da solo: il supporto è sperimentale, il primo avvio è lento e non tutti i giochi funzionano. Se una schermata "Premi per iniziare" non risponde al tocco, apri la tastiera con un tocco a tre dita e premi Invio. Se un gioco non parte, il log è in `~/.local/share/Steam/logs/archdroid-game.log`.

## Il desktop ha difetti grafici: posso disattivare la GPU?

Sì. Plasma usa la scheda grafica quando il tablet lo permette, altrimenti il processore. Per forzare il processore apri Konsole, scrivi il comando qui sotto, poi esci e rientra nel desktop:

`touch ~/.archdroid-no-gpu`

Per riattivare la GPU: `rm ~/.archdroid-no-gpu`

## Dove sono i miei file? Li perdo aggiornando?

Sono dentro lo spazio privato dell'app. Aggiornare ArchDroid li conserva.

Attenzione: disinstallare l'app, o cancellarne i dati dalle impostazioni di Android, elimina Arch e tutti i tuoi file. Prima copia altrove ciò che ti serve.

## Non trovo la risposta

Pannello di controllo, Stato del sistema mostra diagnostica e log. Se un programma non si apre, avvialo da Konsole: lì di solito compare l'errore.
