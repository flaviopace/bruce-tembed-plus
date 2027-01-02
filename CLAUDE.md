# Bruce T-Embed Plus

Fork personale di [Bruce](https://github.com/BruceDevices/firmware) (base: release 1.17) per la
**LilyGO T-Embed CC1101 Plus**, centrato sul Sub-GHz. Ramo di lavoro: `main`. Rispondere in italiano.

## Regole di lavoro
- Dopo ogni modifica: build, installazione sulla scheda, test. **Se i test passano, commit e push senza chiedere.**
- Non pubblicare una funzione radio finché non è stata provata con un segnale vero.
- Il repo è **pubblico**: mai inserire codici di telecomandi, file `.sub` personali, password o dati di casa.
- Il Jammer resta nel menu RF. La scansione resta su **tutte** le frequenze, con priorità a 433.92 e 868.35 MHz.
- Versione in `include/fork_version.h`, da aumentare a ogni rilascio.

## Preparare un nuovo PC
```sh
git clone --recurse-submodules https://github.com/flaviopace/bruce-tembed-plus.git
cd bruce-tembed-plus
git remote add upstream https://github.com/BruceDevices/firmware.git
pipx install platformio && pipx install esptool
pio run -e lilygo-t-embed-cc1101      # la prima volta ~10 min, poi 2-4
```

### Windows
Smart App Control blocca `lto-wrapper.exe`: tutto compila, poi il link fallisce con "could not run lto-wrapper".
Non disattivarlo: compilare senza LTO e ottimizzando le dimensioni (la prima volta ~15 min).
```powershell
$env:PLATFORMIO_BUILD_FLAGS = '-fno-lto -Os'
pio run -e lilygo-t-embed-cc1101
```
- Con il solo `-fno-lto` il firmware non entra nella partizione. Con `-Os` la 0.5.0 lascia circa 430 KB liberi.
- Installare PlatformIO in un ambiente suo, **non** in `~/.platformio/penv`: quello lo gestisce la piattaforma.
- `git` deve essere nel PATH. Se il PC va in sospensione la build si ferma e riprende al risveglio.

## Installare sulla scheda
Porta: macOS `/dev/cu.usbmodem*`, Linux `/dev/ttyACM*`, Windows `COMx`. Usare i tre file separati:
il `.bin` unico scritto da 0x0 azzera anche la NVS. Così configurazione e segnali salvati restano.
**Prima controllare che `firmware.bin` non superi 0x470000 byte**: oltre c'è LittleFS, con i segnali salvati.
```sh
cd .pio/build/lilygo-t-embed-cc1101
esptool --port PORTA write-flash 0x0 bootloader.bin 0x8000 partitions.bin 0x10000 firmware.bin
```
La scheda si riavvia da sola: le catture non salvate vanno perse. Se non compare via USB: tenere premuta la
manopola mentre la si collega.
Test: `python tools/board_test.py PORTA` (richiede `pyserial`; riceve soltanto).

## Hardware
ESP32-S3, 16 MB flash, 8 MB PSRAM, ST7789 320x170, CC1101, PN532, **nRF24L01 integrato** (CS 44, CE 43:
quei pin non sono liberi). La partizione app è di 0x470000 byte: controllare lo spazio.

Funzioni escluse con `FORK_SLIM` e `build_src_filter` in `boards/lilygo-t-embed-cc1101/lilygo-t-embed-cc1101.ini`
(il codice resta, si possono rimettere):
- hardware assente: GPS, LoRa, FM, Ethernet;
- per fare spazio, dalla 0.5.0: Wire Tools, Clock, SSH, Brucegotchi, script JavaScript (`DISABLE_INTERPRETER`),
  lettore musicale. Restano Telnet, i bip e i file WAV, che servono a `playTone()`.

## Cosa cambia rispetto a Bruce
- `src/core/display.cpp`, `utils.cpp`: "Main Menu" in ogni sottomenu (`requestHome()`), chiude tutti i livelli.
  Se la manopola gira mentre la si preme, la pressione viene scartata: non parte una voce diversa da quella vista.
- `src/main.cpp`: logo e versione; timeout del log USB a 1 ms (prima bloccava la UI con cavo collegato e nessuno che legge).
- `src/core/menu_items/RFMenu.cpp`: RF primo menu, con `My Remotes`, `Analyze` e `More`.
- `src/modules/rf/rf_remotes.*`: **My Remotes**, i `.sub` di `/BruceRF` inviati con un clic (20 ripetizioni per i codici
  fissi). `Edit` rinomina ed elimina. Per i rolling code chiede conferma.
- `src/modules/rf/rf_quick.*`: salti veloci (circa 0,4 ms invece di 3), usati solo da Frequency Finder. La calibrazione di ogni
  passo si fa una volta e si riscrive a ogni visita; `refreshNext()` ne rifà una a ogni giro, per seguire la temperatura.
  Con i registri normali il livello è falso (circa -75 dovunque) per 2 ms dopo ogni salto: serve `AGCCTRL2` = 0x80 (non
  `AGCCTRL0`), e allora è vero dopo 0,2 ms. Prima di usare `rf_hop()` altrove chiamare `release()`, dopo `initRfModule()` `lost()`.
  Una lettura che non si ripete entro circa 80 ms è un lampo (`flash: ignored`), non un telecomando.
  `noisy_places` (rf_finder.cpp): a 400 MHz il rumore viene probabilmente dalla scheda (di più con il WiFi acceso); a 758-821 e
  925-960 dai ripetitori dei cellulari. Lì vale solo un segnale da -55 dBm in su.
  Ogni giro parte da un passo a caso: con visite regolari `Fast` andava a tempo con le pause di un telecomando e lo perdeva.
  Soglia iniziale: -70 per `Fast` e `Low` (`FINDER_THRESHOLD`), -67 per le altre ricerche e Scan/copy.
  Radio, schermo e SD usano lo stesso bus SPI. Il driver del CC1101 si selezionava prima di avere il bus e chiudeva la
  transazione di un altro task: bastava `settings` dalla seriale con il Finder aperto per riavviare la scheda
  (`xTaskPriorityDisinherit`). Corretto in `patch_library_conflicts.py`. Una volta la banda bassa ha dato letture finte a -17
  dBm, molto probabilmente per lo stesso motivo.
  `isStale()` le riconosce e `restart()` riavvia la radio, senza scrivere né mandare niente.
- `src/modules/rf/rf_finder.*`: Frequency Finder e `rf_hop()`. `Search` = `Fast` (predefinito: 280-348, 387-464
  e 863-870 MHz senza buchi), `All MHz` (anche il resto di 779-928, cellulari compresi) o `Common` (solo le predefinite).
  `Low` (solo 280-348 MHz, soglia
  -70 perché lì il rumore è più basso) non sente 433,92. Un giro: `Fast` circa 0,11 s, `Low` 0,06 s (misurati sul prototipo). `Fast` salta 390,4-395 MHz (`is_antenna_band()`): lì si sentono solo le antenne
  fisse dei servizi di emergenza (TETRA), che bloccherebbero la ricerca. 390,00 resta, per i telecomandi americani.
  Accanto alla frequenza i dBm: dal vivo mentre il segnale c'è, poi il valore più forte, che resta sullo schermo.
  Un segnale acceso da più di 8 s non è un telecomando: viene messo da parte (`FixedSignals`) finché non tace, così anche
  `All MHz` e `Common` continuano a cercare vicino ai ripetitori dei cellulari (779-821 e 925-928 MHz, larghi vari MHz).
  Un `*` accanto alla lettura = possibile armonica: a metà o a un terzo c'è una portante (`harmonic_of()`), mostrata sotto
  e nello storico. Scan/copy invece passa da solo alla fondamentale.
  L'ultima lettura è il punto di partenza di Scan/copy e Record RAW (`rf_hunt_start_from()`), che poi cercano anche altrove;
  una lettura tra 390,4 e 395 non conta.
  Da `Capture on ...`, nel menu di Frequency Finder, si aprono invece fissi su quella.
  `RfHunter` è la ricerca di un trasmettitore usata sia da Scan/copy sia da Record RAW: le frequenze si cambiano lì.
- `src/modules/rf/rf_scan.*`: stato leggibile, ripresa automatica, scheda del segnale (FIXED/ROLLING), nome al
  salvataggio, conferma prima di Replay. La scansione copre anche gli spazi tra le frequenze predefinite:
  provata con un telecomando vero fuori elenco.
- `src/modules/rf/rf_alert.*`: quando Frequency Finder o Scan/copy trovano qualcosa si accendono LED e schermo per 10 s.
  Lo schermo si rispegne solo se prima era spento o attenuato. Colore e luminosità sono quelli dei menu Config: non fissarli
  nel codice. `LED Config > LED Mode` = `Signals only` (predefinito: LED spenti anche nei menu, senza anteprima), `Always on`
  o `Off`.
- `src/modules/rf/rf_history.*`: `RF > History`, cosa hanno trovato Frequency Finder e Scan/copy e a che ora. Due soli file,
  `/BruceRF/history_last.txt` e `history_prev.txt`, al massimo 200 righe l'uno: il più vecchio si cancella solo quando una
  nuova sessione trova qualcosa. Un segnale che si ripete è una riga sola finché non tace per 10 minuti
  (`HISTORY_BREAK_MS`), anche se se ne alternano altri. La scheda non ha un orologio a batteria: all'accensione riprende
  l'ultima ora salvata e l'ora è segnata con `~` finché non si collega al WiFi o la si imposta (`clock_estimated`).
- `src/core/wifi/wifi_auto.*`: `WiFi > Auto Connect` (predefinito spento): dal menu principale cerca le reti salvate ogni 5 s
  (ogni minuto a schermo spento) e si collega, per esempio all'hotspot del telefono; così prende anche l'ora. Tra un controllo e
  l'altro il WiFi è spento, per la batteria. Mai dentro gli strumenti: `wifiAutoStop()` chiude il controllo prima di aprirli.
  `Turn Off WiFi` lo mette in pausa fino al prossimo collegamento a mano o al riavvio.
- `src/core/wifi/telegram.*`: `RF > Config > Telegram` (predefinito spento): un messaggio per ogni riga nuova di `RF > History`
  per ogni Record RAW riuscito e per ogni `.sub` salvato: frequenza, segnale, tipo di telecomando, nome del file, mai i codici.
  Anche a ogni collegamento WiFi, senza il nome della rete. Lo invia un task in sottofondo; senza WiFi aspetta (10 messaggi al massimo).
  Chiave del bot e chat stanno solo nella configurazione della scheda: le scrive `tools/telegram_setup.py`, via USB.
  Il messaggio dice anche dove si stava cercando (`Range:` `Fast`, `Low`, `All MHz`, `Common`, la banda scelta o `Fixed frequency`).
  Se il telefono condivide la posizione in tempo reale nella chat del bot, ogni messaggio finisce con posizione, età, errore
  stimato e link alla mappa (`getUpdates`, solo dalla chat configurata). La posizione non va mai salvata né stampata sulla seriale.
  Se non è condivisa (`live_period` assente o scaduto) lo ricorda a ogni collegamento WiFi e una volta quando la condivisione finisce.
- `src/modules/rf/record.cpp`: Record RAW cerca sulle stesse frequenze di Scan/copy, le misura e non salva più quella
  trovata come fissa. Usa lo stesso ricevitore (`RfRxSession`). ESC durante la ricerca e `Main Menu` escono davvero.
- `src/modules/rf/protocols/rf_codec.cpp`: il TE salvato è misurato sui bit, non sulla pausa tra due trame.

## Trappole
- Il BQ25896 spegne la scheda solo a batteria: con l'USB collegato `Power Off` manda in deep sleep (0.5.10). Prima non
  succedeva nulla e la batteria restava scollegata. In deep sleep la porta USB sparisce: si risveglia col tasto laterale.
- Il CC1101 si ricalibra solo passando da IDLE a RX: per cambiare frequenza in ricezione usare `rf_hop()`, non `setMHZ()`.
- `setMHZ()` sotto 280 o sopra 928 MHz si sintonizza su 433.92 senza avvisare sullo schermo.
- L'elenco `subghz_frequency_list` ha dei buchi: con il filtro da 650 kHz ogni frequenza copre circa ±0,33 MHz.
- Ogni cambio di banda commuta l'antenna e costa 10 ms, il doppio di un salto: `RfHunter` percorre una banda alla volta.
  Un giro dura circa 1 s misurato (1,6 s sulla 0.5.3); alternando le bande a ogni salto erano circa 5 s stimati. `board_test.py` lo controlla.
- Un telecomando a 1 m può arrivare a soli -72 dBm, con il rumore sotto -78: Record RAW prende da -74 in su. Frequency
  Finder e Scan/copy partono da -67 compreso (`RF_HUNT_THRESHOLD`, scelto da prove vere: un telecomando a mezzo metro a -67, il
  rumore intorno a 400 MHz fino a -68) e si cambia da `Threshold`.
- Un segnale sentito con il filtro largo non basta per agganciare: `rf_measure_near()` controlla che resti con quello
  stretto. Nella banda alta si sentono le armoniche dei telecomandi più bassi: `hunt_fundamental()` cerca la fondamentale.
- La ricerca (`hunt_bands`) copre 280-348 MHz senza buchi, 387-468 solo sulle frequenze predefinite e 863-870 senza buchi.
  Niente 779 e 906-928 MHz: non si usano in Italia e ci sono i cellulari. Scelta della 0.5.4, compilata su Windows e
  mai pubblicata: nella 0.5.5 è ricostruita dal firmware letto dalla scheda.
- TE ricavato dalla pausa: può essere sbagliato del 15%, perché il rapporto pausa/bit cambia da un telecomando all'altro.
- `RfRxSession::begin(false)` e `setup_rf_rx(false)` risintonizzano sulla frequenza salvata: se la radio è già pronta
  passare `true`.
- Una cattura RMT va chiusa dopo una pausa più lunga di quella tra due trame (30 ms, come `RfRxSession`). Con 12 ms
  Record RAW perdeva l'inizio di quasi ogni trama: tra una cattura e l'altra il ricevitore non è armato.
- `settings rfModule|rfFreq|rfScanRange|rfFxdFreq` via seriale **senza valore li azzera**. Per leggerli:
  `cat /brucePins.conf`. Valori giusti: 1, 433.92, 3, 0.
- I menu Config non pubblicano la lista sulla seriale: `options` mostra quella precedente. Il titolo invece è giusto: prima di
  installare guardare quello, per non interrompere chi sta usando la scheda.
- In My Remotes ogni voce **trasmette**: via seriale leggere solo l'elenco e uscire con `nav esc`.
- `rf rx <freq> -raw` via seriale ha mandato in crash la scheda (assert `xTaskPriorityDisinherit`).
- Fino alla 0.5.0 `cat`, `md5` e `crc32` via seriale su file oltre 4 KB (le catture RAW) bloccavano la console finché
  non si premeva un tasto sulla scheda. Dalla 0.5.1 leggono a blocchi (`readFileInBlocks()`). `readSmallFile()` ha
  ancora quel limite e quell'avviso: non usarla nei comandi seriali.
- Via seriale ogni comando diverso da `nav` e `option` torna al menu: chiude la schermata aperta, e con Scan/copy le
  catture non salvate vanno perse.

## Confermato sul campo
- L'invio da My Remotes funziona su ricevitori veri, sia con i file RAW sia con quelli a codice: il nuovo TE è confermato.

## Da confermare
- `hunt_fundamental()` con un telecomando vero.

## Prossimi passi
- Avviso prima di uscire da Scan/copy con segnali non salvati.
- Monitor 433/868: registro di chi trasmette e quando.
- Misurare l'effetto della ricalibrazione a ogni salto e, se confermato, segnalarlo a Bruce.
- Segnalare a Bruce la misura del TE (confermata su ricevitori veri).
