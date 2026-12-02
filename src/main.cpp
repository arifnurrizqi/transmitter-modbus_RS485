#include <Arduino.h>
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
constexpr float nominalOhms = 100.0f;
constexpr float referenceOhms = 430.0f;
constexpr unsigned long sampleIntervalMs = 1000;

Adafruit_MAX31865 rtd(rtdCs, rtdMosi, rtdMiso, rtdClock);
hd44780_I2Cexp lcd;
bool lcdReady = false;

void showLine(uint8_t row, const char *message) {
  if (!lcdReady) {
    return;
  }

  char line[lcdColumns + 1];
  snprintf(line, sizeof(line), "%-20.20s", message);
  lcd.setCursor(0, row);
  lcd.print(line);
}
}

void setup() {
  Serial.begin(115200);
  Wire.begin(lcdSda, lcdScl, 100000);
  const int lcdStatus = lcd.begin(lcdColumns, lcdRows);
  lcdReady = lcdStatus == 0;
  if (lcdReady) {
    lcd.backlight();
    showLine(0, "PT100 - MAX31865");
    showLine(1, "Sensor 3 kabel");
  } else {
    Serial.printf("LCD I2C gagal dimulai (kode %d)\n", lcdStatus);
  }

  rtd.begin(MAX31865_3WIRE);
  rtd.enable50Hz(true);
}

void loop() {
  const float temperature = rtd.temperature(nominalOhms, referenceOhms);
  const uint8_t fault = rtd.readFault();
  char message[lcdColumns + 1];

  if (fault != 0 || !isfinite(temperature) ||
      temperature < -200.0f || temperature > 850.0f) {
    showLine(2, "Suhu: --");
    if (fault != 0) {
      snprintf(message, sizeof(message), "Fault MAX31865: %02X",
               static_cast<unsigned int>(fault));
      showLine(3, message);
      Serial.printf("Bacaan PT100 gagal, fault MAX31865 0x%02X\n",
                    static_cast<unsigned int>(fault));
      rtd.clearFault();
    } else {
      showLine(3, "Bacaan tidak valid");
      Serial.println("Bacaan PT100 di luar rentang atau tidak valid");
    }
  } else {
    snprintf(message, sizeof(message), "Suhu: %.2f %cC", temperature, 223);
    showLine(2, message);
    showLine(3, "Status: OK");
    Serial.printf("Suhu PT100: %.2f C\n", temperature);
  }

  delay(sampleIntervalMs);
}
