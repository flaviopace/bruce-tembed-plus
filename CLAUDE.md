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

## Installare sulla scheda
Porta: macOS `/dev/cu.usbmodem*`, Linux `/dev/ttyACM*`, Windows `COMx`. Usare i tre file separati:
il `.bin` unico scritto da 0x0 azzera anche la NVS. Così configurazione e segnali salvati restano.
```sh
cd .pio/build/lilygo-t-embed-cc1101
esptool --port PORTA write-flash 0x0 bootloader.bin 0x8000 partitions.bin 0x10000 firmware.bin
```
La scheda si riavvia da sola. Se non compare via USB: tenere premuta la manopola mentre la si collega.
Test: `python tools/board_test.py PORTA` (richiede `pyserial`; riceve soltanto).

## Hardware
ESP32-S3, 16 MB flash, 8 MB PSRAM, ST7789 320x170, CC1101, PN532, **nRF24L01 integrato** (CS 44, CE 43:
quei pin non sono liberi). Niente GPS, LoRa, FM, Ethernet: esclusi con `FORK_SLIM` in
`boards/lilygo-t-embed-cc1101/lilygo-t-embed-cc1101.ini`. La partizione app è di 0x470000 byte: controllare lo spazio.

## Cosa cambia rispetto a Bruce
- `src/core/display.cpp`, `utils.cpp`: "Main Menu" in ogni sottomenu (`requestHome()`), chiude tutti i livelli.
- `src/main.cpp`: logo e versione; timeout del log USB a 1 ms (prima bloccava la UI con cavo collegato e nessuno che legge).
- `src/core/menu_items/RFMenu.cpp`: RF primo menu, con `Analyze` e `More`.
- `src/modules/rf/rf_finder.*`: Frequency Finder e `rf_hop()`.
- `src/modules/rf/rf_scan.*`: stato leggibile, ripresa automatica, scheda del segnale (FIXED/ROLLING).

## Trappole
- Il CC1101 si ricalibra solo passando da IDLE a RX: per cambiare frequenza in ricezione usare `rf_hop()`, non `setMHZ()`.
- `RfRxSession::begin(false)` risintonizza sulla frequenza salvata: se la radio è già pronta passare `true`.
- `settings rfModule|rfFreq|rfScanRange|rfFxdFreq` via seriale **senza valore li azzera**. Per leggerli:
  `cat /brucePins.conf`. Valori giusti: 1, 433.92, 3, 0.
- I menu Config non pubblicano la lista sulla seriale: `options` mostra quella precedente.

## Prossimi passi
- "I miei telecomandi": segnali salvati con un nome, inviati con un clic.
- Avviso prima di uscire da Scan/copy con segnali non salvati.
- Monitor 433/868: registro di chi trasmette e quando.
- Misurare l'effetto della ricalibrazione a ogni salto e, se confermato, segnalarlo a Bruce.
