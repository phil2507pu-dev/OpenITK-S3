#include <Arduino.h>
#include <Wire.h>
#include <SPI.h>
#include <FS.h>
#include <SD.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <TFT_eSPI.h>
#include <ESP_I2S.h>
#include <AudioFileSourceSD.h>
#include <AudioGeneratorMP3.h>
#include <AudioOutput.h>

// ==========================================
// 1. PIN-DEFINITIONEN (ES3C28P & GY-61)
// ==========================================
// I2C Bus (ES8311 Audio & FT6336U Touch)
#define I2C_SDA       16
#define I2C_SCL       15
#define ES8311_ADDR   0x18
#define FT6336_ADDR   0x38

// Touch Pins
#define CTP_INT       17
#define CTP_RST       18

// Audio I2S & Endstufe
#define AUDIO_EN_PIN  1     // LOW = Endstufe AN, HIGH = AUS
#define I2S_MCLK      4
#define I2S_BCLK      5
#define I2S_DOUT      8     // DAC Output zum Lautsprecher
#define I2S_LRCK      7

// MicroSD-Slot (exakte Pins laut ES3C28P-Schaltplan)
#define SD_SCLK       38
#define SD_MOSI       40
#define SD_MISO       39
#define SD_CS         47

// Batterie-ADC (interner 1:1 Spannungsteiler)
#define PIN_BAT_ADC   9

// Externer GY-61 Beschleunigungssensor (nur ADC1!)
#define PIN_GY61_X    2
#define PIN_GY61_Y    3

// ==========================================
// 2. PARAMETER & EINSTELLUNGEN
// ==========================================
int triggerThreshold = 115;
uint8_t audioVolume = 0xD0;
const unsigned long COOLDOWN_MS = 3000;
const unsigned long BAT_UPDATE_MS = 10000;
const unsigned long NOISE_UPDATE_MS = 90;  // Takt für Grundrauschen im Standby
const unsigned long POWEROFF_HOLD_MS = 1500;
const char* WORD_FILE = "/words.txt";

// ==========================================
// 3. GLOBALE OBJEKTE & VORWÄRTSDEKLARATIONEN
// ==========================================
TFT_eSPI tft = TFT_eSPI();
Preferences prefs;
I2SClass i2s;
SPIClass sdSPI(FSPI);

uint32_t* lineOffsets = nullptr;
uint32_t totalWords = 0;
bool sdAvailable = false;

int baseX = 0, baseY = 0;
unsigned long lastTriggerTime = 0;
unsigned long lastTouchTime = 0;
unsigned long lastBatCheck = 0;
unsigned long lastNoiseTime = 0;
unsigned long headerPressStart = 0;
int batteryPercent = 100;

String currentWord = "BEREIT / STANDBY";
uint32_t currentWordIndex = 0;
bool currentWordIsFemale = false;
bool isStandbyState = true;
String history[3] = {"---", "---", "---"};

void drawUI(const String& mainWord, bool isStandby = false);
void drawStatusBar();
void drawWaveform(int amplitude, bool isNoise = false);

// ==========================================
// 4. I2S-OUTPUT MIT LIVE-WELLENFORM
// ==========================================
class ES8311Output : public AudioOutput {
private:
    int32_t peakSample = 0;
    uint16_t sampleCounter = 0;

public:
    ES8311Output() {}
    virtual bool begin() override {
        peakSample = 0;
        sampleCounter = 0;
        return true;
    }
    virtual bool SetRate(int hz) override {
        i2s.end();
        i2s.setPins(I2S_BCLK, I2S_LRCK, I2S_DOUT, -1, I2S_MCLK);
        return i2s.begin(I2S_MODE_STD, hz, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH);
    }
    virtual bool ConsumeSample(int16_t sample[2]) override {
        int16_t stereo[2] = { sample[0], sample[1] };
        size_t written = i2s.write((uint8_t*)stereo, sizeof(stereo));

        int32_t absVal = abs((int32_t)sample[0]);
        if (absVal > peakSample) peakSample = absVal;

        sampleCounter++;
        if (sampleCounter >= 650) {
            int amp = map(constrain(peakSample, 0, 20000), 0, 20000, 15, 100);
            drawWaveform(amp, false);
            peakSample = 0;
            sampleCounter = 0;
        }
        return (written == sizeof(stereo));
    }
    virtual bool stop() override {
        peakSample = 0;
        sampleCounter = 0;
        drawWaveform(15, true); // Direkt zurück ins sanfte Grundrauschen
        return true;
    }
};

ES8311Output *out = nullptr;
AudioGeneratorMP3 *mp3 = nullptr;
AudioFileSourceSD *fileSD = nullptr;

// ==========================================
// 5. EINSTELLUNGEN & AKKU
// ==========================================
void loadSettings() {
    prefs.begin("openitk", true);
    triggerThreshold = prefs.getInt("sens", 115);
    audioVolume = prefs.getUChar("vol", 0xD0);
    prefs.end();
}

void saveSettings() {
    prefs.begin("openitk", false);
    prefs.putInt("sens", triggerThreshold);
    prefs.putUChar("vol", audioVolume);
    prefs.end();
}

int readBatteryPercent() {
    long mvSum = 0;
    for (int i = 0; i < 8; i++) {
        mvSum += analogReadMilliVolts(PIN_BAT_ADC);
        delay(2);
    }
    int batMv = (mvSum / 8) * 2;
    int pct = map(batMv, 3250, 4150, 0, 100);
    return constrain(pct, 0, 100);
}

// ==========================================
// 6. ES8311 AUDIO, SD-KARTE & TOUCH
// ==========================================
void es8311_write_reg(uint8_t reg, uint8_t val) {
    Wire.beginTransmission(ES8311_ADDR);
    Wire.write(reg);
    Wire.write(val);
    Wire.endTransmission();
}

void setAudioVolume(uint8_t vol) {
    audioVolume = vol;
    es8311_write_reg(0x32, audioVolume);
}

void initHardware() {
    pinMode(CTP_RST, OUTPUT);
    pinMode(CTP_INT, INPUT_PULLUP);
    digitalWrite(CTP_RST, LOW);
    delay(10);
    digitalWrite(CTP_RST, HIGH);
    delay(50);

    pinMode(AUDIO_EN_PIN, OUTPUT);
    digitalWrite(AUDIO_EN_PIN, LOW);

    i2s.setPins(I2S_BCLK, I2S_LRCK, I2S_DOUT, -1, I2S_MCLK);
    i2s.begin(I2S_MODE_STD, 24000, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH);

    Wire.begin(I2C_SDA, I2C_SCL);
    delay(30);

    es8311_write_reg(0x00, 0x1F);
    delay(20);
    es8311_write_reg(0x00, 0x00);
    es8311_write_reg(0x00, 0x80);
    es8311_write_reg(0x01, 0x3F);
    es8311_write_reg(0x02, 0x00);
    es8311_write_reg(0x03, 0x10);
    es8311_write_reg(0x04, 0x10);
    es8311_write_reg(0x05, 0x00);
    es8311_write_reg(0x06, 0x03);
    es8311_write_reg(0x07, 0x00);
    es8311_write_reg(0x08, 0xFF);
    es8311_write_reg(0x09, 0x0C);
    es8311_write_reg(0x0A, 0x0C);
    es8311_write_reg(0x0D, 0x01);
    es8311_write_reg(0x0E, 0x02);
    es8311_write_reg(0x12, 0x00);
    es8311_write_reg(0x13, 0x10);
    es8311_write_reg(0x14, 0x1A);
    es8311_write_reg(0x31, 0x00);
    es8311_write_reg(0x37, 0x08);
    setAudioVolume(audioVolume);

    pinMode(SD_CS, OUTPUT);
    digitalWrite(SD_CS, HIGH);
    sdSPI.begin(SD_SCLK, SD_MISO, SD_MOSI, SD_CS);

    if (SD.begin(SD_CS, sdSPI, 10000000)) {
        sdAvailable = true;
        Serial.println("MicroSD erfolgreich gemountet!");
    } else {
        sdAvailable = false;
        Serial.println("WARNUNG: Keine MicroSD-Karte gefunden!");
    }
}

void playAudioFile(const char* path) {
    if (!sdAvailable || !out || !mp3) return;
    if (!SD.exists(path)) {
        Serial.printf("Audiodatei fehlt: %s\n", path);
        return;
    }

    if (mp3->isRunning()) mp3->stop();
    if (fileSD) {
        delete fileSD;
        fileSD = nullptr;
    }

    fileSD = new AudioFileSourceSD(path);
    mp3->begin(fileSD, out);

    while (mp3->isRunning()) {
        if (!mp3->loop()) {
            mp3->stop();
        }
    }
}

void speakWordByIndex(uint32_t idx, bool female) {
    char path[36];
    snprintf(path, sizeof(path), "/audio/%c/%05u.mp3", female ? 'f' : 'm', idx);

    if (!SD.exists(path)) {
        snprintf(path, sizeof(path), "/audio/%c/%05u.mp3", female ? 'm' : 'f', idx);
    }
    playAudioFile(path);
}

bool getTouchPoint(int &tx, int &ty) {
    Wire.beginTransmission(FT6336_ADDR);
    Wire.write(0x02);
    if (Wire.endTransmission(false) != 0) return false;

    Wire.requestFrom((uint8_t)FT6336_ADDR, (uint8_t)5);
    if (Wire.available() < 5) return false;

    uint8_t touches = Wire.read() & 0x0F;
    uint8_t xh = Wire.read();
    uint8_t xl = Wire.read();
    uint8_t yh = Wire.read();
    uint8_t yl = Wire.read();

    if (touches == 0 || touches > 2) return false;

    int rawX = ((xh & 0x0F) << 8) | xl;
    int rawY = ((yh & 0x0F) << 8) | yl;

    tx = rawY;
    ty = 240 - rawX;
    return true;
}

// ==========================================
// 7. DEEP SLEEP
// ==========================================
void enterDeepSleep() {
    drawUI("AUSSCHALTEN...", true);
    delay(700);

    int tx, ty;
    while (getTouchPoint(tx, ty)) delay(50);
    delay(200);

    digitalWrite(AUDIO_EN_PIN, HIGH);
    es8311_write_reg(0x00, 0x1F);

    digitalWrite(45, LOW);
    tft.writecommand(0x10);

    pinMode(CTP_INT, INPUT_PULLUP);
    esp_sleep_enable_ext0_wakeup((gpio_num_t)CTP_INT, 0);
    esp_deep_sleep_start();
}

// ==========================================
// 8. SENSOR & WORTDATENBANK
// ==========================================
int readOversampled(uint8_t pin) {
    long sum = 0;
    for (int i = 0; i < 4; i++) {
        sum += analogRead(pin);
        delayMicroseconds(80);
    }
    return sum / 4;
}

void calibrateSensor() {
    long sumX = 0, sumY = 0;
    for (int i = 0; i < 50; i++) {
        sumX += readOversampled(PIN_GY61_X);
        sumY += readOversampled(PIN_GY61_Y);
        delay(10);
    }
    baseX = sumX / 50;
    baseY = sumY / 50;
}

bool indexWordDatabase() {
    if (!LittleFS.begin(true)) return false;
    File file = LittleFS.open(WORD_FILE, "r");
    if (!file) return false;

    uint32_t count = 0;
    while (file.available()) {
        if (file.read() == '\n') count++;
    }
    count++;

    lineOffsets = (uint32_t*)malloc(count * sizeof(uint32_t));
    if (!lineOffsets) return false;

    file.seek(0);
    uint32_t idx = 0;
    lineOffsets[idx++] = 0;

    while (file.available() && idx < count) {
        if (file.read() == '\n') {
            uint32_t pos = file.position();
            if (pos < file.size()) lineOffsets[idx++] = pos;
        }
    }
    totalWords = idx;
    file.close();
    return true;
}

String getRandomWord(uint32_t &outIndex) {
    if (totalWords == 0) return "KEINE DATEN";
    outIndex = esp_random() % totalWords;

    File file = LittleFS.open(WORD_FILE, "r");
    if (!file) return "FEHLER";

    file.seek(lineOffsets[outIndex]);
    String word = file.readStringUntil('\n');
    file.close();
    word.trim();
    return word;
}

// ==========================================
// 9. UI, BATTERIE-ICON, WELLENFORM & TOUCH
// ==========================================
void drawBatteryIcon(int x, int y, int percent) {
    int w = 24;
    int h = 12;

    uint16_t fillColor = TFT_GREEN;
    if (percent <= 20) {
        fillColor = TFT_RED;
    } else if (percent <= 50) {
        fillColor = TFT_ORANGE;
    }

    tft.drawRect(x, y, w, h, TFT_LIGHTGREY);
    tft.fillRect(x + w, y + 3, 2, h - 6, TFT_LIGHTGREY);

    tft.fillRect(x + 2, y + 2, w - 4, h - 4, TFT_BLACK);
    int fillWidth = map(constrain(percent, 0, 100), 0, 100, 0, w - 4);
    if (fillWidth > 0) {
        tft.fillRect(x + 2, y + 2, fillWidth, h - 4, fillColor);
    }
}

void drawStatusBar() {
    tft.fillRect(0, 0, 320, 26, TFT_BLACK);
    tft.setFreeFont(&FreeSans9pt7b);

    tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
    tft.setTextDatum(TL_DATUM);
    tft.drawString("OPENITK-S3", 6, 4);

    drawBatteryIcon(286, 6, batteryPercent);

    int volPct = map(audioVolume, 0x80, 0xFF, 10, 100);
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
    String settingsStr = "S:" + String(triggerThreshold) + " V:" + String(volPct) + "%";
    tft.drawString(settingsStr, 278, 4);

    tft.drawFastHLine(6, 26, 308, TFT_DARKGREY);
}

void drawWaveform(int amplitude, bool isNoise) {
    const int numBars = 15;
    const int centerX = 160;
    const int centerY = 101;
    const int barSpacing = 12;

    // Wellenform-Streifen (y = 85..117, 32px hoch) flackerfrei löschen
    tft.fillRect(68, 85, 184, 32, TFT_BLACK);

    for (int i = 0; i < numBars; i++) {
        int distFromCenter = abs(i - numBars / 2);
        float envelope = 1.0f - (distFromCenter * 0.10f);
        if (envelope < 0.25f) envelope = 0.25f;

        int barHalfH = 1;
        uint16_t color = TFT_DARKGREY;

        if (isNoise) {
            // Subtiles Grundrauschen (1 bis 3 px hoch) im Ruhezustand
            barHalfH = random(1, 4);
            color = isStandbyState ? 0x03EF : 0x03E0; // Gedimmtes Cyan / Dunkelgrün
        } else {
            // Kräftiger, verdoppelter Ausschlag beim Sprechen (bis zu ±15 px = 30 px gesamt)
            int mod = random(65, 118);
            barHalfH = (int)((amplitude * envelope * mod) / 680.0f);
            barHalfH = constrain(barHalfH, 2, 15);
            color = isStandbyState ? TFT_CYAN : TFT_GREEN;
        }

        int x = centerX + (i - numBars / 2) * barSpacing;
        tft.fillRect(x - 2, centerY - barHalfH, 4, barHalfH * 2, color);
    }
}

void drawTouchButtons() {
    int y = 206;
    int h = 30;
    tft.setFreeFont(&FreeSans9pt7b);
    tft.setTextDatum(MC_DATUM);

    const char* labels[4] = {"SENS -", "SENS +", "VOL -", "VOL +"};
    for (int i = 0; i < 4; i++) {
        int x = 6 + (i * 78);
        int w = 74;
        tft.fillRoundRect(x, y, w, h, 5, 0x18E3);
        tft.drawRoundRect(x, y, w, h, 5, TFT_DARKGREY);
        tft.setTextColor(TFT_LIGHTGREY, 0x18E3);
        tft.drawString(labels[i], x + w / 2, y + h / 2 - 1);
    }
}

void drawUI(const String& mainWord, bool isStandby) {
    currentWord = mainWord;
    isStandbyState = isStandby;

    tft.fillScreen(TFT_BLACK);
    drawStatusBar();

    // Hauptwort weiter nach oben gerückt (y = 58)
    tft.setTextDatum(MC_DATUM);
    if (isStandby) {
        tft.setTextColor(TFT_CYAN, TFT_BLACK);
        tft.setFreeFont(&FreeSans12pt7b);
        tft.drawString(mainWord, 160, 58);
    } else {
        tft.setTextColor(TFT_GREEN, TFT_BLACK);
        if (mainWord.length() > 12) {
            tft.setFreeFont(&FreeSans12pt7b);
        } else {
            tft.setFreeFont(&FreeSansBold18pt7b);
        }
        tft.drawString(mainWord, 160, 58);
    }

    // Wellenform mit Grundrauschen bei y = 101 zeichnen
    drawWaveform(15, true);

    // Trennlinie & Historie (3 Wörter)
    tft.drawFastHLine(20, 123, 280, TFT_DARKGREY);
    tft.setFreeFont(&FreeSans9pt7b);
    tft.setTextDatum(TC_DATUM);
    for (int i = 0; i < 3; i++) {
        uint16_t color = (i == 0) ? TFT_LIGHTGREY : TFT_DARKGREY;
        tft.setTextColor(color, TFT_BLACK);
        tft.drawString(history[i], 160, 131 + (i * 22));
    }

    drawTouchButtons();
}

void handleTouch() {
    int tx, ty;
    if (!getTouchPoint(tx, ty)) {
        if (headerPressStart != 0) {
            headerPressStart = 0;
            drawStatusBar();
        }
        return;
    }

    if (tx < 140 && ty < 35) {
        if (headerPressStart == 0) {
            headerPressStart = millis();
        } else {
            unsigned long held = millis() - headerPressStart;
            int barWidth = map(constrain(held, 0, POWEROFF_HOLD_MS), 0, POWEROFF_HOLD_MS, 0, 115);
            tft.fillRect(6, 24, barWidth, 3, TFT_RED);
            if (held >= POWEROFF_HOLD_MS) enterDeepSleep();
        }
        return;
    }

    if (headerPressStart != 0) {
        headerPressStart = 0;
        drawStatusBar();
    }

    if (millis() - lastTouchTime < 250) return;
    lastTouchTime = millis();

    if (ty >= 200) {
        if (tx < 82) {
            triggerThreshold = max(50, triggerThreshold - 10);
        } else if (tx < 160) {
            triggerThreshold = min(300, triggerThreshold + 10);
        } else if (tx < 238) {
            uint8_t newVol = (audioVolume > 0x90) ? (audioVolume - 0x10) : 0x80;
            setAudioVolume(newVol);
        } else {
            uint8_t newVol = (audioVolume < 0xEF) ? (audioVolume + 0x10) : 0xFF;
            setAudioVolume(newVol);
        }
        saveSettings();
        drawStatusBar();
    } else if (ty >= 35 && ty <= 118 && !isStandbyState) {
        speakWordByIndex(currentWordIndex, currentWordIsFemale);
    }
}

// ==========================================
// 10. SETUP & LOOP
// ==========================================
void setup() {
    Serial.begin(115200);
    delay(400);

    loadSettings();

    pinMode(45, OUTPUT);
    digitalWrite(45, HIGH);

    analogReadResolution(12);
    analogSetAttenuation(ADC_11db);
    batteryPercent = readBatteryPercent();

    tft.init();
    tft.setRotation(1);
    drawUI("INITIALISIERE...", true);

    initHardware();
    out = new ES8311Output();
    mp3 = new AudioGeneratorMP3();

    if (!indexWordDatabase()) {
        drawUI("LITTLEFS FEHLER", true);
        while (true) delay(1000);
    }

    if (!sdAvailable) {
        drawUI("KEINE SD-KARTE!", true);
        delay(2000);
    } else {
        playAudioFile("/audio/bereit.mp3");
    }

    drawUI("KALIBRIERE GY-61...", true);
    calibrateSensor();

    drawUI("BEREIT / STANDBY", true);
}

void loop() {
    handleTouch();

    // Grundrauschen der Wellenform im Ruhezustand sanft animieren
    if (millis() - lastNoiseTime > NOISE_UPDATE_MS) {
        lastNoiseTime = millis();
        drawWaveform(15, true);
    }

    if (millis() - lastBatCheck > BAT_UPDATE_MS) {
        lastBatCheck = millis();
        int newPct = readBatteryPercent();
        if (newPct != batteryPercent) {
            batteryPercent = newPct;
            drawStatusBar();
        }
    }

    int curX = readOversampled(PIN_GY61_X);
    int curY = readOversampled(PIN_GY61_Y);

    int deltaX = abs(curX - baseX);
    int deltaY = abs(curY - baseY);
    int maxDelta = max(deltaX, deltaY);

    if (maxDelta > triggerThreshold && (millis() - lastTriggerTime > COOLDOWN_MS)) {
        lastTriggerTime = millis();

        uint32_t wordIdx = 0;
        String newWord = getRandomWord(wordIdx);
        bool useFemale = (esp_random() % 2 == 1);

        currentWordIndex = wordIdx;
        currentWordIsFemale = useFemale;

        Serial.printf("Trigger (dX:%d dY:%d) -> [%s %05u] %s\n",
                      deltaX, deltaY, useFemale ? "F" : "M", wordIdx, newWord.c_str());

        drawUI(newWord, false);
        speakWordByIndex(wordIdx, useFemale);

        history[2] = history[1];
        history[1] = history[0];
        history[0] = newWord;
    }

    delay(15);
}
