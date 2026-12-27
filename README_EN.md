# OpenITK-S3

> 🇩🇪 **[Deutsche Version verfügbar (README.md)](README.md)**

**OpenITK-S3** is a standalone, portable open-source ITC device built around an **ESP32-S3 2.8" IPS Touch Display** (Board SKU: `ES3C28P`). The system detects subtle vibrations using an analog 3-axis accelerometer (GY-61 / ADXL335), selects a word from a flash-stored word list via a fast byte-offset index, and plays back the corresponding voice file through the onboard ES8311 audio codec.

## Features
- **Fast Word Lookup:** LittleFS byte-offset indexing for instant random access across thousands of words (`/words.txt`).
- **Dual Voices:** Random playback of male (`/audio/m/`) and female (`/audio/f/`) MP3 voice files stored on the MicroSD card.
- **Touch UI (320×240 Landscape):**
  - Top status bar with color-coded battery level indicator.
  - Real-time audio waveform visualization (including simulated background noise floor when idle).
  - Word history displaying the last 3 triggered words (tapping the main word replays its voice file).
  - Touch controls for sensor sensitivity (`SENS -/+`) and speaker volume (`VOL -/+`).
- **Persistent Settings:** Automatically saves sensitivity and volume preferences in NVS flash (`Preferences`).
- **Deep Sleep:** Holding the top status bar for 1.5 seconds puts the device into deep sleep; tapping the screen wakes it up again.

---

## Bill of Materials (BOM)

| Component | Specification / Model |
| :--- | :--- |
| **Mainboard** | ESP32-S3 2.8" IPS TFT Capacitive Touch (`ES3C28P`, 16MB Flash, 8MB PSRAM) |
| **Sensor** | GY-61 (ADXL335 analog 3-axis accelerometer) |
| **Battery** | 3.7V LiPo battery (e.g., 3000 mAh, JST connector) |
| **Storage** | MicroSD card (formatted as FAT32) |
| **Enclosure** | 3D-printed case: [ES3C28P Development Board Case on MakerWorld](https://makerworld.com/de/models/2970212-es3c28p-development-board-case#profileId-3330872) |
| **Wiring** | Hookup wire / Dupont connectors for the external sensor |

---

## 3D Printed Enclosure

A custom-fitted enclosure designed specifically for the `ES3C28P` board is available on MakerWorld:
* **[ES3C28P Development Board Case (MakerWorld)](https://makerworld.com/de/models/2970212-es3c28p-development-board-case#profileId-3330872)**

*(Note: Depending on the dimensions of your 3000 mAh LiPo battery and where you mount the GY-61 sensor, you may want to secure the sensor to the inner back shell using double-sided tape.)*

---

## Pinout & Wiring

### Onboard Pin Mapping (`ES3C28P`)

| Subsystem | Signal | ESP32-S3 GPIO | Notes |
| :--- | :--- | :--- | :--- |
| **Display (ILI9341)** | CS / DC | `GPIO 10` / `GPIO 46` | HSPI Port |
| | MOSI / SCLK / MISO | `GPIO 11` / `GPIO 12` / `GPIO 13` | `RST = -1` |
| | Backlight (BL) | `GPIO 45` | `HIGH` = On |
| **Audio (ES8311)** | I2C SDA / SCL | `GPIO 16` / `GPIO 15` | Address `0x18` |
| | MCLK / BCLK / LRCK / DOUT | `GPIO 4` / `5` / `7` / `8` | I2S Interface |
| | Amplifier Enable | `GPIO 1` | `LOW` = Active |
| **Touch (FT6336U)** | I2C SDA / SCL | `GPIO 16` / `GPIO 15` | Address `0x38` |
| | INT / RST | `GPIO 17` / `GPIO 18` | Wakeup Pin (`GPIO 17`) |
| **MicroSD (SPI)** | SCLK / MOSI / MISO / CS | `GPIO 38` / `40` / `39` / `47` | FSPI Bus |
| **Battery Monitor** | ADC Battery | `GPIO 9` | Voltage divider factor 2 |

### External Sensor (GY-61 / ADXL335)

| GY-61 Pin | ESP32-S3 Pin | Function |
| :--- | :--- | :--- |
| **VCC** | `3.3V` | Power supply |
| **GND** | `GND` | Ground |
| **X_OUT** | `GPIO 2` | Analog X-axis |
| **Y_OUT** | `GPIO 3` | Analog Y-axis |
| *(Z_OUT)* | *(unconnected)* | Not used |

---

## Setup & Installation

### 1. Generate Audio Files for the MicroSD Card
1. Create a Python virtual environment and install `edge-tts`:
   ```bash
   python3 -m venv .venv
   source .venv/bin/activate   # On Windows: .venv\Scripts\activate
   pip install edge-tts
   ```
2. Customize the word list in `data/words.txt` if desired (one word per line, UTF-8 encoded).
3. Run the generator script *(note: change the voice IDs in `scripts/generate_audio.py` to e.g. `en-US-GuyNeural` and `en-US-JennyNeural` if you use an English word list)*:
   ```bash
   cd scripts
   python generate_audio.py
   ```
4. Copy the generated `sd_card/audio` folder to the root directory of your FAT32-formatted MicroSD card (`E:\audio\...`).

### 2. Flash Firmware & Word List to the ESP32-S3

#### Option A: Flash Pre-Built Binaries (No Compiling Required)
Under **[GitHub Releases](../../releases)**, you will find both the all-in-one full-flash image (**`OpenITK-S3-full-flash.bin`**) and individual binary files for targeted updates. Flash them via a browser-based tool (such as [ESP Web Flasher](https://esp.huhn.me/) in Chrome/Edge) or using `esptool`:

| File | Flash Address (Offset) | Purpose |
| :--- | :--- | :--- |
| **`OpenITK-S3-full-flash.bin`** | `0x0` | **Full Image (Initial Setup):** Includes bootloader, partition table, firmware, and default word list (`LittleFS`). |
| **`firmware.bin`** | `0x10000` | **Firmware Update:** Updates the application only — preserves your custom word list and saved `SENS`/`VOL` settings. |
| **`littlefs.bin`** | `0xc90000` | **Word List:** Updates only the LittleFS filesystem partition (`/words.txt`). |
| **`bootloader.bin`** | `0x0` | Bootloader (only needed when flashing individual partitions manually). |
| **`partitions.bin`** | `0x8000` | Partition table (`default_16MB.csv`, only needed for manual individual flashing). |

**Example for initial full installation via CLI (`esptool`):**
```bash
esptool.py --chip esp32s3 --baud 460800 write_flash 0x0 OpenITK-S3-full-flash.bin
```

**Example for a firmware-only update without losing settings or custom words:**
```bash
esptool.py --chip esp32s3 --baud 460800 write_flash 0x10000 firmware.bin
```

#### Option B: Build from Source with VS Code & PlatformIO
1. Open the project folder in **VS Code** with the **PlatformIO** extension installed.
2. Connect your ESP32-S3 board via USB-C.
3. First, upload the word list to LittleFS flash memory:
   - *PlatformIO Sidebar -> Project Tasks -> es3c28p -> Platform -> **Upload Filesystem Image***
4. Next, build and flash the firmware:
   - *PlatformIO Sidebar -> Project Tasks -> es3c28p -> General -> **Upload***

## License
This project is licensed under the **MIT License** – see [LICENSE](LICENSE) for details.
