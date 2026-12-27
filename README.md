# OpenITK-S3

> 🇬🇧 **[English Version available here (README_EN.md)](README_EN.md)**

**OpenITK-S3** ist eine eigenständige, tragbare Open-Source-ITK-Box auf Basis eines **ESP32-S3 2.8" IPS Touch-Displays** (Board-SKU: `ES3C28P`). Das System wertet feinste Erschütterungen über einen analogen 3-Achsen-Beschleunigungssensor (GY-61 / ADXL335) aus, wählt daraufhin per Byte-Offset-Index ein Wort aus einer im Flash gespeicherten Wortliste und gibt die passende Sprachdatei über den integrierten ES8311-Audiocodec aus.

## Features
- **Schneller Wort-Zugriff:** LittleFS Byte-Offset-Indexierung für verzögerungsfreie Auswahl aus tausenden Wörtern (`/words.txt`).
- **Zwei Stimmen:** Zufällige Wiedergabe männlicher (`/audio/m/`) und weiblicher (`/audio/f/`) MP3-Sprachdateien von der MicroSD-Karte.
- **Touch-UI (320×240 Querformat):**
  - Statuszeile mit farbiger Batterie-Füllstandsanzeige.
  - Live-Audio-Wellenform (inklusive Grundrauschen im Ruhezustand).
  - Wort-Historie der letzten 3 ausgelösten Begriffe (Antippen des Hauptworts wiederholt die Sprachausgabe).
  - Touch-Buttons für Sensor-Empfindlichkeit (`SENS -/+`) und Lautstärke (`VOL -/+`).
- **Dauerhafte Einstellungen:** Speicherung von Sensitivität und Lautstärke im NVS-Flash (`Preferences`).
- **Deep Sleep:** 1,5 Sekunden langes Gedrückthalten der oberen Statuszeile versetzt das Gerät in den Tiefschlaf; ein Antippen des Displays weckt es wieder auf.

---

## Stückliste (BOM)

| Komponente | Spezifikation / Modell |
| :--- | :--- |
| **Mainboard** | ESP32-S3 2.8" IPS TFT Capacitive Touch (`ES3C28P`, 16MB Flash, 8MB PSRAM) |
| **Sensor** | GY-61 (ADXL335 analoger Beschleunigungssensor) |
| **Akku** | 3,7V LiPo Akku (z. B. 3000 mAh, JST-Anschluss) |
| **Speicherkarte** | MicroSD-Karte (FAT32 formatiert) |
| **Gehäuse** | 3D-gedrucktes Case: [ES3C28P Development Board Case auf MakerWorld](https://makerworld.com/de/models/2970212-es3c28p-development-board-case#profileId-3330872) |
| **Kabel** | Litze / Dupont-Stecker für den externen Sensor |

---

## 3D-Gehäuse

Ein passendes, exakt auf das `ES3C28P`-Board zugeschnittenes Gehäuse findest du auf MakerWorld:
* **[ES3C28P Development Board Case (MakerWorld)](https://makerworld.com/de/models/2970212-es3c28p-development-board-case#profileId-3330872)**

*(Hinweis: Je nach Größe des verwendeten 3000-mAh-Akkus und der Platzierung des GY-61-Sensors empfiehlt sich gegebenenfalls eine doppelseitige Klebebefestigung im Inneren der Rückschale.)*

---

## Pinout & Verdrahtung

### Interne Board-Belegung (`ES3C28P`)

| Subsystem | Signal | ESP32-S3 GPIO | Hinweis |
| :--- | :--- | :--- | :--- |
| **Display (ILI9341)** | CS / DC | `GPIO 10` / `GPIO 46` | HSPI Port |
| | MOSI / SCLK / MISO | `GPIO 11` / `GPIO 12` / `GPIO 13` | `RST = -1` |
| | Backlight (BL) | `GPIO 45` | `HIGH` = Ein |
| **Audio (ES8311)** | I2C SDA / SCL | `GPIO 16` / `GPIO 15` | Adresse `0x18` |
| | MCLK / BCLK / LRCK / DOUT | `GPIO 4` / `5` / `7` / `8` | I2S Interface |
| | Endstufe Enable | `GPIO 1` | `LOW` = Aktiv |
| **Touch (FT6336U)** | I2C SDA / SCL | `GPIO 16` / `GPIO 15` | Adresse `0x38` |
| | INT / RST | `GPIO 17` / `GPIO 18` | Wakeup-Pin (`GPIO 17`) |
| **MicroSD (SPI)** | SCLK / MOSI / MISO / CS | `GPIO 38` / `40` / `39` / `47` | FSPI Bus |
| **Akku-Messung** | ADC Batterie | `GPIO 9` | Spannungsteiler Faktor 2 |

### Externer Sensor (GY-61 / ADXL335)

| GY-61 Pin | ESP32-S3 Pin | Funktion |
| :--- | :--- | :--- |
| **VCC** | `3.3V` | Spannungsversorgung |
| **GND** | `GND` | Masse |
| **X_OUT** | `GPIO 2` | Analoge X-Achse |
| **Y_OUT** | `GPIO 3` | Analoge Y-Achse |
| *(Z_OUT)* | *(unbelegt)* | Nicht verwendet |

---

## Installation & Einrichtung

### 1. Audiodateien für die MicroSD-Karte generieren
1. Erstelle eine virtuelle Python-Umgebung und installiere `edge-tts`:
   ```bash
   python3 -m venv .venv
   source .venv/bin/activate   # Unter Windows: .venv\Scripts\activate
   pip install edge-tts
   ```
2. Passe bei Bedarf die Wortliste in `data/words.txt` an (ein Wort pro Zeile, UTF-8).
3. Starte das Generator-Skript:
   ```bash
   cd scripts
   python generate_audio.py
   ```
4. Kopiere den erzeugten Ordner `sd_card/audio` in das Hauptverzeichnis deiner FAT32-formatierten MicroSD-Karte (`E:\audio\...`).

### 2. Firmware & Wortliste auf den ESP32-S3 flashen

#### Option A: Fertige Binärdateien flashen (ohne Kompilieren)
Unter den **[GitHub Releases](../../releases)** stehen sowohl das Komplett-Image (**`OpenITK-S3-full-flash.bin`**) als auch die einzelnen Binärdateien für gezielte Updates bereit. Du kannst sie bequem im Browser (z. B. über den [ESP Web Flasher](https://esp.huhn.me/) in Chrome/Edge) oder per `esptool` flashen:

| Datei | Flash-Adresse (Offset) | Verwendungszweck |
| :--- | :--- | :--- |
| **`OpenITK-S3-full-flash.bin`** | `0x0` | **Komplett-Image (Erstinstallation):** Enthält Bootloader, Partitionen, Firmware und Standard-Wortliste (`LittleFS`). |
| **`firmware.bin`** | `0x10000` | **Firmware-Update:** Aktualisiert nur das Programm – deine eigene Wortliste und gespeicherten `SENS`/`VOL`-Einstellungen bleiben erhalten. |
| **`littlefs.bin`** | `0xc90000` | **Wortliste:** Aktualisiert ausschließlich den LittleFS-Speicher (`/words.txt`). |
| **`bootloader.bin`** | `0x0` | Bootloader (nur bei manueller Einzelflash-Installation nötig). |
| **`partitions.bin`** | `0x8000` | Partitionstabelle (`default_16MB.csv`, nur bei Einzelflash nötig). |

**Beispiel für Erstinstallation per Kommandozeile (`esptool`):**
```bash
esptool.py --chip esp32s3 --baud 460800 write_flash 0x0 OpenITK-S3-full-flash.bin
```

**Beispiel für reines Firmware-Update ohne Datenverlust:**
```bash
esptool.py --chip esp32s3 --baud 460800 write_flash 0x10000 firmware.bin
```

#### Option B: Selbst kompilieren mit VS Code & PlatformIO
1. Öffne das Projekt in **VS Code** mit der **PlatformIO**-Erweiterung.
2. Verbinde das ESP32-S3-Board per USB-C.
3. Lade zuerst die Wortliste in den LittleFS-Speicher hoch:
   - *PlatformIO Sidebar -> Project Tasks -> es3c28p -> Platform -> **Upload Filesystem Image***
4. Kompiliere und flashe anschließend die Firmware:
   - *PlatformIO Sidebar -> Project Tasks -> es3c28p -> General -> **Upload***

## Lizenz
Dieses Projekt steht unter der **MIT-Lizenz** – siehe [LICENSE](LICENSE) für Details.
