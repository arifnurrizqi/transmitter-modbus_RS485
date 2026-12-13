#include <Arduino.h>
#include <Preferences.h>
#include <ModbusRTUSlave.h>
#include <Wire.h>
#include <Adafruit_MAX31865.h>
#include <hd44780.h>
#include <hd44780ioClass/hd44780_I2Cexp.h>

namespace {
constexpr int rtdCs = 5;
constexpr int rtdMosi = 23;
constexpr int rtdMiso = 19;
constexpr int rtdClock = 18;
constexpr int lcdSda = 21;
constexpr int lcdScl = 22;
constexpr int lcdColumns = 20;
constexpr int lcdRows = 4;
constexpr int modbusRx = 16;
constexpr int modbusTx = 17;
constexpr uint32_t modbusFormat = SERIAL_8N1;
constexpr unsigned long modbusTimeoutMs = 5000;
constexpr uint16_t invalidTemperature = 0x8000;
constexpr float nominalOhms = 100.0f;
constexpr float referenceOhms = 430.0f;
constexpr unsigned long sampleIntervalMs = 1000;
constexpr unsigned long buttonDebounceMs = 25;
constexpr unsigned long repeatDelayMs = 450;
constexpr unsigned long repeatIntervalMs = 100;
constexpr unsigned long baudRates[] = {9600, 19200};
constexpr const char *configurationLabels[] = {"modbus settings", "calibration", "device settings"};
constexpr const char *menuLabels[] = {"tag number", "slave ID", "baud rate"};
constexpr const char *calibrationLabels[] = {"call zero", "span 1", "span 2"};
constexpr const char *deviceLabels[] = {"Backlight LCD", "Reset Factory"};

enum class Key { Back, Up, Down, Ok };
enum class Screen { Main, DeviceInfo, Configuration, Modbus, Calibration, Device, Unavailable, Edit, Backlight, Confirm };

struct Button {
  Button(int gpio, Key action) : pin(gpio), key(action) {}

  int pin;
  Key key;
  int lastReading = HIGH;
  int stableState = HIGH;
  unsigned long changedAt = 0;
  unsigned long repeatAt = 0;
  unsigned long repeatWait = repeatDelayMs;
};

Button buttons[] = {
    {32, Key::Back}, {27, Key::Up}, {4, Key::Down}, {25, Key::Ok},
};

struct Settings {
  uint16_t tag;
  uint8_t slaveId;
  uint8_t baudIndex;
  uint8_t backlight;
  uint8_t reserved;
};
constexpr size_t legacySettingsSize = 4;
static_assert(offsetof(Settings, backlight) == legacySettingsSize && sizeof(Settings) == 6,
              "Unexpected NVS record layout");
constexpr char settingsKey[] = "settings-v2";
constexpr Settings defaultSettings{101, 1, 0, 1, 0};

Adafruit_MAX31865 rtd(rtdCs, rtdMosi, rtdMiso, rtdClock);
hd44780_I2Cexp lcd;
Preferences preferences;
ModbusRTUSlave modbus(Serial2);
// FC04 offsets: signed temperature x10, RTD status, MAX31865 fault, tag number.
uint16_t inputRegisters[] = {invalidTemperature, 3, 0, 101};
Settings settings = defaultSettings;
Settings draft = settings;
Screen screen = Screen::Main;
bool lcdReady = false;
bool backlightLit = false;
bool nvsReady = false;
bool saveFailed = false;
bool redraw = true;
int menuItem = 0;
int configurationItem = 0;
int tagDigit = 0;
float temperature = NAN;
uint8_t fault = 0;
bool sampled = false;
bool modbusOnline = false;
unsigned long lastModbusRequest = 0;

void startModbus() {
  const unsigned long baud = baudRates[settings.baudIndex];
  Serial2.end();
  Serial2.begin(baud, modbusFormat, modbusRx, modbusTx);
  modbus.begin(settings.slaveId, baud, modbusFormat);
  modbusOnline = false;
  Serial.printf("Modbus RTU: ID %u, %lu bps, 8N1\n",
                unsigned(settings.slaveId), baud);
}

void pollModbus() {
  const bool received = modbus.poll();
  const unsigned long now = millis();
  if (received) {
    lastModbusRequest = now;
  }
  const bool online = received ||
      (modbusOnline && now - lastModbusRequest < modbusTimeoutMs);
  redraw = redraw || (screen == Screen::Main && online != modbusOnline);
  modbusOnline = online;
}

void loadSettings() {
  nvsReady = preferences.begin("pt100", false);
  if (!nvsReady) {
    Serial.println("NVS gagal dibuka. Menggunakan pengaturan bawaan.");
    return;
  }
  Settings saved = defaultSettings;
  const bool hasCurrent = preferences.isKey(settingsKey);
  const char *key = hasCurrent ? settingsKey : "settings-v1";
  const size_t size = hasCurrent ? sizeof(saved) : legacySettingsSize;
  if (preferences.isKey(key) && preferences.getBytesLength(key) == size &&
      preferences.getBytes(key, &saved, size) == size &&
      saved.tag <= 999 && saved.slaveId >= 1 && saved.slaveId <= 247 &&
      saved.baudIndex < sizeof(baudRates) / sizeof(baudRates[0]) &&
      saved.backlight <= 1) {
    settings = saved;
  }
}

bool temperatureValid() {
  return fault == 0 && isfinite(temperature) &&
         temperature >= -200.0f && temperature <= 850.0f;
}

void updateInputRegisters() {
  inputRegisters[0] = temperatureValid()
      ? static_cast<uint16_t>(static_cast<int16_t>(lroundf(temperature * 10.0f)))
      : invalidTemperature;
  inputRegisters[1] = fault != 0 ? 1 : temperatureValid() ? 0 : sampled ? 2 : 3;
  inputRegisters[2] = fault;
  inputRegisters[3] = settings.tag;
}

void handleKey(Key key) {
  redraw = true;
  const bool up = key == Key::Up;
  const bool adjust = up || key == Key::Down;

  switch (screen) {
    case Screen::Main:
      if (key == Key::Back) {
        configurationItem = 0;
        screen = Screen::Configuration;
      } else if (key == Key::Down) {
        screen = Screen::DeviceInfo;
      }
      break;
    case Screen::DeviceInfo:
      if (key == Key::Back || adjust) {
        screen = Screen::Main;
      } else if (key == Key::Ok) {
        configurationItem = 0;
        screen = Screen::Configuration;
      }
      break;
    case Screen::Configuration:
      if (key == Key::Back) {
        screen = Screen::Main;
      } else if (key == Key::Ok) {
        constexpr Screen submenus[] = {Screen::Modbus, Screen::Calibration, Screen::Device};
        screen = submenus[configurationItem];
        menuItem = 0;
      } else if (adjust) {
        configurationItem = (configurationItem + (up ? 2 : 1)) % 3;
      }
      break;
    case Screen::Modbus:
    case Screen::Calibration:
    case Screen::Device: {
      const int itemCount = screen == Screen::Device ? 2 : 3;
      if (key == Key::Back) {
        screen = Screen::Configuration;
      } else if (adjust) {
        menuItem = (menuItem + (up ? itemCount - 1 : 1)) % itemCount;
      } else if (key == Key::Ok) {
        if (screen == Screen::Modbus) {
          draft = settings;
          tagDigit = 0;
          screen = Screen::Edit;
        } else if (screen == Screen::Device) {
          draft = menuItem == 0 ? settings : defaultSettings;
          saveFailed = false;
          screen = menuItem == 0 ? Screen::Backlight : Screen::Confirm;
        } else {
          screen = Screen::Unavailable;
        }
      }
      break;
    }
    case Screen::Unavailable:
      if (key == Key::Back || key == Key::Ok) {
        screen = Screen::Calibration;
      }
      break;
    case Screen::Edit:
      if (key == Key::Back) {
        screen = Screen::Modbus;
      } else if (key == Key::Ok) {
        if (menuItem == 0 && tagDigit < 2) {
          ++tagDigit;
        } else {
          saveFailed = false;
          screen = Screen::Confirm;
        }
      } else if (adjust) {
        if (menuItem == 0) {
          constexpr int places[] = {100, 10, 1};
          const int place = places[tagDigit];
          const int digit = (draft.tag / place) % 10;
          const int next = (digit + (up ? 1 : 9)) % 10;
          draft.tag += (next - digit) * place;
        } else if (menuItem == 1) {
          draft.slaveId = constrain(draft.slaveId + (up ? 1 : -1), 1, 247);
        } else {
          draft.baudIndex = 1 - draft.baudIndex;
        }
      }
      break;
    case Screen::Backlight:
      if (key == Key::Back) {
        screen = Screen::Device;
      } else if (key == Key::Ok) {
        saveFailed = false;
        screen = Screen::Confirm;
      } else if (adjust) {
        draft.backlight = !draft.backlight;
      }
      break;
    case Screen::Confirm:
      if (key == Key::Back) {
        screen = configurationItem != 2 ? Screen::Edit :
                 menuItem == 0 ? Screen::Backlight : Screen::Device;
      } else if (key == Key::Ok) {
        if (nvsReady &&
            preferences.putBytes(settingsKey, &draft, sizeof(draft)) == sizeof(draft)) {
          const bool serialChanged = draft.slaveId != settings.slaveId ||
                                     draft.baudIndex != settings.baudIndex;
          settings = draft;
          updateInputRegisters();
          if (serialChanged) {
            startModbus();
          }
          Serial.printf("NVS tersimpan: TT-%03u, ID %u, %lu bps, backlight %s\n",
                        unsigned(settings.tag), unsigned(settings.slaveId),
                        baudRates[settings.baudIndex], settings.backlight ? "ON" : "OFF");
          screen = Screen::Main;
        } else {
          saveFailed = true;
          Serial.println("Pengaturan gagal disimpan ke NVS.");
        }
      }
      break;
  }
}

void pollButtons(unsigned long now) {
  for (Button &button : buttons) {
    const int reading = digitalRead(button.pin);
    if (reading != button.lastReading) {
      button.lastReading = reading;
      button.changedAt = now;
    }

    if (reading != button.stableState &&
        now - button.changedAt >= buttonDebounceMs) {
      button.stableState = reading;
      if (reading == LOW && lcdReady) {
        button.repeatAt = now;
        button.repeatWait = repeatDelayMs;
        handleKey(button.key);
      }
    }
    if (lcdReady && screen == Screen::Edit && menuItem != 2 &&
        (button.key == Key::Up || button.key == Key::Down) &&
        reading == LOW && button.stableState == LOW &&
        now - button.repeatAt >= button.repeatWait) {
      button.repeatAt = now;
      button.repeatWait = repeatIntervalMs;
      handleKey(button.key);
    }
  }
}

void showCells(uint8_t row, const uint8_t *cells) {
  static uint8_t displayed[lcdRows][lcdColumns];
  static bool initialized[lcdRows] = {};
  if (initialized[row] && memcmp(displayed[row], cells, lcdColumns) == 0) {
    return;
  }
  lcd.setCursor(0, row);
  lcd.write(cells, lcdColumns);
  memcpy(displayed[row], cells, lcdColumns);
  initialized[row] = true;
}

void showLine(uint8_t row, const char *message) {
  char line[lcdColumns + 1];
  snprintf(line, sizeof(line), "%-20.20s", message);
  showCells(row, reinterpret_cast<const uint8_t *>(line));
}

void showMenu(const char *title, const char *const *labels, int count, int selected) {
  showLine(0, title);
  for (int item = 0; item < lcdRows - 1; ++item) {
    char line[lcdColumns + 1] = {};
    if (item < count) {
      snprintf(line, sizeof(line), "%c%s", item == selected ? '>' : ' ', labels[item]);
    }
    showLine(item + 1, line);
  }
}

void drawScreen() {
  char line[lcdColumns + 1];
  switch (screen) {
    case Screen::Main:
      snprintf(line, sizeof(line), "TT-%03u        PT-100", unsigned(settings.tag));
      showLine(0, line);
      if (temperatureValid()) {
        snprintf(line, sizeof(line), "Temp   : %.1f %cC", temperature, 223);
      } else {
        snprintf(line, sizeof(line), "Temp   : --.- %cC", 223);
      }
      showLine(1, line);
      showLine(2, modbusOnline ? "Com    : ok" : "Com    : off");
      if (fault != 0) {
        snprintf(line, sizeof(line), "Status : fault 0x%02X", unsigned(fault));
      } else {
        snprintf(line, sizeof(line), "Status : %s",
                 temperatureValid() ? "normal" : sampled ? "invalid" : "waiting");
      }
      showLine(3, line);
      return;
    case Screen::DeviceInfo:
      showLine(0, "--DEVICE INFO--");
      snprintf(line, sizeof(line), "Slave ID : %03u", unsigned(settings.slaveId));
      showLine(1, line);
      snprintf(line, sizeof(line), "Baud     : %lu Bps", baudRates[settings.baudIndex]);
      showLine(2, line);
      showLine(3, "Parity   : 8N1");
      return;
    case Screen::Configuration:
      showMenu("--CONFIGURATION--", configurationLabels, 3, configurationItem);
      return;
    case Screen::Modbus:
      showMenu("--MODBUS SETTING--", menuLabels, 3, menuItem);
      return;
    case Screen::Calibration:
      showMenu("--CALIBRATION--", calibrationLabels, 3, menuItem);
      return;
    case Screen::Device:
      showMenu("--DEVICE SETTINGS--", deviceLabels, 2, menuItem);
      return;
    case Screen::Unavailable:
      showLine(0, calibrationLabels[menuItem]);
      showLine(1, "Belum tersedia");
      showLine(2, "");
      showLine(3, "OK/BACK: Kembali");
      return;
    case Screen::Backlight:
      showLine(0, "Backlight LCD");
      showLine(1, draft.backlight ? "ON" : "OFF");
      showLine(2, "OFF: redup di utama");
      showLine(3, "OK:Lanjut BACK:Batal");
      return;
    case Screen::Edit:
    case Screen::Confirm:
      break;
  }

  if (screen == Screen::Confirm && configurationItem == 2) {
    const bool reset = menuItem == 1;
    showLine(0, saveFailed ? "Gagal simpan ke NVS" :
                reset ? "Reset ke bawaan?" : "Simpan backlight?");
    showLine(1, reset ? "TT-101 / ID 001" : draft.backlight ? "ON" : "OFF");
    showLine(2, reset ? "9600 bps / Lampu ON" : "");
    showLine(3, "OK:Ya   BACK:Batal");
    return;
  }

  if (menuItem == 0) {
    snprintf(line, sizeof(line), "TT-%03u", unsigned(draft.tag));
  } else if (menuItem == 1) {
    snprintf(line, sizeof(line), "%03u  (1-247)", unsigned(draft.slaveId));
  } else {
    snprintf(line, sizeof(line), "%lu bps", baudRates[draft.baudIndex]);
  }

  showLine(1, line);
  if (screen == Screen::Confirm) {
    showLine(0, saveFailed ? "Gagal simpan ke NVS" : "Simpan perubahan?");
    showLine(2, menuLabels[menuItem]);
    showLine(3, saveFailed ? "OK:Coba BACK:Edit" : "OK:Simpan BACK:Edit");
  } else {
    showLine(0, menuLabels[menuItem]);
    if (menuItem == 0) {
      snprintf(line, sizeof(line), "%*s^", 3 + tagDigit, "");
      showLine(2, line);
    } else {
      showLine(2, "UP/DOWN: Ubah nilai");
    }
    showLine(3, "OK:Lanjut BACK:Batal");
  }
}
}

void setup() {
  Serial.begin(115200);
  for (const Button &button : buttons) {
    pinMode(button.pin, INPUT_PULLUP);
  }
  loadSettings();

  Wire.begin(lcdSda, lcdScl, 100000);
  const int lcdStatus = lcd.begin(lcdColumns, lcdRows);
  lcdReady = lcdStatus == 0;
  if (lcdReady) {
    lcd.backlight();
    backlightLit = true;
  } else {
    Serial.printf("LCD I2C gagal dimulai (kode %d)\n", lcdStatus);
  }

  rtd.begin(MAX31865_3WIRE);
  rtd.enable50Hz(true);
  updateInputRegisters();
  modbus.configureInputRegisters(inputRegisters,
                                 sizeof(inputRegisters) / sizeof(inputRegisters[0]));
  startModbus();
}

void loop() {
  pollModbus();
  const unsigned long now = millis();
  pollButtons(now);

  static unsigned long lastSampleAt = now - sampleIntervalMs;
  if (now - lastSampleAt >= sampleIntervalMs) {
    lastSampleAt = now;
    temperature = rtd.temperature(nominalOhms, referenceOhms);
    fault = rtd.readFault();
    sampled = true;
    updateInputRegisters();
    redraw = redraw || screen == Screen::Main;
    if (fault != 0) {
      Serial.printf("Bacaan PT100 gagal, fault MAX31865 0x%02X\n",
                    unsigned(fault));
      rtd.clearFault();
    } else if (temperatureValid()) {
      Serial.printf("Suhu PT100: %.2f C\n", temperature);
    } else {
      Serial.println("Bacaan PT100 di luar rentang atau tidak valid");
    }
  }
  if (lcdReady && redraw) {
    const bool light = settings.backlight || screen != Screen::Main;
    if (light != backlightLit) {
      if (light) {
        lcd.backlight();
      } else {
        lcd.noBacklight();
      }
      backlightLit = light;
    }
    drawScreen();
    redraw = false;
  }
}
