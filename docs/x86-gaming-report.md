# x86, GPU e Steam su ArchDroid

Ricerca del 22 dicembre 2026. Tablet: HONOR ROD2-W09, Snapdragon 8s Gen 3 (SM8635), Adreno 735, circa 11 GiB di RAM, Android 16, niente root.

**Nulla di quanto descritto qui è stato provato sul tablet**, tranne dove è scritto. Le misure altrui sono indicate come tali.

## In breve

1. **"Rosetta" per programmi Linux x86: box64**, come opzione facoltativa dell'app. Si compila dal sorgente ufficiale, come già facciamo con Turnip.
2. **Per Steam non serve box64.** Valve pubblica un client Steam ARM64 e Proton 11 ARM64, che ha già dentro il traduttore FEX.
3. **Il progetto da seguire è [DroidDeck](https://github.com/Droid-Deck/DroidDeck)**: stessa architettura della nostra (PRoot, Turnip, KWin annidato), codice aperto GPL-3.0. "DeckDroid" ne è una copia da evitare (vedi sotto).
4. **Il driver GPU è già recente.** I margini maggiori sono altrove: KWin compone ancora con la CPU e PRoot rallenta gli accessi ai file.
5. **Primo passo consigliato:** installare DroidDeck accanto ad ArchDroid e provare 2 o 3 giochi. Mostra cosa può dare questo tablet prima di scrivere codice.

## 1. Traduttori x86

| | box64 | FEX | QEMU user |
|---|---|---|---|
| Ultima versione | 0.4.4 (2 ago 2026) | 2612.1 (11 dic 2026) | 11.1.4 |
| Nei repo Arch Linux ARM | no (solo AUR) | no | sì |
| Librerie | usa molte di quelle ARM già installate | richiede un sistema x86 a parte (Ubuntu 24.04: circa 525 MB, 1,5 GB estratto) | richiede un sistema x86 |
| Programmi a 32 bit | sì, con Box32, ancora in maturazione | sì | sì |
| Velocità | buona | buona | bassa, senza accelerazione grafica diretta |
| Uso ideale | singoli programmi e giochi Linux | Steam e Proton | ultima risorsa |

Non ho trovato confronti affidabili del 2026 tra box64 e FEX nei giochi su Snapdragon. Scelgo in base all'integrazione, non a una differenza di velocità dimostrata.

**Limiti comuni**
- Senza root non si può registrare il formato x86 nel kernel (`binfmt_misc`): i programmi si avviano con `box64 programma`, o con un collegamento creato da noi.
- FEX sotto PRoot richiede modifiche: DroidDeck ne mantiene decine, alcune proprio per PRoot e per lo spazio di indirizzi ridotto dei kernel Android.

### Come metterlo nell'app

Una casella **"Compatibilità x86 (box64)"** nell'installer, disattivata in partenza, e la stessa voce nel pannello per aggiungerlo dopo.

- Script `x86-setup.sh` sul modello di `gpu-setup.sh`: scarica il sorgente di una versione fissata, controlla lo SHA-256, compila sul tablet, installa in `/usr/local`.
- Un errore non blocca l'installazione del desktop.
- Rispetta la regola del progetto: nessun PC, solo fonti ufficiali.

## 2. Steam

| Tipo di gioco | Percorso | Serve altro? |
|---|---|---|
| Windows | client Steam ARM64 + Proton 11 ARM64 | no, FEX è dentro Proton |
| Linux x86 | client Steam x86 sotto FEX | sì, FEX e il sistema x86 |
| Online con anti-cheat | spesso non funziona | vedi rischi |

- Valve **distribuisce ma non supporta** ufficialmente il client ARM64 su questi dispositivi: può cambiare o sparire.
- Steam si aspetta i container di Linux (`bwrap`), impossibili in un'app Android. DroidDeck li aggira con script documentati.
- Il nostro KWin annidato è un ostacolo per Vulkan nelle finestre X11: DroidDeck usa `MESA_VK_WSI_DEBUG=sw`, **come facciamo già noi**, ma costa copie in memoria. Per giocare avvia invece una sessione separata con `gamescope`, presente nei repo Arch Linux ARM (3.17.3).

## 3. Dove si guadagna in prestazioni

In ordine di priorità. L'ordine è una mia valutazione.

### A. KWin sulla GPU
Oggi KWin usa la CPU, con un core al 99% nelle nostre misure. DroidDeck fa girare **la stessa versione, 6.8.4**, su OpenGL tramite Zink e Turnip.

Cosa serve:
- la loro patch `0002-select-explicit-nested-render-node`, che indica a KWin il dispositivo KGSL;
- `archdroid-display` capace di accettare buffer della GPU, oggi accetta solo memoria normale;
- presentazione su Android con `AHardwareBuffer`, quindi codice nativo nell'APK, che oggi non ne ha.

Avvertenze: loro disattivano il contesto Gallium a thread perché KWin andava in crash, e tengono ferma Mesa alla 26.2.4 perché la 26.2.5 dava crash in Zink su un loro dispositivo. Noi abbiamo la 26.3.2: da provare.

È il lavoro più grande, ma migliora tutto il desktop.

### B. PRoot più veloce
Ogni accesso a un file passa da PRoot. Misure di DroidDeck, su Snapdragon 8 Elite Gen 5:

| Operazione | PRoot Termux | Patch DroidDeck | Patch + fast path |
|---|---|---|---|
| `stat` | 41,7 µs | 25,3 µs | 0,6 µs |
| apertura e chiusura file | 40,4 µs | 25,3 µs | 0,9 µs |
| `ioctl` (comandi alla GPU) | 30,5 µs | 0,2–0,4 µs | 0,2–0,4 µs |

Il "fast path" è una libreria che risponde alle richieste comuni senza passare da PRoot. Aiuterebbe avvio dei programmi, caricamenti, `npm`, Git e compilazioni. La riga `ioctl` conta per i giochi, perché ogni invio di lavoro alla GPU è un `ioctl`.

Le loro misure usano un PRoot precedente al nostro (5.1.107.105): prima di adottarle va misurato il nostro, con `diagnostics/proot-syscall-cost.c`, già pronto.

Costo: dovremmo compilare PRoot invece di usare quello di Termux.

### C. Impostazioni di Turnip
- `TU_DEBUG=sysmem`: predefinito nei giochi di DroidDeck. Da confrontare gioco per gioco, su Adreno 735 può anche peggiorare.
- Mesa in sviluppo (27.0) attiva `tu_enable_ssbo_emulation` per alcuni giochi su Adreno 7xx, contro la geometria mancante. Arriverà con gli aggiornamenti.
- I pacchetti Turnip in formato `.zip` (Banners-Turnip, Peanuts) sono **per app Android, non per il nostro Arch**. Si possono riprendere singole patch, non i file pronti.

### D. DXVK e cache degli shader
Utile solo a Steam funzionante. La patch `gplasync` riduce gli scatti, ma è sconsigliata nei giochi con anti-cheat.

### E. Impostazione di Android, gratis
Android può chiudere i processi in eccesso di un'app, e Steam ne crea molti. DroidDeck chiede di attivare **Disattiva limitazioni processi secondari** nelle Opzioni sviluppatore. Può essere utile anche ad ArchDroid.

## 4. Cosa aspettarsi

- L'Adreno 735 rientra nei requisiti di DroidDeck (Adreno 730 o superiore).
- Non ho trovato misure di fps affidabili di DroidDeck su questo chip.
- Stima mia: realistici indie, 2D e giochi 3D meno recenti; i titoli AAA recenti sono improbabili o molto ridotti. La RAM, condivisa con Android, sarà un limite.

## 5. Rischi

- **DeckDroid:** il repository `deckdroidapp/Deckdroip` ha 0 stelle, nessuna licenza e nessun aggiornamento dal 4 ottobre. Non ho prove che sia dannoso, ma non c'è motivo di affidargli l'account Steam.
- **Siti simili:** il README di DroidDeck indica come ufficiali solo `droid-deck.dev` e le release su GitHub. Gli altri domini simili non lo sono.
- **Anti-cheat:** il client ARM64 non esegue VAC, quindi i server protetti rifiutano la connessione. DroidDeck ha modifiche che emulano ciò che Easy Anti-Cheat controlla: **non le porterei in ArchDroid**, per il rischio di ban.
- **Licenza:** ArchDroid non ha un file di licenza. Se includiamo codice di DroidDeck e distribuiamo l'APK, l'app dovrà rispettare la GPL-3.0. Da decidere prima di copiare codice.

## 6. Piano proposto

| Fase | Lavoro | Risultato |
|---|---|---|
| 0 | Provare DroidDeck sul tablet (circa 4,5 GB liberi, più i giochi) | sapere cosa rende l'hardware |
| 1 | Casella box64 nell'app | programmi Linux x86 |
| 2 | Misurare PRoot, poi patch e fast path | tutto Arch più reattivo |
| 3 | KWin sulla GPU | desktop fluido, CPU libera |
| 4 | Casella Steam: client ARM64, Proton 11, sessione `gamescope` | giochi Windows |
| 5 | FEX con client x86, solo se serve | giochi Linux x86 |

La fase 4 dipende in buona parte dalla 3: senza presentazione via GPU, i giochi perderebbero molto nelle copie.

**Decisione aperta:** se nella fase 0 DroidDeck soddisfa già per i giochi, conviene usarlo per Steam e concentrare ArchDroid sul desktop (fasi 1–3).

## Nota sull'hostname

L'opzione di PRoot aggiunta oggi per l'hostname (`-k`) nelle versioni vecchie rallentava molte chiamate di sistema. Ho controllato il sorgente: la nostra 5.1.107.105 include la correzione. Resta un effetto minore: disattiva la lettura rapida dell'orologio (vDSO), che alcuni giochi usano spesso. Da misurare con lo stesso programma della fase 2.

## Fonti

- DroidDeck: [repository](https://github.com/Droid-Deck/DroidDeck), [prestazioni di PRoot](https://github.com/Droid-Deck/DroidDeck/blob/HEAD/docs/development/proot-performance.md), [client Steam ARM64](https://github.com/Droid-Deck/DroidDeck/blob/HEAD/docs/development/arm64-steam-client.md), [client x86-64](https://github.com/Droid-Deck/DroidDeck/blob/HEAD/docs/development/x86-64-steam-client.md), [desktop KDE](https://github.com/Droid-Deck/DroidDeck/blob/HEAD/tools/desktop-kde/README.md), [Steam in KDE](https://github.com/Droid-Deck/DroidDeck/blob/HEAD/docs/testing/steam-in-kde.md), [anti-cheat](https://github.com/Droid-Deck/DroidDeck/blob/HEAD/docs/development/anti-cheat.md)
- Copia "DeckDroid": [deckdroidapp/Deckdroip](https://github.com/deckdroidapp/Deckdroip)
- Traduttori: [box64](https://github.com/ptitSeb/box64/releases), [box64 0.4.2, SteamRT3 e Proton 11](https://www.phoronix.com/news/Box64-0.4.2-Released), [FEX](https://github.com/FEX-Emu/FEX/releases)
- Steam ARM64: [Interfacing Linux](https://interfacinglinux.com/2026/09/20/steams-unofficially-official-arm-client-for-linux/), [supporto Valve](https://mixed-news.com/en/steam-arm64-client-16k-page-kernel-valve-not-supported-13745/), [Proton 11 e FEX](https://tech.yahoo.com/gaming/articles/steam-shown-running-nintendo-switch-111351016.html)
- Turnip: [Banners-Turnip](https://github.com/The412Banner/Banners-Turnip/releases), [Peanuts Native](https://github.com/Alliance-Sky/turnip-peanuts-native)
- PRoot: [kompat.c in 5.1.107.105](https://github.com/termux/proot/blob/v5.1.107.105/src/extension/kompat/kompat.c)
